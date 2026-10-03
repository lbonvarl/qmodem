#include "modems/SierraWp76Driver.h"

#include "at/AtParse.h"
#include "sierra/SierraParsers.h"

#include <QRegularExpression>

namespace S = SierraParsers;

QString SierraWp76Driver::gpsTrackCommand()
{
    // Standalone, 255 s per fix, 50 m, continuous (1000), 1 s rate.
    return QStringLiteral("AT!GPSTRACK=1,255,50,1000,1");
}

QStringList SierraWp76Driver::initCommands() const
{
    return { QStringLiteral("AT!ENTERCND=\"%1\"").arg(setting(QStringLiteral("cndPassword"), QStringLiteral("A710"))) };
}

QList<DriverStep> SierraWp76Driver::steps(const QString &group) const
{
    const DriverStep cpinr{ QStringLiteral("AT+CPINR"), [](const AtResult &r, ModemState &s) {
                                if (!r.ok()) return;
                                const QVariantMap m = S::cpinr(r.lines);
                                for (auto it = m.cbegin(); it != m.cend(); ++it) s.sim.insert(it.key(), it.value());
                            } };
    const DriverStep gpsStatus{ QStringLiteral("AT!GPSSTATUS?"), [](const AtResult &r, ModemState &s) {
                                    if (!r.ok()) return;
                                    const QVariantMap m = S::gpsstatus(r.lines);
                                    s.gnssEngine.insert(QStringLiteral("on"), m.value(QStringLiteral("sessionActive")).toBool());
                                    s.gnssEngine.insert(QStringLiteral("known"), true);
                                    s.gnssEngine.insert(QStringLiteral("sessionStatus"), m.value(QStringLiteral("sessionStatus")));
                                    s.gnssEngine.insert(QStringLiteral("lastFix"), m.value(QStringLiteral("lastFix")));
                                    if (m.contains(QStringLiteral("ttff"))) s.gnssEngine.insert(QStringLiteral("moduleTtff"), m.value(QStringLiteral("ttff")));
                                } };
    const DriverStep temp{ QStringLiteral("AT!PCTEMP?"), [](const AtResult &r, ModemState &s) {
                               if (!r.ok()) return;
                               const QVariantMap m = S::pctemp(r.lines);
                               if (!m.contains(QStringLiteral("celsius"))) return;
                               s.health.insert(QStringLiteral("temps"),
                                               QVariantList{ QVariantMap{ { QStringLiteral("name"), QStringLiteral("Module") },
                                                                          { QStringLiteral("celsius"), qRound(m.value(QStringLiteral("celsius")).toDouble()) } } });
                               s.health.insert(QStringLiteral("tempState"), m.value(QStringLiteral("state")));
                               s.tempSampled = true;
                           } };

    if (group == QLatin1String("identity")) {
        return {
            Common3gpp::ati(),
            { QStringLiteral("AT+CGMR"), [](const AtResult &r, ModemState &s) {
                  if (!r.ok() || r.lines.isEmpty()) return;
                  s.identity.insert(QStringLiteral("firmware"), r.lines.first().trimmed());
              } },
            { QStringLiteral("AT!PRIID?"), [](const AtResult &r, ModemState &s) {
                  if (!r.ok()) return;
                  const QVariantMap m = S::priid(r.lines);
                  s.identity.insert(QStringLiteral("carrierPri"), m.value(QStringLiteral("carrierPri")));
                  s.identity.insert(QStringLiteral("priPartNumber"), m.value(QStringLiteral("partNumber")));
              } },
            { QStringLiteral("AT!IMPREF?"), [](const AtResult &r, ModemState &s) {
                  if (!r.ok()) return;
                  const QVariantMap m = S::impref(r.lines);
                  s.identity.insert(QStringLiteral("carrier"), m.value(QStringLiteral("carrier")));
                  s.identity.insert(QStringLiteral("carrierConfig"), m.value(QStringLiteral("config")));
              } },
            { QStringLiteral("AT!SKU?"), [](const AtResult &r, ModemState &s) {
                  if (!r.ok()) return;
                  s.identity.insert(QStringLiteral("sku"), AtParse::firstFields(r.lines, QStringLiteral("!SKU")).value(0));
              } },
            { QStringLiteral("AT!HWID?"), [](const AtResult &r, ModemState &s) {
                  if (!r.ok()) return;
                  for (const QString &l : r.lines)
                      if (l.startsWith(QLatin1String("Revision:"))) s.identity.insert(QStringLiteral("hwRevision"), l.mid(9).trimmed());
              } },
        };
    }
    if (group == QLatin1String("sim")) {
        return {
            Common3gpp::cpin(),
            cpinr,
            Common3gpp::clck(),
            Common3gpp::cimi(),
            { QStringLiteral("AT+CCID"), [](const AtResult &r, ModemState &s) {
                  if (!r.ok()) return;
                  const QVariantMap m = S::ccid(r.lines);
                  if (m.contains(QStringLiteral("iccid"))) s.sim.insert(QStringLiteral("iccid"), m.value(QStringLiteral("iccid")));
                  if (m.contains(QStringLiteral("eid"))) {
                      s.sim.insert(QStringLiteral("eid"), m.value(QStringLiteral("eid")));
                      if (!s.uicc.contains(QStringLiteral("eid"))) s.uicc.insert(QStringLiteral("eid"), m.value(QStringLiteral("eid")));
                      s.uicc.insert(QStringLiteral("euicc"), true);
                  }
              } },
            Common3gpp::cnum(),
            Common3gpp::csca(),
        };
    }
    if (group == QLatin1String("config")) {
        return {
            { QStringLiteral("AT!SELRAT=?"), [](const AtResult &r, ModemState &s) {
                  if (r.ok()) s.radioConfig.insert(QStringLiteral("ratModes"), S::selratList(r.lines));
              } },
            { QStringLiteral("AT!SELRAT?"), [](const AtResult &r, ModemState &s) {
                  if (!r.ok()) return;
                  const QVariantMap m = S::selrat(r.lines);
                  s.radioConfig.insert(QStringLiteral("ratMode"), m.value(QStringLiteral("value")));
                  s.radioConfig.insert(QStringLiteral("ratModeText"), m.value(QStringLiteral("text")));
              } },
            { QStringLiteral("AT!BAND=?"), [](const AtResult &r, ModemState &s) {
                  if (!r.ok()) return;
                  const QVariantMap m = S::bandList(r.lines);
                  s.radioConfig.insert(QStringLiteral("bandPresets"), m.value(QStringLiteral("presets")));
                  s.radioConfig.insert(QStringLiteral("supportedLteBands"), m.value(QStringLiteral("lteBands")));
                  s.radioConfig.insert(QStringLiteral("supportedGwBands"), m.value(QStringLiteral("gwBands")));
              }, 5000 },
            { QStringLiteral("AT!BAND?"), [](const AtResult &r, ModemState &s) {
                  if (r.ok()) s.radioConfig.insert(QStringLiteral("band"), S::bandCurrent(r.lines));
              } },
            { QStringLiteral("AT!USBCOMP?"), [](const AtResult &r, ModemState &s) {
                  if (r.ok()) s.radioConfig.insert(QStringLiteral("usbComposition"), S::usbcomp(r.lines).value(QStringLiteral("interfaces")));
              } },
            Common3gpp::cfun(),
        };
    }
    if (group == QLatin1String("gnss")) {
        return {
            gpsStatus,
            { QStringLiteral("AT!GPSAUTOSTART?"), [](const AtResult &r, ModemState &s) {
                  if (!r.ok()) return;
                  const QVariantMap m = S::gpsautostart(r.lines);
                  s.gnssEngine.insert(QStringLiteral("autostart"), m.value(QStringLiteral("function")));
                  s.gnssEngine.insert(QStringLiteral("autostartText"), m.value(QStringLiteral("functionText")));
              } },
            { QStringLiteral("AT!GPSNMEACONFIG?"), [](const AtResult &r, ModemState &s) {
                  if (!r.ok()) return;
                  const QVariantMap m = S::gpsnmeaconfig(r.lines);
                  s.gnssEngine.insert(QStringLiteral("nmeaEnabled"), m.value(QStringLiteral("enabled")));
                  s.gnssEngine.insert(QStringLiteral("nmeaRate"), m.value(QStringLiteral("rate")));
              } },
            { QStringLiteral("AT!GPSXTRADATAENABLE?"), [](const AtResult &r, ModemState &s) {
                  if (!r.ok()) return;
                  const QVariantMap m = S::gpsxtra(r.lines);
                  s.gnssEngine.insert(QStringLiteral("xtraEnabled"), m.value(QStringLiteral("enabled")));
                  s.gnssEngine.insert(QStringLiteral("xtraValidityHours"), m.value(QStringLiteral("validityHours")));
              } },
        };
    }
    if (group == QLatin1String("fast")) {
        return {
            { QStringLiteral("AT!GSTATUS?"), [](const AtResult &r, ModemState &s) {
                  if (!r.ok()) return;
                  const QVariantMap m = S::gstatus(r.lines);
                  s.signal = m.value(QStringLiteral("signal")).toMap();
                  s.signalSampled = true;
                  const QVariantMap sv = m.value(QStringLiteral("serving")).toMap();
                  for (auto it = sv.cbegin(); it != sv.cend(); ++it) s.serving.insert(it.key(), it.value());
                  for (const char *k : { "emmState", "rrcState", "psState", "caState", "mode" })
                      if (m.contains(QString::fromLatin1(k))) s.serving.insert(QString::fromLatin1(k), m.value(QString::fromLatin1(k)));
              } },
        };
    }
    if (group == QLatin1String("packet")) return Common3gpp::packet();
    if (group == QLatin1String("medium")) {
        QList<DriverStep> st = Common3gpp::registration();
        st << Common3gpp::cops()
           << DriverStep{ QStringLiteral("AT!LTEINFO?"), [](const AtResult &r, ModemState &s) {
                              if (!r.ok()) return;
                              const QVariantMap m = S::lteinfo(r.lines);
                              const QVariantMap sv = m.value(QStringLiteral("serving")).toMap();
                              // Cell identity from LTEINFO; live levels stay from GSTATUS.
                              for (auto it = sv.cbegin(); it != sv.cend(); ++it)
                                  if (!s.serving.contains(it.key()) || !QStringList{ "rsrp", "rsrq", "rssi", "sinr" }.contains(it.key()))
                                      s.serving.insert(it.key(), it.value());
                              s.neighbours = m.value(QStringLiteral("neighbours")).toList();
                          }, 5000 };
        st += Common3gpp::packet();
        return st;
    }
    if (group == QLatin1String("slow")) {
        return {
            temp,
            { QStringLiteral("AT!PCVOLT?"), [](const AtResult &r, ModemState &s) {
                  if (!r.ok()) return;
                  const QVariantMap m = S::pcvolt(r.lines);
                  if (m.contains(QStringLiteral("millivolts"))) s.health.insert(QStringLiteral("millivolts"), m.value(QStringLiteral("millivolts")));
                  s.health.insert(QStringLiteral("voltState"), m.value(QStringLiteral("state")));
              } },
            Common3gpp::cclk(),
            Common3gpp::cpin(),
            cpinr,
            Common3gpp::cfun(),
            gpsStatus,
        };
    }
    return {};
}

