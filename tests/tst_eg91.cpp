// Quectel EG91 support: profile selection, GNSS, and the EC25 driver run
// against answers recorded on a real EG91-E (EG91EFBR06A06M4G). The recording in
// tools/sim/eg91.at has the module camped on WCDMA, which exercises the 3G paths.

#include "Transcript.h"
#include "ec25/Ec25Parsers.h"
#include "modems/ModemDriver.h"
#include "modems/ModemProfile.h"
#include "modems/QuectelEc25Driver.h"

#include <QtTest>

class TstEg91 : public QObject
{
    Q_OBJECT

private slots:
    void profileSelection()
    {
        const ModemProfile p = ModemProfiles::byId(QStringLiteral("quectel-eg91"));
        QVERIFY(p.isValid());
        QCOMPARE(p.driver, QStringLiteral("quectel-ec25"));
        QCOMPARE(p.name, QStringLiteral("EG91"));
        QCOMPARE(p.interfaceFor(QStringLiteral("nmea")), 1);
        QCOMPARE(p.interfaceFor(QStringLiteral("at")), 2);
        QCOMPARE(p.interfaceFor(QStringLiteral("modem")), 3);
        QCOMPARE(p.interfaceFor(QStringLiteral("qmi")), 4);
        QCOMPARE(ModemProfiles::resolve(QStringLiteral("2c7c"), QStringLiteral("0191"), {}).id, p.id);
        const QString ati = QStringLiteral("Quectel\nEG91\nRevision: EG91EFBR06A06M4G");
        QCOMPARE(ModemProfiles::resolve({}, {}, ati).id, p.id);
        // The EC25 keeps its own profile, and an EC25 is not taken for an EG91.
        QCOMPARE(ModemProfiles::resolve({}, {}, QStringLiteral("Quectel\nEC25\nRevision: EC25EFAR08A07M4G")).id, QStringLiteral("quectel-ec25"));
        QVERIFY(!p.matchesModel(QStringLiteral("Quectel\nEG95\nRevision: EG95EXGAR08A07M2G")));
    }

    void gnssOnEveryVariant()
    {
        const ModemProfile profile = ModemProfiles::byId(QStringLiteral("quectel-eg91"));
        QVERIFY(!profile.settings.contains(QStringLiteral("noGnssRevision"))); // the EG91-E has GNSS (1.5.1)
        const QuectelEc25Driver driver(profile);
        QCOMPARE(driver.capabilities({}).value(QStringLiteral("lteBands")).toList(), QVariantList({ 1, 3, 7, 8, 20, 28 }));
        QVERIFY(driver.capabilities({}).value(QStringLiteral("gnss")).toBool());

        for (const char *revision : { "EG91EFBR06A06M4G", "EG91EXGAR06A06M4G", "EG91NAXDAR06A06M4G" }) {
            ModemState s;
            s.identity.insert(QStringLiteral("revision"), QString::fromLatin1(revision));
            const QVariantMap caps = driver.capabilities(s);
            QVERIFY2(caps.value(QStringLiteral("gnss")).toBool(), revision);
            QVERIFY2(!caps.value(QStringLiteral("noGnssReceiver")).toBool(), revision);
        }
    }

    // The profile setting still lets a user switch GNSS off for a variant without a receiver.
    void noGnssRevisionOverride()
    {
        ModemProfile profile = ModemProfiles::byId(QStringLiteral("quectel-eg91"));
        profile.settings.insert(QStringLiteral("noGnssRevision"), QStringLiteral("^EG91E(?!X)"));
        const QuectelEc25Driver driver(profile);
        ModemState e;
        e.identity.insert(QStringLiteral("revision"), QStringLiteral("EG91EFBR06A06M4G"));
        QVERIFY(!driver.capabilities(e).value(QStringLiteral("gnss")).toBool());
        QVERIFY(driver.capabilities(e).value(QStringLiteral("noGnssReceiver")).toBool()); // its NMEA port stays closed
        QVERIFY(driver.capabilities({}).value(QStringLiteral("gnss")).toBool()); // identity not read yet
        ModemState ex;
        ex.identity.insert(QStringLiteral("revision"), QStringLiteral("EG91EXGAR06A06M4G"));
        QVERIFY(driver.capabilities(ex).value(QStringLiteral("gnss")).toBool());
    }

    void libraryKnowsTheEg91()
    {
        // Every command the driver polls must be in the recording, so the
        // simulator and this test cover the same set.
        const QHash<QString, TranscriptEntry> at = loadTranscript(QStringLiteral(QMODEM_SOURCE_DIR "/tools/sim/eg91.at"));
        QVERIFY(at.size() > 50);
        // The simulator answers these three live (state, clock, signal).
        const QStringList live = { QStringLiteral("AT+CFUN?"), QStringLiteral("AT+CCLK?"), QStringLiteral("AT+CSQ") };
        const QuectelEc25Driver driver(ModemProfiles::byId(QStringLiteral("quectel-eg91")));
        for (const char *g : { "identity", "sim", "config", "fast", "medium", "slow", "gnss" })
            for (const DriverStep &step : driver.steps(QLatin1String(g)))
                QVERIFY2(live.contains(step.command) || at.contains(step.command.toUpper()), qPrintable(step.command));
    }

