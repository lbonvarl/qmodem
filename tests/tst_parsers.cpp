// Parser tests. Response shapes are real EC25-E (EC25EFAR08A07M4G) captures;
// identifiers (IMEI, IMSI, ICCID, EID, positions) are replaced by test values.

#include "at/AtParse.h"
#include "at/ErrorCodes.h"
#include "ec25/Ec25Parsers.h"
#include "ec25/Ec25Tables.h"

#include <QtTest>

namespace P = Ec25Parsers;
namespace T = Ec25Tables;

class TstParsers : public QObject
{
    Q_OBJECT

private slots:
    void atParse()
    {
        QCOMPARE(AtParse::prefixOf(QStringLiteral("+QENG: \"servingcell\",1")), QStringLiteral("+QENG"));
        QCOMPARE(AtParse::prefixOf(QStringLiteral("$QCRMCALL: 1,V4")), QStringLiteral("$QCRMCALL"));
        QCOMPARE(AtParse::prefixOf(QStringLiteral("Quectel")), QString());
        QCOMPARE(AtParse::fields(QStringLiteral("+COPS: 0,0,\"SFR, the operator\",7")),
                 QStringList({ "0", "0", "SFR, the operator", "7" }));
        QCOMPARE(AtParse::fields(QStringLiteral("+CGCONTRDP: 1,5,JTM2M,10.41.226.207,,8.8.8.8,8.8.4.4")).size(), 7);
        // Space after each comma, as in the Cinterion ^SISX answers.
        QCOMPARE(AtParse::fields(QStringLiteral("^SISX: \"Ping\", 1, 0, \"8.8.8.8\", 152")),
                 QStringList({ "Ping", "1", "0", "8.8.8.8", "152" }));
        QCOMPARE(AtParse::fields(QStringLiteral("+COPS: 0, 0, \" SFR \", 7")), QStringList({ "0", "0", " SFR ", "7" })); // inner spaces kept
        QCOMPARE(AtParse::responsePrefixFor(QStringLiteral("AT+CEREG?")), QStringLiteral("+CEREG"));
        QCOMPARE(AtParse::responsePrefixFor(QStringLiteral("at+qeng=\"servingcell\"")), QStringLiteral("+QENG"));
        QCOMPARE(AtParse::responsePrefixFor(QStringLiteral("AT$QCRMCALL?")), QStringLiteral("$QCRMCALL"));
        QCOMPARE(AtParse::responsePrefixFor(QStringLiteral("ATI")), QString());

        int code = 0;
        QString text;
        QCOMPARE(AtParse::classifyFinal(QStringLiteral("+CME ERROR: 516"), &code, &text), AtParse::Final::CmeError);
        QCOMPARE(code, 516);
        QCOMPARE(AtParse::classifyFinal(QStringLiteral("+CME ERROR: SIM not inserted"), &code, &text), AtParse::Final::CmeError);
        QCOMPARE(code, -1);
        QCOMPARE(text, QStringLiteral("SIM not inserted"));
        QCOMPARE(AtParse::classifyFinal(QStringLiteral("OK")), AtParse::Final::Ok);
        QCOMPARE(AtParse::classifyFinal(QStringLiteral("+CSQ: 18,99")), AtParse::Final::None);
        QCOMPARE(ErrorCodes::cmeText(516), QStringLiteral("GNSS: no fix yet"));
        QCOMPARE(ErrorCodes::statusWordText(0x6115), QStringLiteral("21 bytes available (GET RESPONSE)"));
    }

