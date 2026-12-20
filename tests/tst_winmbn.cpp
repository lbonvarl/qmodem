// Windows' mobile broadband service as qmodem's ModemManager and NetworkManager
// (system/WinMbn): the profile XML both ways, the NetworkManager-like states,
// and a live query of this machine, which needs no modem. Windows only.

#include "system/NetworkManagerClient.h"
#include "system/WinMbn.h"

#include <QSignalSpy>
#include <QTest>

namespace {

// Test values; the shape of the profiles Windows provisions for the EC25.
const QString provisioned = QStringLiteral(
    "<?xml version=\"1.0\"?>\n"
    "<MBNProfileExt xmlns=\"http://www.microsoft.com/networking/WWAN/profile/v4\">"
    "<Name>!!##MBIMModemProvisionedContextInternetProfile##8988211000000000001</Name>"
    "<IsDefault>false</IsDefault><ProfileCreationType>DeviceProvisioned</ProfileCreationType>"
    "<SubscriberID>001010123456789</SubscriberID><SimIccID>8988211000000000001</SimIccID>"
    "<ConnectionMode>auto</ConnectionMode>"
    "<Context><AccessString>iot.example</AccessString><Compression>DISABLE</Compression>"
    "<AuthProtocol>NONE</AuthProtocol><IPType>IPv4</IPType></Context></MBNProfileExt>");

} // namespace

class TstWinMbn : public QObject
{
    Q_OBJECT

private slots:
    void parseProvisioned()
    {
        const QVariantMap p = WinMbn::parseProfile(provisioned);
        QCOMPARE(p.value("name").toString(), QStringLiteral("!!##MBIMModemProvisionedContextInternetProfile##8988211000000000001"));
        QCOMPARE(p.value("apn").toString(), QStringLiteral("iot.example"));
        QCOMPARE(p.value("username").toString(), QString());
        QVERIFY(p.value("autoconnect").toBool());
        QVERIFY(!p.value("homeOnly").toBool());
        QCOMPARE(p.value("ipType").toString(), QStringLiteral("ipv4"));
        QCOMPARE(p.value("iccid").toString(), QStringLiteral("8988211000000000001"));
        QCOMPARE(p.value("subscriberId").toString(), QStringLiteral("001010123456789"));
        QVERIFY(!p.value("isDefault").toBool());
    }

    // What qmodem writes reads back as the profile it came from.
    void roundTrip_data()
    {
        QTest::addColumn<bool>("autoconnect");
        QTest::addColumn<bool>("homeOnly");
        QTest::addColumn<QString>("user");
        QTest::addColumn<QString>("mode");
        QTest::newRow("manual") << false << false << QString() << QStringLiteral("manual");
        QTest::newRow("auto") << true << false << QStringLiteral("web") << QStringLiteral("auto");
        QTest::newRow("home only") << true << true << QString() << QStringLiteral("auto-home");
    }
    void roundTrip()
    {
        QFETCH(bool, autoconnect);
        QFETCH(bool, homeOnly);
        QFETCH(QString, user);
        QFETCH(QString, mode);
        const QVariantMap in{ { "name", QStringLiteral("qmodem <test> & co") }, { "apn", QStringLiteral("internet.example") },
                              { "username", user }, { "password", QStringLiteral("p&ss") },
                              { "autoconnect", autoconnect }, { "homeOnly", homeOnly } };
        const QString xml = WinMbn::profileXml(in, QStringLiteral("001010123456789"), QStringLiteral("8988211000000000001"));
        QVERIFY(xml.contains(QStringLiteral("xmlns=\"http://www.microsoft.com/networking/WWAN/profile/v1\"")));
        QVERIFY(xml.contains(QStringLiteral("<ConnectionMode>%1</ConnectionMode>").arg(mode)));
        QVERIFY(xml.contains(QStringLiteral("<ProfileCreationType>UserProvisioned</ProfileCreationType>")));
        QVERIFY(xml.contains(QStringLiteral("&amp;"))); // escaped, not raw
        QCOMPARE(xml.contains(QStringLiteral("<AuthProtocol>CHAP</AuthProtocol>")), !user.isEmpty());
        QCOMPARE(xml.contains(QStringLiteral("<UserLogonCred>")), !user.isEmpty());

        const QVariantMap out = WinMbn::parseProfile(xml);
        QCOMPARE(out.value("name").toString(), in.value("name").toString());
        QCOMPARE(out.value("apn").toString(), QStringLiteral("internet.example"));
        QCOMPARE(out.value("username").toString(), user);
        QCOMPARE(out.value("autoconnect").toBool(), autoconnect);
        QCOMPARE(out.value("homeOnly").toBool(), homeOnly);
        QCOMPARE(out.value("ipType").toString(), QStringLiteral("ipv4v6")); // v1 has no IP type: the modem's default
        QCOMPARE(out.value("iccid").toString(), QStringLiteral("8988211000000000001"));
        if (!user.isEmpty()) QCOMPARE(out.value("password").toString(), QStringLiteral("p&ss"));
    }

