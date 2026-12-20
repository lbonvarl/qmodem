#include "AppContext.h"

#include "Theme.h"
#include "TileNetwork.h"
#include "controller/GnssController.h"
#include "controller/ModemController.h"
#include "library/CommandLibrary.h"
#include "system/ModemManagerClient.h"
#include "system/NetStats.h"
#include "system/NetworkManagerClient.h"
#include "system/Notifier.h"
#include "system/SystemStatus.h"
#include "terminal/TerminalModel.h"
#include "util/Paths.h"
#include "util/Redact.h"
#include "util/Settings.h"

#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QRegularExpression>
#include <QUrl>

AppContext::AppContext(const AppOptions &options, Theme *theme, Settings *settings, QObject *parent)
    : QObject(parent)
    , m_options(options)
    , m_theme(theme)
    , m_settings(settings)
    , m_library(new CommandLibrary(this))
    , m_modem(new ModemController(settings, this))
    , m_serialPorts(new SerialPorts(this))
    , m_esim(new EsimService(m_modem, settings, this))
    , m_gnss(new GnssController(this))
    , m_mm(new ModemManagerClient(this))
    , m_nm(new NetworkManagerClient(this))
    , m_net(new NetStats(this))
    , m_system(new SystemStatus(this))
    , m_notifier(new Notifier(this))
    , m_terminal(nullptr)
{
    m_library->loadDefaults();
    m_terminal = new TerminalModel(m_modem, m_library, m_settings, this);
    m_modem->setPortOverrides(options.atPort, options.nmeaPort);
    if (!options.profile.isEmpty()) m_modem->setProfileOverride(options.profile);
    m_notifier->setEnabled(m_settings->notifications());
    connect(m_settings, &Settings::changed, this, [this] { m_notifier->setEnabled(m_settings->notifications()); });

    // Ports discovered -> GNSS source, ModemManager conflict check, host netdev.
    connect(m_modem, &ModemController::sessionChanged, this, [this] {
        const QVariantMap ports = m_modem->ports();
        const QString at = ports.value(QStringLiteral("at")).toString();
        const QString nmea = m_modem->nmeaPort();
        m_mm->setOwnPorts({ at, nmea });
#ifdef Q_OS_WIN
        if (!m_options.noSystem) {
            const QString usbDevice = ports.value(QStringLiteral("usbPath")).toString();
            m_nm->setUsbDevice(usbDevice);
            m_mm->setUsbDevice(usbDevice);
            m_nm->refresh();
            m_mm->refresh();
        }
#endif
        applyNmeaPort();
        // NetworkManager's interface wins while it is connected: modems with two
        // network interfaces (Cinterion ECM) may carry data on either.
        const QString netdev = !m_nm->ipInterface().isEmpty() ? m_nm->ipInterface()
                                                              : ports.value(QStringLiteral("netdev")).toString();
        if (!netdev.isEmpty()) m_net->setInterfaceName(netdev);
#ifdef Q_OS_WIN
        else m_net->setInterfaceName({});
#endif
    });
    connect(m_modem, &ModemController::gnssEngineStarted, m_gnss, &GnssController::engineStarted);
    connect(m_modem, &ModemController::nmeaSentence, this, [this](const QString &line) {
        if (m_options.replayNmea.isEmpty() && m_modem->capabilities().value(QStringLiteral("gnssInBand")).toBool()) m_gnss->feedLine(line);
    });
    connect(m_modem, &ModemController::gnssFixReceived, this, [this](const QVariantMap &fix) {
        if (m_options.replayNmea.isEmpty()) m_gnss->feedFix(fix);
    });
    connect(m_modem, &ModemController::capabilitiesChanged, this, [this] {
        if (m_options.replayNmea.isEmpty()) m_gnss->setInBand(m_modem->capabilities().value(QStringLiteral("gnssInBand")).toBool());
        applyNmeaPort(); // the variant (and so GNSS) is known once the identity is read
    });
    // Modems whose NMEA port streams only on request (profile setting "nmeaStart").
    connect(m_modem, &ModemController::profileChanged, this, [this] {
        m_gnss->setStartCommand(m_modem->profile().value(QStringLiteral("settings")).toMap()
                                    .value(QStringLiteral("nmeaStart")).toString());
    });
    connect(m_gnss, &GnssController::fixAcquired, this, [this](double ttff) {
        const QString text = ttff >= 0 ? tr("GNSS fix acquired (TTFF %1 s)").arg(ttff, 0, 'f', 1) : tr("GNSS fix acquired");
        m_modem->logEvent(QStringLiteral("gnss"), text);
    });
    connect(m_gnss, &GnssController::fixLost, this, [this] { m_modem->logEvent(QStringLiteral("gnss"), tr("GNSS fix lost")); });

    connect(m_modem, &ModemController::eventLogged, this, [this](const QString &kind, const QString &text) {
        static const QRegularExpression important(QStringLiteral("lost|denied|Not registered|SIM state|restarted|powered down"),
                                                  QRegularExpression::CaseInsensitiveOption);
        if (important.match(text).hasMatch()) m_notifier->notify(QStringLiteral("qmodem"), text, kind == QLatin1String("port"));
    });
    connect(m_nm, &NetworkManagerClient::actionFinished, this, [this](const QString &action, bool ok, const QString &message) {
        if (action == QLatin1String("connect") || action == QLatin1String("disconnect"))
            m_modem->logEvent(QStringLiteral("data"), ok ? tr("NetworkManager: %1 done").arg(action)
                                                         : tr("NetworkManager: %1 failed — %2").arg(action, message));
    });
    connect(m_nm, &NetworkManagerClient::changed, this, [this] {
        if (!m_nm->ipInterface().isEmpty()) m_net->setInterfaceName(m_nm->ipInterface());
    });

    connect(m_mm, &ModemManagerClient::changed, this, &AppContext::updateIntegration);
    connect(m_system, &SystemStatus::helperFinished, this, [this](const QString &action, bool ok, const QString &message) {
        m_modem->logEvent(QStringLiteral("setup"), ok ? tr("%1: done").arg(action) : tr("%1: %2").arg(action, message));
        m_mm->refresh();
    });

    m_systemTimer.setInterval(5000);
    connect(&m_systemTimer, &QTimer::timeout, this, [this] {
        m_nm->refresh();
        m_mm->refresh();
    });
    m_startFallback.setSingleShot(true);
    m_startFallback.setInterval(2500);
    connect(&m_startFallback, &QTimer::timeout, this, [this] {
        if (!m_started) {
            m_started = true;
            m_modem->start();
        }
    });
}

