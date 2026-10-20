// Sierra Wireless WP76xx support: parsers, the driver's normalized state,
// action commands, profile resolution and the AT+CSIM channel helpers.
// Responses come from tools/sim/wp76.at (real WP7607 captures, identifiers
// replaced by test values).

#include "Transcript.h"
#include "at/AtEngine.h"
#include "ec25/Ec25Parsers.h"
#include "modems/ModemDriver.h"
#include "modems/ModemProfile.h"
#include "sierra/SierraParsers.h"
#include "uicc/Euicc.h"

#include <QJsonDocument>
#include <QTemporaryDir>
#include <QtTest>

namespace S = SierraParsers;

class TstSierra : public QObject
{
    Q_OBJECT

    QHash<QString, TranscriptEntry> m_at;

    QStringList lines(const char *command) const
    {
        const QString key = QString::fromLatin1(command).toUpper();
        if (!m_at.contains(key)) qWarning("no transcript entry for %s", command);
        return m_at.value(key).lines;
    }

    AtResult result(const QString &command) const
    {
        AtResult r;
        r.command = command;
        const auto it = m_at.constFind(command.toUpper());
        if (it == m_at.cend()) {
            r.status = AtResult::Status::Error;
            return r;
        }
        r.lines = it->lines;
        r.status = it->final == QLatin1String("OK") ? AtResult::Status::Ok
                 : it->final.startsWith(QLatin1String("+CME ERROR")) ? AtResult::Status::CmeError
                                                                     : AtResult::Status::Error;
        return r;
    }

    ModemState runGroups(const ModemDriver &driver, const QStringList &groups) const
    {
        ModemState s;
        for (const QString &g : groups)
            for (const DriverStep &step : driver.steps(g))
                if (step.apply) step.apply(result(step.command), s);
        return s;
    }

private slots:
    void initTestCase()
    {
        m_at = loadTranscript(QStringLiteral(QMODEM_SOURCE_DIR "/tools/sim/wp76.at"));
        QVERIFY(m_at.size() > 40);
        QCOMPARE(m_at.value(QStringLiteral("AT!SELRAT?")).final, QStringLiteral("OK"));
        QCOMPARE(m_at.value(QStringLiteral("AT+QCSQ")).final, QStringLiteral("ERROR"));
    }

    void gstatus()
    {
        const QVariantMap m = S::gstatus(lines("AT!GSTATUS?"));
        const QVariantMap sv = m.value("serving").toMap();
        const QVariantMap sig = m.value("signal").toMap();
        QCOMPARE(sv.value("rat").toString(), QStringLiteral("LTE"));
        QCOMPARE(sv.value("band").toInt(), 7);
        QCOMPARE(sv.value("earfcn").toInt(), 2825);
        QCOMPARE(sv.value("ulEarfcn").toInt(), 20825);
        QCOMPARE(sv.value("dlBwMHz").toDouble(), 15.0);
        QCOMPARE(sv.value("tac").toInt(), 6699);
        QCOMPARE(sv.value("tacHex").toString(), QStringLiteral("1A2B"));
        QCOMPARE(sv.value("ciHex").toString(), QStringLiteral("1A2B301"));
        QCOMPARE(sv.value("enbId").toInt(), 0x1A2B3);
        QVERIFY(!sv.contains("txPower")); // "--" while idle
        QCOMPARE(sig.value("sysmode").toString(), QStringLiteral("LTE"));
        QCOMPARE(sig.value("rssi").toInt(), -79);
        QCOMPARE(sig.value("rssiRxD").toInt(), -84);
        QCOMPARE(sig.value("rsrp").toInt(), -113);    // main antenna
        QCOMPARE(sig.value("rsrpRxD").toInt(), -116); // diversity
        QCOMPARE(sig.value("rsrq").toInt(), -14);
        QCOMPARE(sig.value("sinr").toDouble(), 1.2);
        QCOMPARE(m.value("temperature").toInt(), 33);
        QCOMPARE(m.value("emmState").toString(), QStringLiteral("Registered"));
        QCOMPARE(m.value("rrcState").toString(), QStringLiteral("RRC Idle"));
        QCOMPARE(m.value("psState").toString(), QStringLiteral("Attached"));
        QCOMPARE(m.value("mode").toString(), QStringLiteral("ONLINE"));
    }

