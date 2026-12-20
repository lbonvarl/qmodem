#pragma once

#include <QString>
#include <QStringList>
#include <QVariantMap>

#include "modems/ModemProfile.h"

// Locates a supported modem through sysfs: the USB vendor/product id selects a
// modem profile, whose "ports" map turns USB interface numbers into roles.
// EC25 (2c7c:0125): if00 DM, if01 NMEA, if02 AT, if03 AT/modem, if04 QMI + netdev.
// WP76xx (1199:68c0): if00 DM, if02 NMEA, if03 AT, if08 QMI + netdev, if19 ECM.
struct ModemPorts
{
    bool found = false;
    QString profileId;   // matched modem profile ("quectel-ec25", …)
    QString usbPath;     // /sys/bus/usb/devices/2-1.5
    QString vendorId;
    QString productId;
    QString manufacturer;
    QString product;
    QString serial;
    QString dm;          // /dev/ttyUSB0
    QString nmea;        // /dev/ttyUSB1
    QString at;          // /dev/ttyUSB2
    QString modem;       // /dev/ttyUSB3 (secondary AT, URCs by default)
    QString qmi;         // /dev/cdc-wdm0
    QString netdev;      // wwp0s29u1u5i4 (QMI/rmnet data interface)
    QString netDriver;   // qmi_wwan
    QString ecm;         // enp0s29u1u5i19 (Sierra: link to the module's Linux)
    QString serialDriver; // option, qcserial

    QVariantMap toMap() const;
};

#ifdef Q_OS_WIN
// Windows: a COM port and the device nodes from the port up through its parents,
// as SetupAPI and the configuration manager give them. A USB serial interface
// node is "USB\VID_1915&PID_910A&MI_01\7&…" and its USB device
// "USB\VID_1915&PID_910A\<serial>". Tests build these by hand.
struct WinDeviceNode
{
    QString instanceId;
    QString description; // DEVPKEY_Device_BusReportedDeviceDesc: the USB product string
    QString location;    // DEVPKEY_Device_LocationInfo: "Port_#0001.Hub_#0003"
    QString service;     // DEVPKEY_Device_Service: the driver, "usbser"
};

struct WinSerialPort
{
    QString path;                // COM7
    QList<WinDeviceNode> nodes;  // the port's own node first
};
#endif

namespace Discovery {

inline constexpr const char *SysfsUsbDevices = "/sys/bus/usb/devices";

// First USB device matching a modem profile. On macOS the default root reads the
// I/O Registry instead of sysfs (/dev/cu.* ports), on Windows the device tree
// (COMn ports); an explicit root still reads sysfs.
ModemPorts find(const QString &sysfsRoot = QString::fromLatin1(SysfsUsbDevices));
// Resolve the ports of one device directory against a profile.
ModemPorts portsFor(const QString &deviceDir, const ModemProfile &profile);
// Every USB serial port: path, device (USB bus path or macOS location), USB ids,
// interface number, strings, and the matched profile and role ("at", "nmea", "dm",
// "modem"; empty for unknown devices). On macOS the default root reads the I/O Registry.
QVariantList usbSerialPorts(const QString &sysfsRoot = QString::fromLatin1(SysfsUsbDevices));
// The ports to use when `path` is chosen as the AT port: the full ModemPorts of its
// device when the device matches a profile (with `at` = path), else just `at` and
// the USB strings. `found` is always true; unknown paths (PTYs) give only `at`.
ModemPorts findByPort(const QString &path, const QString &sysfsRoot = QString::fromLatin1(SysfsUsbDevices));

#ifdef Q_OS_WIN
// Network adapter GUIDs whose device nodes descend from this USB modem.
QStringList windowsNetworkAdapters(const QString &usbDevice);
// On Windows the default root reads the device tree through these. Profiles
// number interfaces as Linux does, and so does Windows (MI_xx).
QList<WinSerialPort> windowsSerialPorts();
QVariantList usbSerialPortsIn(const QList<WinSerialPort> &ports);
ModemPorts findIn(const QList<WinSerialPort> &ports);
ModemPorts findByPortIn(const QString &path, const QList<WinSerialPort> &ports);
#endif

} // namespace Discovery
