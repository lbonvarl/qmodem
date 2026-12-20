#include "system/ModemManagerClient.h"

#include "system/Process.h"
#include "system/WinMbn.h"

#ifndef Q_OS_WIN
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusServiceWatcher>
#endif
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTimer>

#ifndef Q_OS_WIN
namespace {
const QString kService = QStringLiteral("org.freedesktop.ModemManager1");
}
#endif

#ifdef Q_OS_WIN

// Windows' mobile broadband service stands in for ModemManager (system/WinMbn):
// it drives the modem's network adapter and never opens a COM port, so it
// conflicts with none of qmodem's ports. A modem without a mobile broadband
// interface (the Thingy:91 X) shows as no modem.
ModemManagerClient::ModemManagerClient(QObject *parent)
    : QObject(parent)
    , m_installed(true) // part of Windows
{
}

void ModemManagerClient::refresh()
{
    if (m_refreshing) return;
    m_refreshing = true;
    const WinMbn::Status s = WinMbn::queryForUsbDevice(m_usbDevice);
    m_refreshing = false;
    m_running = s.service;
    m_lastError = s.service ? QString() : s.error;
    if (!s.hasInterface) {
        clearModem();
    } else {
        m_modemPath = s.interfaceId;
        m_state = WinMbn::registrationText(s.registerState);
        m_powerState = s.radioOn ? QStringLiteral("on") : QStringLiteral("off");
        m_primaryPort = WinMbn::adapter(s.interfaceId).name;
        m_signal = WinMbn::signalPercent(s.signal);
        m_ports.clear();
        computeConflicts();
    }
    emit changed();
}

void ModemManagerClient::setEnabled(bool enabled)
{
    const QString action = enabled ? QStringLiteral("enable") : QStringLiteral("disable");
    QString error;
    const bool ok = !m_modemPath.isEmpty() && WinMbn::setRadio(m_modemPath, enabled, &error);
    if (m_modemPath.isEmpty()) error = QStringLiteral("no mobile broadband modem");
    emit actionFinished(action, ok, error);
    // The service switches the radio after answering.
    QTimer::singleShot(2000, this, &ModemManagerClient::refresh);
}

#else

ModemManagerClient::ModemManagerClient(QObject *parent)
    : QObject(parent)
    , m_installed(Process::exists(QStringLiteral("mmcli")))
{

#ifndef Q_OS_WIN
    QDBusConnection bus = QDBusConnection::systemBus();
    if (bus.isConnected()) {
        m_watcher = new QDBusServiceWatcher(kService, bus,
                                            QDBusServiceWatcher::WatchForOwnerChange, this);
        connect(m_watcher, &QDBusServiceWatcher::serviceOwnerChanged, this,
                [this](const QString &, const QString &, const QString &newOwner) {
                    m_running = !newOwner.isEmpty();
                    if (!m_running) clearModem();
                    emit changed();
                    if (m_running) refresh();
                });
        m_running = bus.interface() && bus.interface()->isServiceRegistered(kService).value();
    }
#endif
}

#endif // Q_OS_WIN

void ModemManagerClient::setOwnPorts(const QStringList &devicePaths)
{
    m_ownPorts.clear();
    for (const QString &p : devicePaths)
        if (!p.isEmpty()) m_ownPorts << QFileInfo(p).fileName();
    computeConflicts();
    emit changed();
}

QVariantMap ModemManagerClient::parseModemJson(const QByteArray &json)
{
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    const QJsonObject modem = root.value(QStringLiteral("modem")).toObject();
    if (modem.isEmpty()) return {};
    const QJsonObject generic = modem.value(QStringLiteral("generic")).toObject();
    QVariantMap m;
    m.insert(QStringLiteral("path"), modem.value(QStringLiteral("dbus-path")).toString());
    m.insert(QStringLiteral("state"), generic.value(QStringLiteral("state")).toString());
    m.insert(QStringLiteral("powerState"), generic.value(QStringLiteral("power-state")).toString());
    m.insert(QStringLiteral("primaryPort"), generic.value(QStringLiteral("primary-port")).toString());
    m.insert(QStringLiteral("signal"),
             generic.value(QStringLiteral("signal-quality")).toObject().value(QStringLiteral("value")).toString().toInt());
    QVariantList ports;
    static const QRegularExpression portRe(QStringLiteral("^(\\S+)\\s+\\(([^)]+)\\)$"));
    for (const QJsonValue &v : generic.value(QStringLiteral("ports")).toArray()) {
        const auto match = portRe.match(v.toString().trimmed());
        if (!match.hasMatch()) continue;
        ports << QVariantMap{ { QStringLiteral("name"), match.captured(1) },
                              { QStringLiteral("type"), match.captured(2) } };
    }
    m.insert(QStringLiteral("ports"), ports);
    return m;
}

#ifndef Q_OS_WIN
void ModemManagerClient::refresh()
{
    if (!m_installed || m_refreshing) return;
    if (!m_running) {
        clearModem();
        emit changed();
        return;
    }
    m_refreshing = true;
    Process::run(this, QStringLiteral("mmcli"), { QStringLiteral("-m"), QStringLiteral("any"), QStringLiteral("-J") },
                 [this](const ProcessResult &r) {
                     m_refreshing = false;
                     if (!r.ok()) {
                         clearModem();
                         m_lastError = r.errorText();
                         emit changed();
                         return;
                     }
                     m_lastError.clear();
                     applyModem(parseModemJson(r.out));
                 },
                 8000);
}
#endif

void ModemManagerClient::applyModem(const QVariantMap &modem)
{
    if (modem.isEmpty()) {
        clearModem();
    } else {
        m_modemPath = modem.value(QStringLiteral("path")).toString();
        if (m_modemPath.isEmpty()) m_modemPath = QStringLiteral("any");
        m_state = modem.value(QStringLiteral("state")).toString();
        m_powerState = modem.value(QStringLiteral("powerState")).toString();
        m_primaryPort = modem.value(QStringLiteral("primaryPort")).toString();
        m_signal = modem.value(QStringLiteral("signal")).toInt();
        m_ports = modem.value(QStringLiteral("ports")).toList();
    }
    computeConflicts();
    emit changed();
}

void ModemManagerClient::clearModem()
{
    m_modemPath.clear();
    m_state.clear();
    m_powerState.clear();
    m_primaryPort.clear();
    m_ports.clear();
    m_signal = -1;
    computeConflicts();
}

void ModemManagerClient::computeConflicts()
{
    m_conflicts.clear();
    for (const QVariant &v : std::as_const(m_ports)) {
        const QVariantMap p = v.toMap();
        const QString name = p.value(QStringLiteral("name")).toString();
        const QString type = p.value(QStringLiteral("type")).toString();
        if (type == QLatin1String("ignored") || type == QLatin1String("net")) continue;
        if (m_ownPorts.contains(name)) m_conflicts << QStringLiteral("%1 (%2)").arg(name, type);
    }
}

#ifndef Q_OS_WIN
void ModemManagerClient::setEnabled(bool enabled)
{
    if (!m_installed) return;
    const QString action = enabled ? QStringLiteral("enable") : QStringLiteral("disable");
    Process::run(this, QStringLiteral("mmcli"),
                 { QStringLiteral("-m"), QStringLiteral("any"), enabled ? QStringLiteral("-e") : QStringLiteral("-d") },
                 [this, action](const ProcessResult &r) {
                     emit actionFinished(action, r.ok(), r.ok() ? QString() : r.errorText());
                     refresh();
                 },
                 30000);
}
#endif
