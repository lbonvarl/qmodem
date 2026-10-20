#include "util/Redact.h"

#include <QtTest>

// Redaction mode on free text: the lines are the recorded formats of tools/sim.
class TstRedact : public QObject
{
    Q_OBJECT

private slots:
    void masked_data()
    {
        QTest::addColumn<QString>("in");
        QTest::addColumn<QString>("out");
        // ICCID, EID, IMEI, IMSI
        QTest::newRow("qccid") << "+QCCID: 8988211000000000001F" << "+QCCID: 8988••••••••";
        QTest::newRow("ccid") << "+CCID: 8988211000000000003,89049032123451234512345678901235"
                              << "+CCID: 8988••••••••,8904••••••••";
        QTest::newRow("xiccid") << "%XICCID: 8988211000000000001" << "%XICCID: 8988••••••••";
        QTest::newRow("hex iccid") << "ICCID 89882110000000000AFF" << "ICCID 8988••••••••";
        QTest::newRow("imsi") << "001010123456789" << "0010••••••••";
        // registration and serving cell: cell identity, TAC, LAC
        QTest::newRow("cereg") << "+CEREG: 2,5,\"1A2B\",\"95\",\"1A2B301\",7" << "+CEREG: 2,5,\"••••\",\"95\",\"••••\",7";
        QTest::newRow("cereg timers") << "+CEREG: 4,1,\"76C1\",\"0188D616\",7,,,\"00000101\",\"00100001\""
                                      << "+CEREG: 4,1,\"••••\",\"••••\",7,,,\"00000101\",\"00100001\"";
        QTest::newRow("cgreg") << "+CGREG: 2,5,\"FFFE\",\"1A2B301\",7" << "+CGREG: 2,5,\"••••\",\"••••\",7";
        QTest::newRow("creg urc") << "+CREG: 1,\"FFFE\",\"1A2B301\",7" << "+CREG: 1,\"••••\",\"••••\",7";
        QTest::newRow("xmonitor")
            << "%XMONITOR: 1,\"SimNet\",\"SimNet\",\"00101\",\"1A2B\",7,3,\"01A2B301\",114,1501,-100,12,\"0010\",\"00000101\",\"00100001\",\"00000000\""
            << "%XMONITOR: 1,\"SimNet\",\"SimNet\",\"00101\",\"••••\",7,3,\"••••\",114,1501,-100,12,\"0010\",\"00000101\",\"00100001\",\"00000000\"";
        QTest::newRow("ncellmeas") << "%NCELLMEAS: 0,\"01A2B301\",\"00101\",\"1A2B\",65535,1501,114,40"
                                   << "%NCELLMEAS: 0,\"••••\",\"00101\",\"••••\",65535,1501,114,40";
        QTest::newRow("qeng lte") << "+QENG: \"servingcell\",\"NOCONN\",\"LTE\",\"FDD\",1,1,1A2B301,114,1501,3,4,4,1A2B,-100,-10,-70,12,30"
                                  << "+QENG: \"servingcell\",\"NOCONN\",\"LTE\",\"FDD\",1,1,••••,114,1501,3,4,4,••••,-100,-10,-70,12,30";
        QTest::newRow("qeng wcdma") << "+QENG: \"servingcell\",\"NOCONN\",\"WCDMA\",001,01,1A2B,3C4D5E6,10564,296,2,-91,-6,-,-,-,-,-"
                                    << "+QENG: \"servingcell\",\"NOCONN\",\"WCDMA\",001,01,••••,••••,10564,296,2,-91,-6,-,-,-,-,-";
        QTest::newRow("smoni") << "^SMONI: 4G,1501,3,20,20,FDD,001,01,1A2B,1A2B304,114,28,-103,-8.5,NOCONN"
                               << "^SMONI: 4G,1501,3,20,20,FDD,001,01,••••,••••,114,28,-103,-8.5,NOCONN";
        QTest::newRow("gstatus tac") << "Tx Power:      --\t\tTAC:         1A2B (6699)" << "Tx Power:      --\t\tTAC:         ••••";
        QTest::newRow("gstatus ci") << "RSRQ (dB):     -14\t\tCell ID:     01A2B301 (27439873)" << "RSRQ (dB):     -14\t\tCell ID:     ••••";
        QTest::newRow("lteinfo") << "             2825 001  01 6699 01A2B301  7 4 4  -4 114 -12.5 -113.3  -78.0  16"
                                 << "             2825 001  01 •••• ••••  7 4 4  -4 114 -12.5 -113.3  -78.0  16";
        QTest::newRow("cell change") << "Cell change: PCI 114 (CI 01A2B301) → PCI 349 (CI 01A2B302) (EARFCN 2825, band 7)"
                                     << "Cell change: PCI 114 (CI ••••) → PCI 349 (CI ••••) (EARFCN 2825, band 7)";
        // addresses
        QTest::newRow("cgpaddr") << "+CGPADDR: 1,\"10.64.12.34\"" << "+CGPADDR: 1,\"10.•.•.•\"";
        QTest::newRow("cgpaddr ipv6") << "+CGPADDR: 1,\"10.64.12.34\",\"2001:db8:85a3::8a2e:370:7334\""
                                      << "+CGPADDR: 1,\"10.•.•.•\",\"••••:••••\"";
        QTest::newRow("link local") << "+CGPADDR: 2,fe80::1" << "+CGPADDR: 2,••••:••••";
        QTest::newRow("cgcontrdp") << "+CGCONTRDP: 1,5,\"internet\",\"10.64.12.34.255.0.0.0\",\"10.64.12.35\",\"8.8.8.8\",\"0.0.0.0\""
                                   << "+CGCONTRDP: 1,5,\"internet\",\"10.•.•.•\",\"10.•.•.•\",\"8.•.•.•\",\"0.0.0.0\"";
        QTest::newRow("coords") << "+QGPSLOC: 123519.0,48.117300,N" << "+QGPSLOC: 123519.0,••.•••,N";
    }
    void masked()
    {
        QFETCH(QString, in);
        QFETCH(QString, out);
        QCOMPARE(Redact::text(in), out);
    }