    void lteinfo()
    {
        const QVariantMap m = S::lteinfo(lines("AT!LTEINFO?"));
        const QVariantMap sv = m.value("serving").toMap();
        QCOMPARE(sv.value("earfcn").toInt(), 2825);
        QCOMPARE(sv.value("mcc").toInt(), 1);
        QCOMPARE(sv.value("mnc").toInt(), 1);
        QCOMPARE(sv.value("tac").toInt(), 6699);
        QCOMPARE(sv.value("ciHex").toString(), QStringLiteral("1A2B301"));
        QCOMPARE(sv.value("band").toInt(), 7);
        QCOMPARE(sv.value("pci").toInt(), 114);
        QCOMPARE(sv.value("dlBwMHz").toDouble(), 15.0);
        QCOMPARE(sv.value("rsrp").toDouble(), -113.3);
        QCOMPARE(sv.value("srxlev").toInt(), 16);

        const QVariantList n = m.value("neighbours").toList();
        int intra = 0, inter = 0, wcdma = 0;
        for (const QVariant &v : n) {
            const QVariantMap c = v.toMap();
            const QString kind = c.value("kind").toString();
            if (kind == QLatin1String("intra")) {
                ++intra;
                QVERIFY(c.value("pci").toInt() != 114); // serving cell not repeated
                QCOMPARE(c.value("earfcn").toInt(), 2825);
            } else if (kind == QLatin1String("inter")) {
                ++inter;
            } else if (kind == QLatin1String("wcdma")) {
                ++wcdma;
            }
        }
        QCOMPARE(intra, 1);
        QCOMPARE(inter, 4);
        QCOMPARE(wcdma, 3);
        const QVariantMap first = n.at(0).toMap();
        QCOMPARE(first.value("pci").toInt(), 349);
        QCOMPARE(first.value("rsrq").toDouble(), -15.7);
        const QVariantMap b20 = n.at(3).toMap(); // EARFCN 6300 is band 20
        QCOMPARE(b20.value("earfcn").toInt(), 6300);
        QCOMPARE(b20.value("band").toInt(), 20);
        QCOMPARE(b20.value("priority").toInt(), 4);
        const QVariantMap w = n.last().toMap();
        QCOMPARE(w.value("uarfcn").toInt(), 3075);
        QCOMPARE(w.value("psc").toInt(), 152);
        QCOMPARE(w.value("rscp").toDouble(), -85.0);
        QCOMPARE(w.value("ecno").toDouble(), -15.0);
    }

    void bands()
    {
        const QVariantMap cur = S::bandCurrent(lines("AT!BAND?"));
        QCOMPARE(cur.value("presetIndex").toString(), QStringLiteral("00"));
        QCOMPARE(cur.value("presetName").toString(), QStringLiteral("All bands"));
        QCOMPARE(cur.value("lteMask").toString(), QStringLiteral("0x80800c5"));
        QCOMPARE(cur.value("lteBands").toList(), QVariantList({ 1, 3, 7, 8, 20, 28 }));
        QCOMPARE(cur.value("gwBands").toStringList(),
                 QStringList({ "GSM 1800", "GSM 900E", "WCDMA 2100 (B1)", "WCDMA 900 (B8)" }));

        const QVariantMap list = S::bandList(lines("AT!BAND=?"));
        const QVariantList presets = list.value("presets").toList();
        QCOMPARE(presets.size(), 8);
        const QVariantMap europe = presets.at(4).toMap();
        QCOMPARE(europe.value("value").toString(), QStringLiteral("06"));
        QCOMPARE(europe.value("label").toString(), QStringLiteral("Europe"));
        QCOMPARE(europe.value("lteBands").toList(), QVariantList({ 1, 3, 7, 8, 20 }));
        QCOMPARE(presets.at(5).toMap().value("label").toString(), QStringLiteral("North America"));
        QCOMPARE(presets.at(5).toMap().value("lteBands").toList(), QVariantList{ QVariant(7) });
        QCOMPARE(presets.at(7).toMap().value("gwBands").toStringList(), QStringList());
        QCOMPARE(list.value("lteBands").toList(), QVariantList({ 1, 3, 7, 8, 20, 28 }));
        QCOMPARE(list.value("gwBands").toStringList(), QStringList({ "B8 (900)", "B1 (2100)", "G900E", "G1800" }));
    }

