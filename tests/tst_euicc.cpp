#include "uicc/Euicc.h"

#include <QtTest>

namespace {

QByteArray tlv(const QByteArray &tagHex, const QByteArray &value)
{
    QByteArray out = QByteArray::fromHex(tagHex);
    if (value.size() < 0x80) out.append(char(value.size()));
    else { out.append(char(0x81)); out.append(char(value.size())); }
    return out + value;
}

} // namespace

class TstEuicc : public QObject
{
    Q_OBJECT

private slots:
    void apdus()
    {
        // The exact APDU verified on the EC25.
        QCOMPARE(Euicc::getEidApdu(), QStringLiteral("80E2910006BF3E035C015A"));
        QCOMPARE(Euicc::profilesInfoApdu(), QStringLiteral("80E2910003BF2D00"));
        QCOMPARE(Euicc::euiccInfo2Apdu(), QStringLiteral("80E2910003BF2200"));
        QCOMPARE(Euicc::getResponseApdu(0x15), QStringLiteral("00C0000015"));
    }

    void splitResponse()
    {
        const Euicc::ApduResponse more = Euicc::splitResponse(QStringLiteral("6115"));
        QVERIFY(more.valid);
        QCOMPARE(more.sw, quint16(0x6115));
        QVERIFY(more.data.isEmpty());
        QVERIFY(!Euicc::splitResponse(QStringLiteral("9")).valid);
    }

    void eid()
    {
        // Shape of the real GET RESPONSE (EID replaced by a test value).
        const Euicc::ApduResponse r = Euicc::splitResponse(QStringLiteral("BF3E125A10890490321234512345123456789012359000"));
        QCOMPARE(r.sw, quint16(0x9000));
        QCOMPARE(Euicc::decodeEid(r.data), QStringLiteral("89049032123451234512345678901235"));
    }

    void iccid()
    {
        QCOMPARE(Euicc::decodeIccid(QByteArray::fromHex("988812010000000000F1")), QStringLiteral("8988211000000000001"));
    }

    void profiles()
    {
        auto profile = [](const QByteArray &iccidBcd, int state, const QByteArray &name, int cls) {
            QByteArray p = tlv("5A", QByteArray::fromHex(iccidBcd));
            p += tlv("9F70", QByteArray(1, char(state)));
            p += tlv("91", "SimNet");
            p += tlv("92", name);
            p += tlv("95", QByteArray(1, char(cls)));
            return tlv("E3", p);
        };
        const QByteArray list = profile("988812010000000000F1", 1, "SimNet IoT", 2)
                              + profile("988812010000000000F2", 0, "Provisioning", 1);
        const QByteArray resp = tlv("BF2D", tlv("A0", list));
        QString err;
        const QVariantList profiles = Euicc::decodeProfiles(resp, &err);
        QVERIFY(err.isEmpty());
        QCOMPARE(profiles.size(), 2);
        const QVariantMap first = profiles.at(0).toMap();
        QCOMPARE(first.value("iccid").toString(), QStringLiteral("8988211000000000001"));
        QCOMPARE(first.value("enabled").toBool(), true);
        QCOMPARE(first.value("provider").toString(), QStringLiteral("SimNet"));
        QCOMPARE(first.value("classText").toString(), QStringLiteral("Operational"));
        QCOMPARE(profiles.at(1).toMap().value("stateText").toString(), QStringLiteral("Disabled"));

        const QVariantList none = Euicc::decodeProfiles(tlv("BF2D", tlv("81", QByteArray(1, char(127)))), &err);
        QVERIFY(none.isEmpty());
        QCOMPARE(err, QStringLiteral("profileInfoListError 127"));
    }

    void info2()
    {
        QByteArray info = tlv("81", QByteArray::fromHex("020300")) + tlv("82", QByteArray::fromHex("020202"))
                        + tlv("83", QByteArray::fromHex("010203")) + tlv("84", QByteArray::fromHex("8101028203012340830200F0"));
        const QVariantMap m = Euicc::decodeEuiccInfo2(tlv("BF22", info));
        QCOMPARE(m.value("profileVersion").toString(), QStringLiteral("2.3.0"));
        QCOMPARE(m.value("svn").toString(), QStringLiteral("2.2.2"));
        QCOMPARE(m.value("freeNvmBytes").toInt(), 0x012340);
        QCOMPARE(m.value("installedApps").toInt(), 2);
    }