    void kept_data()
    {
        QTest::addColumn<QString>("line");
        QTest::newRow("echo") << "AT+QENG=\"servingcell\"";
        QTest::newRow("cereg query") << "AT+CEREG?";
        QTest::newRow("firmware") << "Revision: SWI9X07Y_02.37.06.05 b15b59 jenkins 2022/09/27 07:54:33";
        QTest::newRow("version") << "Revision: EG91NAXGAR07A03M1G";
        QTest::newRow("clock") << "+CCLK: \"26/10/05,19:32:59+08\"";
        QTest::newRow("gstatus time") << "Current Time:  2237\t\tTemperature: 33";
        QTest::newRow("neighbour") << "+QENG: \"neighbourcell intra\",\"LTE\",1501,114,-14,-80,-20,16,7,30,12,62";
        QTest::newRow("qcsq") << "+QCSQ: \"LTE\",-70,-100,120,-11";
        QTest::newRow("band") << "+QNWINFO: \"FDD LTE\",\"00101\",\"LTE BAND 7\",2825";
        QTest::newRow("cops") << "+COPS: 0,0,\"SimNet\",7";
        QTest::newRow("cereg short") << "+CEREG: 0,5";
        QTest::newRow("counter") << "Reset Counter: 1234567";
        QTest::newRow("unassigned") << "+CGDCONT: 1,\"IP\",\"internet\",\"0.0.0.0\",0,0,0,0";
        QTest::newRow("uptime") << "uptime 12:34:56";
        QTest::newRow("lteinfo header") << "Serving:   EARFCN MCC MNC   TAC      CID Bd D U SNR PCI  RSRQ   RSRP   RSSI RXLV";
    }
    void kept()
    {
        QFETCH(QString, line);
        QCOMPARE(Redact::text(line), line);
    }
};

QTEST_GUILESS_MAIN(TstRedact)
#include "tst_redact.moc"