    void radioAndHealth()
    {
        QCOMPARE(S::selrat(lines("AT!SELRAT?")).value("value").toString(), QStringLiteral("00"));
        QCOMPARE(S::selrat(lines("AT!SELRAT?")).value("text").toString(), QStringLiteral("Automatic"));
        const QVariantList modes = S::selratList(lines("AT!SELRAT=?"));
        QCOMPARE(modes.size(), 8);
        QCOMPARE(modes.at(4).toMap().value("value").toString(), QStringLiteral("06"));
        QCOMPARE(modes.at(5).toMap().value("label").toString(), QStringLiteral("GSM, UMTS, LTE"));

        QCOMPARE(S::pctemp(lines("AT!PCTEMP?")).value("celsius").toDouble(), 33.0);
        QCOMPARE(S::pctemp(lines("AT!PCTEMP?")).value("state").toString(), QStringLiteral("Normal"));
        QCOMPARE(S::pcvolt(lines("AT!PCVOLT?")).value("millivolts").toInt(), 4185);
    }

    void simAndIdentity()
    {
        const QVariantMap ccid = S::ccid(lines("AT+CCID"));
        QCOMPARE(ccid.value("iccid").toString(), QStringLiteral("8988211000000000003"));
        QCOMPARE(ccid.value("eid").toString(), QStringLiteral("89049032123451234512345678901235"));
        const QVariantMap pins = S::cpinr(lines("AT+CPINR"));
        QCOMPARE(pins.value("pin1").toInt(), 3);
        QCOMPARE(pins.value("puk1").toInt(), 10);
        QCOMPARE(pins.value("pin2").toInt(), 3);
        QCOMPARE(pins.value("puk2").toInt(), 10);

        QCOMPARE(S::priid(lines("AT!PRIID?")).value("partNumber").toString(), QStringLiteral("9907327"));
        QVERIFY(S::priid(lines("AT!PRIID?")).value("carrierPri").toString().endsWith(QLatin1String("GENERIC_002.128_000")));
        QCOMPARE(S::impref(lines("AT!IMPREF?")).value("carrier").toString(), QStringLiteral("GENERIC"));
        QCOMPARE(S::impref(lines("AT!IMPREF?")).value("firmware").toString(), QStringLiteral("02.37.06.05"));
        QCOMPARE(S::usbcomp(lines("AT!USBCOMP?")).value("interfaces").toString(), QStringLiteral("diag,nmea,modem,rmnet0,ecm"));
        QCOMPARE(S::usbcomp(lines("AT!USBCOMP?")).value("bitmask").toString(), QStringLiteral("0008010D"));
    }

    void gnss()
    {
        const QVariantMap st = S::gpsstatus(lines("AT!GPSSTATUS?"));
        QCOMPARE(st.value("sessionStatus").toString(), QStringLiteral("NONE"));
        QCOMPARE(st.value("sessionActive").toBool(), false);
        QCOMPARE(st.value("lastFix").toString(), QStringLiteral("NONE"));
        QVERIFY(!st.contains("ttff"));
        const QVariantMap active = S::gpsstatus({ "2026 10 03 5 15:47:05 Fix Session Status = ACTIVE", "TTFF (sec) = 31.5" });
        QCOMPARE(active.value("sessionActive").toBool(), true);
        QCOMPARE(active.value("ttff").toDouble(), 31.5);

        const QVariantMap auto_ = S::gpsautostart(lines("AT!GPSAUTOSTART?"));
        QCOMPARE(auto_.value("function").toInt(), 2);
        QCOMPARE(auto_.value("functionText").toString(), QStringLiteral("When NMEA port opened"));
        QCOMPARE(auto_.value("maxtime").toInt(), 180);
        QCOMPARE(S::gpsnmeaconfig(lines("AT!GPSNMEACONFIG?")).value("enabled").toBool(), true);
        QCOMPARE(S::gpsxtra(lines("AT!GPSXTRADATAENABLE?")).value("validityHours").toInt(), 168);
    }

