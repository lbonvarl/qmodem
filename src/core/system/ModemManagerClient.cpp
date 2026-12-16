#include "system/ModemManagerClient.h"

#include "system/Process.h"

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

#ifndef Q_OS_WIN
namespace {
const QString kService = QStringLiteral("org.freedesktop.ModemManager1");
}
#endif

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
