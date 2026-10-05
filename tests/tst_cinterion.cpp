// Cinterion ELS61-E R2 (Zoom 4625) support: documented response parsing,
// normalized driver state, bands/RAT actions, and USB profile selection.

#include "cinterion/CinterionParsers.h"
#include "device/Discovery.h"
#include "modems/CinterionEls61Driver.h"
#include "modems/ModemProfile.h"

#include <QtTest>

namespace C = CinterionParsers;

class TstCinterion : public QObject
{
    Q_OBJECT

private slots:
    void profileAndCapabilities()
    {
        const ModemProfile p = ModemProfiles::byId(QStringLiteral("cinterion-els61"));
        QVERIFY(p.isValid());
        QCOMPARE(p.driver, QStringLiteral("cinterion-els61"));
        QCOMPARE(p.name, QStringLiteral("ELS61-E R2 / Zoom 4625"));
        QCOMPARE(p.interfaceFor(QStringLiteral("at")), 2);
        QCOMPARE(p.interfaceFor(QStringLiteral("modem")), 0);
        QVERIFY(p.matchesUsb(QStringLiteral("1E2D"), QStringLiteral("005B")));
        QVERIFY(p.matchesModel(QStringLiteral("Cinterion\nELS61-E-R2\nREVISION 02.000")));
        QCOMPARE(ModemProfiles::resolve(QStringLiteral("1e2d"), QStringLiteral("005b"), {}).id, p.id);

        CinterionEls61Driver driver(p);
        QCOMPARE(driver.euiccMethod(), QStringLiteral("ccho"));
        const QVariantMap caps = driver.capabilities({});
        QCOMPARE(caps.value(QStringLiteral("lteBands")).toList(), QVariantList({ 1, 3, 8, 20, 28 }));
        QCOMPARE(caps.value(QStringLiteral("gsmBands")).toStringList(), QStringList({ "GSM 900", "GSM 1800" }));
        QCOMPARE(caps.value(QStringLiteral("umtsBands")).toStringList(), QStringList({ "WCDMA B1", "WCDMA B8" }));
        QCOMPARE(caps.value(QStringLiteral("ratModes")).toList().size(), 7);
        QVERIFY(caps.value(QStringLiteral("modulePing")).toBool());
        QVERIFY(caps.value(QStringLiteral("moduleDns")).toBool());
        QVERIFY(!caps.value(QStringLiteral("moduleNtp")).toBool());
        QVERIFY(!caps.value(QStringLiteral("gnss")).toBool());
        QCOMPARE(caps.value(QStringLiteral("nativeIpStack")).toBool(), true);
    }

    void bandMasksAndRat()
    {
        const QVariantMap lte = C::radioBand({ QStringLiteral("^SCFG: \"Radio/Band/4G\", \"0x08080085\"") }, QStringLiteral("4G"));
        QCOMPARE(lte.value(QStringLiteral("lteMask")).toString(), QStringLiteral("0x8080085"));
        QCOMPARE(lte.value(QStringLiteral("lteBands")).toList(), QVariantList({ 1, 3, 8, 20, 28 }));
        QVERIFY(lte.value(QStringLiteral("runtimeMask")).toBool());
        QCOMPARE(C::radioBand({ QStringLiteral("^SCFG: \"Radio/Band/2G\", \"0x14\"") }, QStringLiteral("2G"))
                     .value(QStringLiteral("gsmBands")).toStringList(), QStringList({ "GSM 900", "GSM 1800" }));
        QCOMPARE(C::radioBand({ QStringLiteral("^SCFG: \"Radio/Band/3G\", \"0x81\"") }, QStringLiteral("3G"))
                     .value(QStringLiteral("umtsBands")).toStringList(), QStringList({ "WCDMA B1", "WCDMA B8" }));

        const QVariantMap rat = C::ratMode({ QStringLiteral("^SXRAT: 6,3,2") });
        QCOMPARE(rat.value(QStringLiteral("ratMode")).toString(), QStringLiteral("6"));
        QCOMPARE(rat.value(QStringLiteral("ratPref1")).toInt(), 3);
        QCOMPARE(rat.value(QStringLiteral("ratPref2")).toInt(), 2);
        QVERIFY(C::ratMode({ QStringLiteral("^SXRAT: 7,3,2") }).isEmpty());

        CinterionEls61Driver driver(ModemProfiles::byId(QStringLiteral("cinterion-els61")));
        QCOMPARE(driver.actionCommands(QStringLiteral("ratMode"), { { "value", "3" } }, {}).first(), QStringLiteral("AT^SXRAT=3"));
        QVERIFY(driver.actionCommands(QStringLiteral("ratMode"), { { "value", "7" } }, {}).isEmpty());
        QCOMPARE(driver.actionCommands(QStringLiteral("lteBands"), { { "bands", QVariantList({ 1, 3, 8, 20, 28 }) } }, {}).first(),
                 QStringLiteral("AT^SCFG=\"Radio/Band/4G\",\"0x8080085\""));
        QVERIFY(driver.actionCommands(QStringLiteral("lteBands"), { { "bands", QVariantList({ 1, 7 }) } }, {}).isEmpty());
        QVERIFY(driver.actionCommands(QStringLiteral("lteBands"), { { "bands", QVariantList() } }, {}).isEmpty());
    }