    void identity()
    {
        const QVariantMap ati = P::ati({ "Quectel", "EC25", "Revision: EC25EFAR08A07M4G" });
        QCOMPARE(ati.value("manufacturer").toString(), QStringLiteral("Quectel"));
        QCOMPARE(ati.value("model").toString(), QStringLiteral("EC25"));
        QCOMPARE(ati.value("revision").toString(), QStringLiteral("EC25EFAR08A07M4G"));
        QCOMPARE(P::qgmr({ "EC25EFAR08A07M4G_A0.301.A0.301" }), QStringLiteral("EC25EFAR08A07M4G_A0.301.A0.301"));
        QCOMPARE(P::csub({ "SubEdition: V01" }), QStringLiteral("V01"));
        QCOMPARE(P::firstPlainLine({ "356938035643809" }), QStringLiteral("356938035643809"));
        QCOMPARE(P::qccid({ "+QCCID: 8988211000000000001F" }), QStringLiteral("8988211000000000001"));
    }

    void sim()
    {
        QCOMPARE(P::cpin({ "+CPIN: READY" }), QStringLiteral("READY"));
        const QVariantMap pinc = P::qpinc({ "+QPINC: \"SC\",3,10", "+QPINC: \"P2\",3,10" });
        QCOMPARE(pinc.value("pin1").toInt(), 3);
        QCOMPARE(pinc.value("puk1").toInt(), 10);
        QCOMPARE(pinc.value("pin2").toInt(), 3);
        QCOMPARE(P::clckLocked({ "+CLCK: 0" }).toBool(), false);
        QVERIFY(!P::clckLocked({}).isValid());
        QCOMPARE(P::cnum({}), QString());
        QCOMPARE(P::csca({ "+CSCA: \"+10000000000\",145" }), QStringLiteral("+10000000000"));
        QCOMPARE(P::qinistat({ "+QINISTAT: 7" }).value("value").toInt(), 7);
        // EF_SPN: display condition byte + GSM alphabet, FF padded.
        QCOMPARE(P::crsmSpn({ "+CRSM: 144,0,\"0053696D4E6574FFFFFFFFFFFFFFFFFFFF\"" }), QStringLiteral("SimNet"));
        QCOMPARE(P::crsmSpn({ "+CRSM: 106,130,\"\"" }), QString());
    }

    void registration()
    {
        QVariantMap q = P::creg(QStringLiteral("+CEREG: 0,5"), true);
        QCOMPARE(q.value("n").toInt(), 0);
        QCOMPARE(q.value("stat").toInt(), 5);
        QVERIFY(q.value("roaming").toBool());
        QVERIFY(q.value("registered").toBool());

        q = P::creg(QStringLiteral("+CEREG: 2,1,\"1A2B\",\"1A2B301\",7"), true);
        QCOMPARE(q.value("lacHex").toString(), QStringLiteral("1A2B"));
        QCOMPARE(q.value("ci").toInt(), 0x1A2B301);
        QCOMPARE(q.value("actText").toString(), QStringLiteral("LTE"));

        const QVariantMap urc = P::creg(QStringLiteral("+CEREG: 5,\"1A2B\",\"1A2B301\",7"), false);
        QCOMPARE(urc.value("stat").toInt(), 5);
        QVERIFY(!urc.contains("n"));
        QCOMPARE(P::creg(QStringLiteral("+CEREG: 2"), false).value("statText").toString(), QStringLiteral("Searching"));

        // n=4/5 (nRF9151, mfw 2.0.4): causes and quoted PSM timers follow the AcT.
        q = P::creg(QStringLiteral("+CEREG: 5,5,\"1A2B\",\"01A2B301\",9,,,\"00010000\",\"11100000\""), true);
        QCOMPARE(q.value("lacHex").toString(), QStringLiteral("1A2B"));
        QCOMPARE(q.value("ciHex").toString(), QStringLiteral("01A2B301"));
        QCOMPARE(q.value("act").toInt(), 9);
        const QVariantMap psmUrc = P::creg(QStringLiteral("+CEREG: 1,\"1A2B\",\"01A2B301\",7,,,\"00100001\",\"00000110\""), false);
        QCOMPARE(psmUrc.value("ciHex").toString(), QStringLiteral("01A2B301"));
        QCOMPARE(psmUrc.value("act").toInt(), 7);
    }

