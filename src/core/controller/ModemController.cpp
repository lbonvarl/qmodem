#include "controller/ModemController.h"

#include "at/AtParse.h"
#include "at/ErrorCodes.h"
#include "cinterion/CinterionParsers.h"
#include "ec25/Ec25Parsers.h"
#include "ec25/Ec25Tables.h"
#include "uicc/Euicc.h"
#include "util/Paths.h"
#include "util/Series.h"
#include "util/Settings.h"
#include "nordic/NordicParsers.h"

#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QRegularExpression>

#include <algorithm>
#include <memory>

namespace P = Ec25Parsers;
namespace T = Ec25Tables;
namespace C = CinterionParsers;

namespace {

constexpr int kSeriesCapacity = 4000;
constexpr int kMaxEvents = 300;
const char *const kGroups[] = { "identity", "sim", "config", "fast", "medium", "packet", "slow", "gnss" };

QString channelsFile()
{
    return Paths::privateStateDir() + QStringLiteral("/open-channels");
}

qint64 nowMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

QString failureText(const AtResult &r)
{
    QString s = r.finalLine();
    if (!r.errorText.isEmpty() && r.status != AtResult::Status::Error) s += QStringLiteral(" — ") + r.errorText;
    return s;
}

// ELS61 ping/DNS run on one of the module's own internet connection profiles
// (AT^SICS). Without one the command fails with "invalid index", which says
// nothing to the user.
QString noInternetProfileText()
{
    return QObject::tr("The module has no internet connection profile (AT^SICS), so it cannot ping or resolve. "
                       "Set one up under \"Module internet profile\" on this page. Module-side tests use their own "
                       "data connection, not the host link, and can use mobile data.");
}

QString internetProfileHint(const AtResult &r)
{
    if (r.status == AtResult::Status::CmeError && r.errorText.contains(QLatin1String("invalid index"), Qt::CaseInsensitive))
        return noInternetProfileText();
    return {};
}

bool matches(const QString &value, const char *pattern)
{
    return QRegularExpression(QString::fromLatin1(pattern)).match(value).hasMatch();
}

// The APDU inside AT+CSIM=<len>,"<apdu>", upper case; empty for other commands.
QString csimApdu(const QString &command)
{
    static const QRegularExpression re(QStringLiteral("^AT\\+CSIM=\\d+,\"?([0-9A-Fa-f]+)\"?$"), QRegularExpression::CaseInsensitiveOption);
    const auto m = re.match(command.trimmed());
    return m.hasMatch() ? m.captured(1).toUpper() : QString();
}

QString csimCommand(const QString &apdu)
{
    return QStringLiteral("AT+CSIM=%1,\"%2\"").arg(apdu.size()).arg(apdu);
}

QString cellText(const QVariantMap &s)
{
    const QString ci = QStringLiteral("CI %1").arg(s.value(QStringLiteral("ciHex")).toString());
    return s.contains(QStringLiteral("pci")) ? QStringLiteral("PCI %1 (%2)").arg(s.value(QStringLiteral("pci")).toString(), ci) : ci;
}

} // namespace

ModemController::ModemController(Settings *settings, QObject *parent)
    : QObject(parent)
    , m_settings(settings)
    , m_engine(new AtEngine(this))
    , m_rsrp(new Series(QStringLiteral("RSRP"), QStringLiteral("dBm"), kSeriesCapacity, this))
    , m_rsrq(new Series(QStringLiteral("RSRQ"), QStringLiteral("dB"), kSeriesCapacity, this))
    , m_sinr(new Series(QStringLiteral("SINR"), QStringLiteral("dB"), kSeriesCapacity, this))
    , m_rssi(new Series(QStringLiteral("RSSI"), QStringLiteral("dBm"), kSeriesCapacity, this))
    , m_temp(new Series(QStringLiteral("Temperature"), QStringLiteral("°C"), kSeriesCapacity, this))
{
    m_discoveryTimer.setSingleShot(true);
    connect(&m_discoveryTimer, &QTimer::timeout, this, &ModemController::start);

    connect(&m_fastTimer, &QTimer::timeout, this, [this] { pollGroup(QStringLiteral("fast")); });
    connect(&m_mediumTimer, &QTimer::timeout, this, [this] { pollGroup(QStringLiteral("medium")); });
    connect(&m_slowTimer, &QTimer::timeout, this, [this] { pollGroup(QStringLiteral("slow")); });

    connect(m_engine, &AtEngine::portLost, this, &ModemController::onPortLost);
    connect(m_engine, &AtEngine::transportChanged, this, &ModemController::transportChanged);
    connect(m_engine, &AtEngine::commandFinished, this, &ModemController::trackChannels);
    // A modem that stops answering (reset into plain AT under CMUX, firmware
    // crash) leaves the port open: after several timeouts in a row, reconnect.
    connect(m_engine, &AtEngine::commandFinished, this, [this](const AtResult &r) {
        if (r.status != AtResult::Status::Timeout) { m_consecutiveTimeouts = 0; return; }
        if (++m_consecutiveTimeouts < 5 || !ready()) return;
        m_consecutiveTimeouts = 0;
        logEvent(QStringLiteral("port"), tr("No answer to five commands in a row; reconnecting"));
        QTimer::singleShot(0, this, [this] {
            if (!m_engine->isOpen()) return;
            m_engine->close();
            onPortLost(tr("no answer from the modem"));
        });
    });
    connect(m_engine, &AtEngine::nmeaSentence, this, &ModemController::nmeaSentence);
    connect(m_engine, &AtEngine::urc, this, [this](const QString &line) {
        const QString prefix = AtParse::prefixOf(line);
        if (m_driver) {
            const ModemState before = m_s;
            m_driver->applyUrc(line, m_s);
            commit(before);
            if (m_driver->name() == QLatin1String("nordic-nrf91")) {
                const auto fix = NordicParsers::gpsFix(line);
                if (!fix.isEmpty()) emit gnssFixReceived(fix);
            }
        }
        if (prefix == QLatin1String("+CEREG") || prefix == QLatin1String("+CGREG") || prefix == QLatin1String("+CREG")) {
            const QString key = prefix == QLatin1String("+CEREG") ? QStringLiteral("eps")
                              : prefix == QLatin1String("+CGREG") ? QStringLiteral("ps") : QStringLiteral("cs");
            const ModemState before = m_s;
            m_s.network.insert(key, P::creg(line, false));
            commit(before);
            pollGroup(QStringLiteral("medium"));
        } else if (prefix == QLatin1String("+CPIN")) {
            pollGroup(QStringLiteral("sim"), true); // a read already running may predate the change
        } else if (prefix == QLatin1String("+CGEV")) {
            logEvent(QStringLiteral("data"), line.mid(7).trimmed());
            pollGroup(QStringLiteral("packet"));
        } else if (line.trimmed() == QLatin1String("RDY")) {
            logEvent(QStringLiteral("module"), tr("Module reports RDY (restarted)"));
        } else if (line.trimmed() == QLatin1String("POWERED DOWN")) {
            logEvent(QStringLiteral("module"), tr("Module powered down"));
        } else if (prefix == QLatin1String("+QIND") || prefix == QLatin1String("+QUSIM")) {
            logEvent(QStringLiteral("module"), line.trimmed());
        } else if (prefix == QLatin1String("%MDMEV") || prefix == QLatin1String("%XMODEMSLEEP")) {
            logEvent(QStringLiteral("module"), line.trimmed());
        } else if (prefix == QLatin1String("%XSIM")) {
            // After CFUN=41 the card finishes initialising after OK: a read started
            // then failed and must run again.
            pollGroup(QStringLiteral("sim"), true);
        }
    });

    if (m_settings) {
        auto apply = [this] {
            m_fastTimer.setInterval(m_settings->pollFastMs());
            m_mediumTimer.setInterval(m_settings->pollMediumMs());
            m_slowTimer.setInterval(m_settings->pollSlowMs());
            emit readOnlyChanged();
        };
        connect(m_settings, &Settings::changed, this, apply);
        apply();
    } else {
        m_fastTimer.setInterval(3000);
        m_mediumTimer.setInterval(10000);
        m_slowTimer.setInterval(30000);
    }
}

ModemController::~ModemController() = default;

bool ModemController::readOnly() const
{
    return m_settings ? m_settings->readOnly() : true;
}

void ModemController::setPortOverrides(const QString &atPort, const QString &nmeaPort)
{
    m_overrideAt = atPort;
    m_overrideNmea = nmeaPort;
}

void ModemController::setHold(const QString &reason)
{
    if (m_hold == reason) return;
    m_hold = reason;
    if (held()) enterHold();
    else start();
}

void ModemController::enterHold()
{
    stopPolling();
    m_discoveryTimer.stop();
    if (m_engine->isOpen()) m_engine->close();
    if (m_userHold) setState(QStringLiteral("disconnected"), tr("Disconnected; the ports are free for other tools"));
    else setState(QStringLiteral("hold"), m_hold);
}

QString ModemController::portMode() const
{
    if (m_userHold) return QStringLiteral("disconnected");
    return m_overrideAt.isEmpty() ? QStringLiteral("auto") : QStringLiteral("manual");
}

void ModemController::connectPort(const QString &atPort, const QString &nmeaPort)
{
    if (atPort.isEmpty()) return;
    const bool same = !m_userHold && m_overrideAt == atPort && m_engine->isOpen();
    m_overrideAt = atPort;
    m_overrideNmea = nmeaPort;
    m_userHold = false;
    if (same) {
        if (!nmeaPort.isEmpty()) m_ports.nmea = nmeaPort;
        emit sessionChanged(); // the NMEA port may have changed
        return;
    }
    logEvent(QStringLiteral("port"), tr("Connecting to %1").arg(atPort));
    reconnect();
}