    void servingCellAcrossRat()
    {
        QVariantMap m = C::servingCell({ QStringLiteral("^SMONI: 4G,6300,20,10,10,FDD,262,02,BF75,0345103,350,33,-94,-7,NOCONN") });
        QVariantMap cell = m.value(QStringLiteral("serving")).toMap();
        QVariantMap signal = m.value(QStringLiteral("signal")).toMap();
        QCOMPARE(cell.value(QStringLiteral("rat")).toString(), QStringLiteral("LTE"));
        QCOMPARE(cell.value(QStringLiteral("earfcn")).toInt(), 6300);
        QCOMPARE(cell.value(QStringLiteral("band")).toInt(), 20);
        QCOMPARE(cell.value(QStringLiteral("dlBwMHz")).toInt(), 10);
        QCOMPARE(cell.value(QStringLiteral("mcc")).toInt(), 262);
        QCOMPARE(cell.value(QStringLiteral("mnc")).toInt(), 2);
        QCOMPARE(cell.value(QStringLiteral("tac")).toInt(), 0xbf75);
        QCOMPARE(cell.value(QStringLiteral("ciHex")).toString(), QStringLiteral("345103"));
        QCOMPARE(cell.value(QStringLiteral("pci")).toInt(), 350);
        QCOMPARE(cell.value(QStringLiteral("rsrp")).toInt(), -94);
        QCOMPARE(cell.value(QStringLiteral("rsrq")).toInt(), -7);
        QCOMPARE(signal.value(QStringLiteral("rsrp")).toInt(), -94);

        m = C::servingCell({ QStringLiteral("^SMONI: 4G,6300,20,10,10,FDD,262,02,BF75,0345103,350,90,-94,-7,CONN") });
        cell = m.value(QStringLiteral("serving")).toMap();
        QCOMPARE(cell.value(QStringLiteral("txPower")).toInt(), 90);
        QVERIFY(!cell.contains(QStringLiteral("srxlev")));

        m = C::servingCell({ QStringLiteral("^SMONI: 3G,10564,296,-7.5,-79,262,02,0143,00228FF,-92,-78,,NOCONN") });
        cell = m.value(QStringLiteral("serving")).toMap();
        QCOMPARE(cell.value(QStringLiteral("rat")).toString(), QStringLiteral("UMTS"));
        QCOMPARE(cell.value(QStringLiteral("uarfcn")).toInt(), 10564);
        QCOMPARE(cell.value(QStringLiteral("psc")).toInt(), 296);
        QCOMPARE(cell.value(QStringLiteral("ecNo")).toDouble(), -7.5);
        QCOMPARE(cell.value(QStringLiteral("rscp")).toInt(), -79);
        QCOMPARE(cell.value(QStringLiteral("ciHex")).toString(), QStringLiteral("228FF"));

        m = C::servingCell({ QStringLiteral("^SMONI: 3G,10564,96,-7.5,-79,262,02,0143,00228FF,-92,-78,LIMSRV") });
        QCOMPARE(m.value(QStringLiteral("serving")).toMap().value(QStringLiteral("state")).toString(), QStringLiteral("LIMSRV"));

        m = C::servingCell({ QStringLiteral("^SMONI: 2G,71,-61,262,02,0143,83BA,33,33,3,6,G,NOCONN") });
        cell = m.value(QStringLiteral("serving")).toMap();
        QCOMPARE(cell.value(QStringLiteral("rat")).toString(), QStringLiteral("GSM"));
        QCOMPARE(cell.value(QStringLiteral("arfcn")).toInt(), 71);
        QCOMPARE(cell.value(QStringLiteral("rssi")).toInt(), -61);
        QCOMPARE(cell.value(QStringLiteral("lac")).toInt(), 0x143);
        QCOMPARE(cell.value(QStringLiteral("state")).toString(), QStringLiteral("NOCONN"));

        m = C::servingCell({ QStringLiteral("^SMONI: 4G,SEARCH") });
        QCOMPARE(m.value(QStringLiteral("serving")).toMap().value(QStringLiteral("state")).toString(), QStringLiteral("SEARCH"));
    }