    void operators()
    {
        const QVariantMap c = P::cops({ "+COPS: 0,0,\"SFR Kigen\",7" });
        QCOMPARE(c.value("oper").toString(), QStringLiteral("SFR Kigen"));
        QCOMPARE(c.value("actText").toString(), QStringLiteral("LTE"));
        QCOMPARE(c.value("modeText").toString(), QStringLiteral("Automatic"));

        const QVariantList scan = P::copsScan({ "+COPS: (2,\"SimNet\",\"SimNet\",\"00101\",7),(1,\"Other Mobile\",\"Other\",\"00102\",7),(3,\"Forbidden\",\"Forb\",\"00103\",2),,(0-4),(0-2)" });
        QCOMPARE(scan.size(), 3);
        QCOMPARE(scan.at(0).toMap().value("statText").toString(), QStringLiteral("Current"));
        QCOMPARE(scan.at(1).toMap().value("numeric").toString(), QStringLiteral("00102"));
        QCOMPARE(scan.at(2).toMap().value("actText").toString(), QStringLiteral("UTRAN"));
    }

    void signal()
    {
        const QVariantMap csq = P::csq({ "+CSQ: 18,99" });
        QCOMPARE(csq.value("rssiDbm").toInt(), -77);

        // Captured: +QCSQ: "LTE",-78,-112,108,-15 -> SINR 108/5-20 = 1.6 dB
        const QVariantMap q = P::qcsq({ "+QCSQ: \"LTE\",-78,-112,108,-15" });
        QCOMPARE(q.value("sysmode").toString(), QStringLiteral("LTE"));
        QCOMPARE(q.value("rssi").toInt(), -78);
        QCOMPARE(q.value("rsrp").toInt(), -112);
        QCOMPARE(q.value("rsrq").toInt(), -15);
        QVERIFY(qAbs(q.value("sinr").toDouble() - 1.6) < 1e-9);
        QCOMPARE(P::qcsq({ "+QCSQ: \"NOSERVICE\"" }).value("sysmode").toString(), QStringLiteral("NOSERVICE"));

        // EG91 on WCDMA: the RSSI loses its sign, RSCP and EcIo follow.
        const QVariantMap w = P::qcsq({ "+QCSQ: \"WCDMA\",92,-91,-6" });
        QCOMPARE(w.value("sysmode").toString(), QStringLiteral("WCDMA"));
        QCOMPARE(w.value("rssi").toInt(), -92);
        QCOMPARE(w.value("rscp").toInt(), -91);
        QCOMPARE(w.value("ecio").toDouble(), -6.0);
        QCOMPARE(P::qcsq({ "+QCSQ: \"WCDMA\",-92,-91,-6" }).value("rssi").toInt(), -92);
        QCOMPARE(P::qcsq({ "+QCSQ: \"GSM\",70" }).value("rssi").toInt(), -70);
        // EG91 on LTE: "LTE",<rssi>,<rsrp>,<sinr>,<rsrq> with the same unsigned RSSI.
        const QVariantMap l = P::qcsq({ "+QCSQ: \"LTE\",67,-99,113,-13" });
        QCOMPARE(l.value("rssi").toInt(), -67);
        QCOMPARE(l.value("rsrp").toInt(), -99);
        QCOMPARE(l.value("rsrq").toInt(), -13);

        const QVariantMap info = P::qnwinfo({ "+QNWINFO: \"FDD LTE\",\"20810\",\"LTE BAND 7\",2825" });
        QCOMPARE(info.value("bandNumber").toInt(), 7);
        QCOMPARE(info.value("channel").toInt(), 2825);

        const QVariantMap spn = P::qspn({ "+QSPN: \"SFR\",\"SFR\",\"Kigen\",0,\"20810\"" });
        QCOMPARE(spn.value("spn").toString(), QStringLiteral("Kigen"));
        QCOMPARE(spn.value("rplmn").toString(), QStringLiteral("20810"));
    }