void ModemController::disconnectPort()
{
    if (m_userHold) return;
    // A band or RAT change has the radio offline until it completes or its
    // recovery command runs: closing the port now would leave it there.
    if (!m_offlineActions.isEmpty()) {
        emit actionFinished(QStringLiteral("disconnect"), false,
                            tr("Wait for %1 to finish before disconnecting").arg(QStringList(m_offlineActions.begin(), m_offlineActions.end()).join(QStringLiteral(", "))));
        return;
    }
    m_userHold = true;
    const QString port = m_ports.at.isEmpty() ? tr("the modem") : m_ports.at;
    auto finish = [this, port] {
        if (!m_userHold) return; // connected again meanwhile
        logEvent(QStringLiteral("port"), tr("Disconnected from %1").arg(port));
        enterHold();
        emit sessionChanged(); // nmeaPort() is now empty
        emit actionFinished(QStringLiteral("disconnect"), true, {});
    };
    if (m_openChannels.isEmpty() || !m_engine->isOpen()) { finish(); return; }
    // Logical channels we opened would stay open on the card: close them first.
    stopPolling();
    auto remaining = std::make_shared<int>(int(m_openChannels.size()));
    const QList<int> channels = openChannels();
    for (int ch : channels) {
        closeChannel(ch, [remaining, finish] {
            if (--*remaining == 0) finish();
        }, AtRequest::Interactive);
    }
}

void ModemController::resume()
{
    if (!m_userHold) return;
    m_userHold = false;
    logEvent(QStringLiteral("port"), tr("Connecting again"));
    reconnect();
}

void ModemController::autoConnect()
{
    m_overrideAt.clear();
    m_overrideNmea.clear();
    m_userHold = false;
    logEvent(QStringLiteral("port"), tr("Looking for the modem automatically"));
    reconnect();
}

// Profile from the USB id, so the UI knows the modem even while the port is on
// hold; ATI confirms or refines it once the port is open.
void ModemController::provisionalProfile()
{
    if (!m_ports.found || m_ports.profileId.isEmpty()) return;
    if (m_driver && m_driver->profile().id == m_ports.profileId) return;
    QString reason;
    const QString forced = !m_profileOverride.isEmpty() ? m_profileOverride
                         : m_settings ? m_settings->modemProfile() : QString();
    const ModemProfile p = ModemProfiles::resolve(m_ports.vendorId, m_ports.productId, {}, forced, &reason);
    if (!m_driver || m_driver->profile().id != p.id) useProfile(p, reason);
}

void ModemController::setState(const QString &state, const QString &detail)
{
    if (m_state == state && m_stateDetail == detail) return;
    m_state = state;
    m_stateDetail = detail;
    emit sessionChanged();
}

void ModemController::start()
{
    if (held()) {
        enterHold();
        return;
    }
    if (m_engine->isOpen()) return;

    if (!m_overrideAt.isEmpty()) {
        // A chosen port: the rest of its device (profile, NMEA, QMI) when it is a
        // known modem; just the port otherwise (PTYs, other hardware).
        m_ports = Discovery::findByPort(m_overrideAt, m_discoveryRoot);
        if (!m_overrideNmea.isEmpty()) m_ports.nmea = m_overrideNmea;
        if (m_ports.product.isEmpty()) m_ports.product = QStringLiteral("override");
    } else {
        m_ports = Discovery::find(m_discoveryRoot);
    }
    provisionalProfile();
    emit sessionChanged();

    if (!m_ports.found || m_ports.at.isEmpty()) {
        QStringList known;
        for (const ModemProfile &p : ModemProfiles::all())
            for (const ModemProfile::UsbId &u : p.usb) known << QStringLiteral("%1 %2 (%3:%4)").arg(p.vendor, p.name, u.vid, u.pid);
        setState(QStringLiteral("searching"), tr("Looking for a supported modem: %1…").arg(known.join(QStringLiteral(", "))));
        m_discoveryTimer.start(3000);
        return;
    }
    tryOpen();
}

void ModemController::reconnect()
{
    m_cmuxFailedPort.clear(); // an explicit reconnect retries CMUX
    stopPolling();
    m_engine->close();
    m_discoveryTimer.stop();
    start();
}

void ModemController::tryOpen()
{
    QString err;
    const bool exclusive = m_settings ? m_settings->exclusivePort() : true;
    if (!m_engine->open(m_ports.at, exclusive, &err)) {
        const bool denied = err.contains(QLatin1String("ermission"));
        const bool busy = err.contains(QLatin1String("busy"), Qt::CaseInsensitive);
        setState(denied ? QStringLiteral("no-permission") : busy ? QStringLiteral("port-busy") : QStringLiteral("error"),
                 QStringLiteral("%1: %2").arg(m_ports.at, err));
        m_discoveryTimer.start(5000);
        return;
    }
    setState(QStringLiteral("initialising"), tr("Opened %1").arg(m_ports.at));
    initSession();
}

void ModemController::onPortLost(const QString &reason)
{
    stopPolling();
    m_groupsInFlight.clear();
    m_groupsRerun.clear();
    if (!m_openChannels.isEmpty()) {
        m_openChannels.clear(); // a module reset closes them
        persistChannels();
        emit uiccChanged();
    }
    setState(QStringLiteral("lost"), tr("Port lost: %1").arg(reason));
    logEvent(QStringLiteral("port"), tr("AT port lost (%1)").arg(reason));
    m_discoveryTimer.start(2000);
}

void ModemController::initSession()
{
    m_cmuxAttempted = false;
    m_engine->send(QStringLiteral("AT"), AtRequest::Action, [this](const AtResult &r) {
        if (!r.ok()) {
            const QString forced = !m_profileOverride.isEmpty() ? m_profileOverride : m_settings ? m_settings->modemProfile() : QString();
            const bool nordic = (m_driver && m_driver->name() == QLatin1String("nordic-nrf91"))
                || ModemProfiles::byId(forced).driver == QLatin1String("nordic-nrf91");
            if (r.status == AtResult::Status::Timeout && nordic && (!m_settings || m_settings->cmuxEnabled())
                && m_cmuxFailedPort != m_ports.at) {
                m_cmuxAttempted = true;
                m_engine->attachCmux(1, 2, [this](bool ok, const QString &error) {
                    if (ok) logEvent(QStringLiteral("port"), tr("Recovered the modem's existing CMUX link"));
                    else onCmuxResult(false, error);
                });
                return;
            }
            markUnresponsive(r.finalLine());
        }
    }, 3000, QStringLiteral("init"));
    // Echo is a terminal-adapter feature; a native Nordic AT Client can reject it.
    m_engine->send(QStringLiteral("ATE0"), AtRequest::Action, nullptr, 2000, QStringLiteral("init"));
    // Verbose errors, or numeric ones where only those exist (Nordic): ErrorCodes names them.
    m_engine->send(QStringLiteral("AT+CMEE=2"), AtRequest::Action, [this](const AtResult &r) {
        if (r.status == AtResult::Status::Error || r.status == AtResult::Status::CmeError)
            m_engine->send(QStringLiteral("AT+CMEE=1"), AtRequest::Action, nullptr, 2000, QStringLiteral("init"));
    }, 2000, QStringLiteral("init"));
    // ATI picks the profile when USB ids alone do not (port overrides, shared ids).
    auto identify = [this](const AtResult &r) {
        if (r.status == AtResult::Status::PortClosed || r.status == AtResult::Status::Aborted || !m_engine->isOpen()) return;
        // Neither ATI nor AT+CGMM answered: the port is dead, not "ready".
        if (r.status == AtResult::Status::Timeout) { markUnresponsive(r.finalLine()); return; }
        QString reason;
        const QString forced = !m_profileOverride.isEmpty() ? m_profileOverride
                             : m_settings ? m_settings->modemProfile() : QString();
        const ModemProfile profile = ModemProfiles::resolve(m_ports.vendorId, m_ports.productId,
                                                            r.ok() ? r.lines.join(u'\n') : QString(), forced, &reason);
        useProfile(profile, reason);
        sweepStaleChannels();
        for (const QString &cmd : m_driver->initCommands()) {
            AtRequest req;
            req.command = cmd;
            req.priority = AtRequest::Action;
            req.timeoutMs = 3000;
            req.tag = QStringLiteral("init");
            req.sensitive = cmd.contains(u'"'); // passwords (AT!ENTERCND="…")
            m_engine->send(std::move(req));
        }
        setState(QStringLiteral("ready"), m_ports.at);
        logEvent(QStringLiteral("port"), tr("Connected to %1 %2 on %3").arg(profile.vendor, profile.name, m_ports.at));
        startPolling();
    };
    m_engine->send(QStringLiteral("ATI"), AtRequest::Action, [this, identify](const AtResult &r) {
        if (r.ok()) identify(r);
        else if (m_engine->isOpen()) m_engine->send(QStringLiteral("AT+CGMM"), AtRequest::Action, identify, 3000, QStringLiteral("init"));
    }, 3000, QStringLiteral("init"));
}

void ModemController::useProfile(const ModemProfile &profile, const QString &reason)
{
    const bool changed = !m_driver || m_driver->profile().id != profile.id;
    if (changed) {
        // A different modem: forget everything the previous one reported.
        m_s = ModemState();
        m_bandSnapshot.clear();
        m_operators.clear();
        emit identityChanged();
        emit simChanged();
        emit networkChanged();
        emit servingChanged();
        emit neighboursChanged();
        emit signalChanged();
        emit radioConfigChanged();
        emit packetChanged();
        emit healthChanged();
        emit gnssEngineChanged();
        emit uiccChanged();
        emit operatorsChanged();
    }
    m_driver = createModemDriver(profile);
    m_profileMap = profile.toMap();
    m_profileMap.insert(QStringLiteral("resolvedBy"), reason);
    m_profileMap.insert(QStringLiteral("driverName"), m_driver->name());
    m_profileMap.insert(QStringLiteral("euiccMethod"), m_driver->euiccMethod());
    if (m_settings) m_settings->setActiveModem(profile.id);
    emit profileChanged();
    updateCapabilities();
}

void ModemController::updateCapabilities()
{
    const QVariantMap caps = m_driver ? m_driver->capabilities(m_s) : QVariantMap();
    if (caps == m_caps) return;
    m_caps = caps;
    emit capabilitiesChanged();
}

void ModemController::markUnresponsive(const QString &detail)
{
    if (!m_engine->isOpen()) return;
    const QString hint = m_caps.value(QStringLiteral("firmwareHint")).toString();
    stopPolling();
    setState(QStringLiteral("unresponsive"), tr("No answer on %1 (%2)").arg(m_ports.at, detail)
             + (hint.isEmpty() ? QString() : QStringLiteral(". ") + hint));
    m_engine->close();
    m_discoveryTimer.start(5000);
}

void ModemController::onCmuxResult(bool ok, const QString &error)
{
    if (ok) {
        logEvent(QStringLiteral("port"), tr("CMUX connected; AT and GNSS use their multiplexed channel"));
        return;
    }
    // Keep using plain AT on this port until an explicit reconnect, instead of
    // cycling through failed handshakes.
    m_cmuxFailedPort = m_ports.at;
    logEvent(QStringLiteral("port"), tr("%1; staying on plain AT for this port (Reconnect retries CMUX)").arg(error));
    if (m_engine->isOpen() && !ready()) markUnresponsive(error);
}