    void common3gppShapes()
    {
        // Sierra quotes the TAC and CI but adds an RAC field in +CEREG.
        const QVariantMap eps = Ec25Parsers::creg(lines("AT+CEREG?").value(0), true);
        QCOMPARE(eps.value("stat").toInt(), 5);
        QCOMPARE(eps.value("lacHex").toString(), QStringLiteral("1A2B"));
        QCOMPARE(eps.value("ciHex").toString(), QStringLiteral("1A2B301"));
        QCOMPARE(eps.value("act").toInt(), 7);
        // Unquoted addresses, zero placeholders dropped.
        const QVariantList addr = Ec25Parsers::cgpaddr(lines("AT+CGPADDR"));
        QCOMPARE(addr.at(0).toMap().value("addresses").toStringList(), QStringList({ "10.64.12.34" }));
        QVERIFY(addr.at(1).toMap().value("addresses").toStringList().isEmpty());
        QCOMPARE(Ec25Parsers::cgdcont(lines("AT+CGDCONT?")).at(1).toMap().value("address").toString(), QString());
    }

    void driverState()
    {
        const ModemProfile profile = ModemProfiles::byId(QStringLiteral("sierra-wp76"));
        QVERIFY(profile.isValid());
        const auto driver = createModemDriver(profile);
        QCOMPARE(driver->name(), QStringLiteral("sierra-wp76"));
        QCOMPARE(driver->euiccMethod(), QStringLiteral("csim"));
        QCOMPARE(driver->initCommands(), QStringList({ "AT!ENTERCND=\"A710\"" }));
        // The NMEA port streams only after this line (checked on the WP7607).
        QCOMPARE(profile.settings.value("nmeaStart").toString(), QStringLiteral("$GPS_START"));

        // Every command the driver polls has a recorded answer.
        for (const char *g : { "identity", "sim", "config", "fast", "medium", "packet", "slow", "gnss" })
            for (const DriverStep &step : driver->steps(QLatin1String(g)))
                QVERIFY2(m_at.contains(step.command.toUpper()), qPrintable(step.command));

        const ModemState s = runGroups(*driver, { "identity", "sim", "config", "fast", "medium", "slow", "gnss" });
        QCOMPARE(s.identity.value("manufacturer").toString(), QStringLiteral("Sierra Wireless, Incorporated"));
        QCOMPARE(s.identity.value("model").toString(), QStringLiteral("WP7607"));
        QCOMPARE(s.identity.value("imei").toString(), QStringLiteral("354000000000017"));
        QCOMPARE(s.identity.value("sku").toString(), QStringLiteral("1103511"));
        QCOMPARE(s.identity.value("hwRevision").toString(), QStringLiteral("0.3"));
        QCOMPARE(s.identity.value("carrier").toString(), QStringLiteral("GENERIC"));

        QCOMPARE(s.sim.value("state").toString(), QStringLiteral("READY"));
        QCOMPARE(s.sim.value("iccid").toString(), QStringLiteral("8988211000000000003"));
        QCOMPARE(s.sim.value("eid").toString(), QStringLiteral("89049032123451234512345678901235"));
        QCOMPARE(s.uicc.value("eid").toString(), QStringLiteral("89049032123451234512345678901235"));
        QCOMPARE(s.sim.value("pin1").toInt(), 3);
        QCOMPARE(s.sim.value("imsi").toString(), QStringLiteral("001010123456789"));

        QCOMPARE(s.radioConfig.value("ratMode").toString(), QStringLiteral("00"));
        QCOMPARE(s.radioConfig.value("ratModes").toList().size(), 8);
        QCOMPARE(s.radioConfig.value("bandPresets").toList().size(), 8);
        QCOMPARE(s.radioConfig.value("band").toMap().value("presetIndex").toString(), QStringLiteral("00"));
        QCOMPARE(s.network.value("cfun").toInt(), 1);
        QCOMPARE(s.network.value("registered").toBool(), true);
        QCOMPARE(s.network.value("roaming").toBool(), true);
        QCOMPARE(s.network.value("operator").toString(), QStringLiteral("SimNet"));

        QVERIFY(s.signalSampled);
        QCOMPARE(s.signal.value("rsrp").toInt(), -113);
        QCOMPARE(s.serving.value("pci").toInt(), 114);
        QCOMPARE(s.serving.value("earfcn").toInt(), 2825);
        QCOMPARE(s.serving.value("rsrp").toInt(), -113); // live level from GSTATUS kept over LTEINFO
        QCOMPARE(s.serving.value("emmState").toString(), QStringLiteral("Registered"));
        QCOMPARE(s.neighbours.size(), 8);

        const QVariantList contexts = Common3gpp::mergeContexts(s.packet);
        QCOMPARE(contexts.size(), 4);
        QCOMPARE(contexts.at(0).toMap().value("active").toBool(), true);
        QCOMPARE(contexts.at(0).toMap().value("addresses").toStringList(), QStringList({ "10.64.12.34" }));
        QCOMPARE(contexts.at(0).toMap().value("dynamic").toMap().value("dns1").toString(), QStringLiteral("8.8.8.8"));

        QVERIFY(s.tempSampled);
        QCOMPARE(s.health.value("temps").toList().value(0).toMap().value("celsius").toInt(), 33);
        QCOMPARE(s.health.value("millivolts").toInt(), 4185);
        QCOMPARE(s.gnssEngine.value("known").toBool(), true);
        QCOMPARE(s.gnssEngine.value("on").toBool(), false);
        QCOMPARE(s.gnssEngine.value("autostart").toInt(), 2);

        const QVariantMap caps = driver->capabilities(s);
        QCOMPARE(caps.value("bandEditor").toString(), QStringLiteral("presets"));
        QCOMPARE(caps.value("gnss").toString(), QStringLiteral("sierra"));
        QCOMPARE(caps.value("ratModes").toList().size(), 8);
        QCOMPARE(caps.value("cellLock").toBool(), false);
        QCOMPARE(caps.value("modulePing").toBool(), false);
        QCOMPARE(caps.value("legatoHost").toString(), QStringLiteral("192.168.2.2"));
    }