    void info1()
    {
        const QByteArray live = tlv("04", QByteArray::fromHex("81370F5125D0B1D408D4C3B232E6D25E795BEBFB"));
        const QByteArray test = tlv("04", QByteArray::fromHex("F54172BDF98A95D65CBEB88A38A1C11D800A85C3"));
        const QVariantMap m = Euicc::decodeEuiccInfo1(
            tlv("BF20", tlv("82", QByteArray::fromHex("020300")) + tlv("A9", live + test) + tlv("AA", live)));
        QCOMPARE(m.value("svn").toString(), QStringLiteral("2.3.0"));
        QCOMPARE(m.value("ciVerification").toStringList().size(), 2);
        QCOMPARE(m.value("ciSigning").toStringList(), QStringList{ QStringLiteral("81370F5125D0B1D408D4C3B232E6D25E795BEBFB") });
        // Names as in the Kigen SDK's trust anchors (GSMA RSP2 Root CI1; Test CI, RSPTEST).
        QCOMPARE(Euicc::ciName(m.value("ciSigning").toStringList().value(0)), QStringLiteral("GSMA CI (live)"));
        QCOMPARE(Euicc::ciName(m.value("ciVerification").toStringList().value(1)), QStringLiteral("GSMA test CI (SGP.26)"));
        QVERIFY(Euicc::ciName(QStringLiteral("00")).isEmpty());
    }

    void addresses()
    {
        QVariantMap m = Euicc::decodeConfiguredAddresses(tlv("BF3C", tlv("80", "smdp.example.com") + tlv("81", "lpa.ds.gsma.com")));
        QCOMPARE(m.value("defaultDp").toString(), QStringLiteral("smdp.example.com"));
        QCOMPARE(m.value("rootDs").toString(), QStringLiteral("lpa.ds.gsma.com"));
        m = Euicc::decodeConfiguredAddresses(tlv("BF3C", tlv("81", "lpa.ds.gsma.com")));
        QCOMPARE(m.value("defaultDp").toString(), QString());
        QCOMPARE(Euicc::configuredAddressesApdu(), QStringLiteral("80E2910003BF3C00"));
    }

    void notifications()
    {
        // seq 5 install, seq 6 disable+delete (two bits), no ICCID on the second.
        const QByteArray n1 = tlv("80", QByteArray::fromHex("05")) + tlv("81", QByteArray::fromHex("0780"))
                            + tlv("0C", "smdp.example.com") + tlv("5A", QByteArray::fromHex("988812010000000000F1"));
        const QByteArray n2 = tlv("80", QByteArray::fromHex("06")) + tlv("81", QByteArray::fromHex("0430"))
                            + tlv("0C", "dp.example");
        QString error;
        const QVariantList list = Euicc::decodeNotifications(tlv("BF28", tlv("A0", tlv("BF2F", n1) + tlv("BF2F", n2))), &error);
        QVERIFY(error.isEmpty());
        QCOMPARE(list.size(), 2);
        QCOMPARE(list.at(0).toMap().value("seqNumber").toInt(), 5);
        QCOMPARE(list.at(0).toMap().value("operation").toString(), QStringLiteral("install"));
        QCOMPARE(list.at(0).toMap().value("iccid").toString(), QStringLiteral("8988211000000000001"));
        QCOMPARE(list.at(1).toMap().value("operation").toString(), QStringLiteral("disable,delete"));
        QVERIFY(!list.at(1).toMap().contains("iccid"));
        // An empty list, then the error branch.
        QVERIFY(Euicc::decodeNotifications(tlv("BF28", tlv("A0", {}))).isEmpty());
        Euicc::decodeNotifications(tlv("BF28", tlv("81", QByteArray::fromHex("7F"))), &error);
        QCOMPARE(error, QStringLiteral("listNotificationsResultError 127"));
        QCOMPARE(Euicc::listNotificationApdu(), QStringLiteral("80E2910003BF2800"));
    }

    void truncated()
    {
        QList<Tlv::Node> nodes;
        QVERIFY(!Tlv::parse(QByteArray::fromHex("BF3E125A10"), &nodes));
    }
};

QTEST_GUILESS_MAIN(TstEuicc)
#include "tst_euicc.moc"