void ModemController::maybeStartCmux()
{
    if (m_cmuxAttempted || !ready() || (m_settings && !m_settings->cmuxEnabled()) || m_cmuxFailedPort == m_ports.at) return;
    const auto layout = m_s.radioConfig.value(QStringLiteral("cmux")).toMap();
    if (layout.isEmpty()) return;
    m_cmuxAttempted = true;
    const int at = layout.value(QStringLiteral("atChannel")).toInt();
    m_engine->startCmux(QStringLiteral("AT#XCMUX=%1").arg(at), at, layout.value(QStringLiteral("channels")).toInt(),
                        [this](bool ok, const QString &error) { onCmuxResult(ok, error); });
}

void ModemController::startPolling()
{
    for (const char *g : kGroups) pollGroup(QString::fromLatin1(g));
    m_fastTimer.start();
    m_mediumTimer.start();
    m_slowTimer.start();
}

void ModemController::stopPolling()
{
    m_fastTimer.stop();
    m_mediumTimer.stop();
    m_slowTimer.stop();
}

void ModemController::refresh(const QString &area)
{
    if (!ready()) return;
    const bool all = area == QLatin1String("all");
    static const QList<QPair<const char *, const char *>> areas = {
        { "identity", "identity" }, { "sim", "sim" }, { "config", "config" }, { "radio", "fast" },
        { "network", "medium" }, { "packet", "packet" }, { "health", "slow" }, { "gnss", "gnss" } };
    for (const auto &a : areas)
        if (all || area == QLatin1String(a.first)) pollGroup(QString::fromLatin1(a.second), true);
}

void ModemController::pollGroup(const QString &name, bool rerun)
{
    if (!m_engine->isOpen() || !m_driver) return;
    if (m_groupsInFlight.contains(name)) {
        if (rerun) m_groupsRerun.insert(name);
        return;
    }
    const QList<DriverStep> steps = m_driver->steps(name);
    QList<DriverStep> runnable;
    for (const DriverStep &step : steps)
        if (!step.shouldRun || step.shouldRun(m_s)) runnable << step;
    if (runnable.isEmpty()) return;
    m_groupsInFlight.insert(name);
    auto remaining = std::make_shared<int>(int(runnable.size()));
    for (const DriverStep &s : runnable) {
        auto apply = s.apply;
        AtRequest req;
        req.command = s.command;
        req.priority = AtRequest::Poll;
        req.timeoutMs = s.timeoutMs;
        req.tag = QStringLiteral("poll:") + name;
        req.urcPrefix = s.urcPrefix;
        req.urcDone = s.urcDone;
        req.callback = [this, apply, remaining, name](const AtResult &r) {
            if (r.status != AtResult::Status::PortClosed && r.status != AtResult::Status::Aborted && apply) {
                const ModemState before = m_s;
                apply(r, m_s);
                commit(before);
            }
            if (--*remaining == 0) {
                m_groupsInFlight.remove(name);
                if (m_groupsRerun.remove(name)) pollGroup(name);
            }
        };
        m_engine->send(std::move(req));
    }
}

// ---------------------------------------------------------------- state

void ModemController::decorateSignal()
{
    QVariantMap &s = m_s.signal;
    const qint64 t = nowMs();
    if (s.contains(QStringLiteral("rsrp"))) {
        const double rsrp = s.value(QStringLiteral("rsrp")).toDouble();
        s.insert(QStringLiteral("rsrpQuality"), T::rsrpQuality(rsrp));
        if (s.contains(QStringLiteral("rsrq"))) s.insert(QStringLiteral("rsrqQuality"), T::rsrqQuality(s.value(QStringLiteral("rsrq")).toDouble()));
        if (s.contains(QStringLiteral("sinr"))) s.insert(QStringLiteral("sinrQuality"), T::sinrQuality(s.value(QStringLiteral("sinr")).toDouble()));
        if (s.contains(QStringLiteral("rssi"))) s.insert(QStringLiteral("rssiQuality"), T::rssiQuality(s.value(QStringLiteral("rssi")).toDouble()));
        s.insert(QStringLiteral("percent"), T::rsrpPercent(rsrp));
        s.insert(QStringLiteral("quality"), T::rsrpQuality(rsrp));
        s.insert(QStringLiteral("qualityText"), T::qualityText(T::rsrpQuality(rsrp)));
        m_rsrp->append(t, rsrp);
        if (s.contains(QStringLiteral("rsrq"))) m_rsrq->append(t, s.value(QStringLiteral("rsrq")).toDouble());
        if (s.contains(QStringLiteral("sinr"))) m_sinr->append(t, s.value(QStringLiteral("sinr")).toDouble());
        if (s.contains(QStringLiteral("rssi"))) m_rssi->append(t, s.value(QStringLiteral("rssi")).toDouble());
    } else if (s.contains(QStringLiteral("rscp"))) {
        // UMTS: RSCP is the level and Ec/Io the quality ratio; they take the
        // place of RSRP and RSRQ in the series.
        const double rscp = s.value(QStringLiteral("rscp")).toDouble();
        s.insert(QStringLiteral("rscpQuality"), T::rscpQuality(rscp));
        s.insert(QStringLiteral("quality"), T::rscpQuality(rscp));
        s.insert(QStringLiteral("qualityText"), T::qualityText(T::rscpQuality(rscp)));
        s.insert(QStringLiteral("percent"), qBound(0, int((rscp + 120.0) * 100.0 / 50.0), 100));
        m_rsrp->append(t, rscp);
        if (s.contains(QStringLiteral("ecio"))) {
            s.insert(QStringLiteral("ecioQuality"), T::ecioQuality(s.value(QStringLiteral("ecio")).toDouble()));
            m_rsrq->append(t, s.value(QStringLiteral("ecio")).toDouble());
        }
        if (s.contains(QStringLiteral("rssi"))) {
            s.insert(QStringLiteral("rssiQuality"), T::rssiQuality(s.value(QStringLiteral("rssi")).toDouble()));
            m_rssi->append(t, s.value(QStringLiteral("rssi")).toDouble());
        }
    } else if (s.contains(QStringLiteral("rssi"))) {
        const double rssi = s.value(QStringLiteral("rssi")).toDouble();
        s.insert(QStringLiteral("quality"), T::rssiQuality(rssi));
        s.insert(QStringLiteral("qualityText"), T::qualityText(T::rssiQuality(rssi)));
        s.insert(QStringLiteral("percent"), qBound(0, int((rssi + 110) * 2), 100));
        m_rssi->append(t, rssi);
    } else {
        s.insert(QStringLiteral("quality"), 0);
        s.insert(QStringLiteral("qualityText"), T::qualityText(0));
        s.insert(QStringLiteral("percent"), 0);
    }
}

void ModemController::commit(const ModemState &b)
{
    ModemState &s = m_s;

    if (s.identity != b.identity) emit identityChanged();

    if (s.sim != b.sim) {
        const QString before = b.sim.value(QStringLiteral("state")).toString();
        const QString after = s.sim.value(QStringLiteral("state")).toString();
        if (!before.isEmpty() && before != after) logEvent(QStringLiteral("sim"), tr("SIM state: %1 → %2").arg(before, after));
        emit simChanged();
    }
    if (s.uicc != b.uicc) emit uiccChanged();

    if (s.network != b.network) {
        const int epsBefore = b.network.value(QStringLiteral("eps")).toMap().value(QStringLiteral("stat"), -1).toInt();
        const int epsAfter = s.network.value(QStringLiteral("eps")).toMap().value(QStringLiteral("stat"), -1).toInt();
        if (epsBefore >= 0 && epsAfter >= 0 && epsBefore != epsAfter)
            logEvent(QStringLiteral("network"), tr("LTE registration: %1").arg(T::regStatusText(epsAfter)));
        const QString actBefore = b.network.value(QStringLiteral("cops")).toMap().value(QStringLiteral("actText")).toString();
        const QString actAfter = s.network.value(QStringLiteral("cops")).toMap().value(QStringLiteral("actText")).toString();
        if (!actBefore.isEmpty() && actBefore != actAfter) logEvent(QStringLiteral("network"), tr("Access technology: %1").arg(actAfter));
        const int cfunBefore = b.network.value(QStringLiteral("cfun"), -1).toInt();
        const int cfunAfter = s.network.value(QStringLiteral("cfun"), -1).toInt();
        if (cfunBefore >= 0 && cfunBefore != cfunAfter) logEvent(QStringLiteral("radio"), tr("Functionality: %1").arg(s.network.value(QStringLiteral("cfunText")).toString()));
        emit networkChanged();
    }

    if (s.serving != b.serving) {
        auto key = [](const QVariantMap &m) {
            return QStringLiteral("%1/%2").arg(m.value(QStringLiteral("ciHex")).toString(), m.value(QStringLiteral("earfcn")).toString());
        };
        const bool comparable = b.serving.contains(QStringLiteral("ciHex")) && s.serving.contains(QStringLiteral("ciHex"));
        if (comparable && key(b.serving) != key(s.serving)) {
            logEvent(QStringLiteral("radio"), tr("Cell change: %1 → %2 (EARFCN %3, band %4)")
                                                  .arg(cellText(b.serving), cellText(s.serving),
                                                       s.serving.value(QStringLiteral("earfcn")).toString(),
                                                       s.serving.value(QStringLiteral("band")).toString()));
        }
        emit servingChanged();
    }
    if (s.neighbours != b.neighbours) emit neighboursChanged();

    if (s.signalSampled) {
        s.signalSampled = false;
        decorateSignal();
        emit signalChanged();
    } else if (s.signal != b.signal) {
        emit signalChanged();
    }

    if (s.radioConfig != b.radioConfig) {
        emit radioConfigChanged();
        updateCapabilities();
    }

    bool contextsChanged = false;
    for (const char *k : { "_cgdcont", "_cgact", "_cgpaddr", "_cgcontrdp" })
        if (s.packet.value(QLatin1String(k)) != b.packet.value(QLatin1String(k))) contextsChanged = true;
    if (contextsChanged) {
        const QVariantList contexts = Common3gpp::mergeContexts(s.packet);
        const QVariantList previous = s.packet.value(QStringLiteral("contexts")).toList();
        for (const QVariant &c : contexts) {
            const QVariantMap cm = c.toMap();
            if (!cm.contains(QStringLiteral("active"))) continue;
            for (const QVariant &p : previous) {
                const QVariantMap pm = p.toMap();
                if (pm.value(QStringLiteral("cid")) != cm.value(QStringLiteral("cid")) || !pm.contains(QStringLiteral("active"))) continue;
                if (pm.value(QStringLiteral("active")).toBool() != cm.value(QStringLiteral("active")).toBool())
                    logEvent(QStringLiteral("data"), cm.value(QStringLiteral("active")).toBool()
                                                         ? tr("PDP context %1 activated").arg(cm.value(QStringLiteral("cid")).toInt())
                                                         : tr("PDP context %1 deactivated").arg(cm.value(QStringLiteral("cid")).toInt()));
            }
        }
        s.packet.insert(QStringLiteral("contexts"), contexts);
    }
    if (s.packet != b.packet) emit packetChanged();

    if (s.tempSampled) {
        s.tempSampled = false;
        int maxT = -1000;
        for (const QVariant &t : s.health.value(QStringLiteral("temps")).toList())
            maxT = qMax(maxT, t.toMap().value(QStringLiteral("celsius")).toInt());
        if (maxT > -1000) {
            s.health.insert(QStringLiteral("maxTemp"), maxT);
            m_temp->append(nowMs(), maxT);
        }
    }
    if (s.health != b.health) emit healthChanged();

    if (s.gnssEngine != b.gnssEngine) {
        const bool before = b.gnssEngine.value(QStringLiteral("on")).toBool();
        const bool after = s.gnssEngine.value(QStringLiteral("on")).toBool();
        if (b.gnssEngine.contains(QStringLiteral("known")) && before != after)
            logEvent(QStringLiteral("gnss"), after ? tr("GNSS engine on") : tr("GNSS engine off"));
        emit gnssEngineChanged();
    }
    updateCapabilities(); // Firmware probes can change GNSS/diagnostic availability.
    maybeStartCmux();
}

