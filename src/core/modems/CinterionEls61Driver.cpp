#include "modems/CinterionEls61Driver.h"

#include "at/AtParse.h"
#include "cinterion/CinterionParsers.h"
#include "ec25/Ec25Parsers.h"
#include "sierra/SierraParsers.h"

#include <QHash>
#include <QRegularExpression>

namespace C = CinterionParsers;

namespace {

QString ratModeText(const QString &value)
{
    static const QHash<QString, QString> labels = {
        { QStringLiteral("0"), QStringLiteral("GSM only") },
        { QStringLiteral("1"), QStringLiteral("GSM / UMTS") },
        { QStringLiteral("2"), QStringLiteral("UMTS only") },
        { QStringLiteral("3"), QStringLiteral("LTE only") },
        { QStringLiteral("4"), QStringLiteral("UMTS / LTE") },
        { QStringLiteral("5"), QStringLiteral("GSM / LTE") },
        { QStringLiteral("6"), QStringLiteral("Automatic (GSM / UMTS / LTE)") },
    };
    return labels.value(value);
}

DriverStep bandStep(const QString &rat)
{
    return { QStringLiteral("AT^SCFG=\"Radio/Band/%1\"").arg(rat), [rat](const AtResult &r, ModemState &s) {
        if (!r.ok()) return;
        const QVariantMap value = C::radioBand(r.lines, rat);
        if (value.isEmpty()) return;
        QVariantMap band = s.radioConfig.value(QStringLiteral("band")).toMap();
        for (auto it = value.cbegin(); it != value.cend(); ++it) band.insert(it.key(), it.value());
        if (rat == QLatin1String("2G")) {
            QStringList gw = band.value(QStringLiteral("gwBands")).toStringList();
            gw.removeIf([](const QString &v) { return v.startsWith(QLatin1String("GSM ")); });
            gw.append(value.value(QStringLiteral("gsmBands")).toStringList());
            band.insert(QStringLiteral("gwBands"), gw);
        } else if (rat == QLatin1String("3G")) {
            QStringList gw = band.value(QStringLiteral("gwBands")).toStringList();
            gw.removeIf([](const QString &v) { return v.startsWith(QLatin1String("WCDMA ")); });
            gw.append(value.value(QStringLiteral("umtsBands")).toStringList());
            band.insert(QStringLiteral("gwBands"), gw);
        }
        s.radioConfig.insert(QStringLiteral("band"), band);
    } };
}

QList<DriverStep> packetSteps()
{
    QList<DriverStep> st = Common3gpp::packet();
    // The module-side internet service (ping, DNS) runs on a configured profile.
    st << DriverStep{ QStringLiteral("AT^SICS?"), [](const AtResult &r, ModemState &s) {
        if (r.ok()) s.packet.insert(QStringLiteral("moduleProfiles"), C::internetProfiles(r.lines));
    }, 5000 };
    st << DriverStep{ QStringLiteral("AT^SICI?"), [](const AtResult &r, ModemState &s) {
        if (r.ok()) s.packet.insert(QStringLiteral("nativeConnections"), C::internetConnections(r.lines));
    }, 5000 };
    return st;
}

} // namespace

QStringList CinterionEls61Driver::initCommands() const
{
    // AT^SCTM? reports the temperature only with <tempCtrl>=1. URC presentation
    // (first parameter) stays off; the setting is not stored across restarts.
    return { QStringLiteral("AT^SCTM=0,1") };
}

