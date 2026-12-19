#include "library/CommandLibrary.h"
#include "modems/ModemProfile.h"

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

    // Every modem profile has macros (the Terminal page would show an empty card
    // otherwise), and macros only read: they are skipped in read-only mode.
    void macrosPerModem()
    {
        for (const ModemProfile &p : ModemProfiles::all()) {
            int count = 0;
            for (const QVariant &v : lib.macros())
                if (v.toMap().value("modems").toStringList().contains(p.id)) ++count;
            QVERIFY2(count > 0, qPrintable(p.id));
        }
        for (const QVariant &v : lib.macros()) {
            const QVariantMap m = v.toMap();
            for (const QString &c : m.value("commands").toStringList()) {
                const QVariantMap cls = lib.classify(c);
                QVERIFY2(cls.value("risk").toString() == QLatin1String("R"), qPrintable(m.value("id").toString() + ": " + c));
                // Library entries carry the risk and status; an unknown command would be guessed.
                QVERIFY2(cls.value("known").toBool(), qPrintable(m.value("id").toString() + ": " + c));
            }
        }
    }

    void cinterionMacros()
    {
        QStringList ids;
        for (const QVariant &v : lib.macros()) {
            const QVariantMap m = v.toMap();
            if (!m.value("modems").toStringList().contains(QStringLiteral("cinterion-els61"))) continue;
            ids << m.value("id").toString();
            for (const QString &c : m.value("commands").toStringList()) {
                // No Quectel/Sierra commands, no GNSS (the module has no receiver), and
                // no AT+CPINR (firmware 02.000 answers +CME ERROR).
                QVERIFY2(!c.contains(QLatin1String("GPS")) && !c.contains(QLatin1String("GNSS")) && c != QLatin1String("AT+CPINR"), qPrintable(c));
                const QString support = lib.entry(lib.classify(c).value("id").toString())
                                            .value("support").toMap().value("cinterion-els61").toString();
                QVERIFY2(support != QLatin1String("unsupported"), qPrintable(c));
            }
        }
        QCOMPARE(ids, QStringList({ "cinterion-status", "cinterion-cells", "cinterion-radio-config", "cinterion-sim", "cinterion-data" }));
        QCOMPARE(lib.entry(QStringLiteral("cpinr")).value("support").toMap().value("cinterion-els61").toString(), QStringLiteral("unsupported"));
        QCOMPARE(lib.classify(QStringLiteral("AT^SPIC=\"P2\",1")).value("id").toString(), QStringLiteral("cinterion.spic"));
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
        QTest::newRow("assignment ending in query") << "AT+FOO=1?" << "W" << false;
        QTest::newRow("assignment ending in test") << "AT+CPIN=1234=?" << "!" << true;
        QTest::newRow("unknown test") << "AT+FOO=?" << "R" << false;
        QTest::newRow("lowercase") << "at+cfun=1,1" << "!" << true;
        QTest::newRow("sierra band read") << "AT!BAND?" << "R" << true;
        QTest::newRow("sierra band set") << "AT!BAND=09" << "W" << true;
        QTest::newRow("sierra rat set") << "AT!SELRAT=06" << "W" << true;
        QTest::newRow("sierra reset") << "AT!RESET" << "!" << true;
        QTest::newRow("sierra usbcomp") << "AT!USBCOMP=1,1,0000010D" << "!" << true;
        QTest::newRow("sierra unlock") << "AT!ENTERCND=\"A710\"" << "R" << true;
        // Raw APDUs are rated by what they do: reads and ES10 read requests pass read-only mode.
        QTest::newRow("csim manage channel") << "AT+CSIM=10,\"0070000001\"" << "R" << true;
        QTest::newRow("csim eid") << "AT+CSIM=44,\"81E2910006BF3E035C015A\"" << "R" << true;
        QTest::newRow("csim update binary") << "AT+CSIM=14,\"00D6000002AABB\"" << "!" << true;
        QTest::newRow("cgla delete profile") << "AT+CGLA=1,22,\"81E2910006BF33035A0102\"" << "!" << true;
        QTest::newRow("cgla store data continued") << "AT+CGLA=1,22,\"81E2110106BF3E035C015A\"" << "!" << true;
        QTest::newRow("cgla malformed") << "AT+CGLA=1,4,\"81E2\"" << "!" << true;
        // A command line is as risky as its riskiest command; quoted ';' does not split it.
        QTest::newRow("chained reset") << "AT+QADC=0;+CFUN=1,1" << "!" << true;
        QTest::newRow("chained reads") << "AT+CFUN?;+CGMM" << "R" << true;
        QTest::newRow("chained unknown") << "AT+CGMM;+FOO=1" << "W" << false;
        QTest::newRow("quoted semicolon") << "AT+QICSGP=1,1,\"a;b\",\"\",\"\",1" << "W" << true;
        // A placeholder stands for one parameter of its type, not for the rest of the line.
        QTest::newRow("qicsgp read") << "AT+QICSGP=1" << "R" << true;
        QTest::newRow("qicsgp write") << "AT+QICSGP=1,1,\"apn\",\"user\",\"pw\",1" << "W" << true;
        // Unknown actions without a query are writes: dialling, hanging up, resets.
        QTest::newRow("unknown action") << "AT+FOO" << "W" << false;
        QTest::newRow("unknown query") << "AT+FOO?" << "R" << false;
        QTest::newRow("dial") << "ATD*99#" << "W" << true;
        QTest::newRow("hang up") << "ATH" << "W" << true;
        QTest::newRow("profile reset") << "ATZ0" << "W" << true;
        QTest::newRow("profile store") << "AT&W0" << "W" << true;
        QTest::newRow("cinterion power off") << "AT^SMSO" << "!" << true;
        QTest::newRow("nordic modem reset") << "AT#XMODEMRESET" << "!" << true;
        QTest::newRow("identification") << "ATI1" << "R" << true;
        QTest::newRow("extended error") << "AT+CEER" << "R" << true;
        QTest::newRow("nordic version") << "AT%SHORTSWVER" << "R" << true;
        QTest::newRow("pin retries for one code") << "AT+CPINR=\"SIM PIN\"" << "R" << true;
        QTest::newRow("addresses of one context") << "AT+CGPADDR=0" << "R" << true;
        QTest::newRow("test form of a dangerous command") << "AT+CPWD=?" << "R" << true;
        QTest::newRow("cinterion setting read") << "AT^SCFG=\"Radio/Band\"" << "R" << true;
        QTest::newRow("cinterion setting write") << "AT^SCFG=\"Radio/Band\",\"1\"" << "W" << false;
    }

    // Every entry built with its defaults is recognised, and never as less risky than it is.
    void entriesMatchThemselves()
    {
        for (const QVariant &v : lib.commands()) {
            const QVariantMap e = v.toMap();
            const QString id = e.value("id").toString();
            const QString built = lib.build(id, {});
            if (built.contains(u'{')) continue; // a parameter without a default
            const QVariantMap c = lib.classify(built);
            QVERIFY2(c.value("known").toBool(), qPrintable(id + ": " + built));
            if (id == QLatin1String("csim") || id == QLatin1String("cgla")) continue; // rated by their APDU
            QVERIFY2(c.value("riskLevel").toInt() >= CommandLibrary::riskLevel(e.value("risk").toString()), qPrintable(id + ": " + built));
        }
    }

    void vendorsAndSupport()
    {
        QCOMPARE(CommandLibrary::vendorOf(QStringLiteral("AT!GSTATUS?")), QStringLiteral("sierra"));
        QCOMPARE(CommandLibrary::vendorOf(QStringLiteral("AT^SMONI")), QStringLiteral("cinterion"));
        QCOMPARE(CommandLibrary::vendorOf(QStringLiteral("AT$QCRMCALL?")), QStringLiteral("qualcomm"));
        QCOMPARE(CommandLibrary::vendorOf(QStringLiteral("at+qeng=\"servingcell\"")), QStringLiteral("quectel"));
        QCOMPARE(CommandLibrary::vendorOf(QStringLiteral("AT+CEREG?")), QStringLiteral("3gpp"));
        QCOMPARE(lib.entry(QStringLiteral("s.gstatus")).value("vendor").toString(), QStringLiteral("sierra"));
        QCOMPARE(lib.entry(QStringLiteral("csub")).value("vendor").toString(), QStringLiteral("quectel")); // explicit
        QCOMPARE(lib.entry(QStringLiteral("cereg")).value("support").toMap().value("sierra-wp76").toString(), QStringLiteral("verified"));
        QCOMPARE(lib.entry(QStringLiteral("ccho")).value("support").toMap().value("sierra-wp76").toString(), QStringLiteral("unsupported"));
        for (const QVariant &v : lib.commands()) {
            const QVariantMap e = v.toMap();
            QVERIFY2(!e.contains("ec25"), qPrintable(e.value("id").toString()));
            QVERIFY2(!e.value("vendor").toString().isEmpty(), qPrintable(e.value("id").toString()));
        }
        for (const QVariant &v : lib.macros())
            QVERIFY2(v.toMap().contains("modems"), qPrintable(v.toMap().value("id").toString()));

        // v1.0 user files still load: "ec25" becomes support["quectel-ec25"].
        CommandLibrary l;
        QVERIFY(l.loadJson(R"({"commands":[{"id":"mine","area":"radio","template":"AT+QFOO","summary":"x","risk":"R","ec25":"verified"}]})"));
        const QVariantMap e = l.entry(QStringLiteral("mine"));
        QCOMPARE(e.value("support").toMap().value("quectel-ec25").toString(), QStringLiteral("verified"));
        QCOMPARE(e.value("vendor").toString(), QStringLiteral("quectel"));
        QVERIFY(!e.contains("ec25"));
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

    void sensitiveArguments()
    {
        for (const QString &cmd : { QStringLiteral("AT+CPIN=1234;+CFUN?"), QStringLiteral("at+cpin = 1234"),
                                    QStringLiteral("AT+CSQ;+CPWD=\"SC\",1234,5678;+CPIN=?"),
                                    QStringLiteral("AT+CLCK=\"SC\", 1,1234"), QStringLiteral("AT!ENTERCND=\"1234") })
            QVERIFY2(lib.classify(cmd).value("sensitiveInput").toBool(), qPrintable(cmd));
        for (const QString &cmd : { QStringLiteral("AT+CPIN?"), QStringLiteral("AT+CPWD=?"),
                                    QStringLiteral("AT+CLCK=\"SC\",2"), QStringLiteral("AT+CIMI;+CGPADDR=1") })
            QVERIFY2(!lib.classify(cmd).value("sensitiveInput").toBool(), qPrintable(cmd));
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
