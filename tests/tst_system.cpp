#include "device/Discovery.h"
#ifdef Q_OS_WIN
#include "device/DiscoveryWindows.h"
#endif
#include "device/SerialPorts.h"
#include "system/ModemManagerClient.h"
#include "system/NetworkManagerClient.h"
#include "system/SystemStatus.h"

#include <QDir>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

class TstSystem : public QObject
{
    Q_OBJECT

private slots:
#ifdef Q_OS_WIN
    void windowsPortGrouping()
    {
        const auto port = [](const QString &name, const QString &device, const QString &role) {
            return QVariantMap{ { "path", name }, { "usbPath", device }, { "role", role },
                                { "profileId", "quectel-ec25" } };
        };
        const QVariantList ports = {
            port("COM12", "second", "nmea"), port("COM6", "first", "nmea"),
            port("COM4", "first", "at"), port("COM10", "second", "at"), port("COM3", "first", "dm")
        };
        const auto first = Discovery::windowsModem(ports);
        QVERIFY(first.found);
        QCOMPARE(first.at, QStringLiteral("COM4"));
        QCOMPARE(first.nmea, QStringLiteral("COM6"));
        QCOMPARE(first.dm, QStringLiteral("COM3"));
        const auto second = Discovery::windowsModem(ports, QStringLiteral("com10"));
        QCOMPARE(second.at, QStringLiteral("COM10"));
        QCOMPARE(second.nmea, QStringLiteral("COM12"));
        QVERIFY(second.dm.isEmpty());
        QVERIFY(!Discovery::windowsModem({}).found);
    }
#endif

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