    void states()
    {
        WinMbn::Status s;
        QCOMPARE(WinMbn::deviceState(s).second, QStringLiteral("no modem"));
        s.service = s.hasInterface = true;
        QCOMPARE(WinMbn::deviceState(s), qMakePair(20, QStringLiteral("radio off")));
        s.radioOn = true;
        s.readyState = 2; // MBN_READY_STATE_SIM_NOT_INSERTED
        QCOMPARE(WinMbn::deviceState(s), qMakePair(20, QStringLiteral("no SIM")));
        s.readyState = 1; // initialized
        s.registerState = 2;
        QCOMPARE(WinMbn::deviceState(s), qMakePair(30, QStringLiteral("searching")));
        s.registerState = 4; // roaming
        s.activation = WinMbn::Deactivated;
        QCOMPARE(WinMbn::deviceState(s), qMakePair(30, QStringLiteral("disconnected")));
        s.activation = WinMbn::Activating;
        QCOMPARE(WinMbn::deviceState(s).first, 40);
        s.activation = WinMbn::Activated;
        QCOMPARE(WinMbn::deviceState(s), qMakePair(100, QStringLiteral("connected")));
        s.activation = WinMbn::Deactivating;
        QCOMPARE(WinMbn::deviceState(s).first, 110);

        QCOMPARE(WinMbn::registrationText(3), QStringLiteral("registered (home)"));
        QCOMPARE(WinMbn::registrationText(4), QStringLiteral("registered (roaming)"));
        QCOMPARE(WinMbn::signalPercent(-1), -1);
        QCOMPARE(WinMbn::signalPercent(0), 0);
        QCOMPARE(WinMbn::signalPercent(17), 54); // what netsh shows as 54 %
        QCOMPARE(WinMbn::signalPercent(31), 100);
    }

    // Profile names as people read them; the provisioned ones keep their name.
    void profileLabels()
    {
        const QString modem = QStringLiteral("!!##MBIMModemProvisionedContextInternetProfile##8988211000000000001");
        QCOMPARE(WinMbn::profileLabel(modem), QStringLiteral("Modem · Internet"));
        QVERIFY(WinMbn::provisionedProfile(modem));
        QCOMPARE(WinMbn::profileLabel(QStringLiteral("!!##MBIMModemProvisionedContextProfile##8988211000000000001")),
                 QStringLiteral("Modem · default"));
        const QString windows = QStringLiteral("6B5C12DC-FC64-45AF-9DFB-8700E11C4270");
        QCOMPARE(WinMbn::profileLabel(windows), QStringLiteral("Windows · provisioned"));
        QVERIFY(WinMbn::provisionedProfile(windows));
        QVERIFY(WinMbn::provisionedProfile(QStringLiteral("{6b5c12dc-fc64-45af-9dfb-8700e11c4270}")));
        QCOMPARE(WinMbn::profileLabel(QStringLiteral("qmodem")), QStringLiteral("qmodem"));
        QVERIFY(!WinMbn::provisionedProfile(QStringLiteral("qmodem")));
        QVERIFY(!WinMbn::provisionedProfile(QStringLiteral("My profile 6B5C12DC-FC64-45AF-9DFB-8700E11C4270")));
    }

    // What the EC25 met on a roaming IoT SIM with Windows' default roaming control.
    void connectHint()
    {
        const QString refused = QStringLiteral("The group or resource is not in the correct state to perform the requested operation. (0x8007139f)");
        WinMbn::Status s;
        s.registerState = 4; // roaming
        const QString hint = WinMbn::connectHint(refused, s);
        QVERIFY(hint.contains(QLatin1String("roaming")));
        QVERIFY(hint.contains(QLatin1String("Roaming options")));
        QVERIFY(hint.endsWith(QStringLiteral("(%1)").arg(refused)));
        s.registerState = 3; // home: some other cause, said as it is
        QCOMPARE(WinMbn::connectHint(refused, s), refused);
        s.registerState = 4;
        QCOMPARE(WinMbn::connectHint(QStringLiteral("Access is denied. (0x80070005)"), s), QStringLiteral("Access is denied. (0x80070005)"));
    }

    // This machine: the service answers, with or without a modem, and the client
    // never hands QML a profile's XML or password.
    void live()
    {
        const WinMbn::Status s = WinMbn::query();
        QVERIFY2(s.service, qPrintable(s.error));
        if (s.hasInterface) {
            QVERIFY(s.interfaceId.startsWith(u'{'));
            QVERIFY(!WinMbn::adapter(s.interfaceId).name.isEmpty());
        }
        NetworkManagerClient nm;
        QSignalSpy refreshed(&nm, &NetworkManagerClient::refreshed);
        nm.refresh();
        QTRY_COMPARE(refreshed.size(), 1);
        QVERIFY(nm.available());
        QCOMPARE(nm.device().isEmpty(), !s.hasInterface);
        for (const QVariant &v : nm.profiles()) {
            QVERIFY(!v.toMap().contains(QStringLiteral("xml")));
            QVERIFY(!v.toMap().contains(QStringLiteral("password")));
            QCOMPARE(v.toMap().value("uuid"), v.toMap().value("name"));
        }
        qInfo("service up, %s, %d profiles, state %s", s.hasInterface ? "a modem" : "no modem",
              int(nm.profiles().size()), qPrintable(nm.deviceState()));
    }

    void missingUsbDeviceDoesNotUseAnotherModem()
    {
        NetworkManagerClient nm;
        nm.setUsbDevice(QStringLiteral("USB\\VID_0000&PID_0000\\qmodem-test-missing"));
        QSignalSpy refreshed(&nm, &NetworkManagerClient::refreshed);
        nm.refresh();
        QTRY_COMPARE(refreshed.size(), 1);
        QVERIFY(nm.available());
        QVERIFY(nm.device().isEmpty());
        QVERIFY(nm.profiles().isEmpty());
        QVERIFY(!nm.connected());
        QSignalSpy action(&nm, &NetworkManagerClient::actionFinished);
        nm.connectProfile(QStringLiteral("unrelated-profile"));
        QCOMPARE(action.size(), 1);
        QCOMPARE(action.first().at(1).toBool(), false);
        QCOMPARE(nm.lastError(), QStringLiteral("no mobile broadband modem"));
    }
};

QTEST_GUILESS_MAIN(TstWinMbn)
#include "tst_winmbn.moc"