// ---------------------------------------------------------------- events

void ModemController::logEvent(const QString &kind, const QString &text)
{
    QVariantMap e;
    e.insert(QStringLiteral("time"), QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")));
    e.insert(QStringLiteral("epochMs"), nowMs());
    e.insert(QStringLiteral("kind"), kind);
    e.insert(QStringLiteral("text"), text);
    m_events.prepend(e);
    while (m_events.size() > kMaxEvents) m_events.removeLast();
    emit eventsChanged();
    emit eventLogged(kind, text);
}

void ModemController::clearEvents()
{
    m_events.clear();
    emit eventsChanged();
}

// ---------------------------------------------------------------- actions

bool ModemController::guardWrite(const QString &action)
{
    if (readOnly()) {
        emit actionFinished(action, false, tr("Read-only mode is on. Turn it off in Settings to change the modem."));
        return false;
    }
    if (!ready()) {
        emit actionFinished(action, false, tr("The modem is not connected."));
        return false;
    }
    return true;
}

bool ModemController::supports(const QString &capability, const QString &action)
{
    if (m_caps.value(capability).toBool()) return true;
    emit actionFinished(action, false, tr("Not supported by the %1").arg(m_profileMap.value(QStringLiteral("name")).toString()));
    return false;
}

void ModemController::setBusy(const QString &action, bool busy)
{
    const bool changed = busy ? !m_busy.contains(action) : m_busy.contains(action);
    if (busy) m_busy.insert(action);
    else m_busy.remove(action);
    if (changed) emit busyActionsChanged();
}

void ModemController::runAction(const QString &name, const QStringList &commands, const QStringList &refreshAreas,
                                int timeoutMs, bool sensitive, ActionDone done, const QString &recoveryCommand)
{
    if (!guardWrite(name)) return;
    setBusy(name, true);
    if (!recoveryCommand.isEmpty()) m_offlineActions.insert(name);
    auto index = std::make_shared<int>(0);
    auto results = std::make_shared<QList<AtResult>>();
    auto step = std::make_shared<std::function<void()>>();
    auto finishActual = [this, name, refreshAreas, results, done, step](bool ok, const QString &message) {
        m_offlineActions.remove(name);
        setBusy(name, false);
        if (done) done(ok, *results);
        emit actionFinished(name, ok, message);
        if (!ok) logEvent(QStringLiteral("action"), tr("%1 failed: %2").arg(name, message));
        for (const QString &a : refreshAreas) refresh(a);
        *step = nullptr; // break the self-reference
    };
    auto finish = [this, recoveryCommand, finishActual](bool ok, const QString &message) {
        if (!ok && !recoveryCommand.isEmpty() && m_engine->isOpen()) {
            m_engine->send(recoveryCommand, AtRequest::Action, [finishActual, message](const AtResult &r) {
                finishActual(false, message + (r.ok() ? QString() : QStringLiteral("; could not restore radio: ") + failureText(r)));
            }, 15000, QStringLiteral("action:recovery"));
        } else finishActual(ok, message);
    };
    *step = [this, name, commands, timeoutMs, sensitive, index, results, step, finish]() {
        if (*index >= commands.size()) {
            finish(true, QString());
            return;
        }
        QString command = commands.at(*index);
        const bool tolerated = command.startsWith(u'?');
        if (tolerated) command.remove(0, 1);
        AtRequest req;
        req.command = command;
        req.priority = AtRequest::Action;
        req.timeoutMs = timeoutMs;
        req.tag = QStringLiteral("action:") + name;
        req.sensitive = sensitive;
        req.callback = [index, results, step, finish, tolerated](const AtResult &r) {
            results->append(r);
            const bool refused = r.status == AtResult::Status::Error || r.status == AtResult::Status::CmeError;
            if (!r.ok() && !(tolerated && refused)) {
                finish(false, failureText(r));
                return;
            }
            ++*index;
            (*step)();
        };
        m_engine->send(std::move(req));
    };
    (*step)();
}

void ModemController::driverAction(const QString &name, const QString &action, const QVariantMap &args,
                                   const QStringList &refreshAreas, int timeoutMs, ActionDone done)
{
    if (!guardWrite(name)) return;
    const QStringList commands = m_driver ? m_driver->actionCommands(action, args, m_s) : QStringList();
    if (commands.isEmpty()) {
        emit actionFinished(name, false, tr("Not supported by the %1").arg(m_profileMap.value(QStringLiteral("name")).toString()));
        return;
    }
    const QString recovery = m_driver->actionRecoveryCommand(action, m_s);
    runAction(name, commands, refreshAreas, timeoutMs, false, std::move(done), recovery);
}

void ModemController::setFunctionality(int cfun)
{
    if (cfun != 0 && cfun != 1 && cfun != 4) return;
    driverAction(QStringLiteral("cfun"), QStringLiteral("cfun"), { { QStringLiteral("value"), cfun } },
                 { QStringLiteral("config"), QStringLiteral("network"), QStringLiteral("sim"), QStringLiteral("gnss") }, 30000);
}

void ModemController::initializeSim()
{
    driverAction(QStringLiteral("siminit"), QStringLiteral("simOn"), {},
                 { QStringLiteral("sim"), QStringLiteral("config") }, 15000);
}

void ModemController::rebootModule()
{
    driverAction(QStringLiteral("reboot"), QStringLiteral("reboot"), {}, {}, 15000);
}

void ModemController::setBands(const QString &gwMask, const QString &lteMask)
{
    if (!matches(gwMask, "^0x[0-9a-fA-F]{1,16}$") || !matches(lteMask, "^0x[0-9a-fA-F]{1,16}$")) {
        emit actionFinished(QStringLiteral("bands"), false, tr("Invalid band mask"));
        return;
    }
    if (m_bandSnapshot.isEmpty()) {
        const QVariantMap band = m_s.radioConfig.value(QStringLiteral("band")).toMap();
        if (!band.isEmpty()) m_bandSnapshot = band;
    }
    driverAction(QStringLiteral("bands"), QStringLiteral("bandMasks"),
                 { { QStringLiteral("gwMask"), gwMask }, { QStringLiteral("lteMask"), lteMask } },
                 { QStringLiteral("config"), QStringLiteral("radio"), QStringLiteral("network") }, 20000);
}

void ModemController::setLteBands(const QVariantList &bands)
{
    if (m_caps.value(QStringLiteral("bandEditor")).toString() == QLatin1String("binary")) {
        QVariantList normalized;
        for (const auto &b : bands) {
            bool ok;
            const int n = b.toString().toInt(&ok);
            if (!ok || n < 1 || n > 88) {
                emit actionFinished(QStringLiteral("bands"), false, tr("Invalid LTE band"));
                return;
            }
            if (!normalized.contains(n)) normalized << n;
        }
        if (normalized.isEmpty()) {
            emit actionFinished(QStringLiteral("bands"), false, tr("Select at least one LTE band"));
            return;
        }
        if (m_bandSnapshot.isEmpty()) m_bandSnapshot = m_s.radioConfig.value(QStringLiteral("band")).toMap();
        driverAction(QStringLiteral("bands"), QStringLiteral("lteBands"), { { QStringLiteral("bands"), normalized } },
                     { QStringLiteral("config"), QStringLiteral("radio"), QStringLiteral("network") }, 20000);
        return;
    }
    QList<int> list;
    for (const QVariant &b : bands) list << b.toInt();
    if (list.isEmpty()) {
        emit actionFinished(QStringLiteral("bands"), false, tr("Select at least one LTE band"));
        return;
    }
    const QVariantMap band = m_s.radioConfig.value(QStringLiteral("band")).toMap();
    const QString gw = band.value(QStringLiteral("gwMask"), QStringLiteral("0x0")).toString();
    setBands(gw, QStringLiteral("0x%1").arg(T::lteMaskFromBands(list), 0, 16));
}

void ModemController::setBandPreset(const QString &index)
{
    if (!matches(index, "^[0-9A-Fa-f]{2}$")) {
        emit actionFinished(QStringLiteral("bands"), false, tr("Invalid band preset"));
        return;
    }
    if (m_bandSnapshot.isEmpty()) {
        const QVariantMap band = m_s.radioConfig.value(QStringLiteral("band")).toMap();
        if (!band.isEmpty()) m_bandSnapshot = band;
    }
    driverAction(QStringLiteral("bands"), QStringLiteral("bandPreset"), { { QStringLiteral("value"), index } },
                 { QStringLiteral("config"), QStringLiteral("radio"), QStringLiteral("network") }, 20000);
}

void ModemController::revertBands()
{
    if (m_bandSnapshot.isEmpty()) return;
    const QVariantMap snap = m_bandSnapshot;
    m_bandSnapshot.clear();
    if (snap.contains(QStringLiteral("runtimeMask"))) setLteBands(snap.value(QStringLiteral("lteBands")).toList());
    else if (snap.contains(QStringLiteral("presetIndex"))) setBandPreset(snap.value(QStringLiteral("presetIndex")).toString());
    else setBands(snap.value(QStringLiteral("gwMask")).toString(), snap.value(QStringLiteral("lteMask")).toString());
}

void ModemController::setRatMode(const QString &value)
{
    bool known = false;
    for (const QVariant &m : m_caps.value(QStringLiteral("ratModes")).toList())
        if (m.toMap().value(QStringLiteral("value")).toString() == value) known = true;
    if (!known) {
        emit actionFinished(QStringLiteral("ratmode"), false, tr("Unknown RAT mode %1").arg(value));
        return;
    }
    driverAction(QStringLiteral("ratmode"), QStringLiteral("ratMode"), { { QStringLiteral("value"), value } },
                 { QStringLiteral("config"), QStringLiteral("network") });
}

void ModemController::setScanMode(int mode)
{
    setRatMode(QString::number(mode));
}

void ModemController::setScanSequence(const QString &sequence)
{
    if (!matches(sequence, "^(0[1-5]){1,5}$")) {
        emit actionFinished(QStringLiteral("nwscanseq"), false, tr("Scan sequence must be pairs like 0403010205"));
        return;
    }
    driverAction(QStringLiteral("nwscanseq"), QStringLiteral("scanSequence"), { { QStringLiteral("value"), sequence } },
                 { QStringLiteral("config") });
}

void ModemController::setRoamService(int mode)
{
    if (mode != 1 && mode != 2 && mode != 255) return;
    driverAction(QStringLiteral("roamservice"), QStringLiteral("roaming"), { { QStringLiteral("value"), mode } },
                 { QStringLiteral("config"), QStringLiteral("network") });
}

void ModemController::setServiceDomain(int mode)
{
    if (mode < 0 || mode > 2) return;
    driverAction(QStringLiteral("servicedomain"), QStringLiteral("serviceDomain"), { { QStringLiteral("value"), mode } },
                 { QStringLiteral("config"), QStringLiteral("network") });
}

void ModemController::lockCell(int earfcn, int pci)
{
    if (earfcn < 0 || earfcn > 70000 || pci < 0 || pci > 503) return;
    driverAction(QStringLiteral("celllock"), QStringLiteral("cellLock"),
                 { { QStringLiteral("earfcn"), earfcn }, { QStringLiteral("pci"), pci } },
                 { QStringLiteral("config"), QStringLiteral("radio"), QStringLiteral("network") }, 20000);
}

void ModemController::clearCellLock()
{
    driverAction(QStringLiteral("celllock"), QStringLiteral("cellUnlock"), {},
                 { QStringLiteral("config"), QStringLiteral("radio"), QStringLiteral("network") }, 20000);
}

void ModemController::scanOperators()
{
    if (!ready() || m_scanning) return;
    m_scanning = true;
    emit operatorsChanged();
    setBusy(QStringLiteral("scan"), true);
    m_engine->send(QStringLiteral("AT+COPS=?"), AtRequest::Action, [this](const AtResult &r) {
        m_scanning = false;
        setBusy(QStringLiteral("scan"), false);
        if (r.ok()) m_operators = P::copsScan(r.lines);
        emit operatorsChanged();
        emit actionFinished(QStringLiteral("scan"), r.ok(), r.ok() ? QString() : failureText(r));
    }, 200000, QStringLiteral("action:scan"));
}

void ModemController::selectOperator(const QString &numeric, int act)
{
    if (!matches(numeric, "^\\d{5,6}$")) return;
    runAction(QStringLiteral("operator"), { QStringLiteral("AT+COPS=1,2,\"%1\",%2").arg(numeric).arg(act) },
              { QStringLiteral("network") }, 150000);
}

void ModemController::selectAutomaticOperator()
{
    runAction(QStringLiteral("operator"), { QStringLiteral("AT+COPS=0") }, { QStringLiteral("network") }, 150000);
}

void ModemController::enterPin(const QString &pin)
{
    if (!matches(pin, "^\\d{4,8}$")) {
        emit actionFinished(QStringLiteral("pin"), false, tr("A PIN has 4 to 8 digits"));
        return;
    }
    runAction(QStringLiteral("pin"), { QStringLiteral("AT+CPIN=\"%1\"").arg(pin) }, { QStringLiteral("sim") }, 10000, true);
}

void ModemController::setPinLock(bool enabled, const QString &pin)
{
    if (!matches(pin, "^\\d{4,8}$")) {
        emit actionFinished(QStringLiteral("pinlock"), false, tr("A PIN has 4 to 8 digits"));
        return;
    }
    runAction(QStringLiteral("pinlock"), { QStringLiteral("AT+CLCK=\"SC\",%1,\"%2\"").arg(enabled ? 1 : 0).arg(pin) },
              { QStringLiteral("sim") }, 10000, true);
}

void ModemController::changePin(const QString &oldPin, const QString &newPin)
{
    if (!matches(oldPin, "^\\d{4,8}$") || !matches(newPin, "^\\d{4,8}$")) {
        emit actionFinished(QStringLiteral("changepin"), false, tr("A PIN has 4 to 8 digits"));
        return;
    }
    runAction(QStringLiteral("changepin"), { QStringLiteral("AT+CPWD=\"SC\",\"%1\",\"%2\"").arg(oldPin, newPin) },
              { QStringLiteral("sim") }, 10000, true);
}

void ModemController::defineContext(int cid, const QString &type, const QString &apn)
{
    static const QStringList types = { QStringLiteral("IP"), QStringLiteral("IPV6"), QStringLiteral("IPV4V6") };
    if (cid < m_caps.value(QStringLiteral("cidMinimum"), 1).toInt() || cid > 16 || !types.contains(type) || !matches(apn, "^[A-Za-z0-9._-]{0,62}$")) {
        emit actionFinished(QStringLiteral("context"), false, tr("Invalid context parameters"));
        return;
    }
    runAction(QStringLiteral("context"), { QStringLiteral("AT+CGDCONT=%1,\"%2\",\"%3\"").arg(cid).arg(type, apn) },
              { QStringLiteral("packet") });
}

void ModemController::activateContext(int cid, bool active)
{
    if (!supports(QStringLiteral("contextActivation"), QStringLiteral("context")) || cid < 0 || cid > 16) return;
    runAction(QStringLiteral("context"), { QStringLiteral("AT+CGACT=%1,%2").arg(active ? 1 : 0).arg(cid) }, { QStringLiteral("packet") }, 60000);
}

void ModemController::setPowerSaving(bool enabled, const QString &tau, const QString &active)
{
    if (!matches(tau, "^[01]{8}$") || !matches(active, "^[01]{8}$")) {
        emit actionFinished(QStringLiteral("psm"), false, tr("PSM timers must contain eight binary digits"));
        return;
    }
    driverAction(QStringLiteral("psm"), QStringLiteral("psm"), { { "enabled", enabled }, { "tau", tau }, { "active", active } },
                 { QStringLiteral("config"), QStringLiteral("network") });
}

void ModemController::setConnectivityStatistics(bool enabled)
{
    driverAction(QStringLiteral("statistics"), QStringLiteral("connectivityStats"), { { "enabled", enabled } }, { QStringLiteral("packet") });
}

void ModemController::setEdrx(bool enabled, int act, const QString &bits)
{
    if ((act != 4 && act != 5) || !matches(bits, "^[01]{4}$")) {
        emit actionFinished(QStringLiteral("edrx"), false, tr("Select LTE-M or NB-IoT and four binary eDRX digits"));
        return;
    }
    driverAction(QStringLiteral("edrx"), QStringLiteral("edrx"), { { "enabled", enabled }, { "act", act }, { "bits", bits } },
                 { QStringLiteral("config"), QStringLiteral("network") });
}

void ModemController::resetCounters()
{
    driverAction(QStringLiteral("counters"), QStringLiteral("resetCounters"), {}, { QStringLiteral("packet") });
}

int ModemController::internetProfileId() const
{
    const QVariantList profiles = m_s.packet.value(QStringLiteral("moduleProfiles")).toList();
    return profiles.isEmpty() ? -1 : profiles.first().toMap().value(QStringLiteral("id")).toInt();
}

void ModemController::setupInternetProfile(const QString &apn)
{
    if (!matches(apn, "^[A-Za-z0-9._-]{1,62}$")) {
        emit actionFinished(QStringLiteral("internetprofile"), false, tr("Enter the APN of your SIM (letters, digits, dots, dashes)."));
        return;
    }
    // Reuse the configured profile; otherwise the first one.
    driverAction(QStringLiteral("internetprofile"), QStringLiteral("internetProfile"),
                 { { QStringLiteral("id"), qMax(0, internetProfileId()) }, { QStringLiteral("apn"), apn } },
                 { QStringLiteral("packet") });
}

void ModemController::removeInternetProfile()
{
    if (internetProfileId() < 0) return;
    driverAction(QStringLiteral("internetprofile"), QStringLiteral("internetProfileRemove"),
                 { { QStringLiteral("id"), internetProfileId() } }, { QStringLiteral("packet") });
}

void ModemController::ping(const QString &host, int count)
{
    if (!ready() || !matches(host, "^[A-Za-z0-9._:-]{1,253}$") || !supports(QStringLiteral("modulePing"), QStringLiteral("ping"))) return;
    count = qBound(1, count, 10);
    const bool nordic = m_driver && m_driver->name() == QLatin1String("nordic-nrf91");
    const bool cinterion = m_driver && m_driver->name() == QLatin1String("cinterion-els61");
    if (cinterion && internetProfileId() < 0) {
        QVariantMap m{ { "host", host }, { "ok", false }, { "error", noInternetProfileText() },
                       { "time", QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")) } };
        m_diagnostics.insert(QStringLiteral("ping"), m);
        emit diagnosticsChanged();
        emit actionFinished(QStringLiteral("ping"), false, noInternetProfileText());
        return;
    }
    setBusy(QStringLiteral("ping"), true);
    AtRequest req;
    // The address is not quoted: a quoted IP literal is looked up as a host name
    // and fails ("resolve host name failure").
    req.command = nordic ? QStringLiteral("AT#XPING=\"%1\",45,5000,%2,1000").arg(host).arg(count)
                         : cinterion ? QStringLiteral("AT^SISX=Ping,%1,%2,%3,5000").arg(internetProfileId()).arg(host).arg(count)
                                     : QStringLiteral("AT+QPING=1,\"%1\",4,%2").arg(host).arg(count);
    req.priority = AtRequest::Action;
    req.timeoutMs = count * 6000 + 15000;
    req.tag = QStringLiteral("action:ping");
    req.urcPrefix = cinterion ? QString() : nordic ? QStringLiteral("#XPING") : QStringLiteral("+QPING");
    // Done on the average line, or once every requested reply (or its timeout)
    // is in: the firmware may skip the average when fewer than two replies came.
    if (nordic) req.urcDone = [count](const QStringList &lines) {
        int replies = 0;
        for (const auto &l : lines) {
            if (l.contains(QLatin1String("average"), Qt::CaseInsensitive)) return true;
            ++replies;
        }
        return replies >= count;
    };
    else if (!cinterion) req.urcDone = &P::qpingComplete;
    req.callback = [this, host, count, nordic, cinterion](const AtResult &r) {
        setBusy(QStringLiteral("ping"), false);
        QVariantMap m = P::qping(r.urcLines);
        if (cinterion) {
            m = C::ping(r.lines);
            // A failed command has no statistics; do not present it as "4 lost".
            if (r.ok()) {
                if (!m.contains(QStringLiteral("sent"))) m.insert(QStringLiteral("sent"), count);
                const QVariantList replies = m.value(QStringLiteral("replies")).toList();
                if (!m.contains(QStringLiteral("received"))) m.insert(QStringLiteral("received"), replies.size());
                if (!m.contains(QStringLiteral("lost"))) m.insert(QStringLiteral("lost"), qMax(0, count - replies.size()));
            }
        } else if (nordic) {
            QVariantList replies;
            double min = 1e9, max = 0, sum = 0;
            static const QRegularExpression sample(QStringLiteral("^#XPING: ([0-9]+(?:\\.[0-9]+)?) seconds$"));
            for (const auto &l : r.urcLines) {
                const auto match = sample.match(l);
                if (!match.hasMatch()) continue;
                const double ms = match.captured(1).toDouble() * 1000;
                min = qMin(min, ms); max = qMax(max, ms); sum += ms;
                replies << QVariantMap{ { "timeMs", ms }, { "result", 0 }, { "ip", host } };
            }
            m = { { "sent", count }, { "received", replies.size() }, { "lost", count - replies.size() }, { "replies", replies } };
            if (!replies.isEmpty()) { m.insert("min", min); m.insert("max", max); m.insert("avg", sum / replies.size()); }
        }
        m.insert(QStringLiteral("host"), host);
        m.insert(QStringLiteral("ok"), r.ok());
        m.insert(QStringLiteral("time"), QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")));
        const QString failure = failureText(r) + (internetProfileHint(r).isEmpty() ? QString() : QStringLiteral(". ") + internetProfileHint(r));
        if (!r.ok()) m.insert(QStringLiteral("error"), failure);
        m_diagnostics.insert(QStringLiteral("ping"), m);
        emit diagnosticsChanged();
        emit actionFinished(QStringLiteral("ping"), r.ok(), r.ok() ? QString() : failure);
    };
    m_engine->send(std::move(req));
}

void ModemController::dnsLookup(const QString &host)
{
    if (!ready() || !matches(host, "^[A-Za-z0-9._-]{1,253}$") || !supports(QStringLiteral("moduleDns"), QStringLiteral("dns"))) return;
    const bool nordic = m_driver && m_driver->name() == QLatin1String("nordic-nrf91");
    const bool cinterion = m_driver && m_driver->name() == QLatin1String("cinterion-els61");
    if (cinterion && internetProfileId() < 0) {
        QVariantMap m{ { "host", host }, { "ok", false }, { "errorText", noInternetProfileText() }, { "addresses", QStringList() },
                       { "time", QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")) } };
        m_diagnostics.insert(QStringLiteral("dns"), m);
        emit diagnosticsChanged();
        emit actionFinished(QStringLiteral("dns"), false, noInternetProfileText());
        return;
    }
    setBusy(QStringLiteral("dns"), true);
    AtRequest req;
    req.command = nordic ? QStringLiteral("AT#XGETADDRINFO=\"%1\"").arg(host)
                         : cinterion ? QStringLiteral("AT^SISX=HostByName,%1,\"%2\"").arg(internetProfileId()).arg(host)
                                     : QStringLiteral("AT+QIDNSGIP=1,\"%1\"").arg(host);
    req.priority = AtRequest::Action;
    req.timeoutMs = 70000;
    req.tag = QStringLiteral("action:dns");
    if (!nordic && !cinterion) { req.urcPrefix = QStringLiteral("+QIURC"); req.urcDone = &P::dnsgipComplete; }
    req.callback = [this, host, nordic, cinterion](const AtResult &r) {
        setBusy(QStringLiteral("dns"), false);
        QVariantMap m = P::dnsgip(r.urcLines);
        if (cinterion) {
            m = C::hostByName(r.lines);
        } else if (nordic) {
            QStringList addresses;
            for (const auto &f : AtParse::allFields(r.lines, QStringLiteral("#XGETADDRINFO"))) addresses.append(f);
            addresses.removeAll(QString());
            m = { { "addresses", addresses }, { "error", addresses.isEmpty() ? -1 : 0 } };
        }
        m.insert(QStringLiteral("host"), host);
        m.insert(QStringLiteral("ok"), r.ok() && m.value(QStringLiteral("error")).toInt() == 0);
        m.insert(QStringLiteral("time"), QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")));
        if (!r.ok()) m.insert(QStringLiteral("errorText"), failureText(r) + (internetProfileHint(r).isEmpty() ? QString() : QStringLiteral(". ") + internetProfileHint(r)));
        else if (m.value(QStringLiteral("error")).toInt() != 0)
            m.insert(QStringLiteral("errorText"), ErrorCodes::cmeText(m.value(QStringLiteral("error")).toInt()));
        m_diagnostics.insert(QStringLiteral("dns"), m);
        emit diagnosticsChanged();
        emit actionFinished(QStringLiteral("dns"), m.value(QStringLiteral("ok")).toBool(), m.value(QStringLiteral("errorText")).toString());
    };
    m_engine->send(std::move(req));
}

void ModemController::ntpSync(const QString &server)
{
    if (!guardWrite(QStringLiteral("ntp")) || !matches(server, "^[A-Za-z0-9._-]{1,253}$")
        || !supports(QStringLiteral("moduleNtp"), QStringLiteral("ntp")))
        return;
    setBusy(QStringLiteral("ntp"), true);
    AtRequest req;
    req.command = QStringLiteral("AT+QNTP=1,\"%1\"").arg(server);
    req.priority = AtRequest::Action;
    req.timeoutMs = 130000;
    req.tag = QStringLiteral("action:ntp");
    req.urcPrefix = QStringLiteral("+QNTP");
    req.urcDone = &P::qntpComplete;
    req.callback = [this, server](const AtResult &r) {
        setBusy(QStringLiteral("ntp"), false);
        QVariantMap m = P::qntp(r.urcLines);
        m.insert(QStringLiteral("server"), server);
        m.insert(QStringLiteral("ok"), r.ok() && m.value(QStringLiteral("error")).toInt() == 0);
        m_diagnostics.insert(QStringLiteral("ntp"), m);
        emit diagnosticsChanged();
        emit actionFinished(QStringLiteral("ntp"), m.value(QStringLiteral("ok")).toBool(), r.ok() ? QString() : failureText(r));
        refresh(QStringLiteral("health"));
    };
    m_engine->send(std::move(req));
}

void ModemController::setGnssEnabled(bool enabled)
{
    driverAction(QStringLiteral("gnss"), enabled ? QStringLiteral("gnssOn") : QStringLiteral("gnssOff"), {},
                 { QStringLiteral("gnss"), QStringLiteral("sim") }, 10000, [this, enabled](bool ok, const QList<AtResult> &results) {
        // A tolerated failure means "already running": no new session started.
        if (ok && enabled && !results.isEmpty() && results.last().ok()) emit gnssEngineStarted();
    });
}

void ModemController::setGnssConfig(const QString &key, const QString &value)
{
    if (!matches(key, "^[a-z]{3,20}$") || !matches(value, "^[A-Za-z0-9\",]{1,40}$")) {
        emit actionFinished(QStringLiteral("gnsscfg"), false, tr("Invalid GNSS setting"));
        return;
    }
    driverAction(QStringLiteral("gnsscfg"), QStringLiteral("gnssConfig"),
                 { { QStringLiteral("key"), key }, { QStringLiteral("value"), value } }, { QStringLiteral("gnss") });
}

void ModemController::gnssColdStart()
{
    driverAction(QStringLiteral("coldstart"), QStringLiteral("gnssColdStart"), {}, { QStringLiteral("gnss"), QStringLiteral("sim") }, 10000,
                 [this](bool ok, const QList<AtResult> &results) {
        if (!ok) return;
        // The first command stops the session (may fail when none runs); the
        // following ones clear the assistance data and start again.
        const bool cleared = std::all_of(results.begin() + qMin<qsizetype>(1, results.size()), results.end(),
                                         [](const AtResult &r) { return r.ok(); });
        emit gnssEngineStarted();
        logEvent(QStringLiteral("gnss"), cleared ? tr("GNSS cold start") : tr("GNSS restart (assistance data kept)"));
    });
}

void ModemController::setUrcPort(const QString &port)
{
    static const QStringList ports = { QStringLiteral("usbat"), QStringLiteral("usbmodem"), QStringLiteral("uart1") };
    if (!ports.contains(port)) return;
    driverAction(QStringLiteral("urcport"), QStringLiteral("urcPort"), { { QStringLiteral("value"), port } }, { QStringLiteral("config") });
}

quint64 ModemController::sendRaw(const QString &command, const QString &tag, int timeoutMs,
                                 std::function<void(const AtResult &)> callback, bool sensitive, const QString &urcPrefix)
{
    AtRequest req;
    req.command = command;
    req.priority = AtRequest::Interactive;
    req.timeoutMs = timeoutMs;
    req.tag = tag;
    req.sensitive = sensitive;
    req.callback = std::move(callback);
    if (!urcPrefix.isEmpty()) {
        req.urcPrefix = urcPrefix;
        if (urcPrefix == QLatin1String("+QPING")) req.urcDone = &P::qpingComplete;
        else if (urcPrefix == QLatin1String("+QIURC")) req.urcDone = &P::dnsgipComplete;
        else if (urcPrefix == QLatin1String("#XPING")) req.urcDone = [](const QStringList &lines) {
            for (const auto &l : lines) if (l.contains(QLatin1String("average"), Qt::CaseInsensitive)) return true;
            return false;
        };
        else req.urcDone = [](const QStringList &l) { return !l.isEmpty(); };
    }
    return m_engine->send(std::move(req));
}

// ---------------------------------------------------------------- eUICC

bool ModemController::usesCsim() const
{
    return m_driver && m_driver->euiccMethod() == QLatin1String("csim");
}

void ModemController::trackChannels(const AtResult &r)
{
    const QString cmd = r.command.toUpper();
    bool changed = false;
    if (cmd.startsWith(QLatin1String("AT+CCHO=")) && r.ok()) {
        bool found = false;
        QString v = AtParse::firstFields(r.lines, QStringLiteral("+CCHO"), &found).value(0);
        if (!found) v = P::firstPlainLine(r.lines);
        bool ok = false;
        const int ch = v.toInt(&ok);
        if (ok && ch > 0) {
            m_openChannels.insert(ch);
            changed = true;
        }
    } else if (cmd.startsWith(QLatin1String("AT+CCHC="))) {
        // Closed, or the modem answered an error: it has no such channel (gone
        // with a card reset). Unanswered, the channel may still be open: keep
        // it, so shutdown and the next session's sweep close it again.
        const bool answered = r.ok() || r.status == AtResult::Status::Error || r.status == AtResult::Status::CmeError
                              || r.status == AtResult::Status::CmsError;
        const int ch = cmd.mid(8).trimmed().toInt();
        if (answered && m_openChannels.remove(ch)) changed = true;
    } else if (cmd.startsWith(QLatin1String("AT+CSIM=")) && r.ok()) {
        // MANAGE CHANNEL sent through AT+CSIM (by us or from the terminal).
        static const QRegularExpression open(QStringLiteral("^0[0-3]70000001$"));
        static const QRegularExpression close(QStringLiteral("^0[0-3]7080([0-9A-F]{2})"));
        const QString apdu = csimApdu(cmd);
        const Euicc::ApduResponse resp = Euicc::splitResponse(AtParse::firstFields(r.lines, QStringLiteral("+CSIM")).value(1));
        if (open.match(apdu).hasMatch() && resp.valid && resp.sw == 0x9000 && resp.data.size() == 1) {
            m_openChannels.insert(quint8(resp.data.at(0)));
            changed = true;
        } else if (const auto m = close.match(apdu); m.hasMatch() && resp.valid && resp.sw == 0x9000) {
            if (m_openChannels.remove(m.captured(1).toInt(nullptr, 16))) changed = true;
        }
    }
    if (changed) {
        persistChannels();
        emit uiccChanged();
    }
}

// The file names the modem the channels belong to, so a later session only
// closes channels on the same modem: "<profile id> <channel> <channel>…".
void ModemController::persistChannels()
{
    QFile f(channelsFile());
    if (m_openChannels.isEmpty()) {
        f.remove();
        return;
    }
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return;
    QStringList ids = { profileId().isEmpty() ? QStringLiteral("unknown") : profileId() };
    for (int c : std::as_const(m_openChannels)) ids << QString::number(c);
    f.write(ids.join(u' ').toLatin1());
}

void ModemController::sweepStaleChannels()
{
    QFile f(channelsFile());
    if (!f.open(QIODevice::ReadOnly)) return;
    QStringList ids = QString::fromLatin1(f.readAll()).split(u' ', Qt::SkipEmptyParts);
    f.close();
    // Files from v1.0 hold channel numbers only (always the EC25).
    bool legacy = false;
    ids.value(0).toInt(&legacy);
    const QString owner = legacy ? QStringLiteral("quectel-ec25") : ids.value(0);
    if (!legacy) ids.removeFirst();
    if (owner != profileId()) return; // another modem's channels: leave them alone
    f.remove();
    for (const QString &id : std::as_const(ids)) {
        bool ok = false;
        const int ch = id.toInt(&ok);
        // MANAGE CHANNEL numbers stop at 19; +CCHO session ids are opaque
        // (the Cinterion ELS61 hands out 257).
        if (!ok || ch <= 0 || ch > (usesCsim() ? 19 : 65535)) continue;
        // Tracked until the close is answered, so an unanswered one is tried again.
        m_openChannels.insert(ch);
        closeChannel(ch);
        logEvent(QStringLiteral("sim"), tr("Closed logical channel %1 left open by a previous session").arg(ch));
    }
    persistChannels();
}

void ModemController::openChannel(const QString &aid, std::function<void(int, const QByteArray &, const QString &)> done)
{
    const bool isdr = aid.compare(QLatin1String(Euicc::IsdrAid), Qt::CaseInsensitive) == 0;
    auto absent = [isdr, aid](const QString &why) {
        return isdr ? tr("No eUICC: the ISD-R applet is not present (%1)").arg(why)
                    : tr("Application %1 is not present (%2)").arg(aid, why);
    };
    if (!usesCsim()) {
        m_engine->send(QStringLiteral("AT+CCHO=\"%1\"").arg(aid), AtRequest::Action,
                       [done, absent](const AtResult &r) {
            if (!r.ok()) {
                done(0, {}, r.status == AtResult::Status::CmeError || r.status == AtResult::Status::Error
                                ? absent(failureText(r))
                                : failureText(r));
                return;
            }
            bool found = false;
            QString v = AtParse::firstFields(r.lines, QStringLiteral("+CCHO"), &found).value(0);
            if (!found) v = P::firstPlainLine(r.lines);
            const int ch = v.toInt();
            done(ch, {}, ch > 0 ? QString() : tr("Unexpected AT+CCHO answer"));
        }, 8000, QStringLiteral("action:euicc"));
        return;
    }
    // MANAGE CHANNEL (open), then SELECT the application on the channel the card gave.
    m_engine->send(csimCommand(QString::fromLatin1(Euicc::ManageChannelOpenApdu)), AtRequest::Action,
                   [this, done, aid, absent](const AtResult &r) {
        const Euicc::ApduResponse resp = Euicc::splitResponse(AtParse::firstFields(r.lines, QStringLiteral("+CSIM")).value(1));
        if (!r.ok() || !resp.valid || resp.sw != 0x9000 || resp.data.size() != 1) {
            done(0, {}, r.ok() ? tr("MANAGE CHANNEL refused (%1)").arg(ErrorCodes::statusWordText(resp.sw)) : failureText(r));
            return;
        }
        const int ch = quint8(resp.data.at(0));
        const QString select = Euicc::withChannel(Euicc::selectAidApdu(aid), ch);
        if (select.isEmpty()) {
            closeChannel(ch, [done, ch] { done(0, {}, tr("Logical channel %1 cannot be addressed").arg(ch)); });
            return;
        }
        euiccTransmit(ch, select, {}, [this, done, ch, absent](bool ok, const QByteArray &data, quint16 sw) {
            if (ok) {
                done(ch, data + QByteArray(1, char(sw >> 8)) + QByteArray(1, char(sw & 0xff)), QString());
                return;
            }
            closeChannel(ch, [done, sw, absent] {
                done(-1, {}, absent(ErrorCodes::statusWordText(sw)));
            });
        });
    }, 8000, QStringLiteral("action:euicc"));
}

void ModemController::openLogicalChannel(const QByteArray &aid,
                                         std::function<void(int, const QByteArray &, const QString &)> done)
{
    if (!ready()) {
        done(0, {}, tr("No modem session"));
        return;
    }
    openChannel(QString::fromLatin1(aid.toHex()).toUpper(), [done](int ch, const QByteArray &select, const QString &error) {
        done(qMax(ch, 0), select, error);
    });
}

void ModemController::closeLogicalChannel(int channel, std::function<void()> done)
{
    if (!m_engine->isOpen()) {
        if (done) done();
        return;
    }
    closeChannel(channel, std::move(done));
}

// ERROR or +CME ERROR at once: the modem could not pass the command on (a
// channel lost to a card reset, no SIM), so the card never saw it. The EC25
// also answers a bare ERROR when the card takes more than about 6 s (a long
// notification list): that command reached the card.
bool ModemController::apduRefused(const AtResult &r)
{
    const bool error = r.status == AtResult::Status::Error || r.status == AtResult::Status::CmeError
                       || r.status == AtResult::Status::CmsError;
    return error && r.elapsedMs < 1500;
}

void ModemController::transmitApdu(int channel, const QByteArray &apdu,
                                   std::function<void(const QByteArray &, const QString &, bool)> done)
{
    if (!ready()) {
        done({}, tr("No modem session"), true);
        return;
    }
    const bool csim = usesCsim();
    const QString hex = QString::fromLatin1(apdu.toHex()).toUpper();
    const QString body = csim ? Euicc::withChannel(hex, channel) : hex;
    if (body.isEmpty()) {
        done({}, tr("Logical channel %1 cannot be addressed").arg(channel), true);
        return;
    }
    const QString cmd = csim ? csimCommand(body) : QStringLiteral("AT+CGLA=%1,%2,\"%3\"").arg(channel).arg(body.size()).arg(body);
    // Loading a profile package segment can keep the card busy for seconds.
    const bool storeData = apdu.size() > 2 && quint8(apdu.at(1)) == 0xE2;
    m_engine->send(cmd, AtRequest::Action, [this, channel, apdu, done, csim, storeData](const AtResult &r) {
        if (!r.ok()) {
            done({}, failureText(r), apduRefused(r));
            return;
        }
        const QString field = AtParse::firstFields(r.lines, csim ? QStringLiteral("+CSIM") : QStringLiteral("+CGLA")).value(1);
        const QByteArray response = QByteArray::fromHex(field.trimmed().toLatin1());
        if (response.size() < 2) {
            done({}, tr("Unexpected answer: %1").arg(r.lines.join(u' ')), false);
            return;
        }
        // The last STORE DATA block answered with a bare 9000 while the
        // response waits for GET RESPONSE: fetch it, or keep the 9000.
        const bool lastBlock = storeData && (quint8(apdu.at(2)) & 0x80);
        if (lastBlock && response == QByteArray::fromHex("9000") && m_driver && m_driver->storeDataKeepsResponse()) {
            transmitApdu(channel, QByteArray::fromHex("00C0000000"), [done, response](const QByteArray &more, const QString &error, bool) {
                const quint8 sw1 = more.size() >= 2 ? quint8(more.at(more.size() - 2)) : 0;
                done(error.isEmpty() && more.size() > 2 && (sw1 == 0x90 || sw1 == 0x61) ? more : response, {}, false);
            });
            return;
        }
        done(response, {}, false);
    }, storeData ? 30000 : 10000, QStringLiteral("action:esim"));
}

void ModemController::closeChannel(int channel, std::function<void()> done, AtRequest::Priority priority)
{
    const QString cmd = usesCsim() ? csimCommand(Euicc::manageChannelCloseApdu(channel))
                                   : QStringLiteral("AT+CCHC=%1").arg(channel);
    m_engine->send(cmd, priority, [done](const AtResult &) {
        if (done) done();
    }, 5000, priority == AtRequest::Interactive ? QStringLiteral("shutdown") : QStringLiteral("action:euicc"));
}

void ModemController::euiccTransmit(int channel, const QString &apdu, QByteArray accumulated,
                                    std::function<void(bool, const QByteArray &, quint16)> done, int depth)
{
    if (depth > 40) {
        done(false, accumulated, 0);
        return;
    }
    const bool csim = usesCsim();
    const QString body = csim ? Euicc::withChannel(apdu, channel) : apdu;
    if (body.isEmpty()) {
        done(false, accumulated, 0);
        return;
    }
    const QString cmd = csim ? csimCommand(body) : QStringLiteral("AT+CGLA=%1,%2,\"%3\"").arg(channel).arg(body.size()).arg(body);
    m_engine->send(cmd, AtRequest::Action, [this, channel, apdu, accumulated, done, depth, csim](const AtResult &r) {
        if (!r.ok()) {
            done(false, accumulated, 0);
            return;
        }
        const QStringList f = AtParse::firstFields(r.lines, csim ? QStringLiteral("+CSIM") : QStringLiteral("+CGLA"));
        const Euicc::ApduResponse resp = Euicc::splitResponse(f.value(1));
        if (!resp.valid) {
            done(false, accumulated, 0);
            return;
        }
        const QByteArray data = accumulated + resp.data;
        const quint8 sw1 = resp.sw >> 8;
        if (sw1 == 0x61) {
            euiccTransmit(channel, Euicc::getResponseApdu(resp.sw & 0xff), data, done, depth + 1);
            return;
        }
        // Wrong Le: the same command again with Le = xx (ISO/IEC 7816-4).
        const QString again = sw1 == 0x6C ? Euicc::withLe(apdu, resp.sw & 0xff) : QString();
        if (!again.isEmpty()) {
            euiccTransmit(channel, again, accumulated, done, depth + 1);
            return;
        }
        // Some modems (Cinterion ELS61) answer a STORE DATA with a bare 9000 and
        // keep the response pending instead of reporting 61xx: fetch it once.
        if (resp.sw == 0x9000 && data.isEmpty() && depth == 0 && apdu.mid(2, 2).compare(QLatin1String("E2"), Qt::CaseInsensitive) == 0) {
            euiccTransmit(channel, Euicc::getResponseApdu(0), data, done, depth + 1);
            return;
        }
        done(resp.sw == 0x9000 || sw1 == 0x91, data, resp.sw);
    }, 10000, QStringLiteral("action:euicc"));
}

void ModemController::readEuicc()
{
    if (!ready() || m_busy.contains(QStringLiteral("euicc"))) return;
    setBusy(QStringLiteral("euicc"), true);
    m_s.uicc.insert(QStringLiteral("error"), QString());
    emit uiccChanged();

    openChannel(QString::fromLatin1(Euicc::IsdrAid), [this](int ch, const QByteArray &, const QString &error) {
        if (ch <= 0) {
            if (error.startsWith(tr("No eUICC"))) m_s.uicc.insert(QStringLiteral("euicc"), false);
            finishEuicc(0, error);
            return;
        }
        m_s.uicc.insert(QStringLiteral("euicc"), true);
        m_s.uicc.insert(QStringLiteral("channel"), ch);

        euiccTransmit(ch, Euicc::getEidApdu(), {}, [this, ch](bool ok, const QByteArray &data, quint16 sw) {
            if (ok) {
                m_s.uicc.insert(QStringLiteral("eid"), Euicc::decodeEid(data));
            } else {
                m_s.uicc.insert(QStringLiteral("eidError"), ErrorCodes::statusWordText(sw));
            }
            emit uiccChanged();
            euiccTransmit(ch, Euicc::profilesInfoApdu(), {}, [this, ch](bool ok, const QByteArray &data, quint16 sw) {
                if (ok) {
                    QString err;
                    m_s.uicc.insert(QStringLiteral("profiles"), Euicc::decodeProfiles(data, &err));
                    m_s.uicc.insert(QStringLiteral("profilesError"), err);
                } else {
                    m_s.uicc.insert(QStringLiteral("profilesError"), ErrorCodes::statusWordText(sw));
                }
                emit uiccChanged();
                euiccTransmit(ch, Euicc::euiccInfo2Apdu(), {}, [this, ch](bool ok, const QByteArray &data, quint16) {
                    if (ok) m_s.uicc.insert(QStringLiteral("info2"), Euicc::decodeEuiccInfo2(data));
                    readEuiccDetails(ch);
                });
            });
        });
    });
}

// EuiccInfo1 (certificate issuers), configured addresses and pending
// notifications; a card that refuses one still gets the others read.
void ModemController::readEuiccDetails(int channel)
{
    euiccTransmit(channel, Euicc::euiccInfo1Apdu(), {}, [this, channel](bool ok, const QByteArray &data, quint16) {
        if (ok) m_s.uicc.insert(QStringLiteral("info1"), Euicc::decodeEuiccInfo1(data));
        euiccTransmit(channel, Euicc::configuredAddressesApdu(), {}, [this, channel](bool ok, const QByteArray &data, quint16) {
            if (ok) m_s.uicc.insert(QStringLiteral("addresses"), Euicc::decodeConfiguredAddresses(data));
            euiccTransmit(channel, Euicc::listNotificationApdu(), {}, [this, channel](bool ok, const QByteArray &data, quint16 sw) {
                if (ok) {
                    QString err;
                    m_s.uicc.insert(QStringLiteral("notifications"), Euicc::decodeNotifications(data, &err));
                    m_s.uicc.insert(QStringLiteral("notificationsError"), err);
                } else {
                    m_s.uicc.insert(QStringLiteral("notificationsError"), ErrorCodes::statusWordText(sw));
                }
                readEuiccIot(channel);
            });
        });
    });
}

// SGP.32: an IoT eUICC answers GetEimConfigurationData (an SGP.22 one does
// not). Then its connectivity parameters and the eUICC package results still
// waiting for the eIM.
void ModemController::readEuiccIot(int channel)
{
    euiccTransmit(channel, Euicc::eimConfigurationApdu(), {}, [this, channel](bool ok, const QByteArray &data, quint16) {
        bool iot = false;
        const QVariantList eims = ok ? Euicc::decodeEimConfiguration(data, &iot) : QVariantList();
        m_s.uicc.insert(QStringLiteral("sgp32"), iot);
        if (!iot) {
            for (const char *key : { "eims", "connectivity", "packageResults", "packageResultsError" })
                m_s.uicc.remove(QLatin1String(key));
            finishEuicc(channel, QString());
            return;
        }
        m_s.uicc.insert(QStringLiteral("eims"), eims);
        emit uiccChanged();
        euiccTransmit(channel, Euicc::connectivityParametersApdu(), {}, [this, channel](bool ok, const QByteArray &data, quint16) {
            if (ok) m_s.uicc.insert(QStringLiteral("connectivity"), Euicc::decodeConnectivityParameters(data));
            else m_s.uicc.remove(QStringLiteral("connectivity"));
            euiccTransmit(channel, Euicc::euiccPackageResultsApdu(), {}, [this, channel](bool ok, const QByteArray &data, quint16 sw) {
                QString err;
                m_s.uicc.insert(QStringLiteral("packageResults"), ok ? Euicc::decodeEuiccPackageResults(data, &err) : QVariantList());
                m_s.uicc.insert(QStringLiteral("packageResultsError"), ok ? err : ErrorCodes::statusWordText(sw));
                finishEuicc(channel, QString());
            });
        });
    });
}

void ModemController::finishEuicc(int channel, const QString &error)
{
    auto finish = [this, error] {
        setBusy(QStringLiteral("euicc"), false);
        m_s.uicc.insert(QStringLiteral("error"), error);
        m_s.uicc.insert(QStringLiteral("readAt"), QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")));
        emit uiccChanged();
        emit actionFinished(QStringLiteral("euicc"), error.isEmpty(), error);
    };
    if (channel <= 0) {
        finish();
        return;
    }
    closeChannel(channel, finish);
}

void ModemController::shutdown()
{
    stopPolling();
    m_discoveryTimer.stop();
    if (!m_engine->isOpen()) return;
    for (const char *g : kGroups) m_engine->cancelTag(QStringLiteral("poll:") + QLatin1String(g));
    // A band or RAT change takes the radio offline: let it finish, or its recovery
    // command restore the radio, rather than leave the modem at CFUN=4.
    if (!m_offlineActions.isEmpty()) {
        QEventLoop loop;
        connect(this, &ModemController::actionFinished, &loop, [this, &loop] {
            if (m_offlineActions.isEmpty()) loop.quit();
        });
        QTimer::singleShot(20000, &loop, &QEventLoop::quit);
        loop.exec();
    }
    if (m_openChannels.isEmpty()) { m_engine->close(); return; }
    QEventLoop loop;
    auto remaining = std::make_shared<int>(int(m_openChannels.size()));
    const QList<int> channels = openChannels();
    for (int ch : channels) {
        closeChannel(ch, [&loop, remaining] {
            if (--*remaining == 0) loop.quit();
        }, AtRequest::Interactive);
    }
    QTimer::singleShot(2500, &loop, &QEventLoop::quit);
    loop.exec();
    m_engine->close();
}
