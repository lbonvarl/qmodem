// Windows discovery: COM ports, their USB ids, interfaces and roles, from the
// device tree. The fixtures are node chains as SetupAPI and the configuration
// manager give them (the Thingy:91 X's taken from a real one, its serial number
// replaced); the live cases read this machine's tree. Windows only, as the fake
// sysfs trees of tst_system are Linux and macOS only.

#include "device/Discovery.h"
#include "device/SerialPorts.h"

#include <QTest>

namespace {

const QString thingy = QStringLiteral("USB\\VID_1915&PID_910A\\THINGY91X_0123456789A");

WinSerialPort thingyPort(const QString &path, int interfaceNumber)
{
    const QString mi = QStringLiteral("%1").arg(interfaceNumber, 2, 10, QLatin1Char('0'));
    return { path,
             { { QStringLiteral("USB\\VID_1915&PID_910A&MI_%1\\7&1E34178E&0&00%1").arg(mi), QStringLiteral("Thingy:91 X UART"),
                 QStringLiteral("0000.001a.0000.001.001.000.000.000.000"), QStringLiteral("usbser") },
               { thingy, QStringLiteral("Thingy:91 X UART"), QStringLiteral("Port_#0001.Hub_#0003"), QStringLiteral("usbhub3") },
               { QStringLiteral("USB\\ROOT_HUB20\\4&2A3B4C5D&0"), {}, {}, QStringLiteral("usbhub") },
               { QStringLiteral("PCI\\VEN_8086&DEV_1C2D&SUBSYS_1497103C&REV_05\\3&11583659&0&D0"), {}, {}, QStringLiteral("usbehci") },
               { QStringLiteral("HTREE\\ROOT\\0"), {}, {}, {} } } };
}

// A motherboard port: no USB device among its parents.
WinSerialPort com1()
{
    return { QStringLiteral("COM1"),
             { { QStringLiteral("ACPI\\PNP0501\\1"), {}, {}, QStringLiteral("Serial") },
               { QStringLiteral("PCI\\VEN_8086&DEV_1C4C&SUBSYS_1497103C&REV_04\\3&11583659&0&F8"), QStringLiteral("PCI to ISA Bridge"), {}, {} } } };
}

// A single-function adapter under a vendor bus driver: no MI_xx, '+' separators.
WinSerialPort ftdi()
{
    return { QStringLiteral("COM12"),
             { { QStringLiteral("FTDIBUS\\VID_0403+PID_6001+A10KX7Q2A\\0000"), {}, {}, QStringLiteral("FTSER2K") },
               { QStringLiteral("USB\\VID_0403&PID_6001\\A10KX7Q2"), QStringLiteral("FT232R USB UART"), QStringLiteral("Port_#0002.Hub_#0003"), QStringLiteral("FTDIBUS") } } };
}

// Quectel's own driver: one function per interface, a USB device without a
// serial number (a generated instance id).
WinSerialPort ec25(const QString &path, int interfaceNumber)
{
    return { path,
             { { QStringLiteral("USB\\VID_2C7C&PID_0125&MI_%1\\6&3A2B1C0D&0&000%2").arg(interfaceNumber, 2, 10, QLatin1Char('0')).arg(interfaceNumber),
                 QStringLiteral("Android"), {}, QStringLiteral("qcusbser") },
               { QStringLiteral("USB\\VID_2C7C&PID_0125\\5&1D2E3F4A&0&4"), QStringLiteral("Android"), QStringLiteral("Port_#0004.Hub_#0001"), QStringLiteral("usbccgp") } } };
}

QVariantMap byPath(const QVariantList &ports, const QString &path)
{
    for (const QVariant &v : ports)
        if (v.toMap().value(QStringLiteral("path")).toString() == path) return v.toMap();
    return {};
}

} // namespace

