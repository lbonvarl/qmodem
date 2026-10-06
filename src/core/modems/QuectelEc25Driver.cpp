#include "modems/QuectelEc25Driver.h"

#include <QRegularExpression>

#include "at/AtParse.h"
#include "ec25/Ec25Parsers.h"
#include "ec25/Ec25Tables.h"

namespace P = Ec25Parsers;
namespace T = Ec25Tables;

QList<DriverStep> QuectelEc25Driver::simSteps() const
{
    return {
        Common3gpp::cpin(),
        { QStringLiteral("AT+QPINC?"), [](const AtResult &r, ModemState &s) {
              if (!r.ok()) return;
              const QVariantMap m = P::qpinc(r.lines);
              for (auto it = m.cbegin(); it != m.cend(); ++it) s.sim.insert(it.key(), it.value());
          } },
        Common3gpp::clck(),
        Common3gpp::cimi(),
        { QStringLiteral("AT+QCCID"), [](const AtResult &r, ModemState &s) {
              if (r.ok()) s.sim.insert(QStringLiteral("iccid"), P::qccid(r.lines));
          } },
        Common3gpp::cnum(),
        Common3gpp::csca(),
        { QStringLiteral("AT+QINISTAT"), [](const AtResult &r, ModemState &s) {
              if (r.ok()) s.sim.insert(QStringLiteral("init"), P::qinistat(r.lines));
          } },
        { QStringLiteral("AT+QSIMDET?"), [](const AtResult &r, ModemState &s) {
              if (!r.ok()) return;
              const QStringList f = AtParse::firstFields(r.lines, QStringLiteral("+QSIMDET"));
              s.sim.insert(QStringLiteral("hotplug"), f.value(0) == QLatin1String("1"));
          } },
        { QStringLiteral("AT+QSIMSTAT?"), [](const AtResult &r, ModemState &s) {
              if (!r.ok()) return;
              const QStringList f = AtParse::firstFields(r.lines, QStringLiteral("+QSIMSTAT"));
              s.sim.insert(QStringLiteral("inserted"), f.value(1) == QLatin1String("1"));
              s.sim.insert(QStringLiteral("insertReport"), f.value(0) == QLatin1String("1"));
          } },
        { QStringLiteral("AT+CRSM=176,28486,0,0,17"), [](const AtResult &r, ModemState &s) {
              if (r.ok()) s.sim.insert(QStringLiteral("spn"), P::crsmSpn(r.lines));
          }, 5000 },
    };
}

QList<DriverStep> QuectelEc25Driver::configSteps() const
{
    auto qcfgInt = [](const QString &key, std::function<QString(int)> text) {
        return DriverStep{ QStringLiteral("AT+QCFG=\"%1\"").arg(key), [key, text](const AtResult &r, ModemState &s) {
                               if (!r.ok()) return;
                               const QStringList v = P::qcfg(r.lines, key);
                               if (v.isEmpty()) return;
                               bool ok = false;
                               const int n = v.value(0).toInt(&ok);
                               s.radioConfig.insert(key, ok ? QVariant(n) : QVariant(v.value(0)));
                               if (ok && text) s.radioConfig.insert(key + QStringLiteral("Text"), text(n));
                               if (key == QLatin1String("nwscanmode") && ok) {
                                   s.radioConfig.insert(QStringLiteral("ratMode"), QString::number(n));
                                   s.radioConfig.insert(QStringLiteral("ratModeText"), T::nwScanModeText(n));
                               }
                           } };
    };
    return {
        { QStringLiteral("AT+QCFG=\"band\""), [](const AtResult &r, ModemState &s) {
              if (r.ok()) s.radioConfig.insert(QStringLiteral("band"), P::qcfgBand(r.lines));
          } },
        qcfgInt(QStringLiteral("nwscanmode"), T::nwScanModeText),
        { QStringLiteral("AT+QCFG=\"nwscanseq\""), [](const AtResult &r, ModemState &s) {
              if (r.ok()) s.radioConfig.insert(QStringLiteral("nwscanseq"), P::qcfg(r.lines, QStringLiteral("nwscanseq")).value(0));
          } },
        qcfgInt(QStringLiteral("roamservice"), T::roamServiceText),
        qcfgInt(QStringLiteral("servicedomain"), T::serviceDomainText),
        qcfgInt(QStringLiteral("usbnet"), T::usbNetText),
        { QStringLiteral("AT+QURCCFG=\"urcport\""), [](const AtResult &r, ModemState &s) {
              if (r.ok()) s.radioConfig.insert(QStringLiteral("urcport"), P::qurccfg(r.lines).value(QStringLiteral("urcport")));
          } },
        { QStringLiteral("AT+QNWLOCK=\"common/4g\""), [](const AtResult &r, ModemState &s) {
              if (r.ok()) s.radioConfig.insert(QStringLiteral("lock"), P::qnwlock(r.lines));
          } },
        Common3gpp::cfun(),
    };
}

