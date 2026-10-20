#include "modems/NordicNrf91Driver.h"

#include "at/AtParse.h"
#include "ec25/Ec25Parsers.h"
#include "nordic/NordicParsers.h"
#include "sierra/SierraParsers.h"

#include <QRegularExpression>
#include <tuple>

namespace N = NordicParsers;
namespace {
QString value(const AtResult &r, const QString &prefix)
{
    const auto f = AtParse::firstFields(r.lines, prefix);
    return f.isEmpty() ? Ec25Parsers::firstPlainLine(r.lines) : f[0];
}

void applyCells(const QStringList &lines, ModemState &s)
{
    const auto m = N::cells(lines);
    if (m.isEmpty()) return;
    s.neighbours = m.value(QStringLiteral("neighbours")).toList();
    if (!s.network.value(QStringLiteral("registered")).toBool()) return;
    const auto serving = m.value(QStringLiteral("serving")).toMap();
    // Cell search can finish after a reselection. Do not overwrite the live cell.
    if (serving.value(QStringLiteral("ci")) == s.serving.value(QStringLiteral("ci"))) s.serving.insert(serving);
}

QStringList offline(const QString &command, const ModemState &s)
{
    if (!s.network.contains(QStringLiteral("cfun"))) return {};
    const int fun = s.network.value(QStringLiteral("cfun")).toInt();
    if (fun == 0 || fun == 4) return { command };
    return { QStringLiteral("AT+CFUN=4"), command, QStringLiteral("AT+CFUN=%1").arg(fun) };
}

DriverStep gps(const QString &command)
{
    return { command + u'?', [command](const AtResult &r, ModemState &s) {
        if (r.ok()) {
            const auto m = N::gpsStatus(r.lines);
            if (!m.isEmpty()) {
                s.gnssEngine.insert(m);
                s.gnssEngine.insert(QStringLiteral("supported"), true);
                s.gnssEngine.insert(QStringLiteral("command"), command);
            }
        } else if (!s.gnssEngine.value(QStringLiteral("supported")).toBool()
                   && (r.status == AtResult::Status::Error || r.status == AtResult::Status::CmeError)) {
            s.gnssEngine.insert(QStringLiteral("supported"), false);
            s.gnssEngine.insert(QStringLiteral("known"), false);
        }
    } };
}

DriverStep functionality()
{
    auto step = Common3gpp::cfun();
    step.apply = [apply = step.apply](const AtResult &r, ModemState &s) {
        apply(r, s);
        if (!r.ok()) return;
        const int fun = s.network.value(QStringLiteral("cfun")).toInt();
        const QString text = fun == 21 ? QStringLiteral("LTE enabled")
            : fun == 31 ? QStringLiteral("GNSS enabled")
            : fun == 41 ? QStringLiteral("SIM enabled") : QString();
        if (!text.isEmpty()) s.network.insert(QStringLiteral("cfunText"), text);
    };
    return step;
}

void applySim(const QStringList &lines, ModemState &s)
{
    auto init = N::simStatus(lines);
    if (init.isEmpty()) return;
    if (!init.value(QStringLiteral("initialized")).toBool()) {
        // Failed reads must not retain a previous card's identity or READY state.
        s.sim.clear();
        if (s.network.value(QStringLiteral("cfun"), -1).toInt() == 0
            && init.value(QStringLiteral("cause")).toInt() == 0)
            init.insert(QStringLiteral("text"), QStringLiteral("SIM powered off"));
        s.sim.insert(QStringLiteral("state"), init.value(QStringLiteral("text")));
        s.sim.insert(QStringLiteral("ready"), false);
    }
    s.sim.insert(QStringLiteral("init"), init);
}

// One code per query: the firmware rejects the bare AT+CPINR.
DriverStep pinRetries(const QString &code)
{
    return { QStringLiteral("AT+CPINR=\"%1\"").arg(code), [](const AtResult &r, ModemState &s) {
        if (r.ok()) s.sim.insert(SierraParsers::cpinr(r.lines));
    } };
}

DriverStep retryUnknown(DriverStep step, const QString &key)
{
    step.shouldRun = [key](const ModemState &s) {
        return s.sim.value(QStringLiteral("ready")).toBool() && !s.sim.contains(key);
    };
    return step;
}

DriverStep simState()
{
    return { QStringLiteral("AT%XSIM?"), [](const AtResult &r, ModemState &s) {
        if (r.ok()) applySim(r.lines, s);
    } };
}
}