QVariantMap SierraWp76Driver::capabilities(const ModemState &state) const
{
    QVariantList ratModes = state.radioConfig.value(QStringLiteral("ratModes")).toList();
    if (ratModes.isEmpty()) {
        // Fallback when AT!SELRAT=? has not been read yet (WP7607 list).
        const QList<QPair<const char *, const char *>> modes = {
            { "00", "Automatic" }, { "01", "UMTS 3G Only" }, { "02", "GSM 2G Only" }, { "05", "GSM and UMTS Only" },
            { "06", "LTE Only" }, { "07", "GSM, UMTS, LTE" }, { "11", "UMTS and LTE Only" }, { "12", "GSM and LTE Only" } };
        for (const auto &m : modes)
            ratModes << QVariantMap{ { QStringLiteral("value"), QString::fromLatin1(m.first) }, { QStringLiteral("label"), QString::fromLatin1(m.second) } };
    }
    return {
        { QStringLiteral("bandEditor"), QStringLiteral("presets") },
        { QStringLiteral("lteBands"), state.radioConfig.value(QStringLiteral("supportedLteBands")) },
        { QStringLiteral("ratModes"), ratModes },
        { QStringLiteral("scanSequence"), false },
        { QStringLiteral("roaming"), false },
        { QStringLiteral("serviceDomain"), false },
        { QStringLiteral("cellLock"), false },
        { QStringLiteral("operatorScan"), true },
        { QStringLiteral("modulePing"), false },
        { QStringLiteral("moduleDns"), false },
        { QStringLiteral("moduleNtp"), false },
        { QStringLiteral("counters"), false },
        { QStringLiteral("tcpipContext"), false },
        { QStringLiteral("urcPort"), false },
        { QStringLiteral("usbNet"), false },
        { QStringLiteral("simDetails"), false },
        { QStringLiteral("gnss"), QStringLiteral("sierra") },
        { QStringLiteral("euicc"), true },
        { QStringLiteral("rebootCommand"), QStringLiteral("AT!RESET") },
        { QStringLiteral("legatoHost"), setting(QStringLiteral("legatoHost")) },
    };
}