    void servingCell()
    {
        // Captured on hardware.
        const QVariantMap s = P::qengServing({ "+QENG: \"servingcell\",\"NOCONN\",\"LTE\",\"FDD\",208,10,1A2B301,114,2825,7,4,4,1A2B,-110,-13,-78,0,19" });
        QCOMPARE(s.value("state").toString(), QStringLiteral("NOCONN"));
        QCOMPARE(s.value("rat").toString(), QStringLiteral("LTE"));
        QCOMPARE(s.value("mcc").toInt(), 208);
        QCOMPARE(s.value("mnc").toInt(), 10);
        QCOMPARE(s.value("ciHex").toString(), QStringLiteral("1A2B301"));
        QCOMPARE(s.value("enbId").toInt(), 0x1A2B3);
        QCOMPARE(s.value("sector").toInt(), 1);
        QCOMPARE(s.value("pci").toInt(), 114);
        QCOMPARE(s.value("earfcn").toInt(), 2825);
        QCOMPARE(s.value("band").toInt(), 7);
        QCOMPARE(s.value("dlBwMHz").toDouble(), 15.0);
        QCOMPARE(s.value("tac").toInt(), 0x1A2B);
        QCOMPARE(s.value("rsrp").toInt(), -110);
        QCOMPARE(s.value("rsrq").toInt(), -13);
        QCOMPARE(s.value("rssi").toInt(), -78);
        QCOMPARE(s.value("sinr").toInt(), 0);
        QCOMPARE(s.value("srxlev").toInt(), 19);
        QVERIFY(qAbs(s.value("dlMHz").toDouble() - 2627.5) < 1e-6);
        QVERIFY(qAbs(s.value("ulMHz").toDouble() - 2507.5) < 1e-6);

        const QVariantMap search = P::qengServing({ "+QENG: \"servingcell\",\"SEARCH\"" });
        QCOMPARE(search.value("state").toString(), QStringLiteral("SEARCH"));
        QVERIFY(!search.contains("pci"));
    }

    void neighbours()
    {
        // Captured on hardware.
        const QStringList lines = {
            "+QENG: \"neighbourcell intra\",\"LTE\",2825,114,-13,-111,-78,-20,18,7,30,12,62",
            "+QENG: \"neighbourcell inter\",\"LTE\",6300,417,-13,-97,-73,-20,32,0,12,3",
            "+QENG: \"neighbourcell\",\"WCDMA\",10564,2,32,6,-,-,-,-",
            "+QENG: \"neighbourcell\",\"WCDMA\",3075,1,32,6,152,-860,-100,28",
        };
        const QVariantList n = P::qengNeighbours(lines);
        QCOMPARE(n.size(), 4);
        const QVariantMap intra = n.at(0).toMap();
        QCOMPARE(intra.value("kind").toString(), QStringLiteral("intra"));
        QCOMPARE(intra.value("rsrp").toInt(), -111);
        QCOMPARE(intra.value("band").toInt(), 7);
        const QVariantMap inter = n.at(1).toMap();
        QCOMPARE(inter.value("band").toInt(), 20);
        QVERIFY(qAbs(inter.value("dlMHz").toDouble() - 806.0) < 1e-6);
        QVERIFY(!n.at(2).toMap().contains("rscp")); // "-" placeholders
        const QVariantMap w = n.at(3).toMap();
        QCOMPARE(w.value("psc").toInt(), 152);
        QVERIFY(qAbs(w.value("rscp").toDouble() + 86.0) < 1e-9);
        QVERIFY(qAbs(w.value("ecno").toDouble() + 10.0) < 1e-9);
    }