    void driverActions()
    {
        const auto driver = createModemDriver(ModemProfiles::byId(QStringLiteral("sierra-wp76")));
        const ModemState s;
        auto cmds = [&](const char *action, const QVariantMap &args = {}) {
            return driver->actionCommands(QLatin1String(action), args, s);
        };
        QCOMPARE(cmds("ratMode", { { "value", "06" } }), QStringList({ "AT!SELRAT=06" }));
        QVERIFY(cmds("ratMode", { { "value", "6;AT+CFUN=0" } }).isEmpty());
        QCOMPARE(cmds("bandPreset", { { "value", "09" } }), QStringList({ "AT!BAND=09" }));
        QVERIFY(cmds("bandMasks", { { "gwMask", "0x0" }, { "lteMask", "0x1" } }).isEmpty());
        QCOMPARE(cmds("reboot"), QStringList({ "AT!RESET" }));
        QCOMPARE(cmds("cfun", { { "value", 4 } }), QStringList({ "AT+CFUN=4" }));
        QCOMPARE(cmds("gnssOn"), QStringList({ "?AT!GPSTRACK=1,255,50,1000,1" }));
        QCOMPARE(cmds("gnssOff"), QStringList({ "?AT!GPSEND=0" }));
        QCOMPARE(cmds("gnssColdStart"), QStringList({ "?AT!GPSEND=0", "AT!GPSCLRASSIST=1,1,1,1,1", "AT!GPSTRACK=1,255,50,1000,1" }));
        QCOMPARE(cmds("gnssConfig", { { "key", "autostart" }, { "value", "1" } }), QStringList({ "AT!GPSAUTOSTART=1" }));
        QVERIFY(cmds("gnssConfig", { { "key", "autostart" }, { "value", "7" } }).isEmpty());
        QVERIFY(cmds("cellLock", { { "earfcn", 2825 }, { "pci", 114 } }).isEmpty());
        QVERIFY(cmds("resetCounters").isEmpty());
    }