class TstWinDiscovery : public QObject
{
    Q_OBJECT

private slots:
    void thingyPorts()
    {
        // COM8 first: the order Windows lists them in does not matter.
        const QVariantList ports = Discovery::usbSerialPortsIn({ thingyPort(QStringLiteral("COM8"), 4), com1(),
                                                                 thingyPort(QStringLiteral("COM7"), 1) });
        QCOMPARE(ports.size(), 2); // COM1 is not on USB
        QCOMPARE(ports.at(0).toMap().value(QStringLiteral("path")).toString(), QStringLiteral("COM7"));
        const QVariantMap at = ports.at(0).toMap();
        QCOMPARE(at.value(QStringLiteral("vendorId")).toString(), QStringLiteral("1915"));
        QCOMPARE(at.value(QStringLiteral("productId")).toString(), QStringLiteral("910a"));
        QCOMPARE(at.value(QStringLiteral("interface")).toInt(), 1);
        QCOMPARE(at.value(QStringLiteral("role")).toString(), QStringLiteral("at"));
        QCOMPARE(at.value(QStringLiteral("profileId")).toString(), QStringLiteral("nordic-nrf9151"));
        QCOMPARE(at.value(QStringLiteral("profileName")).toString(), QStringLiteral("Nordic Semiconductor nRF9151 / Thingy:91 X"));
        QCOMPARE(at.value(QStringLiteral("product")).toString(), QStringLiteral("Thingy:91 X UART"));
        QCOMPARE(at.value(QStringLiteral("serial")).toString(), QStringLiteral("THINGY91X_0123456789A"));
        QCOMPARE(at.value(QStringLiteral("device")).toString(), thingy);
        QCOMPARE(at.value(QStringLiteral("location")).toString(), QStringLiteral("Port_#0001.Hub_#0003"));
        QCOMPARE(at.value(QStringLiteral("driver")).toString(), QStringLiteral("usbser"));
        const QVariantMap dm = ports.at(1).toMap();
        QCOMPARE(dm.value(QStringLiteral("path")).toString(), QStringLiteral("COM8"));
        QCOMPARE(dm.value(QStringLiteral("interface")).toInt(), 4);
        QCOMPARE(dm.value(QStringLiteral("role")).toString(), QStringLiteral("dm"));
        QCOMPARE(dm.value(QStringLiteral("device")).toString(), thingy);
    }

    void findThingy()
    {
        const ModemPorts p = Discovery::findIn({ com1(), thingyPort(QStringLiteral("COM8"), 4), thingyPort(QStringLiteral("COM7"), 1) });
        QVERIFY(p.found);
        QCOMPARE(p.profileId, QStringLiteral("nordic-nrf9151"));
        QCOMPARE(p.at, QStringLiteral("COM7"));
        QCOMPARE(p.dm, QStringLiteral("COM8"));
        QVERIFY(p.nmea.isEmpty());
        QCOMPARE(p.vendorId, QStringLiteral("1915"));
        QCOMPARE(p.productId, QStringLiteral("910a"));
        QCOMPARE(p.serial, QStringLiteral("THINGY91X_0123456789A"));
        QCOMPARE(p.usbPath, thingy);
        QCOMPARE(p.serialDriver, QStringLiteral("usbser"));

        QVERIFY(!Discovery::findIn({ com1(), ftdi() }).found);
        QVERIFY(!Discovery::findIn({}).found);
    }

    // The port chosen by hand, whatever its spelling, keeps the device's other roles.
    void findByPort()
    {
        const QList<WinSerialPort> ports = { thingyPort(QStringLiteral("COM7"), 1), thingyPort(QStringLiteral("COM8"), 4) };
        ModemPorts p = Discovery::findByPortIn(QStringLiteral("com8"), ports);
        QCOMPARE(p.at, QStringLiteral("com8"));
        QCOMPARE(p.dm, QStringLiteral("COM8"));
        QCOMPARE(p.profileId, QStringLiteral("nordic-nrf9151"));
        p = Discovery::findByPortIn(QStringLiteral("\\\\.\\COM7"), ports);
        QCOMPARE(p.at, QStringLiteral("\\\\.\\COM7"));
        QCOMPARE(p.profileId, QStringLiteral("nordic-nrf9151"));

        p = Discovery::findByPortIn(QStringLiteral("COM12"), { ftdi() });
        QVERIFY(p.found);
        QVERIFY(p.profileId.isEmpty());
        QCOMPARE(p.at, QStringLiteral("COM12"));
        QCOMPARE(p.vendorId, QStringLiteral("0403"));
        QCOMPARE(p.product, QStringLiteral("FT232R USB UART"));
        QCOMPARE(p.serial, QStringLiteral("A10KX7Q2"));

        // A named pipe or a port the tree does not know: just the path.
        p = Discovery::findByPortIn(QStringLiteral("\\\\.\\pipe\\qmodem-sim"), ports);
        QVERIFY(p.found);
        QCOMPARE(p.at, QStringLiteral("\\\\.\\pipe\\qmodem-sim"));
        QVERIFY(p.vendorId.isEmpty());
    }