    void eg91OnLte()
    {
        // EG91-E camped on LTE B3 (cell identity altered): same layout as the EC25,
        // SINR 5 dB and no Srxlev ("-"), and the unsigned RSSI.
        const QVariantMap srv = P::qengServing({ "+QENG: \"servingcell\",\"NOCONN\",\"LTE\",\"FDD\",001,01,1A2B3C4,201,1501,3,5,5,4D2,-99,-12,-66,5,-" });
        QCOMPARE(srv.value("rat").toString(), QStringLiteral("LTE"));
        QCOMPARE(srv.value("band").toInt(), 3);
        QCOMPARE(srv.value("earfcn").toInt(), 1501);
        QCOMPARE(srv.value("pci").toInt(), 201);
        QCOMPARE(srv.value("tac").toInt(), 0x4d2);
        QCOMPARE(srv.value("rsrp").toInt(), -99);
        QCOMPARE(srv.value("rssi").toInt(), -66);
        QCOMPARE(srv.value("sinr").toInt(), 5);
        QVERIFY(!srv.contains("srxlev"));
        const QVariantList n = P::qengNeighbours({ "+QENG: \"neighbourcell intra\",\"LTE\",1501,201,-12,-99,-67,-20,-,-,-,-,-" });
        QCOMPARE(n.size(), 1);
        QCOMPARE(n.at(0).toMap().value("kind").toString(), QStringLiteral("intra"));
        QCOMPARE(n.at(0).toMap().value("rsrp").toInt(), -99);
    }

    void neighboursCampedOnWcdma()
    {
        // EG91 while camped on WCDMA (PSCs altered): <uarfcn>,<rssi x10>,<psc>,
        // <rscp x10>,<ecno x10>,<set>,<srxlev>,-. -32768 means "not measured".
        const QStringList lines = {
            "+QENG: \"neighbourcell\",\"WCDMA\",2950,-778,51,-980,-75,3,-32768,-",
            "+QENG: \"neighbourcell\",\"WCDMA\",2950,-778,396,-890,-115,2,-23,-",
        };
        const QVariantList n = P::qengNeighbours(lines);
        QCOMPARE(n.size(), 2);
        const QVariantMap a = n.at(0).toMap();
        QCOMPARE(a.value("kind").toString(), QStringLiteral("wcdma"));
        QCOMPARE(a.value("uarfcn").toInt(), 2950);
        QCOMPARE(a.value("psc").toInt(), 51);
        QVERIFY(qAbs(a.value("rscp").toDouble() + 98.0) < 1e-9);
        QVERIFY(qAbs(a.value("ecno").toDouble() + 7.5) < 1e-9);
        QVERIFY(qAbs(a.value("rssi").toDouble() + 77.8) < 1e-9);
        QVERIFY(!a.contains("srxlev"));
        QVERIFY(!a.contains("priority"));
        const QVariantMap b = n.at(1).toMap();
        QCOMPARE(b.value("psc").toInt(), 396);
        QVERIFY(qAbs(b.value("rscp").toDouble() + 89.0) < 1e-9);
        QCOMPARE(b.value("srxlev").toInt(), -23);
    }

    void radioConfig()
    {
        const QVariantMap band = P::qcfgBand({ "+QCFG: \"band\",0xd3,0x1a0000800d5,0x0" });
        QCOMPARE(band.value("lteMask").toString(), QStringLiteral("0x1a0000800d5"));
        QVariantList expected;
        for (int b : { 1, 3, 5, 7, 8, 20, 38, 40, 41 }) expected << b;
        QCOMPARE(band.value("lteBands").toList(), expected);
        QCOMPARE(band.value("gwBands").toStringList(),
                 QStringList({ "GSM 900", "GSM 1800", "WCDMA 2100", "WCDMA 850", "WCDMA 900" }));
        QCOMPARE(T::lteMaskFromBands({ 1, 3, 5, 7, 8, 20, 38, 40, 41 }), Q_UINT64_C(0x1a0000800d5));

        QCOMPARE(P::qcfg({ "+QCFG: \"nwscanmode\",0" }, QStringLiteral("nwscanmode")), QStringList({ "0" }));
        QCOMPARE(P::qcfg({ "+QCFG: \"nwscanseq\",0403010205" }, QStringLiteral("nwscanseq")).value(0), QStringLiteral("0403010205"));
        QCOMPARE(P::qurccfg({ "+QURCCFG: \"urcport\",\"usbmodem\"" }).value("urcport").toString(), QStringLiteral("usbmodem"));

        const QVariantMap unlocked = P::qnwlock({ "+QNWLOCK: \"common/4g\",0" });
        QCOMPARE(unlocked.value("locked").toBool(), false);
        const QVariantMap locked = P::qnwlock({ "+QNWLOCK: \"common/4g\",1,6300,417" });
        QVERIFY(locked.value("locked").toBool());
        QCOMPARE(locked.value("cells").toList().value(0).toMap().value("pci").toInt(), 417);
    }

