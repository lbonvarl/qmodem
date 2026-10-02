#pragma once

#include <QString>
#include <QVariantMap>

// Locates the EC25 through sysfs and maps USB interface numbers to roles.
// EC25 (2c7c:0125): if00 DM, if01 NMEA, if02 AT, if03 AT/modem, if04 QMI + netdev.
struct ModemPorts
{
    bool found = false;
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
    QString netdev;      // wwp0s29u1u5i4
    QString netDriver;   // qmi_wwan
    QString serialDriver; // option

    QVariantMap toMap() const;
};

namespace Discovery {

inline constexpr const char *QuectelVendor = "2c7c";
inline constexpr const char *Ec25Product = "0125";

ModemPorts findEc25(const QString &sysfsRoot = QStringLiteral("/sys/bus/usb/devices"));

} // namespace Discovery