    void profiles()
    {
        QVERIFY(ModemProfiles::all().size() >= 3);
        QCOMPARE(ModemProfiles::findByUsb(QStringLiteral("1199"), QStringLiteral("68C0")).id, QStringLiteral("sierra-wp76"));
        QCOMPARE(ModemProfiles::findByUsb(QStringLiteral("2c7c"), QStringLiteral("0125")).id, QStringLiteral("quectel-ec25"));
        QVERIFY(!ModemProfiles::findByUsb(QStringLiteral("046d"), QStringLiteral("c52b")).isValid());

        const QString sierraAti = m_at.value(QStringLiteral("ATI")).lines.join(u'\n');
        QString reason;
        QCOMPARE(ModemProfiles::resolve({}, {}, sierraAti, {}, &reason).id, QStringLiteral("sierra-wp76"));
        QCOMPARE(reason, QStringLiteral("model"));
        QCOMPARE(ModemProfiles::resolve({}, {}, QStringLiteral("Quectel\nEC25\nRevision: EC25EFAR08A07M4G"), {}, &reason).id,
                 QStringLiteral("quectel-ec25"));
        QCOMPARE(ModemProfiles::resolve(QStringLiteral("1199"), QStringLiteral("68c0"), QString(), {}, &reason).id,
                 QStringLiteral("sierra-wp76"));
        QCOMPARE(reason, QStringLiteral("usb"));
        QCOMPARE(ModemProfiles::resolve({}, {}, QStringLiteral("ACME\nX1"), {}, &reason).driver, QStringLiteral("generic"));
        QCOMPARE(reason, QStringLiteral("fallback"));
        QCOMPARE(ModemProfiles::resolve(QStringLiteral("1199"), QStringLiteral("68c0"), sierraAti,
                                        QStringLiteral("generic-3gpp"), &reason).id, QStringLiteral("generic-3gpp"));
        QCOMPARE(reason, QStringLiteral("forced"));
    }

    void userOverrides()
    {
        QTemporaryDir user;
        QVERIFY(user.isValid());
        auto write = [&](const QString &name, const QVariantMap &json) {
            QFile f(user.filePath(name));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(QJsonDocument::fromVariant(json).toJson());
        };
        // Change one setting of a bundled profile; add a sibling module.
        write(QStringLiteral("sierra-wp76.json"), { { "id", "sierra-wp76" }, { "settings", QVariantMap{ { "cndPassword", "B123" } } } });
        write(QStringLiteral("wp7702.json"), { { "id", "sierra-wp7702" }, { "driver", "sierra-wp76" }, { "vendor", "Sierra Wireless" },
                                               { "name", "WP7702" },
                                               { "usb", QVariantList{ QVariantMap{ { "vid", "1199" }, { "pid", "68C1" } } } },
                                               { "ports", QVariantMap{ { "at", 3 }, { "nmea", 2 } } } });
        const QList<ModemProfile> all = ModemProfiles::load({ QStringLiteral(":/qmodem/modems"), user.path() });
        auto find = [&](const QString &id) {
            for (const ModemProfile &p : all)
                if (p.id == id) return p;
            return ModemProfile();
        };
        const ModemProfile wp76 = find(QStringLiteral("sierra-wp76"));
        QCOMPARE(wp76.source, QStringLiteral("bundled+user"));
        QCOMPARE(wp76.settings.value("cndPassword").toString(), QStringLiteral("B123"));
        QCOMPARE(wp76.settings.value("legatoHost").toString(), QStringLiteral("192.168.2.2")); // kept
        QCOMPARE(wp76.interfaceFor(QStringLiteral("at")), 3);
        QCOMPARE(createModemDriver(wp76)->initCommands(), QStringList({ "AT!ENTERCND=\"B123\"" }));

        const ModemProfile wp77 = find(QStringLiteral("sierra-wp7702"));
        QCOMPARE(wp77.source, QStringLiteral("user"));
        QVERIFY(wp77.matchesUsb(QStringLiteral("1199"), QStringLiteral("68c1")));
        QCOMPARE(createModemDriver(wp77)->name(), QStringLiteral("sierra-wp76"));
        QCOMPARE(wp77.interfaceFor(QStringLiteral("qmi")), -1);
    }

    void csimHelpers()
    {
        QCOMPARE(Euicc::withChannel(Euicc::getEidApdu(), 1), QStringLiteral("81E2910006BF3E035C015A"));
        QCOMPARE(Euicc::withChannel(Euicc::getResponseApdu(0x15), 2), QStringLiteral("02C0000015"));
        QCOMPARE(Euicc::withChannel(Euicc::getEidApdu(), 4), QStringLiteral("C0E2910006BF3E035C015A")); // further interindustry
        QVERIFY(Euicc::withChannel(Euicc::getEidApdu(), 20).isEmpty());
        QCOMPARE(Euicc::manageChannelCloseApdu(2), QStringLiteral("0070800200"));
        QCOMPARE(Euicc::selectAidApdu(QString::fromLatin1(Euicc::IsdrAid)),
                 QStringLiteral("00A4040010A0000005591010FFFFFFFF8900000100"));
    }
};

QTEST_GUILESS_MAIN(TstSierra)
#include "tst_sierra.moc"
