#include "device/Discovery.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#ifdef Q_OS_MACOS
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/serial/IOSerialKeys.h>

#include <algorithm>
#endif

namespace {

#ifdef Q_OS_MACOS
struct IoSerialPort
{
    QString path;        // /dev/cu.usbmodem…
    QString vendorId;
    QString productId;
    int interfaceNumber = -1;
    int interfaceClass = -1;
    qint64 location = 0; // USB locationID: one per device
    QString manufacturer;
    QString product;
    QString serial;
};

// The property on the entry or its nearest parent that has it.
QVariant registryValue(io_registry_entry_t entry, const char *key)
{
    const CFStringRef name = CFStringCreateWithCString(kCFAllocatorDefault, key, kCFStringEncodingUTF8);
    const CFTypeRef value = IORegistryEntrySearchCFProperty(entry, kIOServicePlane, name, kCFAllocatorDefault,
                                                            kIORegistryIterateRecursively | kIORegistryIterateParents);
    CFRelease(name);
    if (!value) return {};
    QVariant out;
    if (CFGetTypeID(value) == CFStringGetTypeID()) {
        out = QString::fromCFString(static_cast<CFStringRef>(value));
    } else if (CFGetTypeID(value) == CFNumberGetTypeID()) {
        long long n = 0;
        if (CFNumberGetValue(static_cast<CFNumberRef>(value), kCFNumberLongLongType, &n)) out = qint64(n);
    }
    CFRelease(value);
    return out;
}

QString registryString(io_registry_entry_t entry, std::initializer_list<const char *> keys)
{
    for (const char *key : keys) {
        const QString s = registryValue(entry, key).toString().trimmed();
        if (!s.isEmpty()) return s;
    }
    return {};
}

QList<IoSerialPort> ioSerialPorts()
{
    QList<IoSerialPort> out;
    CFMutableDictionaryRef match = IOServiceMatching(kIOSerialBSDServiceValue);
    if (!match) return out;
    io_iterator_t it = IO_OBJECT_NULL;
    // Consumes the matching dictionary. MACH_PORT_NULL is the default main port.
    if (IOServiceGetMatchingServices(MACH_PORT_NULL, match, &it) != KERN_SUCCESS) return out;
    while (io_object_t service = IOIteratorNext(it)) {
        IoSerialPort p;
        p.path = registryValue(service, kIOCalloutDeviceKey).toString();
        const QVariant vid = registryValue(service, "idVendor");
        const QVariant pid = registryValue(service, "idProduct");
        if (!p.path.isEmpty() && vid.isValid() && pid.isValid()) {
            p.vendorId = QStringLiteral("%1").arg(vid.toLongLong(), 4, 16, QLatin1Char('0'));
            p.productId = QStringLiteral("%1").arg(pid.toLongLong(), 4, 16, QLatin1Char('0'));
            const QVariant number = registryValue(service, "bInterfaceNumber");
            const QVariant cls = registryValue(service, "bInterfaceClass");
            p.interfaceNumber = number.isValid() ? number.toInt() : -1;
            p.interfaceClass = cls.isValid() ? cls.toInt() : -1;
            p.location = registryValue(service, "locationID").toLongLong();
            p.manufacturer = registryString(service, { "kUSBVendorString", "USB Vendor Name" });
            p.product = registryString(service, { "kUSBProductString", "USB Product Name" });
            p.serial = registryString(service, { "kUSBSerialNumberString", "USB Serial Number" });
            out << p;
        }
        IOObjectRelease(service);
    }
    IOObjectRelease(it);
    std::sort(out.begin(), out.end(), [](const IoSerialPort &a, const IoSerialPort &b) { return a.path < b.path; });
    return out;
}

// Profiles number USB interfaces as Linux does: a CDC-ACM port belongs to its
// communication interface. macOS attaches the port to the CDC data interface
// (class 0x0a) that follows it.
int profileInterface(const IoSerialPort &port)
{
    return port.interfaceClass == 0x0a ? port.interfaceNumber - 1 : port.interfaceNumber;
}

ModemPorts findIoRegistry()
{
    const QList<IoSerialPort> ports = ioSerialPorts();
    for (const IoSerialPort &first : ports) {
        const ModemProfile profile = ModemProfiles::findByUsb(first.vendorId, first.productId);
        if (!profile.isValid()) continue;
        ModemPorts p;
        p.found = true;
        p.profileId = profile.id;
        p.vendorId = first.vendorId;
        p.productId = first.productId;
        p.manufacturer = first.manufacturer;
        p.product = first.product;
        p.serial = first.serial;
        for (auto role = profile.ports.cbegin(); role != profile.ports.cend(); ++role) {
            bool ok = false;
            const int number = role.value().toInt(&ok);
            if (!ok) continue;
            for (const IoSerialPort &port : ports) {
                if (port.location != first.location || port.interfaceNumber < 0 || profileInterface(port) != number) continue;
                if (role.key() == QLatin1String("dm")) p.dm = port.path;
                else if (role.key() == QLatin1String("nmea")) p.nmea = port.path;
                else if (role.key() == QLatin1String("at")) p.at = port.path;
                else if (role.key() == QLatin1String("modem")) p.modem = port.path;
            }
        }
        return p;
    }
    return {};
}
#endif

QString readAttr(const QString &dir, const QString &name)
{
    QFile f(dir + u'/' + name);
    if (!f.open(QIODevice::ReadOnly)) return {};
    return QString::fromUtf8(f.readAll()).trimmed();
}

QString driverName(const QString &dir)
{
    const QFileInfo link(dir + QStringLiteral("/driver"));
    return link.isSymLink() ? QFileInfo(link.symLinkTarget()).fileName() : QString();
}

QString firstChildMatching(const QString &dir, const QString &pattern)
{
    const QStringList hits = QDir(dir).entryList({ pattern }, QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    return hits.value(0);
}

} // namespace

QVariantMap ModemPorts::toMap() const
{
    return {
        { QStringLiteral("found"), found },
        { QStringLiteral("profileId"), profileId },
        { QStringLiteral("usbPath"), usbPath },
        { QStringLiteral("vendorId"), vendorId },
        { QStringLiteral("productId"), productId },
        { QStringLiteral("manufacturer"), manufacturer },
        { QStringLiteral("product"), product },
        { QStringLiteral("dm"), dm },
        { QStringLiteral("nmea"), nmea },
        { QStringLiteral("at"), at },
        { QStringLiteral("modem"), modem },
        { QStringLiteral("qmi"), qmi },
        { QStringLiteral("netdev"), netdev },
        { QStringLiteral("netDriver"), netDriver },
        { QStringLiteral("ecm"), ecm },
        { QStringLiteral("serialDriver"), serialDriver },
    };
}

namespace Discovery {

ModemPorts portsFor(const QString &dev, const ModemProfile &profile)
{
    ModemPorts p;
    p.found = true;
    p.profileId = profile.id;
    p.usbPath = dev;
    p.vendorId = readAttr(dev, QStringLiteral("idVendor"));
    p.productId = readAttr(dev, QStringLiteral("idProduct"));
    p.manufacturer = readAttr(dev, QStringLiteral("manufacturer"));
    p.product = readAttr(dev, QStringLiteral("product"));
    p.serial = readAttr(dev, QStringLiteral("serial"));

    QHash<int, QString> roleOf;
    for (auto it = profile.ports.cbegin(); it != profile.ports.cend(); ++it) {
        bool ok = false;
        const int n = it.value().toInt(&ok);
        if (ok) roleOf.insert(n, it.key());
    }

    const QString name = QFileInfo(dev).fileName();
    const QStringList ifaces = QDir(dev).entryList({ name + QStringLiteral(":*") }, QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &iface : ifaces) {
        const QString ifDir = dev + u'/' + iface;
        bool ok = false;
        const int num = readAttr(ifDir, QStringLiteral("bInterfaceNumber")).toInt(&ok, 16);
        if (!ok) continue;
        const QString role = roleOf.value(num);

        QString tty = firstChildMatching(ifDir, QStringLiteral("ttyUSB*"));
        if (tty.isEmpty()) tty = firstChildMatching(ifDir + QStringLiteral("/tty"), QStringLiteral("ttyACM*"));
        if (tty.isEmpty()) tty = firstChildMatching(ifDir, QStringLiteral("ttyACM*"));
        if (!tty.isEmpty()) {
            const QString path = QStringLiteral("/dev/") + tty;
            if (p.serialDriver.isEmpty()) p.serialDriver = driverName(ifDir);
            if (role == QLatin1String("dm")) p.dm = path;
            else if (role == QLatin1String("nmea")) p.nmea = path;
            else if (role == QLatin1String("at")) p.at = path;
            else if (role == QLatin1String("modem")) p.modem = path;
            continue;
        }
        const QString wdm = firstChildMatching(ifDir + QStringLiteral("/usbmisc"), QStringLiteral("cdc-wdm*"));
        if (!wdm.isEmpty() && p.qmi.isEmpty()) p.qmi = QStringLiteral("/dev/") + wdm;
        const QString net = firstChildMatching(ifDir + QStringLiteral("/net"), QStringLiteral("*"));
        if (net.isEmpty()) continue;
        if (role == QLatin1String("ecm")) {
            p.ecm = net;
        } else if (p.netdev.isEmpty() || role == QLatin1String("qmi")) {
            p.netdev = net;
            p.netDriver = driverName(ifDir);
        }
    }
    return p;
}

ModemPorts find(const QString &sysfsRoot)
{
#ifdef Q_OS_MACOS
    if (sysfsRoot == QLatin1String(SysfsUsbDevices)) return findIoRegistry();
#endif
    const QDir root(sysfsRoot);
    const QStringList entries = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &name : entries) {
        if (name.contains(u':')) continue; // interfaces, not devices
        const QString dev = root.absoluteFilePath(name);
        const QString vid = readAttr(dev, QStringLiteral("idVendor"));
        const QString pid = readAttr(dev, QStringLiteral("idProduct"));
        if (vid.isEmpty()) continue;
        const ModemProfile profile = ModemProfiles::findByUsb(vid, pid);
        if (!profile.isValid()) continue;
        return portsFor(dev, profile);
    }
    return {};
}

QVariantList usbSerialPorts()
{
    QVariantList out;
#ifdef Q_OS_MACOS
    for (const IoSerialPort &port : ioSerialPorts()) {
        out << QVariantMap{
            { QStringLiteral("path"), port.path },
            { QStringLiteral("vendorId"), port.vendorId },
            { QStringLiteral("productId"), port.productId },
            { QStringLiteral("interface"), port.interfaceNumber },
            { QStringLiteral("interfaceClass"), port.interfaceClass },
            { QStringLiteral("profileInterface"), profileInterface(port) },
            { QStringLiteral("location"), QStringLiteral("0x%1").arg(port.location, 8, 16, QLatin1Char('0')) },
            { QStringLiteral("manufacturer"), port.manufacturer },
            { QStringLiteral("product"), port.product },
            { QStringLiteral("serial"), port.serial },
        };
    }
#endif
    return out;
}

} // namespace Discovery