QStringList SierraWp76Driver::actionCommands(const QString &action, const QVariantMap &args, const ModemState &state) const
{
    static const QRegularExpression twoDigits(QStringLiteral("^[0-9A-Fa-f]{2}$"));
    const QString value = args.value(QStringLiteral("value")).toString();
    if (action == QLatin1String("ratMode")) {
        if (!twoDigits.match(value).hasMatch()) return {};
        return { QStringLiteral("AT!SELRAT=%1").arg(value) };
    }
    if (action == QLatin1String("bandPreset")) {
        if (!twoDigits.match(value).hasMatch()) return {};
        return { QStringLiteral("AT!BAND=%1").arg(value) };
    }
    if (action == QLatin1String("reboot")) return { QStringLiteral("AT!RESET") };
    // !GPSTRACK answers ERROR while a session already runs: tolerated.
    if (action == QLatin1String("gnssOn")) return { u'?' + gpsTrackCommand() };
    if (action == QLatin1String("gnssOff")) return { QStringLiteral("?AT!GPSEND=0") };
    if (action == QLatin1String("gnssColdStart"))
        return { QStringLiteral("?AT!GPSEND=0"), QStringLiteral("AT!GPSCLRASSIST=1,1,1,1,1"), gpsTrackCommand() };
    if (action == QLatin1String("gnssConfig") && args.value(QStringLiteral("key")).toString() == QLatin1String("autostart")) {
        const int f = value.toInt();
        if (f < 0 || f > 2) return {};
        return { QStringLiteral("AT!GPSAUTOSTART=%1").arg(f) };
    }
    return ModemDriver::actionCommands(action, args, state);
}
