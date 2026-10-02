#include "library/CommandLibrary.h"

#include <QtTest>

class TstLibrary : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QVERIFY(lib.loadFile(QStringLiteral(":/qmodem/commands.json")));
        QVERIFY(lib.commands().size() > 100);
        QVERIFY(!lib.areas().isEmpty());
        QVERIFY(!lib.macros().isEmpty());
    }

    void riskClassification_data()
    {
        QTest::addColumn<QString>("command");
        QTest::addColumn<QString>("risk");
        QTest::addColumn<bool>("known");
        QTest::newRow("query") << "AT+CFUN?" << "R" << true;
        QTest::newRow("radio off") << "AT+CFUN=4" << "W" << true;
        QTest::newRow("reboot") << "AT+CFUN=1,1" << "!" << true;
        QTest::newRow("bands") << "AT+QCFG=\"band\",0xd3,0x1a0000800d5,0x0,1" << "W" << true;
        QTest::newRow("band read") << "AT+QCFG=\"band\"" << "R" << true;
        QTest::newRow("factory") << "AT&F" << "!" << true;
        QTest::newRow("pin") << "AT+CPIN=\"1234\"" << "!" << true;
        QTest::newRow("cell lock") << "AT+QNWLOCK=\"common/4g\",1,6300,417" << "!" << true;
        QTest::newRow("cell unlock") << "AT+QNWLOCK=\"common/4g\",0" << "W" << true;
        QTest::newRow("eid") << "AT+CGLA=1,22,\"80E2910006BF3E035C015A\"" << "R" << true;
        QTest::newRow("unknown write") << "AT+FOO=1" << "W" << false;
        QTest::newRow("unknown test") << "AT+FOO=?" << "R" << false;
        QTest::newRow("lowercase") << "at+cfun=1,1" << "!" << true;
    }
    void riskClassification()
    {
        QFETCH(QString, command);
        QFETCH(QString, risk);
        QFETCH(bool, known);
        const QVariantMap c = lib.classify(command);
        QCOMPARE(c.value("risk").toString(), risk);
        QCOMPARE(c.value("known").toBool(), known);
    }

    void build()
    {
        QCOMPARE(lib.build(QStringLiteral("qping"), { { QStringLiteral("host"), QStringLiteral("1.1.1.1") } }),
                 QStringLiteral("AT+QPING=1,\"1.1.1.1\",4,4"));
        QCOMPARE(lib.build(QStringLiteral("qnwlock.set"), { { QStringLiteral("earfcn"), 6300 }, { QStringLiteral("pci"), 417 } }),
                 QStringLiteral("AT+QNWLOCK=\"common/4g\",1,6300,417"));
        QVERIFY(lib.classify(lib.build(QStringLiteral("qping"), {})).value("urc").toString() == QLatin1String("+QPING"));
    }

    void completion()
    {
        const QStringList c = lib.complete(QStringLiteral("AT+QGPS"));
        QVERIFY(c.contains(QStringLiteral("AT+QGPS?")));
        QVERIFY(c.size() <= 12);
        QVERIFY(lib.complete(QStringLiteral("A")).isEmpty());
    }

    void userOverride()
    {
        CommandLibrary l;
        QVERIFY(l.loadFile(QStringLiteral(":/qmodem/commands.json")));
        const int before = int(l.commands().size());
        QVERIFY(l.loadJson(R"({"commands":[{"id":"cfun.reset","area":"power","template":"AT+CFUN=1,1","summary":"custom","risk":"!"},
                                            {"id":"custom.x","area":"general","template":"AT+QXYZ","summary":"x","risk":"R"}]})"));
        QCOMPARE(int(l.commands().size()), before + 1);
        QCOMPARE(l.entry(QStringLiteral("cfun.reset")).value("summary").toString(), QStringLiteral("custom"));
    }

private:
    CommandLibrary lib;
};

QTEST_GUILESS_MAIN(TstLibrary)
#include "tst_library.moc"