QList<DriverStep> CinterionEls61Driver::steps(const QString &group) const
{
    if (group == QLatin1String("identity")) {
        DriverStep ati = Common3gpp::ati();
        ati.apply = [apply = ati.apply](const AtResult &r, ModemState &s) {
            apply(r, s);
            if (!r.ok()) return;
            for (const QString &line : r.lines) {
                const auto match = QRegularExpression(QStringLiteral("^\\s*REVISION\\s*:?\\s*(.+)$"), QRegularExpression::CaseInsensitiveOption).match(line);
                if (match.hasMatch()) {
                    s.identity.insert(QStringLiteral("revision"), match.captured(1).trimmed());
                    break;
                }
            }
        };
        return {
            ati,
            { QStringLiteral("AT+CGMR"), [](const AtResult &r, ModemState &s) {
                  if (!r.ok()) return;
                  const QString revision = Ec25Parsers::firstPlainLine(r.lines);
                  if (!revision.isEmpty()) {
                      s.identity.insert(QStringLiteral("firmware"), revision);
                      if (!s.identity.contains(QStringLiteral("revision"))) s.identity.insert(QStringLiteral("revision"), revision);
                  }
              } },
            Common3gpp::cgsn(),
        };
    }
    if (group == QLatin1String("sim")) {
        // AT+CPINR is not supported (+CME ERROR); AT^SPIC gives each counter.
        auto counter = [](const char *command, const char *key) {
            return DriverStep{ QString::fromLatin1(command), [key = QString::fromLatin1(key)](const AtResult &r, ModemState &s) {
                const QVariant n = r.ok() ? C::pinCounter(r.lines) : QVariant();
                if (n.isValid()) s.sim.insert(key, n);
            } };
        };
        return {
            Common3gpp::cpin(),
            counter("AT^SPIC=\"SC\"", "pin1"),
            counter("AT^SPIC=\"SC\",1", "puk1"),
            counter("AT^SPIC=\"P2\"", "pin2"),
            counter("AT^SPIC=\"P2\",1", "puk2"),
            Common3gpp::clck(),
            Common3gpp::cimi(),
            { QStringLiteral("AT+CCID"), [](const AtResult &r, ModemState &s) {
                  if (!r.ok()) return;
                  const QVariantMap m = SierraParsers::ccid(r.lines);
                  for (auto it = m.cbegin(); it != m.cend(); ++it) s.sim.insert(it.key(), it.value());
              } },
            Common3gpp::cnum(),
            Common3gpp::csca(),
        };
    }
    if (group == QLatin1String("config")) {
        return {
            Common3gpp::cfun(),
            { QStringLiteral("AT^SXRAT?"), [](const AtResult &r, ModemState &s) {
                  if (!r.ok()) return;
                  const QVariantMap m = C::ratMode(r.lines);
                  if (m.isEmpty()) return;
                  s.radioConfig.insert(m);
                  s.radioConfig.insert(QStringLiteral("ratModeText"), ratModeText(m.value(QStringLiteral("ratMode")).toString()));
              } },
            bandStep(QStringLiteral("2G")),
            bandStep(QStringLiteral("3G")),
            bandStep(QStringLiteral("4G")),
            { QStringLiteral("AT^SSRVSET=\"actSrvSet\""), [](const AtResult &r, ModemState &s) {
                  // Answers "^SSRVSET: 1" (some firmware echoes the parameter name first).
                  const QStringList f = AtParse::firstFields(r.lines, QStringLiteral("^SSRVSET"));
                  if (r.ok() && !f.isEmpty() && !f.last().isEmpty()) s.radioConfig.insert(QStringLiteral("usbServiceSet"), f.last());
              } },
        };
    }
    if (group == QLatin1String("fast")) {
        return {
            { QStringLiteral("AT^SMONI"), [](const AtResult &r, ModemState &s) {
                  if (!r.ok()) return;
                  const QVariantMap m = C::servingCell(r.lines);
                  if (m.isEmpty()) return;
                  s.serving = m.value(QStringLiteral("serving")).toMap();
                  s.signal = m.value(QStringLiteral("signal")).toMap();
                  if (!s.network.value(QStringLiteral("registered")).toBool()) s.neighbours.clear();
                  s.signalSampled = true;
              } },
            { QStringLiteral("AT+CSQ"), [](const AtResult &r, ModemState &s) {
                  if (!r.ok()) return;
                  const QVariantMap m = Ec25Parsers::csq(r.lines);
                  if (m.contains(QStringLiteral("rssiDbm"))) {
                      s.signal.insert(QStringLiteral("rssi"), m.value(QStringLiteral("rssiDbm")));
                      s.serving.insert(QStringLiteral("rssi"), m.value(QStringLiteral("rssiDbm")));
                  }
                  s.signalSampled = true;
              } },
        };
    }
    if (group == QLatin1String("packet")) return packetSteps();
    if (group == QLatin1String("medium")) {
        QList<DriverStep> st = Common3gpp::registration();
        st << Common3gpp::cops();
        st += packetSteps();
        DriverStep neighbours{ QStringLiteral("AT^SMONP"), [](const AtResult &r, ModemState &s) {
            if (r.ok()) s.neighbours = C::neighbourCells(r.lines, s.serving.value(QStringLiteral("earfcn"), -1).toInt());
        }, 5000 };
        neighbours.shouldRun = [](const ModemState &s) {
            if (!s.network.value(QStringLiteral("registered")).toBool()) return false;
            const QString state = s.serving.value(QStringLiteral("state")).toString();
            return state.compare(QLatin1String("SEARCH"), Qt::CaseInsensitive) != 0
                && state.compare(QLatin1String("LIMSRV"), Qt::CaseInsensitive) != 0;
        };
        st << neighbours;
        return st;
    }
    if (group == QLatin1String("slow")) {
        return {
            Common3gpp::cclk(),
            { QStringLiteral("AT^SBV"), [](const AtResult &r, ModemState &s) {
                  if (r.ok()) s.health.insert(C::supplyVoltage(r.lines));
              } },
            { QStringLiteral("AT^SCTM?"), [](const AtResult &r, ModemState &s) {
                  if (!r.ok()) return;
                  const QVariantMap m = C::temperatureState(r.lines);
                  if (m.isEmpty()) return;
                  s.health.insert(QStringLiteral("tempState"), m.value(QStringLiteral("tempState")));
                  if (m.contains(QStringLiteral("temperature"))) {
                      s.health.insert(QStringLiteral("temps"), QVariantList{ QVariantMap{
                          { QStringLiteral("name"), QStringLiteral("Module") },
                          { QStringLiteral("celsius"), m.value(QStringLiteral("temperature")) } } });
                      s.tempSampled = true;
                  }
              } },
            Common3gpp::cpin(),
            Common3gpp::cfun(),
        };
    }
    return {};
}