    // Every polled command against the answers recorded on a real EG91-E.
    void recordedModem()
    {
        const QHash<QString, TranscriptEntry> at = loadTranscript(QStringLiteral(QMODEM_SOURCE_DIR "/tools/sim/eg91.at"));
        auto result = [&](const QString &command) {
            AtResult r;
            r.command = command;
            const auto it = at.constFind(command.toUpper());
            if (it == at.cend()) { r.status = AtResult::Status::Error; return r; }
            r.lines = it->lines;
            r.status = it->final == QLatin1String("OK") ? AtResult::Status::Ok : AtResult::Status::CmeError;
            return r;
        };
        const QuectelEc25Driver driver(ModemProfiles::byId(QStringLiteral("quectel-eg91")));
        ModemState s;
        for (const char *g : { "identity", "sim", "config", "fast", "medium", "slow", "gnss" })
            for (const DriverStep &step : driver.steps(QLatin1String(g))) {
                if (step.shouldRun && !step.shouldRun(s)) continue;
                step.apply(result(step.command), s);
            }

        QCOMPARE(s.identity.value("model").toString(), QStringLiteral("EG91"));
        QCOMPARE(s.identity.value("revision").toString(), QStringLiteral("EG91EFBR06A06M4G"));
        QCOMPARE(s.identity.value("firmware").toString(), QStringLiteral("EG91EFBR06A06M4G_01.006.01.006"));
        QVERIFY(driver.capabilities(s).value(QStringLiteral("gnss")).toBool());

        // WCDMA: RSSI sign restored, RSCP/EcIo present, no LTE-only values.
        QCOMPARE(s.signal.value("sysmode").toString(), QStringLiteral("WCDMA"));
        QCOMPARE(s.signal.value("rssi").toInt(), -92);
        QCOMPARE(s.signal.value("rscp").toInt(), -91);
        QCOMPARE(s.signal.value("ecio").toDouble(), -6.0);
        QVERIFY(!s.signal.contains("rsrp"));
        QCOMPARE(s.serving.value("rat").toString(), QStringLiteral("WCDMA"));
        QCOMPARE(s.serving.value("uarfcn").toInt(), 10564);
        QCOMPARE(s.serving.value("psc").toInt(), 296);
        QCOMPARE(s.serving.value("lacHex").toString(), QStringLiteral("1A2B"));
        QCOMPARE(s.serving.value("rscp").toInt(), -91);
        QCOMPARE(s.neighbours.size(), 4);
        QCOMPARE(s.neighbours.at(2).toMap().value("psc").toInt(), 396);
        QVERIFY(qAbs(s.neighbours.at(2).toMap().value("rscp").toDouble() + 89.0) < 1e-9);

        QCOMPARE(s.network.value("nwinfo").toMap().value("band").toString(), QStringLiteral("WCDMA 2100"));
        QCOMPARE(s.network.value("spn").toMap().value("fullName").toString(), QStringLiteral("SimNet"));

        // Radio configuration: GSM 900/1800, WCDMA B1/B8 and the LTE set in the datasheet.
        const QVariantMap band = s.radioConfig.value("band").toMap();
        QCOMPARE(band.value("lteBands").toList(), QVariantList({ 1, 3, 7, 8, 20, 28 }));
        QCOMPARE(band.value("gwBands").toStringList(), QStringList({ "GSM 900", "GSM 1800", "WCDMA 2100", "WCDMA 900" }));
        QCOMPARE(s.radioConfig.value("nwscanseq").toString(), QStringLiteral("0403010205"));
        QCOMPARE(s.radioConfig.value("usbnet").toInt(), 0);

        QCOMPARE(s.sim.value("state").toString(), QStringLiteral("READY"));
        QCOMPARE(s.sim.value("pin1").toInt(), 3);
        QCOMPARE(s.sim.value("puk1").toInt(), 10);
        QCOMPARE(s.sim.value("iccid").toString(), QStringLiteral("8988211000000000001"));
        QCOMPARE(s.health.value("temps").toList().size(), 3);
        QCOMPARE(s.health.value("millivolts").toInt(), 3561);
        const QVariantList contexts = Common3gpp::mergeContexts(s.packet);
        QCOMPARE(contexts.size(), 1);
        QCOMPARE(contexts.at(0).toMap().value("apn").toString(), QStringLiteral("internet"));
        QVERIFY(!contexts.at(0).toMap().value("active").toBool());
    }
};

QTEST_GUILESS_MAIN(TstEg91)
#include "tst_eg91.moc"