AppContext::~AppContext() = default;

QString AppContext::version() const
{
    return QStringLiteral(QMODEM_VERSION);
}

QVariantList AppContext::modemProfiles() const
{
    QVariantList out;
    for (const ModemProfile &p : ModemProfiles::all()) out << p.toMap();
    return out;
}

QString AppContext::modemProfileDirectory() const
{
    return ModemProfiles::userDirectory();
}

QString AppContext::displayPath(const QString &path) const
{
#ifdef Q_OS_WIN
    const QString clean = QDir::cleanPath(path);
    for (const char *var : { "LOCALAPPDATA", "APPDATA", "USERPROFILE" }) {
        const QString base = QDir::cleanPath(QDir::fromNativeSeparators(qEnvironmentVariable(var)));
        if (base.isEmpty() || !clean.startsWith(base + u'/', Qt::CaseInsensitive)) continue;
        return QDir::toNativeSeparators(QStringLiteral("%%1%").arg(QLatin1String(var)) + clean.mid(base.size()));
    }
    return QDir::toNativeSeparators(clean);
#endif
    const QString home = QDir::homePath();
    if (path.startsWith(home + u'/')) return QStringLiteral("~") + path.mid(home.size());
    return path;
}

void AppContext::reloadModemProfiles()
{
    ModemProfiles::reload();
    emit modemProfilesChanged();
    m_modem->reconnect();
}