    void otherDevices()
    {
        QVariantList ports = Discovery::usbSerialPortsIn({ ftdi() });
        QCOMPARE(ports.size(), 1);
        QVariantMap adapter = ports.at(0).toMap();
        QCOMPARE(adapter.value(QStringLiteral("interface")).toInt(), 0); // one function
        QCOMPARE(adapter.value(QStringLiteral("role")).toString(), QString());
        QCOMPARE(adapter.value(QStringLiteral("profileId")).toString(), QString());
        QCOMPARE(adapter.value(QStringLiteral("driver")).toString(), QStringLiteral("FTSER2K"));

        ports = Discovery::usbSerialPortsIn({ ec25(QStringLiteral("COM5"), 2), ec25(QStringLiteral("COM3"), 0),
                                              ec25(QStringLiteral("COM4"), 1), ec25(QStringLiteral("COM6"), 3) });
        QCOMPARE(ports.size(), 4);
        QCOMPARE(byPath(ports, QStringLiteral("COM3")).value(QStringLiteral("role")).toString(), QStringLiteral("dm"));
        QCOMPARE(byPath(ports, QStringLiteral("COM4")).value(QStringLiteral("role")).toString(), QStringLiteral("nmea"));
        QCOMPARE(byPath(ports, QStringLiteral("COM5")).value(QStringLiteral("role")).toString(), QStringLiteral("at"));
        QCOMPARE(byPath(ports, QStringLiteral("COM6")).value(QStringLiteral("role")).toString(), QStringLiteral("modem"));
        QCOMPARE(byPath(ports, QStringLiteral("COM5")).value(QStringLiteral("serial")).toString(), QString()); // generated id
        const ModemPorts p = Discovery::findIn({ ec25(QStringLiteral("COM5"), 2), ec25(QStringLiteral("COM3"), 0),
                                                 ec25(QStringLiteral("COM4"), 1), ec25(QStringLiteral("COM6"), 3) });
        QCOMPARE(p.profileId, QStringLiteral("quectel-ec25"));
        QCOMPARE(p.dm, QStringLiteral("COM3"));
        QCOMPARE(p.nmea, QStringLiteral("COM4"));
        QCOMPARE(p.at, QStringLiteral("COM5"));
        QCOMPARE(p.modem, QStringLiteral("COM6"));
    }

    // This machine's tree: every port is a COM port, and the USB ones are described.
    void live()
    {
        const QList<WinSerialPort> raw = Discovery::windowsSerialPorts();
        for (const WinSerialPort &port : raw) {
            QVERIFY2(port.path.startsWith(QLatin1String("COM"), Qt::CaseInsensitive), qPrintable(port.path));
            QVERIFY(!port.nodes.isEmpty());
        }
        const QVariantList ports = Discovery::usbSerialPorts();
        for (const QVariant &v : ports) {
            const QVariantMap port = v.toMap();
            QCOMPARE(port.value(QStringLiteral("vendorId")).toString().size(), 4);
            QVERIFY(port.value(QStringLiteral("interface")).toInt() >= 0);
        }
        SerialPorts list;
        QCOMPARE(list.ports(), ports);
        qInfo("%d COM ports, %d on USB", int(raw.size()), int(ports.size()));
    }
};

QTEST_GUILESS_MAIN(TstWinDiscovery)
#include "tst_windiscovery.moc"