    // Without nmcli (macOS, a minimal system) a refresh still completes, after the
    // caller has entered its event loop, so `qmodemctl data` reports at once.
    void nmMissingCompletesRefresh()
    {
        QTemporaryDir empty;
        const QByteArray path = qgetenv("PATH");
        qputenv("PATH", empty.path().toLocal8Bit());
        NetworkManagerClient nm;
        QSignalSpy refreshed(&nm, &NetworkManagerClient::refreshed);
        nm.refresh();
        QCOMPARE(refreshed.count(), 0);
        QVERIFY(refreshed.wait(1000));
        QVERIFY(!nm.available());
        qputenv("PATH", path);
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

    // Profiles are not tied to the modem attached when they are created, and one tied
    // to another modem's device name is detected (NetworkManager refuses it).
    void nmProfileBinding()
    {
        const QStringList args = NetworkManagerClient::createArgs({ { "name", "qmodem" }, { "apn", "JTM2M" } });
        QCOMPARE(args.at(args.indexOf(QStringLiteral("ifname")) + 1), QStringLiteral("*"));
        QCOMPARE(args.at(args.indexOf(QStringLiteral("con-name")) + 1), QStringLiteral("qmodem"));
        QVERIFY(NetworkManagerClient::interfaceMismatch(QStringLiteral("ttyACM0"), QStringLiteral("cdc-wdm0")));
        QVERIFY(!NetworkManagerClient::interfaceMismatch(QStringLiteral("cdc-wdm0"), QStringLiteral("cdc-wdm0")));
        QVERIFY(!NetworkManagerClient::interfaceMismatch(QString(), QStringLiteral("cdc-wdm0"))); // unpinned
        QVERIFY(!NetworkManagerClient::interfaceMismatch(QStringLiteral("ttyACM0"), QString()));  // no modem now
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
#ifdef Q_OS_WIN
        QSKIP("USB sysfs fixtures require colons in directory names");
#endif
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

        const ModemPorts p = Discovery::find(root.path());
        QVERIFY(p.found);
        QCOMPARE(p.profileId, QStringLiteral("quectel-ec25"));
        QCOMPARE(p.product, QStringLiteral("EC25-E"));
        QCOMPARE(p.dm, QStringLiteral("/dev/ttyUSB0"));
        QCOMPARE(p.nmea, QStringLiteral("/dev/ttyUSB1"));
        QCOMPARE(p.at, QStringLiteral("/dev/ttyUSB2"));
        QCOMPARE(p.modem, QStringLiteral("/dev/ttyUSB3"));
        QCOMPARE(p.qmi, QStringLiteral("/dev/cdc-wdm0"));
        QCOMPARE(p.netdev, QStringLiteral("wwp0s29u1u5i4"));
    }

    void discoveryEg91FromFakeSysfs()
    {
#ifdef Q_OS_WIN
        QSKIP("USB sysfs fixtures require colons in directory names");
#endif
        // Quectel EG91-E (2c7c:0191): same interface layout as the EC25.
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
        write(dev + "/idProduct", "0191\n");
        write(dev + "/manufacturer", "Android\n"); // the EG91's default USB strings
        write(dev + "/product", "Android\n");
        for (int i = 0; i < 4; ++i) {
            const QString iface = dev + QStringLiteral("/1-1.5:1.%1").arg(i);
            write(iface + "/bInterfaceNumber", QStringLiteral("%1\n").arg(i, 2, 10, QLatin1Char('0')).toLatin1());
            QDir().mkpath(iface + QStringLiteral("/ttyUSB%1").arg(i));
        }
        const QString qmi = dev + QStringLiteral("/1-1.5:1.4");
        write(qmi + "/bInterfaceNumber", "04\n");
        QDir().mkpath(qmi + "/usbmisc/cdc-wdm0");
        QDir().mkpath(qmi + "/net/wwp0s29u1u5i4");

        const ModemPorts p = Discovery::find(root.path());
        QVERIFY(p.found);
        QCOMPARE(p.profileId, QStringLiteral("quectel-eg91"));
        QCOMPARE(p.nmea, QStringLiteral("/dev/ttyUSB1"));
        QCOMPARE(p.at, QStringLiteral("/dev/ttyUSB2"));
        QCOMPARE(p.modem, QStringLiteral("/dev/ttyUSB3"));
        QCOMPARE(p.qmi, QStringLiteral("/dev/cdc-wdm0"));
        // Same driver as the EC25, its own profile, bands and model pattern.
        const ModemProfile eg91 = ModemProfiles::byId(QStringLiteral("quectel-eg91"));
        QCOMPARE(eg91.driver, QStringLiteral("quectel-ec25"));
        QVERIFY(eg91.matchesModel(QStringLiteral("Quectel\nEG91\nRevision: EG91EFBR06A06M4G")));
        QVERIFY(!ModemProfiles::byId(QStringLiteral("quectel-ec25")).matchesModel(QStringLiteral("Quectel\nEG91\nRevision: EG91EFBR06A06M4G")));
        QCOMPARE(ModemProfiles::resolve({}, {}, QStringLiteral("Quectel\nEG91\nRevision: EG91EFBR06A06M4G")).id, QStringLiteral("quectel-eg91"));
        QCOMPARE(ModemProfiles::resolve({}, {}, QStringLiteral("Quectel\nEC25\nRevision: EC25EFAR08A07M4G")).id, QStringLiteral("quectel-ec25"));
    }

    void discoveryWp76FromFakeSysfs()
    {
#ifdef Q_OS_WIN
        QSKIP("USB sysfs fixtures require colons in directory names");
#endif
        // Sierra WP7607 (qcserial): if00 DM, if02 NMEA, if03 AT, if08 QMI,
        // if13 (0x13 = 19) ECM to the module's Linux.
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString dev = root.filePath(QStringLiteral("2-1.5"));
        auto write = [](const QString &path, const QByteArray &content) {
            QDir().mkpath(QFileInfo(path).absolutePath());
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(content);
        };
        write(dev + "/idVendor", "1199\n");
        write(dev + "/idProduct", "68c0\n");
        write(dev + "/manufacturer", "Sierra Wireless, Incorporated\n");
        write(dev + "/product", "Sierra Wireless WP7607\n");
        const QList<QPair<QString, QString>> ttys = { { "00", "ttyUSB0" }, { "02", "ttyUSB1" }, { "03", "ttyUSB2" } };
        for (const auto &t : ttys) {
            const QString iface = dev + QStringLiteral("/2-1.5:1.%1").arg(t.first.toInt(nullptr, 16));
            write(iface + "/bInterfaceNumber", t.first.toLatin1() + "\n");
            QDir().mkpath(iface + "/" + t.second);
        }
        const QString qmi = dev + QStringLiteral("/2-1.5:1.8");
        write(qmi + "/bInterfaceNumber", "08\n");
        QDir().mkpath(qmi + "/usbmisc/cdc-wdm0");
        QDir().mkpath(qmi + "/net/wwp0s29u1u5i8");
        const QString ecm = dev + QStringLiteral("/2-1.5:1.19");
        write(ecm + "/bInterfaceNumber", "13\n");
        QDir().mkpath(ecm + "/net/enp0s29u1u5i19");

        const ModemPorts p = Discovery::find(root.path());
        QVERIFY(p.found);
        QCOMPARE(p.profileId, QStringLiteral("sierra-wp76"));
        QCOMPARE(p.dm, QStringLiteral("/dev/ttyUSB0"));
        QCOMPARE(p.nmea, QStringLiteral("/dev/ttyUSB1"));
        QCOMPARE(p.at, QStringLiteral("/dev/ttyUSB2"));
        QVERIFY(p.modem.isEmpty());
        QCOMPARE(p.qmi, QStringLiteral("/dev/cdc-wdm0"));
        QCOMPARE(p.netdev, QStringLiteral("wwp0s29u1u5i8"));
        QCOMPARE(p.ecm, QStringLiteral("enp0s29u1u5i19"));
    }

    void portRuleMatchesProfilesAndHelper()
    {
        QFile rule(QStringLiteral(QMODEM_SOURCE_DIR "/packaging/78-qmodem.rules"));
        QVERIFY(rule.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(rule.readAll());
        // Every bundled profile with USB ids has its AT and NMEA interfaces ignored.
        for (const ModemProfile &p : ModemProfiles::all()) {
            for (const ModemProfile::UsbId &u : p.usb) {
                QVERIFY2(SystemStatus::ruleTextCovers(text, u.vid, u.pid), qPrintable(p.id));
                for (const char *role : { "at", "nmea" }) {
                    const int n = p.interfaceFor(QLatin1String(role));
                    if (n < 0) continue;
                    const QString line = QStringLiteral("ATTRS{idVendor}==\"%1\", ATTRS{idProduct}==\"%2\", ENV{.QMODEM_IFNUM}==\"%3\"")
                                             .arg(u.vid, u.pid).arg(n, 2, 16, QLatin1Char('0'));
                    QVERIFY2(text.contains(line), qPrintable(p.id + u' ' + QLatin1String(role)));
                }
            }
        }
        QVERIFY(!SystemStatus::ruleTextCovers(text, QStringLiteral("046d"), QStringLiteral("c52b")));
        QVERIFY(!SystemStatus::ruleTextCovers(QStringLiteral("# ATTRS{idVendor}==\"1199\", ATTRS{idProduct}==\"68c0\""),
                                              QStringLiteral("1199"), QStringLiteral("68c0")));

        // The helper writes the very same rule.
        QFile helper(QStringLiteral(QMODEM_SOURCE_DIR "/packaging/qmodem-setup"));
        QVERIFY(helper.open(QIODevice::ReadOnly));
        const QString h = QString::fromUtf8(helper.readAll());
        const qsizetype start = h.indexOf(QLatin1String("cat <<'EOF'\n"));
        const qsizetype end = h.indexOf(QLatin1String("\nEOF\n"), start);
        QVERIFY(start > 0 && end > start);
        QCOMPARE(h.mid(start + 12, end - start - 11), text);
    }

    void discoveryNordicCdc()
    {
#ifdef Q_OS_WIN
        QSKIP("USB sysfs fixtures require colons in directory names");
#endif
        QTemporaryDir root;
        const QString dev = root.filePath("1-1.5");
        auto write = [](const QString &path, const QByteArray &content) {
            QDir().mkpath(QFileInfo(path).absolutePath());
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(content);
        };
        write(dev + "/idVendor", "1915\n");
        write(dev + "/idProduct", "910a\n");
        write(dev + "/product", "Thingy:91 X UART\n");
        write(dev + "/1-1.5:1.1/bInterfaceNumber", "01\n");
        write(dev + "/1-1.5:1.4/bInterfaceNumber", "04\n");
        QDir().mkpath(dev + "/1-1.5:1.1/tty/ttyACM7");
        QDir().mkpath(dev + "/1-1.5:1.4/tty/ttyACM8");
        const auto ports = Discovery::find(root.path());
        QCOMPARE(ports.profileId, QStringLiteral("nordic-nrf9151"));
        QCOMPARE(ports.at, QStringLiteral("/dev/ttyACM7"));
        QCOMPARE(ports.dm, QStringLiteral("/dev/ttyACM8"));
        QVERIFY(ports.nmea.isEmpty());
        QVERIFY(ports.qmi.isEmpty());
    }

    void discoveryCinterionZoom4625()
    {
#ifdef Q_OS_WIN
        QSKIP("USB sysfs fixtures require colons in directory names");
#endif
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString dev = root.filePath(QStringLiteral("1-1.7"));
        auto write = [](const QString &path, const QByteArray &content) {
            QDir().mkpath(QFileInfo(path).absolutePath());
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(content);
        };
        write(dev + "/idVendor", "1e2d\n");
        write(dev + "/idProduct", "005b\n");
        write(dev + "/manufacturer", "Cinterion Wireless Modules\n");
        write(dev + "/product", "ELSx\n");
        for (int i = 0; i < 5; ++i) {
            const QString iface = dev + QStringLiteral("/1-1.7:1.%1").arg(i * 2);
            write(iface + "/bInterfaceNumber", QStringLiteral("%1\n").arg(i * 2, 2, 10, QLatin1Char('0')).toLatin1());
            QDir().mkpath(iface + QStringLiteral("/tty/ttyACM%1").arg(i));
        }
        const QString firstEcm = dev + QStringLiteral("/1-1.7:1.10");
        write(firstEcm + "/bInterfaceNumber", "0a\n");
        QDir().mkpath(firstEcm + "/net/enx-cinterion0");
        const QString secondEcm = dev + QStringLiteral("/1-1.7:1.12");
        write(secondEcm + "/bInterfaceNumber", "0c\n");
        QDir().mkpath(secondEcm + "/net/enx-cinterion1");

        const ModemPorts p = Discovery::find(root.path());
        QVERIFY(p.found);
        QCOMPARE(p.profileId, QStringLiteral("cinterion-els61"));
        QCOMPARE(p.modem, QStringLiteral("/dev/ttyACM0")); // stays with ModemManager
        QCOMPARE(p.at, QStringLiteral("/dev/ttyACM1"));    // qmodem secondary AT channel
        QVERIFY(p.nmea.isEmpty());
        QCOMPARE(p.ecm, QStringLiteral("enx-cinterion0"));
        QCOMPARE(p.netdev, QStringLiteral("enx-cinterion1"));
    }

    void serialPortsFromFakeSysfs()
    {
#ifdef Q_OS_WIN
        QSKIP("USB sysfs fixtures require colons in directory names");
#endif
        // An EC25, an unknown FTDI adapter and a Nordic CDC-ACM board.
        QTemporaryDir root;
        QVERIFY(root.isValid());
        auto write = [](const QString &path, const QByteArray &content) {
            QDir().mkpath(QFileInfo(path).absolutePath());
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(content);
        };
        const QString ec25 = root.filePath(QStringLiteral("1-1.5"));
        write(ec25 + "/idVendor", "2c7c\n");
        write(ec25 + "/idProduct", "0125\n");
        write(ec25 + "/manufacturer", "Quectel\n");
        write(ec25 + "/product", "EC25-E\n");
        write(ec25 + "/serial", "0123456789ABCDEF\n");
        for (int i = 3; i >= 0; --i) { // created out of order: the list sorts by interface
            const QString iface = ec25 + QStringLiteral("/1-1.5:1.%1").arg(i);
            write(iface + "/bInterfaceNumber", QStringLiteral("%1\n").arg(i, 2, 10, QLatin1Char('0')).toLatin1());
            QDir().mkpath(iface + QStringLiteral("/ttyUSB%1").arg(i + 1));
        }
        const QString qmi = ec25 + QStringLiteral("/1-1.5:1.4");
        write(qmi + "/bInterfaceNumber", "04\n");
        QDir().mkpath(qmi + "/usbmisc/cdc-wdm0");
        QDir().mkpath(qmi + "/net/wwp0s29u1u5i4");

        const QString ftdi = root.filePath(QStringLiteral("1-2"));
        write(ftdi + "/idVendor", "0403\n");
        write(ftdi + "/idProduct", "6001\n");
        write(ftdi + "/product", "FT232R USB UART\n");
        write(ftdi + "/1-2:1.0/bInterfaceNumber", "00\n");
        QDir().mkpath(ftdi + "/1-2:1.0/ttyUSB0");

        const QString nordic = root.filePath(QStringLiteral("3-1"));
        write(nordic + "/idVendor", "1915\n");
        write(nordic + "/idProduct", "910a\n");
        write(nordic + "/product", "Thingy:91 X UART\n");
        write(nordic + "/3-1:1.1/bInterfaceNumber", "01\n");
        QDir().mkpath(nordic + "/3-1:1.1/tty/ttyACM0");
        write(nordic + "/3-1:1.0/bInterfaceNumber", "00\n"); // CDC data interface: no tty
        // A hub: a USB device without serial ports.
        write(root.filePath(QStringLiteral("usb1/idVendor")), "1d6b\n");

        const QVariantList ports = Discovery::usbSerialPorts(root.path());
        QCOMPARE(ports.size(), 6);
        QStringList paths;
        for (const QVariant &v : ports) paths << v.toMap().value("path").toString();
        QCOMPARE(paths, QStringList({ "/dev/ttyUSB1", "/dev/ttyUSB2", "/dev/ttyUSB3", "/dev/ttyUSB4", "/dev/ttyUSB0", "/dev/ttyACM0" }));

        const QVariantMap at = ports.at(2).toMap();
        QCOMPARE(at.value("device").toString(), QStringLiteral("1-1.5"));
        QCOMPARE(at.value("vendorId").toString(), QStringLiteral("2c7c"));
        QCOMPARE(at.value("interface").toInt(), 2);
        QCOMPARE(at.value("product").toString(), QStringLiteral("EC25-E"));
        QCOMPARE(at.value("serial").toString(), QStringLiteral("0123456789ABCDEF"));
        QCOMPARE(at.value("profileId").toString(), QStringLiteral("quectel-ec25"));
        QCOMPARE(at.value("profileName").toString(), QStringLiteral("Quectel EC25"));
        QCOMPARE(at.value("role").toString(), QStringLiteral("at"));
        QCOMPARE(ports.at(0).toMap().value("role").toString(), QStringLiteral("dm"));
        QCOMPARE(ports.at(1).toMap().value("role").toString(), QStringLiteral("nmea"));
        QCOMPARE(ports.at(3).toMap().value("role").toString(), QStringLiteral("modem"));

        const QVariantMap unknown = ports.at(4).toMap();
        QCOMPARE(unknown.value("device").toString(), QStringLiteral("1-2"));
        QVERIFY(unknown.value("profileId").toString().isEmpty());
        QVERIFY(unknown.value("role").toString().isEmpty());

        const QVariantMap acm = ports.at(5).toMap();
        QCOMPARE(acm.value("profileId").toString(), QStringLiteral("nordic-nrf9151"));
        QCOMPARE(acm.value("role").toString(), QStringLiteral("at"));

        // Choosing a port: the rest of a known modem comes along.
        ModemPorts p = Discovery::findByPort(QStringLiteral("/dev/ttyUSB4"), root.path());
        QVERIFY(p.found);
        QCOMPARE(p.profileId, QStringLiteral("quectel-ec25"));
        QCOMPARE(p.at, QStringLiteral("/dev/ttyUSB4")); // the chosen port, not the profile's AT
        QCOMPARE(p.nmea, QStringLiteral("/dev/ttyUSB2"));
        QCOMPARE(p.qmi, QStringLiteral("/dev/cdc-wdm0"));
        QCOMPARE(p.serial, QStringLiteral("0123456789ABCDEF"));
        p = Discovery::findByPort(QStringLiteral("/dev/ttyUSB0"), root.path());
        QVERIFY(p.profileId.isEmpty());
        QCOMPARE(p.at, QStringLiteral("/dev/ttyUSB0"));
        QCOMPARE(p.product, QStringLiteral("FT232R USB UART"));
        QVERIFY(p.nmea.isEmpty());
        p = Discovery::findByPort(QStringLiteral("/dev/pts/7"), root.path());
        QVERIFY(p.found);
        QCOMPARE(p.at, QStringLiteral("/dev/pts/7"));
        QVERIFY(p.profileId.isEmpty() && p.product.isEmpty());

        // The list follows plug and unplug through the device directory.
        QTemporaryDir dev;
        SerialPorts list;
        list.setRoots(root.path(), dev.path());
        QCOMPARE(list.ports().size(), 6);
        QSignalSpy changed(&list, &SerialPorts::portsChanged);
        QVERIFY(QDir(ftdi).removeRecursively());
        write(dev.filePath(QStringLiteral("ttyUSB0.gone")), "");
        QTRY_COMPARE_WITH_TIMEOUT(changed.count(), 1, 3000);
        QCOMPARE(list.ports().size(), 5);
    }

    void discoveryIgnoresUnknownDevices()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString dev = root.filePath(QStringLiteral("3-1"));
        QDir().mkpath(dev);
        QFile f(dev + "/idVendor");
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("046d\n");
        f.close();
        QVERIFY(!Discovery::find(root.path()).found);
    }
};

QTEST_GUILESS_MAIN(TstSystem)
#include "tst_system.moc"
