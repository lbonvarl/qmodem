#include "at/AtParse.h"
#include "controller/GnssController.h"
#include "controller/ModemController.h"
#include "library/CommandLibrary.h"
#include "modems/NordicNrf91Driver.h"
#include "nordic/NordicParsers.h"
#include "serial/Cmux.h"
#include "serial/PipePort.h"
#include "serial/Pty.h"
#include "serial/SerialPort.h"
#include "util/Settings.h"

#include <QElapsedTimer>
#include <QJsonDocument>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#ifndef Q_OS_WIN
#include <unistd.h>
#endif

namespace N = NordicParsers;

class TstNordic : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase()
    {
        QVERIFY(home.isValid());
        qputenv("XDG_CONFIG_HOME", home.filePath("config").toLocal8Bit());
        qputenv("XDG_STATE_HOME", home.filePath("state").toLocal8Bit());
        QStandardPaths::setTestModeEnabled(false);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, home.filePath("config"));
    }

    void cleanup()
    {
        sim.kill();
        if (sim.state() != QProcess::NotRunning) sim.waitForFinished(2000);
    }

    void prefixes()
    {
        QCOMPARE(AtParse::prefixOf("%XMONITOR: 0"), QStringLiteral("%XMONITOR"));
        QCOMPARE(AtParse::responsePrefixFor("at#xgps?"), QStringLiteral("#XGPS"));
        QCOMPARE(AtParse::fields("%XBANDLOCK: \"1000\",\"\",\"\""), QStringList({ "1000", "", "" }));
        CommandLibrary lib;
        lib.loadDefaults();
        QCOMPARE(CommandLibrary::vendorOf("AT%XMONITOR"), QStringLiteral("nordic"));
        QCOMPARE(CommandLibrary::vendorOf("AT#XGPS?"), QStringLiteral("nordic-slm"));
        QCOMPARE(lib.classify("AT#XRESET").value("risk").toString(), QStringLiteral("!"));
        QCOMPARE(lib.classify("AT%XBANDLOCK=0").value("risk").toString(), QStringLiteral("!"));
        QCOMPARE(lib.classify("AT%NCELLMEAS").value("risk").toString(), QStringLiteral("R"));
    }

    void radioParsers()
    {
        const auto m = N::monitor({ "%XMONITOR: 5,\"SimNet\",\"Sim\",\"00101\",\"1A2B\",9,3,\"01A2B301\",114,1501,40,33,\"0010\",\"00000101\",\"00100001\",\"00000000\"" });
        QVERIFY(m.value("registered").toBool());
        QVERIFY(m.value("roaming").toBool());
        const auto s = m.value("serving").toMap();
        QCOMPARE(s.value("rat").toString(), QStringLiteral("NB-IoT"));
        QCOMPARE(s.value("rsrp").toDouble(), -101.0);
        QCOMPARE(s.value("sinr").toDouble(), 8.0);
        QCOMPARE(s.value("dlMHz").toDouble(), 1835.1);
        QCOMPARE(s.value("enbId").toInt(), 0x1A2B3);
        QCOMPARE(s.value("sector").toInt(), 1);
        QCOMPARE(m.value("tauSeconds").toInt(), 3600);
        QCOMPARE(m.value("activeTimeSeconds").toInt(), 10);
        QCOMPARE(N::cesq({ "+CESQ: 99,99,255,255,18,40" }).value("rsrq").toDouble(), -11.0);
        QVERIFY(N::cesq({ "+CESQ: 99,99,255,255,255,255" }).isEmpty());
        QVERIFY(N::monitor({ "%XMONITOR: 0" }).value("serving").toMap().isEmpty());
        QVERIFY(N::monitor({ "%XMONITOR: nonsense" }).isEmpty());
        const auto unknown = N::monitor({ "%XMONITOR: 1,\"\",\"\",\"00101\",\"1A2B\",7,3,\"01A2B301\",114,1501,255,127" });
        QVERIFY(!unknown.value("signal").toMap().contains("rsrp"));
        QVERIFY(!unknown.value("signal").toMap().contains("sinr"));
        QCOMPARE(N::connectivityStats({ "%XCONNSTAT: 2,3,45,60,708,650" }).value("sent").toLongLong(), 45000LL);
        QVERIFY(N::connectivityStats({ "%XCONNSTAT: 2,3,-1,60,708,650" }).isEmpty());
        QCOMPARE(N::monitor({ "%XMONITOR: 1,\"\",\"\",\"00101\",\"1A2B\",7,85,\"01A2B301\",114,70366,40,33" })
            .value("serving").toMap().value("dlMHz").toDouble(), 728.0);

        // NB-IoT in RRC idle (mfw 2.0.4): no names, no PCI/EARFCN/RSRP/SNR. An empty
        // name must not hide the operator +COPS reported.
        const auto idle = N::monitor({ "%XMONITOR: 5,\"\",\"\",\"00101\",\"1A2B\",9,20,\"01A2B301\",,,,,\"\",\"00010000\",\"11100000\",\"01001000\"" });
        QVERIFY(idle.value("registered").toBool());
        QVERIFY(!idle.contains("operator"));
        QCOMPARE(idle.value("serving").toMap().value("band").toInt(), 20);
        QVERIFY(!idle.value("serving").toMap().contains("rsrp"));

        // %CONEVAL measures in RRC idle too.
        const auto c = N::coneval({ "%CONEVAL: 0,0,8,55,24,30,\"01A2B301\",\"00101\",248,6246,20,0,0,-1,1,8,113" });
        QCOMPARE(c.value("state").toString(), QStringLiteral("Idle"));
        QCOMPARE(c.value("rsrp").toDouble(), -86.0);
        QCOMPARE(c.value("rsrq").toDouble(), -8.0);
        QCOMPARE(c.value("sinr").toDouble(), 5.0);
        QCOMPARE(c.value("pci").toInt(), 248);
        QCOMPARE(c.value("earfcn").toInt(), 6246);
        QCOMPARE(c.value("band").toInt(), 20);
        QCOMPARE(c.value("energyEstimate").toInt(), 8);
        QCOMPARE(c.value("ceLevel").toInt(), 0);
        QCOMPARE(c.value("pathLoss").toInt(), 113);
        QCOMPARE(N::coneval({ "%CONEVAL: 0,1,7,20,0,10,\"01A2B301\",\"00101\",248,6246,20,0,2,23,8,32,140" }).value("state").toString(), QStringLiteral("Connected"));
        QVERIFY(N::coneval({ "%CONEVAL: 4" }).isEmpty()); // busy, e.g. GNSS
        QVERIFY(N::coneval({ "%CONEVAL: nonsense" }).isEmpty());
        QCOMPARE(N::edrxDynamicText({ "+CEDRXRDP: 5,\"\",\"\",\"\"" }), QStringLiteral("not in use"));
        QCOMPARE(N::edrxDynamicText({ "+CEDRXRDP: 5,\"0010\",\"\",\"\"" }), QStringLiteral("NB-IoT · requested 0010"));
    }

    void neighbours()
    {
        const auto m = N::cells({ "%NCELLMEAS: 0,\"01A2B301\",\"00101\",\"1A2B\",65535,1501,114,40,18,10000,1501,211,35,16,0,6300,417,45,20,184,0" });
        const auto n = m.value("neighbours").toList();
        QCOMPARE(n.size(), 2);
        QCOMPARE(n[0].toMap().value("rsrp").toDouble(), -106.0);
        QCOMPARE(n[0].toMap().value("rsrq").toDouble(), -12.0);
        QCOMPARE(n[0].toMap().value("kind").toString(), QStringLiteral("intra"));
        QCOMPARE(n[1].toMap().value("kind").toString(), QStringLiteral("inter"));
        QVERIFY(N::cells({ "%NCELLMEAS: 1" }).value("neighbours").toList().isEmpty());
        QVERIFY(!m.value("serving").toMap().contains("timingAdvance")); // 65535: not valid
        // Extended ranges: RSRP -17..97, RSRQ -30..46 (strong cells, coverage enhancement).
        const auto x = N::cells({ "%NCELLMEAS: 0,\"01A2B301\",\"00101\",\"1A2B\",12,1501,114,-5,40,10000,1501,211,0,-3,0" });
        QCOMPARE(x.value("serving").toMap().value("timingAdvance").toInt(), 12);
        QCOMPARE(x.value("serving").toMap().value("rsrp").toDouble(), -145.0);
        QCOMPARE(x.value("serving").toMap().value("rsrq").toDouble(), 0.0);
        QCOMPARE(x.value("neighbours").toList().value(0).toMap().value("rsrq").toDouble(), -21.0);
    }

    // The fast poll on a Thingy:91 X in NB-IoT RRC idle (mfw 2.0.4, Serial Modem 1.0.1):
    // %XMONITOR and +CESQ have no measurements, %CONEVAL does. The values and the RRC
    // state survive the next poll.
    void idleFastPoll()
    {
        NordicNrf91Driver driver(ModemProfiles::byId("nordic-nrf9151"));
        const QHash<QString, QString> answers{
            { "AT%XMONITOR", "%XMONITOR: 5,\"\",\"\",\"00101\",\"1A2B\",9,20,\"01A2B301\",,,,,\"\",\"00010000\",\"11100000\",\"01001000\"" },
            { "AT+CESQ", "+CESQ: 99,99,255,255,255,255" },
            { "AT%CONEVAL", "%CONEVAL: 0,0,8,55,24,30,\"01A2B301\",\"00101\",248,6246,20,0,0,-1,1,8,113" },
            { "AT+CSQ", "+CSQ: 99,99" } };
        ModemState s;
        s.network.insert("operator", "00101"); // from +COPS
        s.serving.insert("state", "Idle");     // from +CSCON
        for (int poll = 0; poll < 2; ++poll) {
            for (const DriverStep &step : driver.steps("fast")) {
                QVERIFY2(answers.contains(step.command), qPrintable(step.command));
                AtResult r;
                r.status = AtResult::Status::Ok;
                r.lines = { answers.value(step.command) };
                if (step.apply) step.apply(r, s);
            }
            QCOMPARE(s.network.value("operator").toString(), QStringLiteral("00101"));
            QCOMPARE(s.serving.value("rsrp").toDouble(), -86.0);
            QCOMPARE(s.serving.value("rsrq").toDouble(), -8.0);
            QCOMPARE(s.serving.value("sinr").toDouble(), 5.0);
            QCOMPARE(s.signal.value("rsrp").toDouble(), -86.0);
            QCOMPARE(s.serving.value("pci").toInt(), 248);
            QCOMPARE(s.serving.value("earfcn").toInt(), 6246);
            QCOMPARE(s.serving.value("band").toInt(), 20);
            QCOMPARE(s.serving.value("state").toString(), QStringLiteral("Idle"));
            QCOMPARE(s.serving.value("ciHex").toString(), QStringLiteral("01A2B301"));
        }
        driver.applyUrc("+CSCON: 1", s);
        QCOMPARE(s.serving.value("state").toString(), QStringLiteral("Connected"));
    }

    // +CPINR sometimes answers +CME ERROR: 0 on a ready card (mfw 2.0.4): the slow poll
    // asks again while the retries are unknown, and not once they are.
    void pinRetriesRetried()
    {
        NordicNrf91Driver driver(ModemProfiles::byId("nordic-nrf9151"));
        auto slowAsks = [&driver](const ModemState &s) {
            int n = 0;
            for (const DriverStep &step : driver.steps("slow"))
                if (step.command.startsWith("AT+CPINR") && (!step.shouldRun || step.shouldRun(s))) ++n;
            return n;
        };
        ModemState s;
        s.sim = { { "ready", true } };
        QCOMPARE(slowAsks(s), 2);
        s.sim.insert("pin1", 3);
        s.sim.insert("puk1", 10);
        QCOMPARE(slowAsks(s), 0);
        s.sim = { { "ready", false } };
        QCOMPARE(slowAsks(s), 0);
    }

    void masksAndModes()
    {
        const QVariantList bands{ 1, 3, 65, 66, 85 };
        const auto mask = N::bandMask(bands);
        QCOMPARE(mask.size(), 85);
        QCOMPARE(N::bandsFromMask(mask), bands);
        QVERIFY(N::bandMask({ 0 }).isEmpty());
        QVERIFY(N::bandMask({ 89 }).isEmpty());
        QVERIFY(N::bandMask({ 1.5 }).isEmpty());
        QVERIFY(N::bandMask({ true }).isEmpty());
        QVERIFY(N::bandsFromMask("10x1").isEmpty());
        const auto lock = N::bandLock({ "%XBANDLOCK: \"101\",\"100\",\"\"" }, { 1, 3, 65 });
        QCOMPARE(lock.value("lteBands").toList(), QVariantList{ 3 });
        // mfw 2.0.4 answers six fields.
        const auto none = N::bandLock({ "%XBANDLOCK: \"\",\"\",\"\",\"\",\"\",\"\"" }, { 1, 3, 65 });
        QCOMPARE(none.value("lteBands").toList(), QVariantList({ 1, 3, 65 }));
        QCOMPARE(none.value("runtimeMask").toString(), QString());
        const auto perRat = N::bandLock({ "%XBANDLOCK: \"\",\"100\",\"\",\"\",\"\",\"\"" }, { 1, 3, 65 });
        QCOMPARE(perRat.value("lteBands").toList(), QVariantList{ 3 });
        QVERIFY(N::bandLock({ "%XBANDLOCK: \"\",\"\",\"\",\"\",\"\",\"\",\"\"" }, { 1 }).isEmpty());
        QCOMPARE(N::systemMode({ "%XSYSTEMMODE: 1,1,1,4" }).value("ratMode").toString(), QStringLiteral("prefer-4"));
        QCOMPARE(N::systemMode({ "%XSYSTEMMODE: 0,0,1,0" }).value("ratMode").toString(), QStringLiteral("gnss-only"));
        QVERIFY(N::systemMode({ "%XSYSTEMMODE: 1,1,1,99" }).isEmpty());
        QCOMPARE(N::timerSeconds("11100000", true), -1);
        QCOMPARE(N::timerSeconds("bad", false), -1);
    }

    void gnssParsers()
    {
        const QString pvt = "#XGPS: 48.858370,2.294480,82.0,5.0,1.0,90.0,\"2026-10-04 12:30:00\"";
        const auto m = N::gpsFix(pvt);
        QVERIFY(m.value("hasFix").toBool());
        QCOMPARE(m.value("speedKmh").toDouble(), 3.6);
        QCOMPARE(m.value("altitudeReference").toString(), QStringLiteral("WGS-84 ellipsoid"));
        QVERIFY(N::gpsStatus({ pvt }).isEmpty());
        QVERIFY(N::gpsStatus({ "#XGPS: 1,4" }).value("on").toBool());
        QVERIFY(!N::gpsStatus({ "#XGPS: 1,0" }).value("on").toBool());
        QVERIFY(N::gpsFix(QString(pvt).replace("48.858370", "148.858370")).isEmpty());
        QVERIFY(N::gpsFix(QString(pvt).replace("82.0", "nan")).isEmpty());
        QCOMPARE(N::gpsFix(QString(pvt).replace("#XGPS:", "#XGNSSPOS:")), m);
        QVERIFY(N::gpsStatus({ "#XGNSS: 0,0" }).value("known").toBool());
        const auto suspended = N::gpsStatus({ "#XGNSS: 0,1" });
        QVERIFY(!suspended.value("on").toBool());
        QVERIFY(suspended.value("sessionActive").toBool());
    }

    void simInitialization()
    {
        QVERIFY(N::simStatus({ "%XSIM: 1" }).value("initialized").toBool());
        QCOMPARE(N::simStatus({ "%XSIM: 0,1" }).value("text").toString(), QStringLiteral("SIM PIN"));
        QVERIFY(!N::simStatus({ "%XSIM: 0,12" }).value("initialized").toBool());
        for (const QString bad : { "%XSIM: bad", "%XSIM: 2", "%XSIM: 0,99", "%XSIM: 0,bad" })
            QVERIFY(N::simStatus({ bad }).isEmpty());
        NordicNrf91Driver driver(ModemProfiles::byId("nordic-nrf9151"));
        ModemState s;
        s.sim = { { "state", "READY" }, { "ready", true }, { "iccid", "old card" }, { "pin1", 3 } };
        driver.applyUrc("%XSIM: 0,9", s);
        QCOMPARE(s.sim.value("state").toString(), QStringLiteral("SIM card failure"));
        QVERIFY(!s.sim.value("ready").toBool());
        QVERIFY(!s.sim.contains("iccid"));
        QVERIFY(!s.sim.contains("pin1"));
    }

    void coldBootSimAndGnss()
    {
        startSim({ "--model", "nrf9151-sm", "--cold-boot", "--fix-delay", "30" });
        Settings settings;
        settings.setReadOnly(true);
        ModemController modem(&settings);
        GnssController gnss;
        gnss.setInBand(true);
        connect(&modem, &ModemController::gnssEngineStarted, &gnss, &GnssController::engineStarted);
        modem.setPortOverrides(at, {});
        modem.start();
        QTRY_VERIFY_WITH_TIMEOUT(modem.sim().contains("init"), 5000);
        QCOMPARE(modem.sim().value("state").toString(), QStringLiteral("SIM powered off"));
        QVERIFY(!modem.sim().value("ready").toBool());
        QVERIFY(!modem.sim().contains("iccid"));
        QTRY_VERIFY_WITH_TIMEOUT(modem.gnssEngine().value("supported").toBool(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(modem.transport().value("state").toString(), QStringLiteral("cmux"), 5000);
        QSignalSpy finished(&modem, &ModemController::actionFinished);
        modem.initializeSim();
        QCOMPARE(finished.count(), 1);
        QVERIFY(!finished[0][1].toBool());
        QCOMPARE(modem.network().value("cfun").toInt(), 0);

        settings.setReadOnly(false);
        modem.setGnssEnabled(true);
        QTRY_VERIFY_WITH_TIMEOUT(modem.gnssEngine().value("on").toBool(), 5000);
        QVERIFY(gnss.waitingForFix());
        QVERIFY(!gnss.receiving()); // PVT-only firmware emits nothing until a fix.
        QTRY_COMPARE_WITH_TIMEOUT(modem.network().value("cfun").toInt(), 31, 5000);
        QVERIFY(!modem.sim().value("ready").toBool()); // GNSS activation does not power the SIM.

        modem.initializeSim();
        QTRY_VERIFY_WITH_TIMEOUT(modem.sim().value("ready").toBool(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!modem.sim().value("iccid").toString().isEmpty(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!modem.sim().value("imsi").toString().isEmpty(), 5000);
        QVERIFY(modem.gnssEngine().value("on").toBool());
        QVERIFY(!modem.network().value("registered").toBool()); // UICC activation does not attach LTE.

        modem.setFunctionality(0);
        QTRY_COMPARE_WITH_TIMEOUT(modem.sim().value("state").toString(), QStringLiteral("SIM powered off"), 5000);
        QVERIFY(!modem.sim().contains("iccid"));
        QVERIFY(!modem.sim().contains("imsi"));
        QTRY_VERIFY_WITH_TIMEOUT(!modem.gnssEngine().value("on").toBool(), 5000);
        QVERIFY(modem.gnssEngine().value("sessionActive").toBool());
        // Nordic keeps the application's session after CFUN=0. Starting it again
        // would fail as already running; re-enable the service to resume it.
        finished.clear();
        modem.setGnssEnabled(true);
        QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(), 5000);
        QVERIFY2(finished.last()[1].toBool(), qPrintable(finished.last()[2].toString()));
        QTRY_VERIFY_WITH_TIMEOUT(modem.gnssEngine().value("on").toBool(), 5000);
        modem.setFunctionality(0);
        QTRY_VERIFY_WITH_TIMEOUT(!modem.gnssEngine().value("on").toBool(), 5000);
        finished.clear();
        modem.gnssColdStart();
        QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(), 5000);
        QVERIFY2(finished.last()[1].toBool(), qPrintable(finished.last()[2].toString()));
        QTRY_VERIFY_WITH_TIMEOUT(modem.gnssEngine().value("on").toBool(), 5000);
        modem.setGnssEnabled(false);
        QTRY_VERIFY_WITH_TIMEOUT(!modem.gnssEngine().value("sessionActive").toBool(), 5000);
        modem.setFunctionality(1);
        QTRY_VERIFY_WITH_TIMEOUT(modem.sim().value("ready").toBool(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!modem.sim().value("iccid").toString().isEmpty(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!modem.sim().value("imsi").toString().isEmpty(), 5000);
        modem.shutdown();
    }

    void driverActions()
    {
        const auto p = ModemProfiles::byId("nordic-nrf9151");
        QVERIFY(p.isValid());
        QCOMPARE(ModemProfiles::resolve({}, {}, "+CGMM: nRF9151").id, p.id);
        NordicNrf91Driver driver(p);
        ModemState s;
        s.network.insert("cfun", 1);
        s.radioConfig = N::systemMode({ "%XSYSTEMMODE: 1,0,1,0" });
        const auto action = driver.actionCommands("lteBands", { { "bands", QVariantList{ 3, 65, 85 } } }, s);
        QCOMPARE(action.first(), QStringLiteral("AT+CFUN=4"));
        QCOMPARE(action.last(), QStringLiteral("AT+CFUN=1"));
        QVERIFY(action[1].contains(N::bandMask({ 3, 65, 85 })));
        const auto mode = driver.actionCommands("ratMode", { { "value", "nb-iot" } }, s);
        QCOMPARE(mode[1], QStringLiteral("AT%XSYSTEMMODE=0,1,1,0"));
        QVERIFY(driver.actionCommands("gnssOn", {}, s).isEmpty());
        QVERIFY(driver.actionCommands("reboot", {}, s).isEmpty());
        QCOMPARE(driver.actionRecoveryCommand("lteBands", s), QStringLiteral("AT+CFUN=1"));
        s.radioConfig.insert("band", N::bandLock({ "%XBANDLOCK: \"101\",\"\",\"\"" }, { 1, 3, 85 }));
        QVERIFY(driver.actionCommands("lteBands", { { "bands", QVariantList{ 85 } } }, s).isEmpty());
    }

    void plainTransportOptOut()
    {
        startSim({ "--model", "nrf9151-sm" });
        Settings settings; settings.setCmuxEnabled(false);
        ModemController modem(&settings); modem.setPortOverrides(at, {}); modem.start();
        QTRY_VERIFY_WITH_TIMEOUT(modem.capabilities().value("cmux").toBool(), 5000);
        QCOMPARE(modem.transport().value("state").toString(), QStringLiteral("plain"));
        modem.shutdown(); settings.setCmuxEnabled(true);
    }

    void edrxReadAndDynamic()
    {
        const NordicNrf91Driver driver(ModemProfiles::byId(QStringLiteral("nordic-nrf9151")));
        ModemState s;
        AtResult r; r.status = AtResult::Status::Ok;
        r.lines = { QStringLiteral("+CEDRXS: 4,\"0010\""), QStringLiteral("+CEDRXS: 5,\"0101\"") };
        for (const char *group : { "config", "slow", "medium" })
            for (const DriverStep &step : driver.steps(QLatin1String(group)))
                if (step.command == QLatin1String("AT+CEDRXS?")) step.apply(r, s);
        const QVariantList rows = s.radioConfig.value("edrx").toList();
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows.at(0).toMap().value("act").toInt(), 4);
        QCOMPARE(rows.at(0).toMap().value("bits").toString(), QStringLiteral("0010"));

        QCOMPARE(N::edrxDynamicText({ QStringLiteral("+CEDRXRDP: 4,\"0010\",\"0010\",\"0000\"") }),
                 QStringLiteral("LTE-M · requested 0010 · network 0010 · paging window 0000"));
        QCOMPARE(N::edrxDynamicText({ QStringLiteral("+CEDRXRDP: 0") }), QStringLiteral("not in use"));
    }

    void changingGnssSourceClearsSky()
    {
        GnssController gnss;
        const QString body = QStringLiteral("GPGSV,1,1,01,12,25,216,43");
        quint8 checksum = 0;
        for (QChar c : body) checksum ^= quint8(c.toLatin1());
        const QString line = QStringLiteral("$%1*%2").arg(body, QString::number(checksum, 16).rightJustified(2, u'0').toUpper());
        gnss.feedLine(line);
        QTRY_COMPARE(gnss.satellitesInView(), 1);
        gnss.feedLine(line); // Pending decoder publication must also be cancelled.
        gnss.setInBand(true);
        QVERIFY(gnss.satellites().isEmpty());
        gnss.feedFix(N::gpsFix("#XGNSSPOS: 48.858370,2.294480,82.0,5.0,1.0,90.0,\"2026-10-04 12:30:00\""));
        QTest::qWait(300);
        QVERIFY(gnss.fix().value("hasFix").toBool());
        QVERIFY(gnss.satellites().isEmpty());
        gnss.stop();
    }

    void session_data()
    {
        QTest::addColumn<QString>("model");
        QTest::addColumn<bool>("slm");
        QTest::newRow("SLM") << "nrf9151" << true;
        QTest::newRow("Serial Modem") << "nrf9151-sm" << true;
        QTest::newRow("AT Client") << "nrf9151-at" << false;
    }

    void session()
    {
        QFETCH(QString, model);
        QFETCH(bool, slm);
        startSim({ "--model", model, "--fix-delay", "1" });
        Settings settings;
        settings.setReadOnly(true);
        settings.setPollFastMs(1000);
        ModemController modem(&settings);
        GnssController gnss;
        gnss.setInBand(true);
        connect(&modem, &ModemController::gnssFixReceived, &gnss, &GnssController::feedFix);
        connect(&modem, &ModemController::gnssEngineStarted, &gnss, &GnssController::engineStarted);
        modem.setPortOverrides(at, {});
        modem.start();
        QTRY_VERIFY_WITH_TIMEOUT(modem.ready(), 6000); // ATI/ATE0 rejected; CGMM fallback.
        QCOMPARE(modem.profile().value("id").toString(), QStringLiteral("nordic-nrf9151"));
        QTRY_COMPARE_WITH_TIMEOUT(modem.identity().value("model").toString(), QStringLiteral("nRF9151"), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(modem.radioConfig().contains("band"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(modem.neighbours().size(), 2, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(modem.sim().value("pin1").toInt(), 3, 5000); // +CPINR per code
        QCOMPARE(modem.sim().value("puk1").toInt(), 10);
        QTRY_COMPARE_WITH_TIMEOUT(modem.serving().value("state").toString(), QStringLiteral("Idle"), 5000); // %CONEVAL
        QTRY_VERIFY_WITH_TIMEOUT(modem.gnssEngine().contains("supported"), 5000);
        if (model == "nrf9151-sm") {
            QTRY_COMPARE_WITH_TIMEOUT(modem.transport().value("state").toString(), QStringLiteral("cmux"), 5000);
#ifdef Q_OS_WIN
            QVERIFY(modem.transport().value("pppPort").toString().isEmpty()); // no PPP channel there
#else
            QVERIFY(!modem.transport().value("pppPort").toString().isEmpty());
#endif
        }
        QTRY_COMPARE_WITH_TIMEOUT(modem.capabilities().value("gnss").toString(), slm ? QStringLiteral("nordic-slm") : QString(), 5000);
        if (slm) QCOMPARE(modem.gnssEngine().value("command").toString(), model == "nrf9151-sm" ? QStringLiteral("AT#XGNSS") : QStringLiteral("AT#XGPS"));
        QCOMPARE(modem.capabilities().value("modulePing").toBool(), slm);
        QTRY_VERIFY_WITH_TIMEOUT(modem.health().value("maxTemp").toInt() > 20, 5000);
        QCOMPARE(modem.packet().value("counters").toMap().value("received").toLongLong(), 60000LL);
        QTRY_VERIFY_WITH_TIMEOUT(modem.rsrpSeries()->count() > 1, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(modem.rssiSeries()->count() > 0, 5000);
        const auto bandBefore = modem.radioConfig().value("band").toMap();
        QSignalSpy finished(&modem, &ModemController::actionFinished);
        modem.setLteBands({ 3 });
        QCOMPARE(finished.count(), 1);
        QVERIFY(!finished[0][1].toBool());
        settings.setReadOnly(false);
        finished.clear();
        modem.setLteBands({ 3 });
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
        QVERIFY2(finished[0][1].toBool(), qPrintable(finished[0][2].toString()));
        QTRY_COMPARE_WITH_TIMEOUT(modem.radioConfig().value("band").toMap().value("lteBands").toList(), QVariantList{ 3 }, 5000);
        QCOMPARE(modem.radioConfig().value("band").toMap().value("permanentMask"), bandBefore.value("permanentMask"));
        modem.revertBands();
        QTRY_COMPARE_WITH_TIMEOUT(modem.radioConfig().value("band").toMap().value("lteBands").toList(), bandBefore.value("lteBands").toList(), 5000);
        modem.setRatMode("nb-iot");
        QTRY_COMPARE_WITH_TIMEOUT(modem.radioConfig().value("ratMode").toString(), QStringLiteral("nb-iot"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(modem.serving().value("rat").toString(), QStringLiteral("NB-IoT"), 5000);
        QCOMPARE(modem.network().value("cfun").toInt(), 1);
        modem.setPowerSaving(true, "00100001", "00000101");
        QTRY_COMPARE_WITH_TIMEOUT(modem.radioConfig().value("psm").toMap().value("mode").toInt(), 1, 5000);
        modem.setEdrx(true, 5, "0011");
        QTRY_COMPARE_WITH_TIMEOUT(modem.radioConfig().value("edrx").toList().value(0).toMap().value("bits").toString(), QStringLiteral("0011"), 5000);
        modem.activateContext(0, false);
        QTRY_VERIFY_WITH_TIMEOUT(!modem.packet().value("contexts").toList().value(0).toMap().value("active").toBool(), 5000);
        if (slm) {
            modem.ping("8.8.8.8", 3);
            QTRY_COMPARE_WITH_TIMEOUT(modem.diagnostics().value("ping").toMap().value("received").toInt(), 3, 5000);
            modem.dnsLookup("example.com");
            QTRY_VERIFY_WITH_TIMEOUT(modem.diagnostics().value("dns").toMap().value("ok").toBool(), 5000);
            modem.setGnssEnabled(true);
            QTRY_VERIFY_WITH_TIMEOUT(gnss.fix().value("hasFix").toBool(), 5000);
            QVERIFY(!gnss.track().isEmpty());
            QCOMPARE(gnss.source(), QStringLiteral("at"));
            QVERIFY(gnss.satellites().isEmpty()); // SLM PVT doesn't invent sky data.
            modem.gnssColdStart();
            QTRY_VERIFY_WITH_TIMEOUT(!modem.busyActions().contains("coldstart"), 5000);
        } else {
            finished.clear();
            modem.setGnssEnabled(true);
            QCOMPARE(finished.count(), 1);
            QVERIFY(!finished[0][1].toBool());
        }
        modem.readEuicc();
        QTRY_VERIFY_WITH_TIMEOUT(!modem.busyActions().contains("euicc"), 8000);
        QCOMPARE(modem.uicc().value("profiles").toList().size(), 2);
        QVERIFY(modem.openChannels().isEmpty());
        modem.shutdown();
    }

    void radioRecovery()
    {
        startSim({ "--model", "nrf9151", "--reject-bands" });
        Settings settings;
        settings.setReadOnly(false);
        ModemController modem(&settings);
        modem.setPortOverrides(at, {});
        modem.start();
        QTRY_VERIFY_WITH_TIMEOUT(modem.radioConfig().contains("band"), 7000);
        QSignalSpy finished(&modem, &ModemController::actionFinished);
        modem.setLteBands({ 3 });
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
        QVERIFY(!finished[0][1].toBool());
        modem.refresh("config");
        QTRY_COMPARE_WITH_TIMEOUT(modem.network().value("cfun").toInt(), 1, 5000);
        modem.shutdown();
    }

    // Quitting in the middle of a band change does not leave the radio off.
    void shutdownDuringBandChange()
    {
        startSim({ "--model", "nrf9151" });
        Settings settings;
        settings.setReadOnly(false);
        {
            ModemController modem(&settings);
            modem.setPortOverrides(at, {});
            modem.start();
            QTRY_VERIFY_WITH_TIMEOUT(modem.radioConfig().contains("band"), 7000);
            QTRY_COMPARE_WITH_TIMEOUT(modem.network().value("cfun").toInt(), 1, 5000);
            bool offline = false;
            connect(modem.engine(), &AtEngine::commandFinished, this, [&](const AtResult &r) {
                if (r.command == QLatin1String("AT+CFUN=4") && !offline) {
                    offline = true;
                    QTimer::singleShot(0, &modem, &ModemController::shutdown);
                }
            });
            modem.setLteBands({ 3 });
            QTRY_VERIFY_WITH_TIMEOUT(offline && !modem.engine()->isOpen(), 10000);
        }
        QProcess cli;
        cli.start(QStringLiteral(QMODEM_CTL_PATH), { "--port", at, "at", "AT+CFUN?" });
        QVERIFY(cli.waitForFinished(5000));
        QVERIFY(cli.readAllStandardOutput().contains("+CFUN: 1"));
    }

    void cliStatus()
    {
        startSim({ "--model", "nrf9151-at" });
        QProcess cli;
        cli.start(QStringLiteral(QMODEM_CTL_PATH), { "--port", at, "status" });
        QVERIFY(cli.waitForFinished(15000));
        QCOMPARE(cli.exitCode(), 0);
        const auto json = QJsonDocument::fromJson(cli.readAllStandardOutput()).object();
        QCOMPARE(json.value("profile").toString(), QStringLiteral("nordic-nrf9151"));
        QCOMPARE(json.value("neighbours").toArray().size(), 2);
    }

    void cliCmux()
    {
        startSim({ "--model", "nrf9151-sm" });
        QProcess cli;
        cli.start(QStringLiteral(QMODEM_CTL_PATH), { "--port", at, "--cmux", "status" });
        QVERIFY(cli.waitForFinished(15000));
        QCOMPARE(cli.exitCode(), 0);
        const auto json = QJsonDocument::fromJson(cli.readAllStandardOutput()).object();
        QCOMPARE(json.value("transport").toObject().value("state").toString(), QStringLiteral("cmux"));
        QVERIFY(json.value("transport").toObject().value("rxFrames").toInt() > 10);
        cli.start(QStringLiteral(QMODEM_CTL_PATH), { "--port", at, "at", "AT+CPIN?" });
        QVERIFY(cli.waitForFinished(5000));
        QCOMPARE(cli.exitCode(), 0);
        QVERIFY(cli.readAllStandardOutput().contains("READY"));
    }

    // A session killed in CMUX mode leaves the link up, and plain AT times out:
    // qmodemctl attaches to it, answers, and leaves the modem on plain AT.
    void cliRecoversCmux()
    {
        startSim({ "--model", "nrf9151-sm" });
        {
            SerialPort port;
            QString error;
            QVERIFY2(port.open(at, false, &error), qPrintable(error));
            QByteArray rx;
            connect(&port, &SerialPort::dataReceived, this, [&rx](const QByteArray &b) { rx += b; });
            QVERIFY(port.write("AT#XCMUX=1\r\n"));
            QTRY_VERIFY_WITH_TIMEOUT(rx.contains("OK"), 3000);
            rx.clear();
            QVERIFY(port.write(CmuxWire::frame(0, 0x3f) + CmuxWire::frame(1, 0x3f)));
            QTRY_COMPARE_WITH_TIMEOUT(rx.count(char(0x73)), 2, 3000); // UA|PF on DLCI 0 and 1
        } // closed without CLD, like a killed program
        QProcess cli;
        cli.start(QStringLiteral(QMODEM_CTL_PATH), { "--port", at, "--profile", "nordic-nrf9151", "at", "AT+CGMM" });
        QVERIFY(cli.waitForFinished(15000));
        QCOMPARE(cli.exitCode(), 0);
        QVERIFY(cli.readAllStandardOutput().contains("nRF9151"));
        QVERIFY(cli.readAllStandardError().contains("recovered"));
        cli.start(QStringLiteral(QMODEM_CTL_PATH), { "--port", at, "--profile", "nordic-nrf9151", "at", "AT+CGMM" });
        QVERIFY(cli.waitForFinished(15000));
        QCOMPARE(cli.exitCode(), 0);
        QVERIFY(!cli.readAllStandardError().contains("recovered"));
    }

    // qmodemctl at sends only reads unless --write is given; status stops when the
    // modem does not answer instead of timing out on every command.
    void cliGuards()
    {
        startSim({ "--model", "nrf9151-at" });
        QProcess cli;
        cli.start(QStringLiteral(QMODEM_CTL_PATH), { "--port", at, "--write", "at", "AT\rAT+CPIN=912345" });
        QVERIFY(cli.waitForFinished(5000));
        QCOMPARE(cli.exitCode(), 1);
        const QByteArray invalid = cli.readAllStandardError();
        QVERIFY(invalid.contains("single AT"));
        QVERIFY(!invalid.contains("912345"));
        cli.start(QStringLiteral(QMODEM_CTL_PATH), { "--port", at, "at", "AT+CPIN=912345;+CFUN?" });
        QVERIFY(cli.waitForFinished(5000));
        QCOMPARE(cli.exitCode(), 1);
        const QByteArray blocked = cli.readAllStandardError();
        QVERIFY(blocked.contains("--write"));
        QVERIFY(!blocked.contains("912345"));
        cli.start(QStringLiteral(QMODEM_CTL_PATH), { "--port", at, "--write", "at", "AT+CSQ;#XCMUX=1" });
        QVERIFY(cli.waitForFinished(5000));
        QCOMPARE(cli.exitCode(), 1);
        QVERIFY(cli.readAllStandardOutput().contains("CMUX"));
        cli.start(QStringLiteral(QMODEM_CTL_PATH), { "--port", at, "at", "AT+CFUN=4" });
        QVERIFY(cli.waitForFinished(5000));
        QCOMPARE(cli.exitCode(), 1);
        QVERIFY(cli.readAllStandardError().contains("--write"));
        cli.start(QStringLiteral(QMODEM_CTL_PATH), { "--port", at, "at", "AT+CFUN?;+CFUN=1,1" });
        QVERIFY(cli.waitForFinished(5000));
        QCOMPARE(cli.exitCode(), 1);
        cli.start(QStringLiteral(QMODEM_CTL_PATH), { "--port", at, "--write", "at", "AT+CFUN=4" });
        QVERIFY(cli.waitForFinished(5000));
        QCOMPARE(cli.exitCode(), 0);
        cli.start(QStringLiteral(QMODEM_CTL_PATH), { "--port", at, "--write", "at", "AT+CFUN=1" });
        QVERIFY(cli.waitForFinished(5000));
        QCOMPARE(cli.exitCode(), 0);

        sim.kill();
        sim.waitForFinished(2000);
#ifdef Q_OS_WIN
        PipePort port; // a pipe nobody reads: the client's writes wait in its buffer
        QVERIFY(port.open());
        const QString silent = port.path();
#else
        int master = -1, slave = -1;
        QString silent;
        QVERIFY(openRawPty(master, slave, silent));
#endif
        QElapsedTimer clock;
        clock.start();
        cli.start(QStringLiteral(QMODEM_CTL_PATH), { "--port", silent, "status" });
        QVERIFY(cli.waitForFinished(30000));
#ifndef Q_OS_WIN
        ::close(master);
        ::close(slave);
#endif
        QCOMPARE(cli.exitCode(), 1);
        QVERIFY(cli.readAllStandardError().contains("no answer"));
        QVERIFY(clock.elapsed() < 15000);
    }

private:
    void startSim(const QStringList &args)
    {
        sim.start(QStringLiteral(QMODEM_SIM_PATH), args);
        QVERIFY(sim.waitForStarted(3000));
        QTRY_VERIFY_WITH_TIMEOUT(sim.bytesAvailable() > 10, 3000);
        const auto out = QString::fromLatin1(sim.readAllStandardOutput());
        at = out.section("AT=", 1).section(u'\n', 0, 0);
        QVERIFY(!at.isEmpty());
    }
    QTemporaryDir home;
    QProcess sim;
    QString at;
};

QTEST_GUILESS_MAIN(TstNordic)
#include "tst_nordic.moc"