void AppContext::start()
{
    if (!m_options.replayNmea.isEmpty()) m_gnss->replayFile(m_options.replayNmea, 250);
    if (m_options.noSystem || !m_mm->running()) {
        m_started = true;
        m_modem->start();
    } else {
        // Wait for ModemManager's port list before opening anything it may hold.
        connect(m_mm, &ModemManagerClient::changed, this, [this] {
            if (m_started || !m_mm->hasModem()) return;
            m_started = true;
            updateIntegration();
            m_modem->start();
        });
        m_startFallback.start();
        m_mm->refresh();
    }
    if (!m_options.noSystem) {
        m_nm->refresh();
        m_systemTimer.start();
    }
}

void AppContext::shutdown()
{
    m_systemTimer.stop();
    m_gnss->stopRecording();
    m_modem->shutdown();
}

bool AppContext::mmManagesModem() const
{
    return !m_options.noSystem && m_mm->running() && m_mm->hasModem();
}

void AppContext::updateIntegration()
{
    QString issue;
    const QString at = QFileInfo(m_modem->ports().value(QStringLiteral("at")).toString()).fileName();
    if (!m_options.noSystem && !at.isEmpty() && !m_mm->conflicts().filter(at).isEmpty())
        issue = tr("ModemManager is using %1. Install the qmodem port rule (Setup) so it leaves the AT and NMEA ports to qmodem.").arg(at);
    if (issue != m_issue) {
        m_issue = issue;
        m_modem->setHold(issue);
        emit integrationChanged();
    } else {
        emit integrationChanged();
    }
    // GNSS follows the same rule for the NMEA port.
    applyNmeaPort();
}

// The NMEA port feeds GNSS unless ModemManager holds it, or the modem variant has no
// receiver (profile setting noGnssRevision, as on the EG91-E), which still streams empty
// sentences on it.
void AppContext::applyNmeaPort()
{
    if (!m_options.replayNmea.isEmpty()) return;
    const QString nmea = m_modem->nmeaPort();
    const QVariantMap caps = m_modem->capabilities();
    const bool noReceiver = caps.value(QStringLiteral("noGnssReceiver")).toBool();
    const bool nmeaHeld = !nmea.isEmpty() && !m_mm->conflicts().filter(QFileInfo(nmea).fileName()).isEmpty();
    m_gnss->setNmeaPort(nmeaHeld || noReceiver ? QString() : nmea);
}

QString AppContext::redact(const QString &kind, const QVariant &value) const
{
    const QString v = value.toString();
    if (!m_settings->redact() || v.isEmpty()) return v;
    if (kind == QLatin1String("location")) return QStringLiteral("••.••••");
    if (kind == QLatin1String("ip")) return v.contains(u':') ? QStringLiteral("••••:••••") : v.section(u'.', 0, 0) + QStringLiteral(".•.•.•");
    if (kind == QLatin1String("cell")) return QStringLiteral("••••");
    // Keep the first 4 characters (issuer / MCC) and mask the rest.
    if (v.size() <= 4) return QStringLiteral("••••");
    return v.left(4) + QString(v.size() - 4, QChar(0x2022));
}

QString AppContext::redactText(const QString &text) const
{
    return m_settings->redact() ? Redact::text(text) : text;
}

void AppContext::copyToClipboard(const QString &text) const
{
    if (QClipboard *c = QGuiApplication::clipboard()) c->setText(text);
}

void AppContext::openUrl(const QString &url) const
{
    QDesktopServices::openUrl(QUrl::fromUserInput(url));
}

QString AppContext::stateDirectory() const
{
    return Paths::privateStateDir();
}

QString AppContext::tileCacheDirectory() const
{
    return TileNetworkAccessManager::cacheDirectory();
}

QString AppContext::themeOverrideFile() const
{
    return Theme::overrideFile();
}
