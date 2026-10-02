#include "controller/ModemController.h"

#include "at/AtParse.h"
#include "at/ErrorCodes.h"
#include "ec25/Ec25Parsers.h"
#include "ec25/Ec25Tables.h"
#include "uicc/Euicc.h"
#include "util/Series.h"
#include "util/Settings.h"

#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QMap>
#include <QRegularExpression>
#include <QStandardPaths>

#include <memory>

namespace P = Ec25Parsers;
namespace T = Ec25Tables;

namespace {

constexpr int kSeriesCapacity = 4000;
constexpr int kMaxEvents = 300;

QString channelsFile()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation)
                        + QStringLiteral("/qmodem");
    QDir().mkpath(dir);
    return dir + QStringLiteral("/open-channels");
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

bool matches(const QString &value, const char *pattern)
{
    return QRegularExpression(QString::fromLatin1(pattern)).match(value).hasMatch();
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

    connect(&m_fastTimer, &QTimer::timeout, this, [this] { pollGroup(QStringLiteral("fast"), fastSteps()); });
    connect(&m_mediumTimer, &QTimer::timeout, this, [this] { pollGroup(QStringLiteral("medium"), mediumSteps()); });
    connect(&m_slowTimer, &QTimer::timeout, this, [this] { pollGroup(QStringLiteral("slow"), slowSteps()); });

    connect(m_engine, &AtEngine::portLost, this, &ModemController::onPortLost);
    connect(m_engine, &AtEngine::commandFinished, this, &ModemController::trackChannels);
    connect(m_engine, &AtEngine::urc, this, [this](const QString &line) {
        const QString prefix = AtParse::prefixOf(line);
        if (prefix == QLatin1String("+CEREG") || prefix == QLatin1String("+CGREG") || prefix == QLatin1String("+CREG")) {
            const QString key = prefix == QLatin1String("+CEREG") ? QStringLiteral("eps")
                              : prefix == QLatin1String("+CGREG") ? QStringLiteral("ps") : QStringLiteral("cs");
            m_network.insert(key, P::creg(line, false));
            emit networkChanged();
            pollGroup(QStringLiteral("medium"), mediumSteps());
        } else if (prefix == QLatin1String("+CPIN")) {
            pollGroup(QStringLiteral("sim"), simSteps());
        } else if (prefix == QLatin1String("+CGEV")) {
            logEvent(QStringLiteral("data"), line.mid(7).trimmed());
            pollGroup(QStringLiteral("packet"), packetSteps());
        } else if (line.trimmed() == QLatin1String("RDY")) {
            logEvent(QStringLiteral("module"), tr("Module reports RDY (restarted)"));
        } else if (line.trimmed() == QLatin1String("POWERED DOWN")) {
            logEvent(QStringLiteral("module"), tr("Module powered down"));
        } else if (prefix == QLatin1String("+QIND") || prefix == QLatin1String("+QUSIM")) {
            logEvent(QStringLiteral("module"), line.trimmed());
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
    if (!m_hold.isEmpty()) {
        stopPolling();
        m_discoveryTimer.stop();
        if (m_engine->isOpen()) m_engine->close();
        setState(QStringLiteral("hold"), m_hold);
    } else {
        start();
    }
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
    if (!m_hold.isEmpty()) {
        setState(QStringLiteral("hold"), m_hold);
        return;
    }
    if (m_engine->isOpen()) return;

    if (!m_overrideAt.isEmpty()) {
        m_ports = ModemPorts();
        m_ports.found = true;
        m_ports.at = m_overrideAt;
        m_ports.nmea = m_overrideNmea;
        m_ports.product = QStringLiteral("override");
    } else {
        m_ports = Discovery::findEc25();
    }
    emit sessionChanged();

    if (!m_ports.found || m_ports.at.isEmpty()) {
        setState(QStringLiteral("searching"), tr("Looking for a Quectel EC25 (USB 2c7c:0125)…"));
        m_discoveryTimer.start(3000);
        return;
    }
    tryOpen();
}

void ModemController::reconnect()
{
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
    sweepStaleChannels();
    m_engine->send(QStringLiteral("ATE0"), AtRequest::Action, [this](const AtResult &r) {
        if (!r.ok()) {
            setState(QStringLiteral("unresponsive"), tr("No answer on %1 (%2)").arg(m_ports.at, r.finalLine()));
            m_engine->close();
            m_discoveryTimer.start(5000);
            return;
        }
        setState(QStringLiteral("ready"), m_ports.at);
        logEvent(QStringLiteral("port"), tr("Connected on %1").arg(m_ports.at));
        startPolling();
    }, 3000, QStringLiteral("init"));
    m_engine->send(QStringLiteral("AT+CMEE=2"), AtRequest::Action, nullptr, 2000, QStringLiteral("init"));
}

void ModemController::startPolling()
{
    pollGroup(QStringLiteral("identity"), identitySteps());
    pollGroup(QStringLiteral("sim"), simSteps());
    pollGroup(QStringLiteral("config"), configSteps());
    pollGroup(QStringLiteral("fast"), fastSteps());
    pollGroup(QStringLiteral("medium"), mediumSteps());
    pollGroup(QStringLiteral("slow"), slowSteps());
    pollGroup(QStringLiteral("gnss"), gnssSteps());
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
    if (all || area == QLatin1String("identity")) pollGroup(QStringLiteral("identity"), identitySteps());
    if (all || area == QLatin1String("sim")) pollGroup(QStringLiteral("sim"), simSteps());
    if (all || area == QLatin1String("config")) pollGroup(QStringLiteral("config"), configSteps());
    if (all || area == QLatin1String("radio")) pollGroup(QStringLiteral("fast"), fastSteps());
    if (all || area == QLatin1String("network")) pollGroup(QStringLiteral("medium"), mediumSteps());
    if (all || area == QLatin1String("packet")) pollGroup(QStringLiteral("packet"), packetSteps());
    if (all || area == QLatin1String("health")) pollGroup(QStringLiteral("slow"), slowSteps());
    if (all || area == QLatin1String("gnss")) pollGroup(QStringLiteral("gnss"), gnssSteps());
}

void ModemController::pollGroup(const QString &name, const QList<Step> &steps)
{
    if (!m_engine->isOpen() || steps.isEmpty() || m_groupsInFlight.contains(name)) return;
    m_groupsInFlight.insert(name);
    auto remaining = std::make_shared<int>(int(steps.size()));
    for (const Step &s : steps) {
        auto handler = s.handler;
        m_engine->send(s.command, AtRequest::Poll, [this, handler, remaining, name](const AtResult &r) {
            if (r.status != AtResult::Status::PortClosed && r.status != AtResult::Status::Aborted && handler)
                handler(r);
            if (--*remaining == 0) m_groupsInFlight.remove(name);
        }, s.timeoutMs, QStringLiteral("poll:") + name);
    }
}

// ---------------------------------------------------------------- poll groups

QList<ModemController::Step> ModemController::identitySteps()
{
    return {
        { QStringLiteral("ATI"), [this](const AtResult &r) {
              if (!r.ok()) return;
              const QVariantMap m = P::ati(r.lines);
              for (auto it = m.begin(); it != m.end(); ++it) m_identity.insert(it.key(), it.value());
              emit identityChanged();
          } },
        { QStringLiteral("AT+QGMR"), [this](const AtResult &r) {
              if (!r.ok()) return;
              m_identity.insert(QStringLiteral("firmware"), P::qgmr(r.lines));
              emit identityChanged();
          } },
        { QStringLiteral("AT+CSUB"), [this](const AtResult &r) {
              if (!r.ok()) return;
              m_identity.insert(QStringLiteral("subEdition"), P::csub(r.lines));
              emit identityChanged();
          } },
        { QStringLiteral("AT+CGSN"), [this](const AtResult &r) {
              if (!r.ok()) return;
              m_identity.insert(QStringLiteral("imei"), P::firstPlainLine(r.lines));
              emit identityChanged();
          } },
    };
}

QList<ModemController::Step> ModemController::simSteps()
{
    return {
        { QStringLiteral("AT+CPIN?"), [this](const AtResult &r) {
              const QString before = m_sim.value(QStringLiteral("state")).toString();
              QString state;
              if (r.ok()) state = P::cpin(r.lines);
              else if (r.status == AtResult::Status::CmeError) state = r.errorText;
              else return;
              m_sim.insert(QStringLiteral("state"), state);
              m_sim.insert(QStringLiteral("ready"), state == QLatin1String("READY"));
              if (!before.isEmpty() && before != state)
                  logEvent(QStringLiteral("sim"), tr("SIM state: %1 → %2").arg(before, state));
              emit simChanged();
          } },
        { QStringLiteral("AT+QPINC?"), [this](const AtResult &r) {
              if (!r.ok()) return;
              const QVariantMap m = P::qpinc(r.lines);
              for (auto it = m.begin(); it != m.end(); ++it) m_sim.insert(it.key(), it.value());
              emit simChanged();
          } },
        { QStringLiteral("AT+CLCK=\"SC\",2"), [this](const AtResult &r) {
              if (!r.ok()) return;
              m_sim.insert(QStringLiteral("pinLocked"), P::clckLocked(r.lines));
              emit simChanged();
          }, 5000 },
        { QStringLiteral("AT+CIMI"), [this](const AtResult &r) {
              if (!r.ok()) return;
              const QString imsi = P::firstPlainLine(r.lines);
              m_sim.insert(QStringLiteral("imsi"), imsi);
              if (imsi.size() >= 5) m_sim.insert(QStringLiteral("homeMcc"), imsi.left(3));
              emit simChanged();
          } },
        { QStringLiteral("AT+QCCID"), [this](const AtResult &r) {
              if (!r.ok()) return;
              m_sim.insert(QStringLiteral("iccid"), P::qccid(r.lines));
              emit simChanged();
          } },
        { QStringLiteral("AT+CNUM"), [this](const AtResult &r) {
              if (!r.ok()) return;
              m_sim.insert(QStringLiteral("msisdn"), P::cnum(r.lines));
              emit simChanged();
          } },
        { QStringLiteral("AT+CSCA?"), [this](const AtResult &r) {
              if (!r.ok()) return;
              m_sim.insert(QStringLiteral("smsc"), P::csca(r.lines));
              emit simChanged();
          } },
        { QStringLiteral("AT+QINISTAT"), [this](const AtResult &r) {
              if (!r.ok()) return;
              m_sim.insert(QStringLiteral("init"), P::qinistat(r.lines));
              emit simChanged();
          } },
        { QStringLiteral("AT+QSIMDET?"), [this](const AtResult &r) {
              if (!r.ok()) return;
              const QStringList f = AtParse::firstFields(r.lines, QStringLiteral("+QSIMDET"));
              m_sim.insert(QStringLiteral("hotplug"), f.value(0) == QLatin1String("1"));
              emit simChanged();
          } },
        { QStringLiteral("AT+QSIMSTAT?"), [this](const AtResult &r) {
              if (!r.ok()) return;
              const QStringList f = AtParse::firstFields(r.lines, QStringLiteral("+QSIMSTAT"));
              m_sim.insert(QStringLiteral("inserted"), f.value(1) == QLatin1String("1"));
              m_sim.insert(QStringLiteral("insertReport"), f.value(0) == QLatin1String("1"));
              emit simChanged();
          } },
        { QStringLiteral("AT+CRSM=176,28486,0,0,17"), [this](const AtResult &r) {
              if (!r.ok()) return;
              m_sim.insert(QStringLiteral("spn"), P::crsmSpn(r.lines));
              emit simChanged();
          }, 5000 },
    };
}

QList<ModemController::Step> ModemController::configSteps()
{
    auto qcfgInt = [this](const QString &key, std::function<QString(int)> text) {
        return Step{ QStringLiteral("AT+QCFG=\"%1\"").arg(key), [this, key, text](const AtResult &r) {
                         if (!r.ok()) return;
                         const QStringList v = P::qcfg(r.lines, key);
                         if (v.isEmpty()) return;
                         bool ok = false;
                         const int n = v.value(0).toInt(&ok);
                         m_radioConfig.insert(key, ok ? QVariant(n) : QVariant(v.value(0)));
                         if (ok && text) m_radioConfig.insert(key + QStringLiteral("Text"), text(n));
                         emit radioConfigChanged();
                     } };
    };
    return {
        { QStringLiteral("AT+QCFG=\"band\""), [this](const AtResult &r) {
              if (!r.ok()) return;
              m_radioConfig.insert(QStringLiteral("band"), P::qcfgBand(r.lines));
              emit radioConfigChanged();
          } },
        qcfgInt(QStringLiteral("nwscanmode"), T::nwScanModeText),
        { QStringLiteral("AT+QCFG=\"nwscanseq\""), [this](const AtResult &r) {
              if (!r.ok()) return;
              m_radioConfig.insert(QStringLiteral("nwscanseq"), P::qcfg(r.lines, QStringLiteral("nwscanseq")).value(0));
              emit radioConfigChanged();
          } },
        qcfgInt(QStringLiteral("roamservice"), T::roamServiceText),
        qcfgInt(QStringLiteral("servicedomain"), T::serviceDomainText),
        qcfgInt(QStringLiteral("usbnet"), T::usbNetText),
        { QStringLiteral("AT+QURCCFG=\"urcport\""), [this](const AtResult &r) {
              if (!r.ok()) return;
              m_radioConfig.insert(QStringLiteral("urcport"), P::qurccfg(r.lines).value(QStringLiteral("urcport")));
              emit radioConfigChanged();
          } },
        { QStringLiteral("AT+QNWLOCK=\"common/4g\""), [this](const AtResult &r) {
              if (!r.ok()) return;
              m_radioConfig.insert(QStringLiteral("lock"), P::qnwlock(r.lines));
              emit radioConfigChanged();
          } },
        { QStringLiteral("AT+CFUN?"), [this](const AtResult &r) {
              if (!r.ok()) return;
              const int v = P::cfun(r.lines);
              const int before = m_network.value(QStringLiteral("cfun"), -1).toInt();
              m_network.insert(QStringLiteral("cfun"), v);
              m_network.insert(QStringLiteral("cfunText"), T::cfunText(v));
              if (before >= 0 && before != v) logEvent(QStringLiteral("radio"), tr("Functionality: %1").arg(T::cfunText(v)));
              emit networkChanged();
          } },
    };
}

QList<ModemController::Step> ModemController::fastSteps()
{
    return {
        { QStringLiteral("AT+QCSQ"), [this](const AtResult &r) {
              if (!r.ok()) return;
              const QVariantMap q = P::qcsq(r.lines);
              QVariantMap s = q;
              const qint64 t = nowMs();
              if (q.value(QStringLiteral("sysmode")) == QLatin1String("LTE")) {
                  const double rsrp = q.value(QStringLiteral("rsrp")).toDouble();
                  const double rsrq = q.value(QStringLiteral("rsrq")).toDouble();
                  const double sinr = q.value(QStringLiteral("sinr")).toDouble();
                  const double rssi = q.value(QStringLiteral("rssi")).toDouble();
                  s.insert(QStringLiteral("rsrpQuality"), T::rsrpQuality(rsrp));
                  s.insert(QStringLiteral("rsrqQuality"), T::rsrqQuality(rsrq));
                  s.insert(QStringLiteral("sinrQuality"), T::sinrQuality(sinr));
                  s.insert(QStringLiteral("rssiQuality"), T::rssiQuality(rssi));
                  s.insert(QStringLiteral("percent"), T::rsrpPercent(rsrp));
                  s.insert(QStringLiteral("quality"), T::rsrpQuality(rsrp));
                  s.insert(QStringLiteral("qualityText"), T::qualityText(T::rsrpQuality(rsrp)));
                  if (q.contains(QStringLiteral("rsrp"))) m_rsrp->append(t, rsrp);
                  if (q.contains(QStringLiteral("rsrq"))) m_rsrq->append(t, rsrq);
                  if (q.contains(QStringLiteral("sinr"))) m_sinr->append(t, sinr);
                  if (q.contains(QStringLiteral("rssi"))) m_rssi->append(t, rssi);
              } else if (q.contains(QStringLiteral("rssi"))) {
                  const double rssi = q.value(QStringLiteral("rssi")).toDouble();
                  s.insert(QStringLiteral("quality"), T::rssiQuality(rssi));
                  s.insert(QStringLiteral("qualityText"), T::qualityText(T::rssiQuality(rssi)));
                  s.insert(QStringLiteral("percent"), qBound(0, int((rssi + 110) * 2), 100));
                  m_rssi->append(t, rssi);
              } else {
                  s.insert(QStringLiteral("quality"), 0);
                  s.insert(QStringLiteral("qualityText"), T::qualityText(0));
                  s.insert(QStringLiteral("percent"), 0);
              }
              m_signal = s;
              emit signalChanged();
          } },
        { QStringLiteral("AT+QENG=\"servingcell\""), [this](const AtResult &r) {
              if (!r.ok()) return;
              const QVariantMap s = P::qengServing(r.lines);
              const QString beforeKey = QStringLiteral("%1/%2/%3").arg(m_serving.value(QStringLiteral("ciHex")).toString(),
                                                                       m_serving.value(QStringLiteral("pci")).toString(),
                                                                       m_serving.value(QStringLiteral("earfcn")).toString());
              const QString afterKey = QStringLiteral("%1/%2/%3").arg(s.value(QStringLiteral("ciHex")).toString(),
                                                                      s.value(QStringLiteral("pci")).toString(),
                                                                      s.value(QStringLiteral("earfcn")).toString());
              if (!m_serving.isEmpty() && s.contains(QStringLiteral("pci")) && m_serving.contains(QStringLiteral("pci"))
                  && beforeKey != afterKey) {
                  logEvent(QStringLiteral("radio"),
                           tr("Cell change: PCI %1 → %2 (EARFCN %3, band %4)")
                               .arg(m_serving.value(QStringLiteral("pci")).toString(), s.value(QStringLiteral("pci")).toString(),
                                    s.value(QStringLiteral("earfcn")).toString(), s.value(QStringLiteral("band")).toString()));
              }
              m_serving = s;
              emit servingChanged();
          } },
    };
}

QList<ModemController::Step> ModemController::mediumSteps()
{
    auto reg = [this](const QString &cmd, const QString &prefix, const QString &key) {
        return Step{ cmd, [this, prefix, key](const AtResult &r) {
                         if (!r.ok()) return;
                         for (const QString &l : r.lines) {
                             if (AtParse::prefixOf(l) != prefix) continue;
                             const QVariantMap m = P::creg(l, true);
                             const int before = m_network.value(key).toMap().value(QStringLiteral("stat"), -1).toInt();
                             const int after = m.value(QStringLiteral("stat"), -1).toInt();
                             m_network.insert(key, m);
                             if (key == QLatin1String("eps") || key == QLatin1String("ps")) {
                                 const bool registered = m_network.value(QStringLiteral("eps")).toMap().value(QStringLiteral("registered")).toBool()
                                                         || m_network.value(QStringLiteral("ps")).toMap().value(QStringLiteral("registered")).toBool();
                                 m_network.insert(QStringLiteral("registered"), registered);
                                 m_network.insert(QStringLiteral("roaming"),
                                                  m_network.value(QStringLiteral("eps")).toMap().value(QStringLiteral("roaming")).toBool()
                                                      || m_network.value(QStringLiteral("ps")).toMap().value(QStringLiteral("roaming")).toBool());
                             }
                             if (key == QLatin1String("eps") && before >= 0 && before != after)
                                 logEvent(QStringLiteral("network"), tr("LTE registration: %1").arg(T::regStatusText(after)));
                             emit networkChanged();
                             break;
                         }
                     } };
    };
    QList<Step> steps = {
        reg(QStringLiteral("AT+CEREG?"), QStringLiteral("+CEREG"), QStringLiteral("eps")),
        reg(QStringLiteral("AT+CGREG?"), QStringLiteral("+CGREG"), QStringLiteral("ps")),
        reg(QStringLiteral("AT+CREG?"), QStringLiteral("+CREG"), QStringLiteral("cs")),
        { QStringLiteral("AT+COPS?"), [this](const AtResult &r) {
              if (!r.ok()) return;
              const QVariantMap c = P::cops(r.lines);
              const QString before = m_network.value(QStringLiteral("cops")).toMap().value(QStringLiteral("actText")).toString();
              m_network.insert(QStringLiteral("cops"), c);
              m_network.insert(QStringLiteral("operator"), c.value(QStringLiteral("oper")));
              const QString after = c.value(QStringLiteral("actText")).toString();
              if (!before.isEmpty() && before != after) logEvent(QStringLiteral("network"), tr("Access technology: %1").arg(after));
              emit networkChanged();
          }, 10000 },
        { QStringLiteral("AT+QNWINFO"), [this](const AtResult &r) {
              if (!r.ok()) return;
              m_network.insert(QStringLiteral("nwinfo"), P::qnwinfo(r.lines));
              emit networkChanged();
          } },
        { QStringLiteral("AT+QSPN"), [this](const AtResult &r) {
              if (!r.ok()) return;
              m_network.insert(QStringLiteral("spn"), P::qspn(r.lines));
              emit networkChanged();
          } },
        { QStringLiteral("AT+QENG=\"neighbourcell\""), [this](const AtResult &r) {
              if (!r.ok()) return;
              m_neighbours = P::qengNeighbours(r.lines);
              emit neighboursChanged();
          }, 5000 },
    };
    steps += packetSteps();
    return steps;
}

QList<ModemController::Step> ModemController::packetSteps()
{
    return {
        { QStringLiteral("AT+CGDCONT?"), [this](const AtResult &r) {
              if (!r.ok()) return;
              m_cgdcont = P::cgdcont(r.lines);
              mergeContexts();
          } },
        { QStringLiteral("AT+CGACT?"), [this](const AtResult &r) {
              if (!r.ok()) return;
              m_cgact = P::cgact(r.lines);
              mergeContexts();
          } },
        { QStringLiteral("AT+CGPADDR"), [this](const AtResult &r) {
              if (!r.ok()) return;
              m_cgpaddr = P::cgpaddr(r.lines);
              mergeContexts();
          } },
        { QStringLiteral("AT+CGCONTRDP"), [this](const AtResult &r) {
              m_cgcontrdp = r.ok() ? P::cgcontrdp(r.lines) : QVariantList();
              mergeContexts();
          } },
        { QStringLiteral("AT+QICSGP=1"), [this](const AtResult &r) {
              if (!r.ok()) return;
              m_packet.insert(QStringLiteral("qicsgp"), P::qicsgp(r.lines));
              emit packetChanged();
          } },
        { QStringLiteral("AT+QGDCNT?"), [this](const AtResult &r) {
              if (!r.ok()) return;
              m_packet.insert(QStringLiteral("counters"), P::qgdcnt(r.lines));
              emit packetChanged();
          } },
        { QStringLiteral("AT$QCRMCALL?"), [this](const AtResult &r) {
              if (!r.ok()) return;
              m_packet.insert(QStringLiteral("rmnet"), P::qcrmcall(r.lines));
              emit packetChanged();
          } },
    };
}

QList<ModemController::Step> ModemController::slowSteps()
{
    QList<Step> steps = {
        { QStringLiteral("AT+QTEMP"), [this](const AtResult &r) {
              if (!r.ok()) return;
              const QVariantList temps = P::qtemp(r.lines);
              m_health.insert(QStringLiteral("temps"), temps);
              int maxT = -1000;
              for (const QVariant &t : temps) maxT = qMax(maxT, t.toMap().value(QStringLiteral("celsius")).toInt());
              if (maxT > -1000) {
                  m_health.insert(QStringLiteral("maxTemp"), maxT);
                  m_temp->append(nowMs(), maxT);
              }
              emit healthChanged();
          } },
        { QStringLiteral("AT+CBC"), [this](const AtResult &r) {
              if (!r.ok()) return;
              m_health.insert(QStringLiteral("millivolts"), P::cbc(r.lines).value(QStringLiteral("millivolts")));
              emit healthChanged();
          } },
        { QStringLiteral("AT+CCLK?"), [this](const AtResult &r) {
              if (!r.ok()) return;
              m_health.insert(QStringLiteral("clock"), P::cclk(r.lines));
              emit healthChanged();
          } },
        { QStringLiteral("AT+QLTS=1"), [this](const AtResult &r) {
              if (!r.ok()) return;
              m_health.insert(QStringLiteral("networkTime"), P::qlts(r.lines));
              emit healthChanged();
          } },
    };
    const QList<Step> sim = simSteps();
    steps << sim.value(0) << sim.value(1); // CPIN?, QPINC?
    steps << configSteps().last();         // CFUN?
    steps << gnssSteps().first();          // QGPS?
    return steps;
}

QList<ModemController::Step> ModemController::gnssSteps()
{
    auto cfg = [this](const QString &key) {
        return Step{ QStringLiteral("AT+QGPSCFG=\"%1\"").arg(key), [this, key](const AtResult &r) {
                         if (!r.ok()) return;
                         m_gnssEngine.insert(key, P::qgpscfg(r.lines, key).join(QStringLiteral(",")));
                         emit gnssEngineChanged();
                     } };
    };
    return {
        { QStringLiteral("AT+QGPS?"), [this](const AtResult &r) {
              if (!r.ok()) return;
              const QVariant on = P::qgps(r.lines);
              if (!on.isValid()) return;
              const bool before = m_gnssEngine.value(QStringLiteral("on")).toBool();
              m_gnssEngine.insert(QStringLiteral("on"), on.toBool());
              if (m_gnssEngine.contains(QStringLiteral("known")) && before != on.toBool())
                  logEvent(QStringLiteral("gnss"), on.toBool() ? tr("GNSS engine on") : tr("GNSS engine off"));
              m_gnssEngine.insert(QStringLiteral("known"), true);
              emit gnssEngineChanged();
          } },
        cfg(QStringLiteral("outport")),
        cfg(QStringLiteral("nmeasrc")),
        cfg(QStringLiteral("gnssconfig")),
        cfg(QStringLiteral("autogps")),
        cfg(QStringLiteral("gpsnmeatype")),
    };
}

void ModemController::mergeContexts()
{
    QMap<int, QVariantMap> byCid;
    for (const QVariant &v : std::as_const(m_cgdcont)) {
        const QVariantMap m = v.toMap();
        QVariantMap &c = byCid[m.value(QStringLiteral("cid")).toInt()];
        c.insert(m);
    }
    for (const QVariant &v : std::as_const(m_cgact)) {
        const QVariantMap m = v.toMap();
        byCid[m.value(QStringLiteral("cid")).toInt()].insert(QStringLiteral("active"), m.value(QStringLiteral("active")));
    }
    for (const QVariant &v : std::as_const(m_cgpaddr)) {
        const QVariantMap m = v.toMap();
        byCid[m.value(QStringLiteral("cid")).toInt()].insert(QStringLiteral("addresses"), m.value(QStringLiteral("addresses")));
    }
    for (const QVariant &v : std::as_const(m_cgcontrdp)) {
        const QVariantMap m = v.toMap();
        QVariantMap &c = byCid[m.value(QStringLiteral("cid")).toInt()];
        c.insert(QStringLiteral("dynamic"), m);
    }
    QVariantList contexts;
    const QVariantList previous = m_packet.value(QStringLiteral("contexts")).toList();
    for (auto it = byCid.begin(); it != byCid.end(); ++it) {
        it->insert(QStringLiteral("cid"), it.key());
        contexts << *it;
        for (const QVariant &p : previous) {
            const QVariantMap pm = p.toMap();
            if (pm.value(QStringLiteral("cid")).toInt() != it.key() || !pm.contains(QStringLiteral("active"))) continue;
            if (pm.value(QStringLiteral("active")).toBool() != it->value(QStringLiteral("active")).toBool())
                logEvent(QStringLiteral("data"), it->value(QStringLiteral("active")).toBool()
                                                     ? tr("PDP context %1 activated").arg(it.key())
                                                     : tr("PDP context %1 deactivated").arg(it.key()));
        }
    }
    m_packet.insert(QStringLiteral("contexts"), contexts);
    emit packetChanged();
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

void ModemController::setBusy(const QString &action, bool busy)
{
    const bool changed = busy ? !m_busy.contains(action) : m_busy.contains(action);
    if (busy) m_busy.insert(action);
    else m_busy.remove(action);
    if (changed) emit busyActionsChanged();
}

void ModemController::runAction(const QString &name, const QStringList &commands, const QStringList &refreshAreas,
                                int timeoutMs, bool sensitive)
{
    if (!guardWrite(name)) return;
    setBusy(name, true);
    auto index = std::make_shared<int>(0);
    auto step = std::make_shared<std::function<void()>>();
    *step = [this, name, commands, refreshAreas, timeoutMs, sensitive, index, step]() {
        if (*index >= commands.size()) {
            setBusy(name, false);
            emit actionFinished(name, true, QString());
            for (const QString &a : refreshAreas) refresh(a);
            *step = nullptr; // break the self-reference
            return;
        }
        AtRequest req;
        req.command = commands.at(*index);
        req.priority = AtRequest::Action;
        req.timeoutMs = timeoutMs;
        req.tag = QStringLiteral("action:") + name;
        req.sensitive = sensitive;
        req.callback = [this, name, refreshAreas, index, step](const AtResult &r) {
            if (!r.ok()) {
                setBusy(name, false);
                emit actionFinished(name, false, failureText(r));
                logEvent(QStringLiteral("action"), tr("%1 failed: %2").arg(name, failureText(r)));
                for (const QString &a : refreshAreas) refresh(a);
                *step = nullptr;
                return;
            }
            ++*index;
            (*step)();
        };
        m_engine->send(std::move(req));
    };
    (*step)();
}

void ModemController::setFunctionality(int cfun)
{
    if (cfun != 0 && cfun != 1 && cfun != 4) return;
    runAction(QStringLiteral("cfun"), { QStringLiteral("AT+CFUN=%1").arg(cfun) }, { QStringLiteral("config"), QStringLiteral("network") }, 30000);
}

void ModemController::rebootModule()
{
    runAction(QStringLiteral("reboot"), { QStringLiteral("AT+CFUN=1,1") }, {}, 15000);
}

void ModemController::setBands(const QString &gwMask, const QString &lteMask)
{
    if (!matches(gwMask, "^0x[0-9a-fA-F]{1,8}$") || !matches(lteMask, "^0x[0-9a-fA-F]{1,16}$")) {
        emit actionFinished(QStringLiteral("bands"), false, tr("Invalid band mask"));
        return;
    }
    if (m_bandSnapshot.isEmpty()) {
        const QVariantMap band = m_radioConfig.value(QStringLiteral("band")).toMap();
        if (!band.isEmpty()) m_bandSnapshot = band;
    }
    runAction(QStringLiteral("bands"), { QStringLiteral("AT+QCFG=\"band\",%1,%2,0,1").arg(gwMask, lteMask) },
              { QStringLiteral("config"), QStringLiteral("radio"), QStringLiteral("network") }, 20000);
}

void ModemController::setLteBands(const QVariantList &bands)
{
    QList<int> list;
    for (const QVariant &b : bands) list << b.toInt();
    if (list.isEmpty()) {
        emit actionFinished(QStringLiteral("bands"), false, tr("Select at least one LTE band"));
        return;
    }
    const QVariantMap band = m_radioConfig.value(QStringLiteral("band")).toMap();
    const QString gw = band.value(QStringLiteral("gwMask"), QStringLiteral("0x0")).toString();
    setBands(gw, QStringLiteral("0x%1").arg(T::lteMaskFromBands(list), 0, 16));
}

void ModemController::revertBands()
{
    if (m_bandSnapshot.isEmpty()) return;
    const QVariantMap snap = m_bandSnapshot;
    m_bandSnapshot.clear();
    setBands(snap.value(QStringLiteral("gwMask")).toString(), snap.value(QStringLiteral("lteMask")).toString());
}

void ModemController::setScanMode(int mode)
{
    if (mode < 0 || mode > 3) return;
    runAction(QStringLiteral("nwscanmode"), { QStringLiteral("AT+QCFG=\"nwscanmode\",%1,1").arg(mode) },
              { QStringLiteral("config"), QStringLiteral("network") });
}

void ModemController::setScanSequence(const QString &sequence)
{
    if (!matches(sequence, "^(0[1-5]){1,5}$")) {
        emit actionFinished(QStringLiteral("nwscanseq"), false, tr("Scan sequence must be pairs like 0403010205"));
        return;
    }
    runAction(QStringLiteral("nwscanseq"), { QStringLiteral("AT+QCFG=\"nwscanseq\",%1,1").arg(sequence) }, { QStringLiteral("config") });
}

void ModemController::setRoamService(int mode)
{
    if (mode != 1 && mode != 2 && mode != 255) return;
    runAction(QStringLiteral("roamservice"), { QStringLiteral("AT+QCFG=\"roamservice\",%1,1").arg(mode) },
              { QStringLiteral("config"), QStringLiteral("network") });
}

void ModemController::setServiceDomain(int mode)
{
    if (mode < 0 || mode > 2) return;
    runAction(QStringLiteral("servicedomain"), { QStringLiteral("AT+QCFG=\"servicedomain\",%1,1").arg(mode) },
              { QStringLiteral("config"), QStringLiteral("network") });
}

void ModemController::lockCell(int earfcn, int pci)
{
    if (earfcn < 0 || earfcn > 70000 || pci < 0 || pci > 503) return;
    runAction(QStringLiteral("celllock"), { QStringLiteral("AT+QNWLOCK=\"common/4g\",1,%1,%2").arg(earfcn).arg(pci) },
              { QStringLiteral("config"), QStringLiteral("radio"), QStringLiteral("network") }, 20000);
}

void ModemController::clearCellLock()
{
    runAction(QStringLiteral("celllock"), { QStringLiteral("AT+QNWLOCK=\"common/4g\",0") },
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
    if (cid < 1 || cid > 16 || !types.contains(type) || !matches(apn, "^[A-Za-z0-9._-]{0,62}$")) {
        emit actionFinished(QStringLiteral("context"), false, tr("Invalid context parameters"));
        return;
    }
    runAction(QStringLiteral("context"), { QStringLiteral("AT+CGDCONT=%1,\"%2\",\"%3\"").arg(cid).arg(type, apn) },
              { QStringLiteral("packet") });
}

void ModemController::resetCounters()
{
    runAction(QStringLiteral("counters"), { QStringLiteral("AT+QGDCNT=0") }, { QStringLiteral("packet") });
}

void ModemController::ping(const QString &host, int count)
{
    if (!ready() || !matches(host, "^[A-Za-z0-9._:-]{1,253}$")) return;
    count = qBound(1, count, 10);
    setBusy(QStringLiteral("ping"), true);
    AtRequest req;
    req.command = QStringLiteral("AT+QPING=1,\"%1\",4,%2").arg(host).arg(count);
    req.priority = AtRequest::Action;
    req.timeoutMs = count * 5000 + 15000;
    req.tag = QStringLiteral("action:ping");
    req.urcPrefix = QStringLiteral("+QPING");
    req.urcDone = &P::qpingComplete;
    req.callback = [this, host](const AtResult &r) {
        setBusy(QStringLiteral("ping"), false);
        QVariantMap m = P::qping(r.urcLines);
        m.insert(QStringLiteral("host"), host);
        m.insert(QStringLiteral("ok"), r.ok());
        m.insert(QStringLiteral("time"), QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")));
        if (!r.ok()) m.insert(QStringLiteral("error"), failureText(r));
        m_diagnostics.insert(QStringLiteral("ping"), m);
        emit diagnosticsChanged();
        emit actionFinished(QStringLiteral("ping"), r.ok(), r.ok() ? QString() : failureText(r));
    };
    m_engine->send(std::move(req));
}

void ModemController::dnsLookup(const QString &host)
{
    if (!ready() || !matches(host, "^[A-Za-z0-9._-]{1,253}$")) return;
    setBusy(QStringLiteral("dns"), true);
    AtRequest req;
    req.command = QStringLiteral("AT+QIDNSGIP=1,\"%1\"").arg(host);
    req.priority = AtRequest::Action;
    req.timeoutMs = 70000;
    req.tag = QStringLiteral("action:dns");
    req.urcPrefix = QStringLiteral("+QIURC");
    req.urcDone = &P::dnsgipComplete;
    req.callback = [this, host](const AtResult &r) {
        setBusy(QStringLiteral("dns"), false);
        QVariantMap m = P::dnsgip(r.urcLines);
        m.insert(QStringLiteral("host"), host);
        m.insert(QStringLiteral("ok"), r.ok() && m.value(QStringLiteral("error")).toInt() == 0);
        m.insert(QStringLiteral("time"), QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")));
        if (!r.ok()) m.insert(QStringLiteral("errorText"), failureText(r));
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
    if (!guardWrite(QStringLiteral("ntp")) || !matches(server, "^[A-Za-z0-9._-]{1,253}$")) return;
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
    if (!guardWrite(QStringLiteral("gnss"))) return;
    setBusy(QStringLiteral("gnss"), true);
    const QString cmd = enabled ? QStringLiteral("AT+QGPS=1") : QStringLiteral("AT+QGPSEND");
    m_engine->send(cmd, AtRequest::Action, [this, enabled](const AtResult &r) {
        setBusy(QStringLiteral("gnss"), false);
        // 504: already running, 505: not running — both mean "already there".
        const bool ok = r.ok() || (r.status == AtResult::Status::CmeError && (r.errorCode == 504 || r.errorCode == 505));
        if (ok && enabled && r.ok()) emit gnssEngineStarted();
        emit actionFinished(QStringLiteral("gnss"), ok, ok ? QString() : failureText(r));
        refresh(QStringLiteral("gnss"));
    }, 10000, QStringLiteral("action:gnss"));
}

void ModemController::setGnssConfig(const QString &key, const QString &value)
{
    if (!matches(key, "^[a-z]{3,20}$") || !matches(value, "^[A-Za-z0-9\",]{1,40}$")) {
        emit actionFinished(QStringLiteral("gnsscfg"), false, tr("Invalid GNSS setting"));
        return;
    }
    runAction(QStringLiteral("gnsscfg"), { QStringLiteral("AT+QGPSCFG=\"%1\",%2").arg(key, value) }, { QStringLiteral("gnss") });
}

void ModemController::gnssColdStart()
{
    if (!guardWrite(QStringLiteral("coldstart"))) return;
    setBusy(QStringLiteral("coldstart"), true);
    m_engine->send(QStringLiteral("AT+QGPSEND"), AtRequest::Action, [this](const AtResult &) {
        m_engine->send(QStringLiteral("AT+QGPSDEL=0"), AtRequest::Action, [this](const AtResult &del) {
            m_engine->send(QStringLiteral("AT+QGPS=1"), AtRequest::Action, [this, del](const AtResult &on) {
                setBusy(QStringLiteral("coldstart"), false);
                const bool ok = on.ok();
                if (ok) {
                    emit gnssEngineStarted();
                    logEvent(QStringLiteral("gnss"), del.ok() ? tr("GNSS cold start") : tr("GNSS restart (assistance data kept)"));
                }
                emit actionFinished(QStringLiteral("coldstart"), ok, ok ? QString() : failureText(on));
                refresh(QStringLiteral("gnss"));
            }, 10000, QStringLiteral("action:coldstart"));
        }, 10000, QStringLiteral("action:coldstart"));
    }, 10000, QStringLiteral("action:coldstart"));
}

void ModemController::setUrcPort(const QString &port)
{
    static const QStringList ports = { QStringLiteral("usbat"), QStringLiteral("usbmodem"), QStringLiteral("uart1") };
    if (!ports.contains(port)) return;
    runAction(QStringLiteral("urcport"), { QStringLiteral("AT+QURCCFG=\"urcport\",\"%1\"").arg(port) }, { QStringLiteral("config") });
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
        else req.urcDone = [](const QStringList &l) { return !l.isEmpty(); };
    }
    return m_engine->send(std::move(req));
}

// ---------------------------------------------------------------- eUICC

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
        const int ch = cmd.mid(8).trimmed().toInt();
        if (m_openChannels.remove(ch)) changed = true;
    }
    if (changed) {
        persistChannels();
        emit uiccChanged();
    }
}

void ModemController::persistChannels()
{
    QFile f(channelsFile());
    if (m_openChannels.isEmpty()) {
        f.remove();
        return;
    }
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return;
    QStringList ids;
    for (int c : std::as_const(m_openChannels)) ids << QString::number(c);
    f.write(ids.join(u' ').toLatin1());
}

void ModemController::sweepStaleChannels()
{
    QFile f(channelsFile());
    if (!f.open(QIODevice::ReadOnly)) return;
    const QStringList ids = QString::fromLatin1(f.readAll()).split(u' ', Qt::SkipEmptyParts);
    f.close();
    f.remove();
    for (const QString &id : ids) {
        bool ok = false;
        const int ch = id.toInt(&ok);
        if (!ok || ch <= 0 || ch > 19) continue;
        m_engine->send(QStringLiteral("AT+CCHC=%1").arg(ch), AtRequest::Action, nullptr, 3000, QStringLiteral("init:sweep"));
        logEvent(QStringLiteral("sim"), tr("Closed logical channel %1 left open by a previous session").arg(ch));
    }
}

void ModemController::euiccTransmit(int channel, const QString &apdu, QByteArray accumulated,
                                    std::function<void(bool, const QByteArray &, quint16)> done, int depth)
{
    if (depth > 40) {
        done(false, accumulated, 0);
        return;
    }
    const QString cmd = QStringLiteral("AT+CGLA=%1,%2,\"%3\"").arg(channel).arg(apdu.size()).arg(apdu);
    m_engine->send(cmd, AtRequest::Action, [this, channel, accumulated, done, depth](const AtResult &r) {
        if (!r.ok()) {
            done(false, accumulated, 0);
            return;
        }
        const QStringList f = AtParse::firstFields(r.lines, QStringLiteral("+CGLA"));
        const Euicc::ApduResponse resp = Euicc::splitResponse(f.value(1));
        if (!resp.valid) {
            done(false, accumulated, 0);
            return;
        }
        const QByteArray data = accumulated + resp.data;
        const quint8 sw1 = resp.sw >> 8;
        if (sw1 == 0x61 || sw1 == 0x6C) {
            euiccTransmit(channel, Euicc::getResponseApdu(resp.sw & 0xff), data, done, depth + 1);
            return;
        }
        done(resp.sw == 0x9000 || sw1 == 0x91, data, resp.sw);
    }, 10000, QStringLiteral("action:euicc"));
}

void ModemController::readEuicc()
{
    if (!ready() || m_busy.contains(QStringLiteral("euicc"))) return;
    setBusy(QStringLiteral("euicc"), true);
    m_uicc.insert(QStringLiteral("error"), QString());
    emit uiccChanged();

    m_engine->send(QStringLiteral("AT+CCHO=\"%1\"").arg(QLatin1String(Euicc::IsdrAid)), AtRequest::Action,
                   [this](const AtResult &r) {
        if (!r.ok()) {
            m_uicc.insert(QStringLiteral("euicc"), false);
            finishEuicc(0, r.status == AtResult::Status::CmeError || r.status == AtResult::Status::Error
                               ? tr("No eUICC: the ISD-R applet is not present (%1)").arg(failureText(r))
                               : failureText(r));
            return;
        }
        bool found = false;
        QString v = AtParse::firstFields(r.lines, QStringLiteral("+CCHO"), &found).value(0);
        if (!found) v = P::firstPlainLine(r.lines);
        const int ch = v.toInt();
        if (ch <= 0) {
            finishEuicc(0, tr("Unexpected AT+CCHO answer"));
            return;
        }
        m_uicc.insert(QStringLiteral("euicc"), true);
        m_uicc.insert(QStringLiteral("channel"), ch);

        euiccTransmit(ch, Euicc::getEidApdu(), {}, [this, ch](bool ok, const QByteArray &data, quint16 sw) {
            if (ok) m_uicc.insert(QStringLiteral("eid"), Euicc::decodeEid(data));
            else m_uicc.insert(QStringLiteral("eidError"), ErrorCodes::statusWordText(sw));
            emit uiccChanged();
            euiccTransmit(ch, Euicc::profilesInfoApdu(), {}, [this, ch](bool ok, const QByteArray &data, quint16 sw) {
                if (ok) {
                    QString err;
                    m_uicc.insert(QStringLiteral("profiles"), Euicc::decodeProfiles(data, &err));
                    m_uicc.insert(QStringLiteral("profilesError"), err);
                } else {
                    m_uicc.insert(QStringLiteral("profilesError"), ErrorCodes::statusWordText(sw));
                }
                emit uiccChanged();
                euiccTransmit(ch, Euicc::euiccInfo2Apdu(), {}, [this, ch](bool ok, const QByteArray &data, quint16) {
                    if (ok) m_uicc.insert(QStringLiteral("info2"), Euicc::decodeEuiccInfo2(data));
                    finishEuicc(ch, QString());
                });
            });
        });
    }, 8000, QStringLiteral("action:euicc"));
}

void ModemController::finishEuicc(int channel, const QString &error)
{
    auto finish = [this, error] {
        setBusy(QStringLiteral("euicc"), false);
        m_uicc.insert(QStringLiteral("error"), error);
        m_uicc.insert(QStringLiteral("readAt"), QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")));
        emit uiccChanged();
        emit actionFinished(QStringLiteral("euicc"), error.isEmpty(), error);
    };
    if (channel <= 0) {
        finish();
        return;
    }
    m_engine->send(QStringLiteral("AT+CCHC=%1").arg(channel), AtRequest::Action,
                   [finish](const AtResult &) { finish(); }, 5000, QStringLiteral("action:euicc"));
}

void ModemController::shutdown()
{
    stopPolling();
    m_discoveryTimer.stop();
    if (!m_engine->isOpen()) return;
    for (const char *g : { "fast", "medium", "slow", "identity", "sim", "config", "packet", "gnss" })
        m_engine->cancelTag(QStringLiteral("poll:") + QLatin1String(g));
    if (m_openChannels.isEmpty()) return;
    QEventLoop loop;
    auto remaining = std::make_shared<int>(int(m_openChannels.size()));
    const QList<int> channels = openChannels();
    for (int ch : channels) {
        m_engine->send(QStringLiteral("AT+CCHC=%1").arg(ch), AtRequest::Interactive, [&loop, remaining](const AtResult &) {
            if (--*remaining == 0) loop.quit();
        }, 1500, QStringLiteral("shutdown"));
    }
    QTimer::singleShot(2500, &loop, &QEventLoop::quit);
    loop.exec();
}