QList<DriverStep> QuectelEc25Driver::gnssSteps() const
{
    auto cfg = [](const QString &key) {
        return DriverStep{ QStringLiteral("AT+QGPSCFG=\"%1\"").arg(key), [key](const AtResult &r, ModemState &s) {
                               if (r.ok()) s.gnssEngine.insert(key, P::qgpscfg(r.lines, key).join(QStringLiteral(",")));
                           } };
    };
    return {
        { QStringLiteral("AT+QGPS?"), [](const AtResult &r, ModemState &s) {
              if (!r.ok()) return;
              const QVariant on = P::qgps(r.lines);
              if (!on.isValid()) return;
              s.gnssEngine.insert(QStringLiteral("on"), on.toBool());
              s.gnssEngine.insert(QStringLiteral("known"), true);
          } },
        cfg(QStringLiteral("outport")),
        cfg(QStringLiteral("nmeasrc")),
        cfg(QStringLiteral("gnssconfig")),
        cfg(QStringLiteral("autogps")),
        cfg(QStringLiteral("gpsnmeatype")),
    };
}

QList<DriverStep> QuectelEc25Driver::steps(const QString &group) const
{
    if (group == QLatin1String("identity")) {
        return {
            Common3gpp::ati(),
            { QStringLiteral("AT+QGMR"), [](const AtResult &r, ModemState &s) {
                  if (r.ok()) s.identity.insert(QStringLiteral("firmware"), P::qgmr(r.lines));
              } },
            { QStringLiteral("AT+CSUB"), [](const AtResult &r, ModemState &s) {
                  if (r.ok()) s.identity.insert(QStringLiteral("subEdition"), P::csub(r.lines));
              } },
            Common3gpp::cgsn(),
        };
    }
    if (group == QLatin1String("sim")) return simSteps();
    if (group == QLatin1String("config")) return configSteps();
    if (group == QLatin1String("gnss")) return gnssSteps();
    if (group == QLatin1String("fast")) {
        return {
            { QStringLiteral("AT+QCSQ"), [](const AtResult &r, ModemState &s) {
                  if (!r.ok()) return;
                  s.signal = P::qcsq(r.lines);
                  s.signalSampled = true;
              } },
            { QStringLiteral("AT+QENG=\"servingcell\""), [](const AtResult &r, ModemState &s) {
                  if (r.ok()) s.serving = P::qengServing(r.lines);
              } },
        };
    }
    if (group == QLatin1String("packet")) {
        QList<DriverStep> st = Common3gpp::packet();
        st << DriverStep{ QStringLiteral("AT+QICSGP=1"), [](const AtResult &r, ModemState &s) {
                              if (r.ok()) s.packet.insert(QStringLiteral("qicsgp"), P::qicsgp(r.lines));
                          } }
           << DriverStep{ QStringLiteral("AT+QGDCNT?"), [](const AtResult &r, ModemState &s) {
                              if (r.ok()) s.packet.insert(QStringLiteral("counters"), P::qgdcnt(r.lines));
                          } }
           << DriverStep{ QStringLiteral("AT$QCRMCALL?"), [](const AtResult &r, ModemState &s) {
                              if (r.ok()) s.packet.insert(QStringLiteral("rmnet"), P::qcrmcall(r.lines));
                          } };
        return st;
    }
    if (group == QLatin1String("medium")) {
        QList<DriverStep> st = Common3gpp::registration();
        st << Common3gpp::cops()
           << DriverStep{ QStringLiteral("AT+QNWINFO"), [](const AtResult &r, ModemState &s) {
                              if (r.ok()) s.network.insert(QStringLiteral("nwinfo"), P::qnwinfo(r.lines));
                          } }
           << DriverStep{ QStringLiteral("AT+QSPN"), [](const AtResult &r, ModemState &s) {
                              if (r.ok()) s.network.insert(QStringLiteral("spn"), P::qspn(r.lines));
                          } }
           << DriverStep{ QStringLiteral("AT+QENG=\"neighbourcell\""), [](const AtResult &r, ModemState &s) {
                              if (r.ok()) s.neighbours = P::qengNeighbours(r.lines);
                          }, 5000 };
        st += steps(QStringLiteral("packet"));
        return st;
    }
    if (group == QLatin1String("slow")) {
        QList<DriverStep> st = {
            { QStringLiteral("AT+QTEMP"), [](const AtResult &r, ModemState &s) {
                  if (!r.ok()) return;
                  s.health.insert(QStringLiteral("temps"), P::qtemp(r.lines));
                  s.tempSampled = true;
              } },
            { QStringLiteral("AT+CBC"), [](const AtResult &r, ModemState &s) {
                  if (r.ok()) s.health.insert(QStringLiteral("millivolts"), P::cbc(r.lines).value(QStringLiteral("millivolts")));
              } },
            Common3gpp::cclk(),
            { QStringLiteral("AT+QLTS=1"), [](const AtResult &r, ModemState &s) {
                  if (r.ok()) s.health.insert(QStringLiteral("networkTime"), P::qlts(r.lines));
              } },
        };
        const QList<DriverStep> sim = simSteps();
        st << sim.value(0) << sim.value(1); // CPIN?, QPINC?
        st << Common3gpp::cfun();
        st << gnssSteps().first();          // QGPS?
        return st;
    }
    return {};
}