QList<DriverStep> NordicNrf91Driver::steps(const QString &group) const
{
    const auto supported = profile().settings.value(QStringLiteral("lteBands")).toList();
    const DriverStep mode{ QStringLiteral("AT%XSYSTEMMODE?"), [](const AtResult &r, ModemState &s) {
        if (r.ok()) s.radioConfig.insert(N::systemMode(r.lines));
    } };
    const DriverStep psm{ QStringLiteral("AT+CPSMS?"), [](const AtResult &r, ModemState &s) {
        if (r.ok()) s.radioConfig.insert(QStringLiteral("psm"), N::psm(r.lines));
    } };
    const DriverStep edrx{ QStringLiteral("AT+CEDRXS?"), [](const AtResult &r, ModemState &s) {
        if (!r.ok()) return;
        QVariantList rows;
        // Read form is +CEDRXS: <AcT>,<bits> (the mode only exists in the set form).
        for (const auto &f : AtParse::allFields(r.lines, QStringLiteral("+CEDRXS"))) {
            if (f.size() >= 3) rows << QVariantMap{ { QStringLiteral("mode"), f[0].toInt() },
                { QStringLiteral("act"), f[1].toInt() }, { QStringLiteral("bits"), f[2] } };
            else if (f.size() == 2) rows << QVariantMap{ { QStringLiteral("act"), f[0].toInt() }, { QStringLiteral("bits"), f[1] } };
        }
        s.radioConfig.insert(QStringLiteral("edrx"), rows);
    } };
    if (group == QLatin1String("identity")) {
        QList<DriverStep> st;
        for (const auto &[command, prefix, key] : QList<std::tuple<QString, QString, QString>>{
                { QStringLiteral("AT+CGMI"), QStringLiteral("+CGMI"), QStringLiteral("manufacturer") },
                { QStringLiteral("AT+CGMM"), QStringLiteral("+CGMM"), QStringLiteral("model") },
                { QStringLiteral("AT+CGMR"), QStringLiteral("+CGMR"), QStringLiteral("firmware") },
                { QStringLiteral("AT+CGSN=1"), QStringLiteral("+CGSN"), QStringLiteral("imei") },
                { QStringLiteral("AT%HWVERSION"), QStringLiteral("%HWVERSION"), QStringLiteral("hwRevision") },
                { QStringLiteral("AT%XMODEMUUID"), QStringLiteral("%XMODEMUUID"), QStringLiteral("modemUuid") },
                { QStringLiteral("AT#XSLMVER"), QStringLiteral("#XSLMVER"), QStringLiteral("slmVersion") },
                { QStringLiteral("AT#XSMVER"), QStringLiteral("#XSMVER"), QStringLiteral("serialModemVersion") } }) {
            st << DriverStep{ command, [prefix, key](const AtResult &r, ModemState &s) {
                if (r.ok()) s.identity.insert(key, value(r, prefix));
            } };
        }
        st << DriverStep{ QStringLiteral("AT#XCLAC"), [](const AtResult &r, ModemState &s) {
            if (r.ok()) s.radioConfig.insert(QStringLiteral("slmCommands"), r.lines);
        } };
        return st;
    }
    if (group == QLatin1String("sim")) return {
        functionality(), simState(),
        Common3gpp::cpin(), Common3gpp::clck(), Common3gpp::cimi(), Common3gpp::cnum(),
        pinRetries(QStringLiteral("SIM PIN")), pinRetries(QStringLiteral("SIM PUK")),
        { QStringLiteral("AT%XICCID"), [](const AtResult &r, ModemState &s) {
            if (r.ok()) s.sim.insert(QStringLiteral("iccid"), value(r, QStringLiteral("%XICCID")));
        } },
        { QStringLiteral("AT+CRSM=176,28486,0,0,17"), [](const AtResult &r, ModemState &s) {
            if (r.ok()) s.sim.insert(QStringLiteral("spn"), Ec25Parsers::crsmSpn(r.lines));
        } }
    };
    if (group == QLatin1String("config")) return {
        functionality(), mode,
        { QStringLiteral("AT#XCMUX?"), [](const AtResult &r, ModemState &s) {
            if (!r.ok()) return;
            const auto f = AtParse::firstFields(r.lines, QStringLiteral("#XCMUX"));
            if (f.size() != 2) return;
            bool ok1 = false, ok2 = false;
            const int at = f[0].toInt(&ok1), count = f[1].toInt(&ok2);
            if (ok1 && ok2 && at >= 1 && at <= count && count <= 63)
                s.radioConfig.insert(QStringLiteral("cmux"), QVariantMap{{"atChannel", at}, {"channels", count}});
        } },
        { QStringLiteral("AT%XBANDLOCK?"), [supported](const AtResult &r, ModemState &s) {
            if (r.ok()) s.radioConfig.insert(QStringLiteral("band"), N::bandLock(r.lines, supported));
        } }, psm, edrx,
        { QStringLiteral("AT%XDATAPRFL?"), [](const AtResult &r, ModemState &s) {
            if (r.ok()) s.radioConfig.insert(QStringLiteral("dataProfile"), AtParse::firstFields(r.lines, QStringLiteral("%XDATAPRFL")).value(0));
        } }
    };
    if (group == QLatin1String("fast")) return {
        { QStringLiteral("AT%XMONITOR"), [](const AtResult &r, ModemState &s) {
            if (!r.ok()) return;
            auto m = N::monitor(r.lines);
            if (m.isEmpty()) return;
            // A fresh cell each poll; the RRC state comes from +CSCON and %CONEVAL.
            const QVariant rrc = s.serving.value(QStringLiteral("state"));
            s.serving = m.take(QStringLiteral("serving")).toMap();
            if (rrc.isValid() && !s.serving.isEmpty()) s.serving.insert(QStringLiteral("state"), rrc);
            s.signal = m.take(QStringLiteral("signal")).toMap();
            s.network.insert(m);
            if (!m.value(QStringLiteral("registered")).toBool()) s.neighbours.clear();
        } },
        { QStringLiteral("AT+CESQ"), [](const AtResult &r, ModemState &s) {
            if (!r.ok()) return;
            const auto m = N::cesq(r.lines);
            s.signal.remove(QStringLiteral("rsrq"));
            s.serving.remove(QStringLiteral("rsrq"));
            s.signal.insert(m);
            s.serving.insert(m);
        } },
        // In RRC idle (NB-IoT especially) %XMONITOR and +CESQ leave the measurements
        // empty; the connection evaluation has them, and the RRC state.
        { QStringLiteral("AT%CONEVAL"), [](const AtResult &r, ModemState &s) {
            if (!r.ok() || !s.network.value(QStringLiteral("registered")).toBool()) return;
            const auto c = N::coneval(r.lines);
            if (c.isEmpty() || (s.serving.contains(QStringLiteral("ci")) && c.value(QStringLiteral("ci")) != s.serving.value(QStringLiteral("ci")))) return;
            for (const char *key : { "rsrp", "rsrq", "sinr" }) {
                const QString k = QLatin1String(key);
                if (!c.contains(k) || s.serving.contains(k)) continue;
                s.serving.insert(k, c.value(k));
                s.signal.insert(k, c.value(k));
            }
            for (const char *key : { "pci", "earfcn", "band", "duplex", "dlMHz", "ulMHz" })
                if (c.contains(QLatin1String(key)) && !s.serving.contains(QLatin1String(key))) s.serving.insert(QLatin1String(key), c.value(QLatin1String(key)));
            for (const char *key : { "state", "ceLevel", "energyEstimate", "pathLoss" })
                if (c.contains(QLatin1String(key))) s.serving.insert(QLatin1String(key), c.value(QLatin1String(key)));
        } },
        // Last step of the group: one chart point per poll, with every value in.
        { QStringLiteral("AT+CSQ"), [](const AtResult &r, ModemState &s) {
            s.signalSampled = true;
            if (!r.ok()) return;
            s.signal.remove(QStringLiteral("rssi"));
            s.serving.remove(QStringLiteral("rssi"));
            const auto m = Ec25Parsers::csq(r.lines);
            if (m.contains(QStringLiteral("rssiDbm"))) {
                s.signal.insert(QStringLiteral("rssi"), m.value(QStringLiteral("rssiDbm")));
                s.serving.insert(QStringLiteral("rssi"), m.value(QStringLiteral("rssiDbm")));
            }
            s.signalSampled = true;
        } }
    };
    if (group == QLatin1String("packet")) {
        auto st = Common3gpp::packet();
        st << DriverStep{ QStringLiteral("AT%XCONNSTAT?"), [](const AtResult &r, ModemState &s) {
            if (r.ok()) s.packet.insert(QStringLiteral("counters"), N::connectivityStats(r.lines));
        } };
        return st;
    }
    if (group == QLatin1String("medium")) {
        QList<DriverStep> st{
            Common3gpp::creg(QStringLiteral("AT+CEREG?"), QStringLiteral("+CEREG"), QStringLiteral("eps")), Common3gpp::cops(),
            { QStringLiteral("AT+CSCON?"), [](const AtResult &r, ModemState &s) {
                if (!r.ok()) return;
                const auto f = AtParse::firstFields(r.lines, QStringLiteral("+CSCON"));
                if (f.size() >= 2) s.serving.insert(QStringLiteral("state"), f[1] == QLatin1String("1") ? QStringLiteral("Connected") : QStringLiteral("Idle"));
            } },
            // A neighbour search takes radio time from GNSS and holds the queue for
            // up to 15 s: not while the receiver runs.
            { QStringLiteral("AT%NCELLMEAS"), [](const AtResult &r, ModemState &s) {
                if (r.ok()) applyCells(r.urcLines, s);
            }, 15000, QStringLiteral("%NCELLMEAS"), [](const QStringList &lines) { return !N::cells(lines).isEmpty(); },
              [](const ModemState &s) { return !s.gnssEngine.value(QStringLiteral("on")).toBool(); } }
        };
        st += steps(QStringLiteral("packet"));
        return st;
    }
    if (group == QLatin1String("slow")) return {
        { QStringLiteral("AT%XTEMP?"), [](const AtResult &r, ModemState &s) {
            if (!r.ok()) return;
            const auto f = AtParse::firstFields(r.lines, QStringLiteral("%XTEMP"));
            bool ok = false;
            const int t = f.value(0).toInt(&ok);
            if (!ok) return;
            s.health.insert(QStringLiteral("temps"), QVariantList{ QVariantMap{
                { QStringLiteral("name"), QStringLiteral("Modem") }, { QStringLiteral("celsius"), t } } });
            s.tempSampled = true;
        } },
        { QStringLiteral("AT%XVBAT"), [](const AtResult &r, ModemState &s) {
            if (!r.ok()) return;
            bool ok;
            const int v = AtParse::firstFields(r.lines, QStringLiteral("%XVBAT")).value(0).toInt(&ok);
            if (ok) s.health.insert(QStringLiteral("millivolts"), v);
        } }, Common3gpp::cclk(), functionality(), simState(), Common3gpp::cpin(), psm, edrx,
        // +CPINR sometimes fails on a ready card: ask again until the retries are known.
        retryUnknown(pinRetries(QStringLiteral("SIM PIN")), QStringLiteral("pin1")),
        retryUnknown(pinRetries(QStringLiteral("SIM PUK")), QStringLiteral("puk1")),
        gps(QStringLiteral("AT#XGPS")), gps(QStringLiteral("AT#XGNSS")),
        { QStringLiteral("AT+CEDRXRDP"), [](const AtResult &r, ModemState &s) {
            if (r.ok()) s.network.insert(QStringLiteral("edrxDynamic"), NordicParsers::edrxDynamicText(r.lines));
        } }
    };
    if (group == QLatin1String("gnss")) return { gps(QStringLiteral("AT#XGPS")), gps(QStringLiteral("AT#XGNSS")), functionality(), mode };
    return {};
}

