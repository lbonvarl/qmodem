#include "device/Discovery.h"
#include "system/ModemManagerClient.h"
#include "system/NetworkManagerClient.h"

#include <QDir>
#include <QTemporaryDir>
#include <QtTest>

class TstSystem : public QObject
{
    Q_OBJECT

private slots:
    void nmTerse()
    {
        QCOMPARE(NetworkManagerClient::splitTerse(QStringLiteral("Omarchy Cellular:4038b837:gsm:no:no:")),
                 QStringList({ "Omarchy Cellular", "4038b837", "gsm", "no", "no", "" }));
        QCOMPARE(NetworkManagerClient::splitTerse(QStringLiteral("a\\:b:c")), QStringList({ "a:b", "c" }));

        const QVariantMap kv = NetworkManagerClient::parseKeyValues(
            "GENERAL.STATE:100 (connected)\n"
            "GENERAL.CONNECTION:qmodem\n"
            "IP4.ADDRESS[1]:10.41.226.207/30\n"
            "IP4.DNS[1]:8.8.8.8\n"
            "IP4.DNS[2]:8.8.4.4\n"
            "IP6.ADDRESS[1]:2a01\\:cb00\\:\\:1/64\n");
        QCOMPARE(kv.value("GENERAL.CONNECTION").toString(), QStringLiteral("qmodem"));
        QCOMPARE(kv.value("IP4.DNS").toStringList(), QStringList({ "8.8.8.8", "8.8.4.4" }));
        QCOMPARE(kv.value("IP6.ADDRESS").toStringList(), QStringList({ "2a01:cb00::1/64" }));
    }

    void nmProfileArgs()
    {
        const QStringList create = NetworkManagerClient::profileArgs(
            { { "name", "qmodem" }, { "apn", "JTM2M" }, { "ipType", "ipv4" }, { "routeMetric", 700 },
              { "autoconnect", false }, { "homeOnly", true }, { "password", "" } }, true);
        QVERIFY(!create.contains(QStringLiteral("connection.id"))); // con-name is used when creating
        QVERIFY(!create.contains(QStringLiteral("gsm.password")));  // empty password not sent
        QCOMPARE(create.at(create.indexOf(QStringLiteral("gsm.apn")) + 1), QStringLiteral("JTM2M"));
        QCOMPARE(create.at(create.indexOf(QStringLiteral("ipv6.method")) + 1), QStringLiteral("disabled"));
        QCOMPARE(create.at(create.indexOf(QStringLiteral("ipv4.route-metric")) + 1), QStringLiteral("700"));
        QCOMPARE(create.at(create.indexOf(QStringLiteral("gsm.home-only")) + 1), QStringLiteral("yes"));

        const QStringList update = NetworkManagerClient::profileArgs({ { "name", "renamed" } }, false);
        QCOMPARE(update, QStringList({ "connection.id", "renamed" }));
    }

    void mmJson()
    {
        // Trimmed `mmcli -m any -J` from the reference machine.
        const QByteArray json = R"json({"modem":{"dbus-path":"/org/freedesktop/ModemManager1/Modem/0","generic":{
            "state":"registered","power-state":"on","primary-port":"cdc-wdm0",
            "signal-quality":{"recent":"yes","value":"60"},
            "ports":["cdc-wdm0 (qmi)","ttyUSB0 (ignored)","ttyUSB1 (gps)","ttyUSB2 (at)","ttyUSB3 (at)","wwp0s29u1u5i4 (net)"]}}})json";
        const QVariantMap m = ModemManagerClient::parseModemJson(json);
        QCOMPARE(m.value("state").toString(), QStringLiteral("registered"));
        QCOMPARE(m.value("signal").toInt(), 60);
        const QVariantList ports = m.value("ports").toList();
        QCOMPARE(ports.size(), 6);
        QCOMPARE(ports.at(3).toMap().value("name").toString(), QStringLiteral("ttyUSB2"));
        QCOMPARE(ports.at(3).toMap().value("type").toString(), QStringLiteral("at"));
        QVERIFY(ModemManagerClient::parseModemJson("{}").isEmpty());
    }

    void discoveryFromFakeSysfs()
    {
        // Mirror of the reference EC25 sysfs layout.
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString dev = root.filePath(QStringLiteral("1-1.5"));
        auto write = [](const QString &path, const QByteArray &content) {
            QDir().mkpath(QFileInfo(path).absolutePath());
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(content);
        };
        write(dev + "/idVendor", "2c7c\n");
        write(dev + "/idProduct", "0125\n");
        write(dev + "/manufacturer", "Quectel\n");
        write(dev + "/product", "EC25-E\n");
        const char *ttys[] = { "ttyUSB0", "ttyUSB1", "ttyUSB2", "ttyUSB3" };
        for (int i = 0; i < 4; ++i) {
            const QString iface = dev + QStringLiteral("/1-1.5:1.%1").arg(i);
            write(iface + "/bInterfaceNumber", QStringLiteral("%1\n").arg(i, 2, 10, QLatin1Char('0')).toLatin1());
            QDir().mkpath(iface + "/" + ttys[i]);
        }
        const QString qmi = dev + QStringLiteral("/1-1.5:1.4");
        write(qmi + "/bInterfaceNumber", "04\n");
        QDir().mkpath(qmi + "/usbmisc/cdc-wdm0");
        QDir().mkpath(qmi + "/net/wwp0s29u1u5i4");

        const ModemPorts p = Discovery::findEc25(root.path());
        QVERIFY(p.found);
        QCOMPARE(p.product, QStringLiteral("EC25-E"));
        QCOMPARE(p.dm, QStringLiteral("/dev/ttyUSB0"));
        QCOMPARE(p.nmea, QStringLiteral("/dev/ttyUSB1"));
        QCOMPARE(p.at, QStringLiteral("/dev/ttyUSB2"));
        QCOMPARE(p.modem, QStringLiteral("/dev/ttyUSB3"));
        QCOMPARE(p.qmi, QStringLiteral("/dev/cdc-wdm0"));
        QCOMPARE(p.netdev, QStringLiteral("wwp0s29u1u5i4"));
    }
};

QTEST_GUILESS_MAIN(TstSystem)
#include "tst_system.moc"