    void packetData()
    {
        const QVariantList ctx = P::cgdcont({ "+CGDCONT: 1,\"IP\",\"JTM2M\",\"0.0.0.0\",0,0,0,0" });
        QCOMPARE(ctx.value(0).toMap().value("apn").toString(), QStringLiteral("JTM2M"));
        QCOMPARE(P::cgact({ "+CGACT: 1,1" }).value(0).toMap().value("active").toBool(), true);
        QCOMPARE(P::cgpaddr({ "+CGPADDR: 1,\"10.43.224.151\"" }).value(0).toMap().value("addresses").toStringList(),
                 QStringList({ "10.43.224.151" }));

        // Captured: no subnet mask, empty gateway.
        QVariantMap rdp = P::cgcontrdp({ "+CGCONTRDP: 1,5,JTM2M,10.41.226.207,,8.8.8.8,8.8.4.4" }).value(0).toMap();
        QCOMPARE(rdp.value("address").toString(), QStringLiteral("10.41.226.207"));
        QCOMPARE(rdp.value("dns2").toString(), QStringLiteral("8.8.4.4"));
        QVERIFY(!rdp.contains("mask"));
        rdp = P::cgcontrdp({ "+CGCONTRDP: 1,5,internet,10.64.12.34.255.255.255.0,,8.8.8.8,8.8.4.4" }).value(0).toMap();
        QCOMPARE(rdp.value("address").toString(), QStringLiteral("10.64.12.34"));
        QCOMPARE(rdp.value("mask").toString(), QStringLiteral("255.255.255.0"));

        const QVariantMap csgp = P::qicsgp({ "+QICSGP: 1,\"JTM2M\",\"\",\"\",0" });
        QCOMPARE(csgp.value("apn").toString(), QStringLiteral("JTM2M"));
        QCOMPARE(csgp.value("authText").toString(), QStringLiteral("None"));
        QCOMPARE(csgp.value("hasPassword").toBool(), false);

        const QVariantMap cnt = P::qgdcnt({ "+QGDCNT: 25195,39504" });
        QCOMPARE(cnt.value("sent").toLongLong(), 25195);
        QCOMPARE(cnt.value("received").toLongLong(), 39504);
    }

    void health()
    {
        const QVariantList t = P::qtemp({ "+QTEMP: 30,27,27" });
        QCOMPARE(t.size(), 3);
        QCOMPARE(t.at(0).toMap().value("name").toString(), QStringLiteral("PMIC"));
        QCOMPARE(t.at(0).toMap().value("celsius").toInt(), 30);
        const QVariantList named = P::qtemp({ "+QTEMP: \"qfe_wtr_pa0\",\"35\"", "+QTEMP: \"mdm_case_therm\",\"31\"" });
        QCOMPARE(named.size(), 2);
        QCOMPARE(named.at(1).toMap().value("celsius").toInt(), 31);

        QCOMPARE(P::cbc({ "+CBC: 0,12,3558" }).value("millivolts").toInt(), 3558);
        const QVariantMap clk = P::cclk({ "+CCLK: \"26/10/02,16:44:04+08\"" });
        QCOMPARE(clk.value("offsetMinutes").toInt(), 120);
        QCOMPARE(clk.value("iso").toString(), QStringLiteral("2026-10-02T16:44:04+02:00"));
        const QVariantMap lts = P::qlts({ "+QLTS: \"2026/10/02,14:44:10+08,1\"" });
        QCOMPARE(lts.value("dst").toInt(), 1);
        QCOMPARE(lts.value("offsetMinutes").toInt(), 120);
        QCOMPARE(P::cfun({ "+CFUN: 1" }), 1);
    }

