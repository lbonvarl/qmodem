#include "uicc/Euicc.h"

#include <QJsonDocument>
#include <QJsonObject>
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

    // ISO/IEC 7816-4 class byte: channels 0-3 in the first interindustry
    // encoding (b4b3 secure messaging), 4-19 in the further one (b6).
    void classByteChannels()
    {
        QCOMPARE(Euicc::claWithChannel(0x80, 4), quint8(0xC0));
        QCOMPARE(Euicc::claWithChannel(0x00, 19), quint8(0x4F));
        QCOMPARE(Euicc::claWithChannel(0x08, 6), quint8(0x62));  // SM, header not processed
        QCOMPARE(Euicc::claWithChannel(0x0C, 4), quint8(0x60));  // SM, header authenticated
        QCOMPARE(Euicc::claWithChannel(0x84, 4), quint8(0xE0));  // GlobalPlatform secured
        QCOMPARE(Euicc::claWithChannel(0x91, 7), quint8(0xD3));  // chaining, no SM
        QCOMPARE(Euicc::claWithChannel(0x62, 1), quint8(0x09));
        QCOMPARE(Euicc::claWithChannel(0xE0, 0), quint8(0x88));
        QCOMPARE(Euicc::claWithChannel(0xD3, 3), quint8(0x93));
        // Every SM class keeps an SM indication across the encodings.
        for (int cla : { 0x04, 0x08, 0x0C, 0x84, 0x88, 0x8C })
            QVERIFY(Euicc::claWithChannel(Euicc::claWithChannel(quint8(cla), 9), 1) & 0x0C);

        // AT+CSIM: the class byte of the channel the card handed out, up to 19.
        QCOMPARE(Euicc::withChannel(Euicc::getEidApdu(), 4), QStringLiteral("C0E2910006BF3E035C015A"));
        QCOMPARE(Euicc::withChannel(Euicc::getResponseApdu(0x15), 19), QStringLiteral("4FC0000015"));
        QCOMPARE(Euicc::withChannel(Euicc::selectAidApdu(QString::fromLatin1(Euicc::IsdrAid)), 5),
                 QStringLiteral("41A4040010A0000005591010FFFFFFFF8900000100"));
        QVERIFY(Euicc::withChannel(Euicc::getEidApdu(), 20).isEmpty());
        QVERIFY(Euicc::withChannel(Euicc::getEidApdu(), -1).isEmpty());
    }

    // 6Cxx: the same command again with Le = xx (ISO/IEC 7816-4).
    void exactLength()
    {
        QCOMPARE(Euicc::withLe(QStringLiteral("00C0000000"), 0x15), QStringLiteral("00C0000015"));   // case 2
        QCOMPARE(Euicc::withLe(Euicc::getEidApdu(), 0x15), QStringLiteral("80E2910006BF3E035C015A15")); // case 3
        QCOMPARE(Euicc::withLe(QStringLiteral("80E2910006BF3E035C015A00"), 0x15), QStringLiteral("80E2910006BF3E035C015A15"));
        QCOMPARE(Euicc::withLe(QStringLiteral("80CA00FE"), 0x08), QStringLiteral("80CA00FE08"));   // case 1
        QVERIFY(Euicc::withLe(QStringLiteral("80E2"), 0x15).isEmpty());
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

    // ---- SGP.32

    void eimConfiguration()
    {
        QCOMPARE(Euicc::eimConfigurationApdu(), QStringLiteral("80E2910003BF5500"));
        // The layout of an IoT eUICC's answer (EC25, 2026-10-13), with test values.
        const QByteArray spki = QByteArray::fromHex("301306072A8648CE3D020106082A8648CE3D030107")
                              + tlv("03", QByteArray::fromHex("0004") + QByteArray(32, '\x11') + QByteArray(32, '\x22'));
        QByteArray eim = tlv("80", "eim.example.com") + tlv("82", QByteArray::fromHex("02"))
                       + tlv("A5", tlv("A0", spki)) + tlv("A6", tlv("A0", spki))
                       + tlv("87", QByteArray::fromHex("06C0")) + tlv("88", QByteArray::fromHex("81370F5125D0B1D408D4C3B232E6D25E795BEBFB"))
                       + tlv("89", {});
        bool ok = false;
        const QVariantList eims = Euicc::decodeEimConfiguration(tlv("BF55", tlv("A0", tlv("30", eim))), &ok);
        QVERIFY(ok);
        QCOMPARE(eims.size(), 1);
        const QVariantMap e = eims.at(0).toMap();
        QCOMPARE(e.value("eimId").toString(), QStringLiteral("eim.example.com"));
        QCOMPARE(e.value("eimIdTypeText").toString(), QStringLiteral("FQDN"));
        QCOMPARE(e.value("protocols").toStringList(), QStringList({ "https-retrieve", "coaps-retrieve" }));
        QVERIFY(e.value("indirectProfileDownload").toBool());
        QVERIFY(!e.contains("counterValue")); // the card leaves it out
        QCOMPARE(e.value("keyType").toString(), QStringLiteral("publicKey"));
        // The key comes back as a whole SubjectPublicKeyInfo.
        QVERIFY(e.value("key").toString().startsWith(QLatin1String("3059301306072A8648CE3D0201")));
        QCOMPARE(e.value("keyFingerprint").toString().size(), 16);
        QCOMPARE(e.value("tlsKeyType").toString(), QStringLiteral("publicKey"));
        QCOMPARE(Euicc::ciName(e.value("euiccCiPKId").toString()), QStringLiteral("GSMA CI (live)"));

        // An SGP.22 eUICC has no answer; an IoT one without an eIM has an empty list.
        QVERIFY(Euicc::decodeEimConfiguration(QByteArray::fromHex("6D00"), &ok).isEmpty());
        QVERIFY(!ok);
        QVERIFY(Euicc::decodeEimConfiguration(tlv("BF55", tlv("A0", {})), &ok).isEmpty());
        QVERIFY(ok);
    }

    void connectivityParameters()
    {
        QCOMPARE(Euicc::connectivityParametersApdu(), QStringLiteral("80E2910003BF5F00"));
        // What the IoT eUICC answers: parametersNotAvailable.
        QVariantMap m = Euicc::decodeConnectivityParameters(QByteArray::fromHex("BF5F03810101"));
        QCOMPARE(m.value("available").toBool(), false);
        QCOMPARE(m.value("errorText").toString(), QStringLiteral("not available"));
        m = Euicc::decodeConnectivityParameters(tlv("BF5F", tlv("A0", tlv("81", QByteArray::fromHex("0102")))));
        QVERIFY(m.value("available").toBool());
        QCOMPARE(m.value("httpParams").toString(), QStringLiteral("0102"));
    }

    void packageResults()
    {
        QCOMPARE(Euicc::euiccPackageResultsApdu(), QStringLiteral("80E2910007BF2B04A0028200"));
        const QByteArray data = tlv("80", "eim.example.com") + tlv("81", QByteArray::fromHex("05")) + tlv("83", QByteArray::fromHex("03"))
                              + tlv("30", tlv("83", QByteArray::fromHex("00")) + tlv("8C", QByteArray::fromHex("14")));
        const QByteArray ok = tlv("BF51", tlv("A0", tlv("30", data) + tlv("5F37", QByteArray(64, 'S'))));
        const QByteArray err = tlv("BF51", tlv("A1", tlv("30", tlv("80", "eim.example.com") + tlv("81", QByteArray::fromHex("06"))
                                                           + tlv("02", QByteArray::fromHex("04")))
                                                   + tlv("5F37", QByteArray(64, 'S'))));
        const QByteArray unsignedErr = tlv("BF51", tlv("A2", tlv("80", "eim.example.com") + tlv("8F", QByteArray::fromHex("0F"))));
        QString error;
        const QVariantList list = Euicc::decodeEuiccPackageResults(tlv("BF2B", tlv("A2", ok + err + unsignedErr)), &error);
        QVERIFY(error.isEmpty());
        QCOMPARE(list.size(), 3);
        QVariantMap r = list.at(0).toMap();
        QCOMPARE(r.value("kind").toString(), QStringLiteral("result"));
        QCOMPARE(r.value("seqNumber").toInt(), 3);
        QCOMPARE(r.value("counterValue").toInt(), 5);
        QCOMPARE(r.value("results").toStringList(), QStringList({ "enable: ok", "rollback: rollback not available" }));
        r = list.at(1).toMap();
        QCOMPARE(r.value("kind").toString(), QStringLiteral("error"));
        QCOMPARE(r.value("errorText").toString(), QStringLiteral("replay error"));
        r = list.at(2).toMap();
        QCOMPARE(r.value("kind").toString(), QStringLiteral("unsignedError"));
        QCOMPARE(r.value("errorText").toString(), QStringLiteral("size overflow"));
        QVERIFY(Euicc::decodeEuiccPackageResults(QByteArray::fromHex("BF2B02A200")).isEmpty());
    }

    void iotInfo()
    {
        const QByteArray info = tlv("81", QByteArray::fromHex("020300")) + tlv("82", QByteArray::fromHex("020300"))
                              + tlv("90", QByteArray::fromHex("01"))
                              + tlv("B4", tlv("A0", tlv("04", QByteArray::fromHex("010200"))) + tlv("81", {}));
        const QVariantMap m = Euicc::decodeEuiccInfo2(tlv("BF22", info));
        QCOMPARE(m.value("ipaMode").toString(), QStringLiteral("IPAe"));
        QCOMPARE(m.value("iotVersions").toStringList(), QStringList({ "1.2.0" }));
        QVERIFY(m.value("ecallSupported").toBool());
        QVERIFY(!m.value("fallbackSupported").toBool());
        // The IoT eUICC reports neither.
        QVERIFY(!Euicc::decodeEuiccInfo2(tlv("BF22", tlv("81", QByteArray::fromHex("020301")))).contains("ipaMode"));

        // ProfileInfo: eCall indication and fallback attribute.
        const QByteArray p = tlv("5A", QByteArray::fromHex("98001032547698103214")) + tlv("9F70", QByteArray::fromHex("00"))
                           + QByteArray::fromHex("9F7B01FF") + QByteArray::fromHex("9F2601FF");
        const QVariantMap profile = Euicc::decodeProfiles(tlv("BF2D", tlv("A0", tlv("E3", p)))).value(0).toMap();
        QCOMPARE(profile.value("iccid").toString(), QStringLiteral("89000123456789012341"));
        QVERIFY(profile.value("ecall").toBool());
        QVERIFY(profile.value("fallback").toBool());
        QVERIFY(!profile.contains("fallbackAllowed"));
    }

    void downloadTrigger()
    {
        // ESipa ProfileDownloadTriggerRequest, as `ipa process` decodes it.
        QCOMPARE(Euicc::profileDownloadTrigger(QStringLiteral("LPA:1$smdp.invalid$TEST")).toHex().toUpper(),
                 QByteArray("BF5417A01580133124736D64702E696E76616C69642454455354"));
        QCOMPARE(Euicc::profileDownloadTrigger({}).toHex().toUpper(), QByteArray("BF5404A0028100"));
        QCOMPARE(Euicc::profileDownloadTrigger({}, true).toHex().toUpper(), QByteArray("BF5404A002A200"));
        QCOMPARE(Euicc::profileDownloadTrigger(QStringLiteral("ds.example"), true).toHex().toUpper(),
                 QByteArray("BF5410A00EA20C800A") + QByteArray("ds.example").toHex().toUpper());
        // A long code takes a two-byte length.
        const QString longCode = QStringLiteral("1$smdp.example.com$") + QString(150, u'A');
        QCOMPARE(Euicc::profileDownloadTrigger(longCode).left(3), QByteArray::fromHex("BF5481"));

        const QJsonObject json = QJsonDocument::fromJson(Euicc::eimPackageJson(Euicc::profileDownloadTrigger({}))).object();
        QCOMPARE(json.value("header").toObject().value("functionExecutionStatus").toObject().value("status").toString(),
                 QStringLiteral("Executed-Success"));
        QCOMPARE(QByteArray::fromBase64(json.value("profileDownloadTriggerRequest").toString().toLatin1()).toHex().toUpper(),
                 QByteArray("BF5404A0028100"));
    }

    void packageResult()
    {
        // What `ipa process` returned when the SM-DP+ could not be reached (eimPackageResult "v1QFMAOAAX8=").
        QVariantMap m = Euicc::decodeEimPackageResult(QByteArray::fromBase64("v1QFMAOAAX8="));
        QCOMPARE(m.value("type").toString(), QStringLiteral("profileDownloadTriggerResult"));
        QCOMPARE(m.value("ok").toBool(), false);
        QCOMPARE(m.value("errorReason").toInt(), 127);

        // An installed profile: ProfileInstallationResult with a success result.
        const QByteArray meta = tlv("BF2F", tlv("80", QByteArray::fromHex("07")) + tlv("81", QByteArray::fromHex("0780"))
                                                + tlv("0C", "smdp.example.com") + tlv("5A", QByteArray::fromHex("988812010000000000F1")));
        auto pir = [&meta](const QByteArray &finalResult) {
            const QByteArray data = tlv("80", QByteArray(16, '\x01')) + meta + tlv("06", QByteArray::fromHex("2B0601"))
                                  + tlv("A2", finalResult);
            return tlv("BF37", tlv("BF27", data) + tlv("5F37", QByteArray(64, 'S')));
        };
        m = Euicc::decodeEimPackageResult(tlv("BF54", pir(tlv("A0", tlv("4F", QByteArray::fromHex("A0000005591010FFFFFFFF8900001200"))
                                                                     + tlv("04", {})))));
        QVERIFY(m.value("ok").toBool());
        QCOMPARE(m.value("iccid").toString(), QStringLiteral("8988211000000000001"));
        QCOMPARE(m.value("aid").toString(), QStringLiteral("A0000005591010FFFFFFFF8900001200"));
        m = Euicc::decodeEimPackageResult(tlv("BF54", pir(tlv("A1", tlv("80", QByteArray::fromHex("05")) + tlv("81", QByteArray::fromHex("09"))))));
        QVERIFY(!m.value("ok").toBool());
        QCOMPARE(m.value("errorText").toString(), QStringLiteral("the ICCID is already on the eUICC"));
    }
};

QTEST_GUILESS_MAIN(TstEuicc)
#include "tst_euicc.moc"