QVariantMap CinterionEls61Driver::capabilities(const ModemState &) const
{
    QVariantList bands = profile().settings.value(QStringLiteral("lteBands")).toList();
    if (bands.isEmpty()) bands = { 1, 3, 8, 20, 28 };
    QVariantList modes;
    const QList<QPair<const char *, const char *>> ratModes = {
        { "0", "GSM only" }, { "1", "GSM / UMTS" }, { "2", "UMTS only" },
        { "3", "LTE only" }, { "4", "UMTS / LTE" }, { "5", "GSM / LTE" },
        { "6", "Automatic (GSM / UMTS / LTE)" },
    };
    for (const auto &mode : ratModes)
        modes << QVariantMap{ { QStringLiteral("value"), QString::fromLatin1(mode.first) },
                              { QStringLiteral("label"), QString::fromLatin1(mode.second) } };
    return {
        { QStringLiteral("bandEditor"), QStringLiteral("binary") },
        { QStringLiteral("signalRatio"), false }, // ^SMONI reports no SINR/SNR
        { QStringLiteral("bandChangeNote"), QStringLiteral("The modem applies band changes immediately. Selecting a set that excludes the serving band forces reselection.") },
        { QStringLiteral("lteBands"), bands },
        { QStringLiteral("gsmBands"), profile().settings.value(QStringLiteral("gsmBands")).toList() },
        { QStringLiteral("umtsBands"), profile().settings.value(QStringLiteral("umtsBands")).toList() },
        { QStringLiteral("ratModes"), modes },
        { QStringLiteral("operatorScan"), true },
        { QStringLiteral("modulePing"), true },
        { QStringLiteral("moduleDns"), true },
        { QStringLiteral("moduleNtp"), false },
        { QStringLiteral("nativeIpStack"), true },
        { QStringLiteral("internetProfileSetup"), true },
        { QStringLiteral("firmwareHint"), profile().settings.value(QStringLiteral("firmwareHint")) },
        { QStringLiteral("gnss"), QString() },
        { QStringLiteral("euicc"), true },
        { QStringLiteral("rebootCommand"), QStringLiteral("AT+CFUN=1,1") },
    };
}

QStringList CinterionEls61Driver::actionCommands(const QString &action, const QVariantMap &args, const ModemState &state) const
{
    Q_UNUSED(state);
    if (action == QLatin1String("ratMode")) {
        const QString value = args.value(QStringLiteral("value")).toString();
        if (!QRegularExpression(QStringLiteral("^[0-6]$")).match(value).hasMatch()) return {};
        return { QStringLiteral("AT^SXRAT=%1").arg(value) };
    }
    if (action == QLatin1String("lteBands")) {
        const QVariantList selected = args.value(QStringLiteral("bands")).toList();
        const QVariantList supported = profile().settings.value(QStringLiteral("lteBands"), QVariantList{ 1, 3, 8, 20, 28 }).toList();
        quint64 mask = 0;
        for (const QVariant &v : selected) {
            bool ok = false;
            const int band = v.toInt(&ok);
            if (!ok || band < 1 || band > 32 || !supported.contains(band)) return {};
            mask |= quint64(1) << (band - 1);
        }
        if (!mask) return {};
        const QString hex = QStringLiteral("0x%1").arg(mask, 0, 16);
        return { QStringLiteral("AT^SCFG=\"Radio/Band/4G\",\"%1\"").arg(hex) };
    }
    if (action == QLatin1String("internetProfile") || action == QLatin1String("internetProfileRemove")) {
        bool ok = false;
        const int id = args.value(QStringLiteral("id"), 0).toInt(&ok);
        if (!ok || id < 0 || id > 5) return {};
        if (action == QLatin1String("internetProfileRemove")) return { QStringLiteral("AT^SICS=%1,conType,none").arg(id) };
        const QString apn = args.value(QStringLiteral("apn")).toString();
        if (!QRegularExpression(QStringLiteral("^[A-Za-z0-9._-]{1,62}$")).match(apn).hasMatch()) return {};
        // Parameters are refused ("operation not allowed") while the profile's
        // connection is up, which ends by itself about 20 s after the last use.
        return { QStringLiteral("AT^SICS=%1,conType,GPRS0").arg(id), QStringLiteral("AT^SICS=%1,apn,\"%2\"").arg(id).arg(apn) };
    }
    return ModemDriver::actionCommands(action, args, state);
}

void CinterionEls61Driver::applyUrc(const QString &line, ModemState &state) const
{
    const QVariantMap m = C::temperatureState({ line });
    if (m.contains(QStringLiteral("tempState"))) state.health.insert(QStringLiteral("tempState"), m.value(QStringLiteral("tempState")));
}
