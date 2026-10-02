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

    void truncated()
    {
        QList<Tlv::Node> nodes;
        QVERIFY(!Tlv::parse(QByteArray::fromHex("BF3E125A10"), &nodes));
    }
};

QTEST_GUILESS_MAIN(TstEuicc)
#include "tst_euicc.moc"