QVariantMap NordicNrf91Driver::capabilities(const ModemState &s) const
{
    const auto commands = s.radioConfig.value(QStringLiteral("slmCommands")).toStringList();
    const bool gnss = s.gnssEngine.value(QStringLiteral("supported")).toBool();
    auto bands = profile().settings.value(QStringLiteral("lteBands")).toList();
    const auto lock = s.radioConfig.value(QStringLiteral("band")).toMap();
    for (const char *key : { "permanentMask", "protectedMask" }) {
        const auto mask = lock.value(QLatin1String(key)).toString();
        if (mask.isEmpty()) continue;
        const auto allowed = N::bandsFromMask(mask);
        bands.removeIf([&allowed](const QVariant &b) { return !allowed.contains(b); });
    }
    return {
        { QStringLiteral("bandEditor"), QStringLiteral("binary") },
        { QStringLiteral("bandChangeNote"), QStringLiteral("Changes briefly take LTE offline. Permanent board band limits are preserved; Revert restores the previous allowed bands.") },
        { QStringLiteral("lteBands"), bands },
        { QStringLiteral("signalRatioLabel"), QStringLiteral("SNR") },
        { QStringLiteral("connectivityStats"), true },
        { QStringLiteral("ratModes"), QVariantList{
            QVariantMap{ { "value", "lte-m" }, { "label", "LTE-M only" } },
            QVariantMap{ { "value", "nb-iot" }, { "label", "NB-IoT only" } },
            QVariantMap{ { "value", "auto" }, { "label", "LTE-M / NB-IoT automatic" } },
            QVariantMap{ { "value", "prefer-1" }, { "label", "Prefer LTE-M" } },
            QVariantMap{ { "value", "prefer-2" }, { "label", "Prefer NB-IoT" } },
            QVariantMap{ { "value", "prefer-3" }, { "label", "Network priority, prefer LTE-M" } },
            QVariantMap{ { "value", "prefer-4" }, { "label", "Network priority, prefer NB-IoT" } } } },
        { QStringLiteral("operatorScan"), true }, { QStringLiteral("euicc"), true },
        { QStringLiteral("cmux"), s.radioConfig.contains(QStringLiteral("cmux")) },
        { QStringLiteral("simActivation"), s.radioConfig.value(QStringLiteral("lteM")).toBool()
            || s.radioConfig.value(QStringLiteral("nbIot")).toBool() },
        { QStringLiteral("gnss"), gnss ? QStringLiteral("nordic-slm") : QString() },
        { QStringLiteral("gnssColdStart"), commands.contains(s.gnssEngine.value(QStringLiteral("command")).toString() + QStringLiteral("DEL")) },
        { QStringLiteral("serialDialect"), s.identity.contains(QStringLiteral("serialModemVersion")) ? QStringLiteral("sm")
            : s.identity.contains(QStringLiteral("slmVersion")) ? QStringLiteral("slm") : QStringLiteral("at-client") },
        { QStringLiteral("gnssInBand"), true },
        { QStringLiteral("modulePing"), commands.contains(QStringLiteral("AT#XPING")) },
        { QStringLiteral("moduleDns"), commands.contains(QStringLiteral("AT#XGETADDRINFO")) },
        { QStringLiteral("rebootCommand"), commands.contains(QStringLiteral("AT#XRESET")) ? QStringLiteral("AT#XRESET") : QString() },
        { QStringLiteral("iotPower"), true }, { QStringLiteral("hostData"), false },
        { QStringLiteral("contextActivation"), true }, { QStringLiteral("cidMinimum"), 0 },
        { QStringLiteral("firmwareHint"), profile().settings.value(QStringLiteral("firmwareHint")) }
    };
}