    void gnss()
    {
        QCOMPARE(P::qgps({ "+QGPS: 1" }).toBool(), true);
        const QVariantMap loc = P::qgpsloc({ "+QGPSLOC: 144621.00,48.85837,2.29448,0.7,150.0,3,0.00,0.0,0.0,021026,09" });
        QCOMPARE(loc.value("fix").toInt(), 3);
        QCOMPARE(loc.value("sats").toInt(), 9);
        QVERIFY(qAbs(loc.value("lat").toDouble() - 48.85837) < 1e-9);
        QCOMPARE(P::qgpscfg({ "+QGPSCFG: \"outport\",\"usbnmea\"" }, QStringLiteral("outport")), QStringList({ "usbnmea" }));
    }

    void urcCompleted()
    {
        // Captured: OK first, then one URC per reply and a summary.
        QStringList urcs = { "+QPING: 0,\"8.8.8.8\",32,72,255", "+QPING: 0,\"8.8.8.8\",32,67,255" };
        QVERIFY(!P::qpingComplete(urcs));
        urcs << "+QPING: 0,\"8.8.8.8\",32,79,255" << "+QPING: 0,\"8.8.8.8\",32,72,255" << "+QPING: 0,4,4,0,67,79,72";
        QVERIFY(P::qpingComplete(urcs));
        const QVariantMap ping = P::qping(urcs);
        QCOMPARE(ping.value("replies").toList().size(), 4);
        QCOMPARE(ping.value("received").toInt(), 4);
        QCOMPARE(ping.value("avg").toInt(), 72);
        QVERIFY(P::qpingComplete({ "+QPING: 565" }));

        QStringList dns = { "+QIURC: \"dnsgip\",0,2,600", "+QIURC: \"dnsgip\",\"93.184.215.14\"" };
        QVERIFY(!P::dnsgipComplete(dns));
        dns << "+QIURC: \"dnsgip\",\"2606:2800:21f:cb07:6820:80da:af6b:8b2c\"";
        QVERIFY(P::dnsgipComplete(dns));
        QCOMPARE(P::dnsgip(dns).value("addresses").toStringList().size(), 2);
        QVERIFY(P::dnsgipComplete({ "+QIURC: \"dnsgip\",565" }));
    }

    void tables()
    {
        QVERIFY(qAbs(T::lteDlFrequencyMHz(2825) - 2627.5) < 1e-6);
        QVERIFY(qAbs(T::lteDlFrequencyMHz(6300) - 806.0) < 1e-6);
        QVERIFY(qAbs(T::lteDlFrequencyMHz(1501) - 1835.1) < 1e-6);
        QVERIFY(qAbs(T::lteUlFrequencyMHz(6300) - 847.0) < 1e-6);
        QCOMPARE(T::lteBandForEarfcn(39000)->band, 40);
        QVERIFY(qAbs(T::lteUlFrequencyMHz(39000) - T::lteDlFrequencyMHz(39000)) < 1e-9); // TDD
        QVERIFY(T::lteBandForEarfcn(99999) == nullptr);
        QCOMPARE(T::lteBandwidthMHz(5), 20.0);
        QCOMPARE(T::rsrpQuality(-110), 1);
        QCOMPARE(T::rsrpQuality(-85), 3);
        QCOMPARE(T::regStatusText(5), QStringLiteral("Registered (roaming)"));
        QCOMPARE(P::decodeGsmAlphaHex(QStringLiteral("4B6967656EFFFF")), QStringLiteral("Kigen"));
    }
};

QTEST_GUILESS_MAIN(TstParsers)
#include "tst_parsers.moc"