    void neighbourCellsAcrossRat()
    {
        const QVariantList cells = C::neighbourCells({
            QStringLiteral("4G:"), QStringLiteral("1830,-11.7,-91,38,368,-61"),
            QStringLiteral("3G:"), QStringLiteral("10786,49,-5.5,-78,25,34"),
            QStringLiteral("2G:"), QStringLiteral("658,50,-61,262,07,7,4,45,45,4EED,08B8") });
        QCOMPARE(cells.size(), 3);
        QCOMPARE(cells.at(0).toMap().value(QStringLiteral("rat")).toString(), QStringLiteral("LTE"));
        QCOMPARE(cells.at(0).toMap().value(QStringLiteral("rsrp")).toInt(), -91);
        QCOMPARE(cells.at(0).toMap().value(QStringLiteral("pci")).toInt(), 368);
        QCOMPARE(cells.at(1).toMap().value(QStringLiteral("rat")).toString(), QStringLiteral("UMTS"));
        QCOMPARE(cells.at(1).toMap().value(QStringLiteral("ecNo")).toDouble(), -5.5);
        QCOMPARE(cells.at(2).toMap().value(QStringLiteral("rat")).toString(), QStringLiteral("GSM"));
        QCOMPARE(cells.at(2).toMap().value(QStringLiteral("rssi")).toInt(), -61);
    }

    void nativeIpAndHealth()
    {
        const QVariantList connections = C::internetConnections({
            QStringLiteral("^SICI: 1,2,1,\"10.23.4.5\""), QStringLiteral("^SICI: 2,0,0,\"0.0.0.0\"") });
        QCOMPARE(connections.size(), 2);
        QCOMPARE(connections.first().toMap().value(QStringLiteral("state")).toString(), QStringLiteral("Up"));
        QCOMPARE(connections.first().toMap().value(QStringLiteral("address")).toString(), QStringLiteral("10.23.4.5"));

        const QVariantMap ping = C::ping({
            QStringLiteral("^SISX: \"Ping\",1,1,\"203.0.113.9\",16"),
            QStringLiteral("^SISX: \"Ping\",1,1,\"203.0.113.9\",-1"),
            QStringLiteral("^SISX: \"Ping\",2,1,2,1,1,50"),
            QStringLiteral("^SISX: \"Ping\",3,1,16,16,16") });
        QCOMPARE(ping.value(QStringLiteral("sent")).toInt(), 2);
        QCOMPARE(ping.value(QStringLiteral("received")).toInt(), 1);
        QCOMPARE(ping.value(QStringLiteral("lost")).toInt(), 1);
        QCOMPARE(ping.value(QStringLiteral("avg")).toInt(), 16);
        QCOMPARE(ping.value(QStringLiteral("replies")).toList().size(), 2);

        const QVariantMap dns = C::hostByName({ QStringLiteral("^SISX: \"HostByName\",\"203.0.113.10\"") });
        QCOMPARE(dns.value(QStringLiteral("addresses")).toStringList(), QStringList({ "203.0.113.10" }));
        QCOMPARE(C::supplyVoltage({ QStringLiteral("^SBV: 3812") }).value(QStringLiteral("millivolts")).toInt(), 3812);
        QCOMPARE(C::temperatureState({ QStringLiteral("^SCTM: 0,1,52") }).value(QStringLiteral("temperature")).toInt(), 52);
        QCOMPARE(C::temperatureState({ QStringLiteral("^SCTM_B: -1") }).value(QStringLiteral("tempState")).toString(), QStringLiteral("Cool"));
    }