QVariantMap QuectelEc25Driver::capabilities(const ModemState &state) const
{
    QVariantList bands = profile().settings.value(QStringLiteral("lteBands")).toList();
    if (bands.isEmpty())
        for (int b : T::ec25eLteBands()) bands << b;
    QVariantMap caps = {
        { QStringLiteral("bandEditor"), QStringLiteral("mask") },
        { QStringLiteral("lteBands"), bands },
        { QStringLiteral("ratModes"), QVariantList{
              QVariantMap{ { QStringLiteral("value"), QStringLiteral("0") }, { QStringLiteral("label"), T::nwScanModeText(0) } },
              QVariantMap{ { QStringLiteral("value"), QStringLiteral("1") }, { QStringLiteral("label"), T::nwScanModeText(1) } },
              QVariantMap{ { QStringLiteral("value"), QStringLiteral("2") }, { QStringLiteral("label"), T::nwScanModeText(2) } },
              QVariantMap{ { QStringLiteral("value"), QStringLiteral("3") }, { QStringLiteral("label"), T::nwScanModeText(3) } } } },
        { QStringLiteral("scanSequence"), true },
        { QStringLiteral("roaming"), true },
        { QStringLiteral("serviceDomain"), true },
        { QStringLiteral("cellLock"), true },
        { QStringLiteral("operatorScan"), true },
        { QStringLiteral("modulePing"), true },
        { QStringLiteral("moduleDns"), true },
        { QStringLiteral("moduleNtp"), true },
        { QStringLiteral("counters"), true },
        { QStringLiteral("tcpipContext"), true },
        { QStringLiteral("urcPort"), true },
        { QStringLiteral("usbNet"), true },
        { QStringLiteral("simDetails"), true },
        { QStringLiteral("gnss"), QStringLiteral("quectel") },
        { QStringLiteral("euicc"), true },
        { QStringLiteral("rebootCommand"), QStringLiteral("AT+CFUN=1,1") },
    };
    // Some variants of a family share the firmware, so they answer AT+QGPS without
    // having a receiver (EG91-E: no GNSS in its datasheet). The profile names the
    // revisions without one.
    const QString noGnss = profile().settings.value(QStringLiteral("noGnssRevision")).toString();
    const QString revision = state.identity.value(QStringLiteral("revision")).toString();
    if (!noGnss.isEmpty() && !revision.isEmpty()
        && QRegularExpression(noGnss, QRegularExpression::CaseInsensitiveOption).match(revision).hasMatch()) {
        caps.insert(QStringLiteral("gnss"), false);
        caps.insert(QStringLiteral("noGnssReceiver"), true); // the app leaves the NMEA port closed
    }
    return caps;
}

QStringList QuectelEc25Driver::actionCommands(const QString &action, const QVariantMap &args, const ModemState &state) const
{
    auto arg = [&args](const char *k) { return args.value(QString::fromLatin1(k)); };
    if (action == QLatin1String("ratMode")) return { QStringLiteral("AT+QCFG=\"nwscanmode\",%1,1").arg(arg("value").toInt()) };
    if (action == QLatin1String("bandMasks"))
        return { QStringLiteral("AT+QCFG=\"band\",%1,%2,0,1").arg(arg("gwMask").toString(), arg("lteMask").toString()) };
    if (action == QLatin1String("scanSequence")) return { QStringLiteral("AT+QCFG=\"nwscanseq\",%1,1").arg(arg("value").toString()) };
    if (action == QLatin1String("roaming")) return { QStringLiteral("AT+QCFG=\"roamservice\",%1,1").arg(arg("value").toInt()) };
    if (action == QLatin1String("serviceDomain")) return { QStringLiteral("AT+QCFG=\"servicedomain\",%1,1").arg(arg("value").toInt()) };
    if (action == QLatin1String("cellLock"))
        return { QStringLiteral("AT+QNWLOCK=\"common/4g\",1,%1,%2").arg(arg("earfcn").toInt()).arg(arg("pci").toInt()) };
    if (action == QLatin1String("cellUnlock")) return { QStringLiteral("AT+QNWLOCK=\"common/4g\",0") };
    if (action == QLatin1String("resetCounters")) return { QStringLiteral("AT+QGDCNT=0") };
    // 504: already running, 505: not running — tolerated.
    if (action == QLatin1String("gnssOn")) return { QStringLiteral("?AT+QGPS=1") };
    if (action == QLatin1String("gnssOff")) return { QStringLiteral("?AT+QGPSEND") };
    if (action == QLatin1String("gnssColdStart"))
        return { QStringLiteral("?AT+QGPSEND"), QStringLiteral("?AT+QGPSDEL=0"), QStringLiteral("AT+QGPS=1") };
    if (action == QLatin1String("gnssConfig"))
        return { QStringLiteral("AT+QGPSCFG=\"%1\",%2").arg(arg("key").toString(), arg("value").toString()) };
    if (action == QLatin1String("urcPort")) return { QStringLiteral("AT+QURCCFG=\"urcport\",\"%1\"").arg(arg("value").toString()) };
    return ModemDriver::actionCommands(action, args, state);
}