QString NordicNrf91Driver::actionRecoveryCommand(const QString &action, const ModemState &s) const
{
    if (action != QLatin1String("lteBands") && action != QLatin1String("ratMode")
        && action != QLatin1String("gnssOn") && action != QLatin1String("gnssColdStart")) return {};
    if (!s.network.contains(QStringLiteral("cfun"))) return {};
    return QStringLiteral("AT+CFUN=%1").arg(s.network.value(QStringLiteral("cfun")).toInt());
}

QStringList NordicNrf91Driver::actionCommands(const QString &action, const QVariantMap &a, const ModemState &s) const
{
    if (action == QLatin1String("simOn")) return capabilities(s).value(QStringLiteral("simActivation")).toBool()
        ? QStringList{ QStringLiteral("AT+CFUN=41") } : QStringList();
    if (action == QLatin1String("reboot")) {
        const QString c = capabilities(s).value(QStringLiteral("rebootCommand")).toString();
        return c.isEmpty() ? QStringList() : QStringList{ c };
    }
    if (action == QLatin1String("lteBands")) {
        const auto bands = a.value(QStringLiteral("bands")).toList();
        const auto supported = capabilities(s).value(QStringLiteral("lteBands")).toList();
        const auto locked = s.radioConfig.value(QStringLiteral("band")).toMap();
        for (const auto &b : bands) {
            if (!supported.contains(b)) return {};
            for (const char *key : { "permanentMask", "protectedMask" }) {
                const QString mask = locked.value(QLatin1String(key)).toString();
                if (!mask.isEmpty() && !N::bandsFromMask(mask).contains(b)) return {};
            }
        }
        const QString mask = N::bandMask(bands);
        if (mask.isEmpty()) return {};
        return offline(QStringLiteral("AT%XBANDLOCK=2,\"%1\"").arg(mask), s);
    }
    if (action == QLatin1String("ratMode")) {
        if (!s.radioConfig.contains(QStringLiteral("gnssEnabled"))) return {};
        const QString v = a.value(QStringLiteral("value")).toString();
        const bool lteM = v != QLatin1String("nb-iot"), nbIot = v != QLatin1String("lte-m");
        const int pref = v.startsWith(QLatin1String("prefer-")) ? v.mid(7).toInt() : 0;
        bool known = false;
        for (const auto &mode : capabilities(s).value(QStringLiteral("ratModes")).toList())
            if (mode.toMap().value(QStringLiteral("value")).toString() == v) known = true;
        if (!known) return {};
        return offline(QStringLiteral("AT%XSYSTEMMODE=%1,%2,%3,%4").arg(lteM ? 1 : 0).arg(nbIot ? 1 : 0)
            .arg(s.radioConfig.value(QStringLiteral("gnssEnabled")).toBool() ? 1 : 0).arg(pref), s);
    }
    if (action == QLatin1String("psm")) return { QStringLiteral("AT+CPSMS=%1,,,\"%2\",\"%3\"")
        .arg(a.value(QStringLiteral("enabled")).toBool() ? 1 : 0).arg(a.value(QStringLiteral("tau")).toString(), a.value(QStringLiteral("active")).toString()) };
    if (action == QLatin1String("edrx")) return { QStringLiteral("AT+CEDRXS=%1,%2,\"%3\"")
        .arg(a.value(QStringLiteral("enabled")).toBool() ? 1 : 0).arg(a.value(QStringLiteral("act")).toInt()).arg(a.value(QStringLiteral("bits")).toString()) };
    if (action == QLatin1String("connectivityStats")) return { QStringLiteral("AT%XCONNSTAT=%1").arg(a.value(QStringLiteral("enabled")).toBool() ? 1 : 0) };
    const auto gnssCommand = s.gnssEngine.value(QStringLiteral("command")).toString();
    if (action == QLatin1String("gnssOff") && s.gnssEngine.value(QStringLiteral("supported")).toBool()) return { gnssCommand + QStringLiteral("=0") };
    if (action == QLatin1String("gnssOn") || action == QLatin1String("gnssColdStart")) {
        if (!s.gnssEngine.value(QStringLiteral("supported")).toBool() || !s.radioConfig.contains(QStringLiteral("gnssEnabled"))) return {};
        QStringList commands;
        if (!s.radioConfig.value(QStringLiteral("gnssEnabled")).toBool()) {
            const QString mode = QStringLiteral("AT%XSYSTEMMODE=%1,%2,1,%3")
                .arg(s.radioConfig.value(QStringLiteral("lteM")).toBool() ? 1 : 0)
                .arg(s.radioConfig.value(QStringLiteral("nbIot")).toBool() ? 1 : 0)
                .arg(s.radioConfig.value(QStringLiteral("preference")).toInt());
            commands = offline(mode, s);
            if (commands.isEmpty()) return {};
        }
        commands << QStringLiteral("AT+CFUN=31");
        if (action == QLatin1String("gnssColdStart")) {
            if (!capabilities(s).value(QStringLiteral("gnssColdStart")).toBool()) return {};
            if (s.gnssEngine.value(QStringLiteral("sessionActive"), s.gnssEngine.value(QStringLiteral("on"))).toBool())
                commands << gnssCommand + QStringLiteral("=0");
            commands << gnssCommand + QStringLiteral("DEL=383");
        } else if (s.gnssEngine.value(QStringLiteral("sessionActive"), s.gnssEngine.value(QStringLiteral("on"))).toBool())
            return commands; // CFUN resumes a session retained while the GNSS service was disabled.
        commands << gnssCommand + QStringLiteral("=1,0,1");
        return commands;
    }
    return ModemDriver::actionCommands(action, a, s);
}

void NordicNrf91Driver::applyUrc(const QString &line, ModemState &s) const
{
    const auto prefix = AtParse::prefixOf(line);
    if (prefix == QLatin1String("%NCELLMEAS")) applyCells({ line }, s);
    else if (prefix == QLatin1String("%XSIM")) applySim({ line }, s);
    else if (prefix == QLatin1String("#XGPS") || prefix == QLatin1String("#XGNSS")) s.gnssEngine.insert(N::gpsStatus({ line }));
    else if (prefix == QLatin1String("+CSCON")) {
        const auto f = AtParse::fields(line);
        if (f.size() == 1) s.serving.insert(QStringLiteral("state"), f[0] == QLatin1String("1") ? QStringLiteral("Connected") : QStringLiteral("Idle"));
    }
}