    void driverStateComposition()
    {
        const CinterionEls61Driver driver(ModemProfiles::byId(QStringLiteral("cinterion-els61")));
        auto find = [](const QList<DriverStep> &steps, const QString &command) {
            for (const DriverStep &step : steps) if (step.command == command) return step;
            return DriverStep{};
        };
        ModemState state;
        const DriverStep smoni = find(driver.steps(QStringLiteral("fast")), QStringLiteral("AT^SMONI"));
        QVERIFY(bool(smoni.apply));
        AtResult r; r.status = AtResult::Status::Ok;
        r.lines = { QStringLiteral("^SMONI: 4G,6300,20,10,10,FDD,262,02,BF75,0345103,350,33,-94,-7,NOCONN") };
        smoni.apply(r, state);
        QCOMPARE(state.serving.value(QStringLiteral("band")).toInt(), 20);
        QCOMPARE(state.signal.value(QStringLiteral("rsrp")).toInt(), -94);
        QVERIFY(state.signalSampled);

        const DriverStep configBand = find(driver.steps(QStringLiteral("config")), QStringLiteral("AT^SCFG=\"Radio/Band/4G\""));
        QVERIFY(bool(configBand.apply));
        r.lines = { QStringLiteral("^SCFG: \"Radio/Band/4G\", \"0x08080085\"") };
        configBand.apply(r, state);
        QCOMPARE(state.radioConfig.value(QStringLiteral("band")).toMap().value(QStringLiteral("lteBands")).toList().size(), 5);

        const DriverStep ccid = find(driver.steps(QStringLiteral("sim")), QStringLiteral("AT+CCID"));
        QVERIFY(bool(ccid.apply));
        r.lines = { QStringLiteral("+CCID: 8988211000000000001") };
        ccid.apply(r, state);
        QCOMPARE(state.sim.value(QStringLiteral("iccid")).toString(), QStringLiteral("8988211000000000001"));

        const DriverStep neighbours = find(driver.steps(QStringLiteral("medium")), QStringLiteral("AT^SMONP"));
        QVERIFY(bool(neighbours.apply));
        QVERIFY(bool(neighbours.shouldRun));
        QVERIFY(!neighbours.shouldRun(state));
        state.network.insert(QStringLiteral("registered"), true);
        QVERIFY(neighbours.shouldRun(state));
        state.serving.insert(QStringLiteral("state"), QStringLiteral("LIMSRV"));
        QVERIFY(!neighbours.shouldRun(state));
        state.serving.insert(QStringLiteral("state"), QStringLiteral("CONN"));
        r.lines = { QStringLiteral("4G:"), QStringLiteral("1830,-11.7,-91,38,368,-61") };
        neighbours.apply(r, state);
        QCOMPARE(state.neighbours.size(), 1);

        driver.applyUrc(QStringLiteral("^SCTM_B: -1"), state);
        QCOMPARE(state.health.value(QStringLiteral("tempState")).toString(), QStringLiteral("Cool"));
    }
};

QTEST_GUILESS_MAIN(TstCinterion)
#include "tst_cinterion.moc"
