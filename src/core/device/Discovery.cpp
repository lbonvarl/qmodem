#include "device/Discovery.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <algorithm>

#ifdef Q_OS_MACOS
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/serial/IOSerialKeys.h>
#endif

#ifdef Q_OS_WIN
#include <QRegularExpression>
#include <QSet>

#include <optional>
#include <vector>

#include <windows.h>
#include <cfgmgr32.h>
#include <setupapi.h>
// The class GUIDs and property keys, defined in this file (selectany).
#include <initguid.h>
#include <devguid.h>
#include <devpkey.h>
#endif

namespace {

#ifdef Q_OS_WIN
// A COM port on a USB device, read from its node chain.
struct WinUsbPort
{
    QString path;          // COM7
    QString device;        // the USB device's instance id: one per device
    QString vendorId;      // lower case, as sysfs gives it
    QString productId;
    int interfaceNumber = -1;
    QString product;
    QString serial;
    QString location;
    QString driver;
};

// The nearest node that is a USB device ("USB\VID_xxxx&PID_xxxx\<instance>")
// gives the ids and strings; the nearest "&MI_xx" gives the interface. A device
// with one function has no MI_xx: its port is interface 0, as Linux numbers it.
// Windows uses the USB serial number as the instance when the device has one
// (upper-cased), and a generated id with '&' in it otherwise.
std::optional<WinUsbPort> describe(const WinSerialPort &port)
{
    static const QRegularExpression usbDevice(QStringLiteral(R"(^USB\\VID_([0-9A-F]{4})&PID_([0-9A-F]{4})\\([^\\]+)$)"),
                                              QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression function(QStringLiteral(R"(&MI_([0-9A-F]{2})(?:[&\\]|$))"),
                                             QRegularExpression::CaseInsensitiveOption);
    WinUsbPort out;
    out.path = port.path;
    if (!port.nodes.isEmpty()) out.driver = port.nodes.first().service;
    for (const WinDeviceNode &node : port.nodes) {
        if (out.interfaceNumber < 0) {
            const auto m = function.match(node.instanceId);
            if (m.hasMatch()) out.interfaceNumber = m.captured(1).toInt(nullptr, 16);
        }
        const auto m = usbDevice.match(node.instanceId);
        if (!m.hasMatch()) continue;
        out.device = node.instanceId;
        out.vendorId = m.captured(1).toLower();
        out.productId = m.captured(2).toLower();
        const QString instance = m.captured(3);
        if (!instance.contains(u'&')) out.serial = instance;
        out.product = node.description;
        out.location = node.location;
        if (out.interfaceNumber < 0) out.interfaceNumber = 0;
        return out;
    }
    return std::nullopt; // not on USB: a motherboard or Bluetooth port
}

QList<WinUsbPort> winUsbPorts(const QList<WinSerialPort> &ports)
{
    QList<WinUsbPort> out;
    for (const WinSerialPort &port : ports)
        if (const auto usb = describe(port)) out << *usb;
    std::sort(out.begin(), out.end(), [](const WinUsbPort &a, const WinUsbPort &b) {
        if (a.device != b.device) return a.device < b.device;
        if (a.interfaceNumber != b.interfaceNumber) return a.interfaceNumber < b.interfaceNumber;
        return a.path < b.path;
    });
    return out;
}

// "COM7", "com7" and "\\.\COM7" name the same port.
QString portName(const QString &path)
{
    QString name = path.startsWith(QLatin1String("\\\\.\\")) ? path.mid(4) : path;
    return name.toUpper();
}

ModemPorts portsForDevice(const QList<WinUsbPort> &ports, const WinUsbPort &first, const ModemProfile &profile)
{
    ModemPorts p;
    p.found = true;
    p.profileId = profile.id;
    p.usbPath = first.device;
    p.vendorId = first.vendorId;
    p.productId = first.productId;
    p.product = first.product;
    p.serial = first.serial;
    p.serialDriver = first.driver;
    for (auto role = profile.ports.cbegin(); role != profile.ports.cend(); ++role) {
        bool ok = false;
        const int number = role.value().toInt(&ok);
        if (!ok) continue;
        for (const WinUsbPort &port : ports) {
            if (port.device != first.device || port.interfaceNumber != number) continue;
            if (role.key() == QLatin1String("dm")) p.dm = port.path;
            else if (role.key() == QLatin1String("nmea")) p.nmea = port.path;
            else if (role.key() == QLatin1String("at")) p.at = port.path;
            else if (role.key() == QLatin1String("modem")) p.modem = port.path;
        }
    }
    return p;
}

QString devnodeId(DEVINST node)
{
    wchar_t id[MAX_DEVICE_ID_LEN + 1] = {};
    if (CM_Get_Device_IDW(node, id, MAX_DEVICE_ID_LEN + 1, 0) != CR_SUCCESS) return {};
    return QString::fromWCharArray(id);
}

QString devnodeString(DEVINST node, const DEVPROPKEY &key)
{
    DEVPROPTYPE type = 0;
    ULONG size = 0;
    if (CM_Get_DevNode_PropertyW(node, &key, &type, nullptr, &size, 0) != CR_BUFFER_SMALL
        || type != DEVPROP_TYPE_STRING || size < sizeof(wchar_t))
        return {};
    std::vector<wchar_t> buffer(size / sizeof(wchar_t) + 1, 0);
    if (CM_Get_DevNode_PropertyW(node, &key, &type, reinterpret_cast<PBYTE>(buffer.data()), &size, 0) != CR_SUCCESS)
        return {};
    return QString::fromWCharArray(buffer.data()).trimmed();
}

// The device's "PortName" (COM7), from its hardware key.
QString devicePortName(HDEVINFO set, SP_DEVINFO_DATA &info)
{
    const HKEY key = SetupDiOpenDevRegKey(set, &info, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
    if (key == INVALID_HANDLE_VALUE) return {};
    wchar_t name[64] = {};
    DWORD size = sizeof name - sizeof(wchar_t);
    DWORD type = 0;
    const LSTATUS status = RegQueryValueExW(key, L"PortName", nullptr, &type, reinterpret_cast<LPBYTE>(name), &size);
    RegCloseKey(key);
    if (status != ERROR_SUCCESS || type != REG_SZ) return {};
    return QString::fromWCharArray(name).trimmed();
}
#endif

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

ModemPorts portsForLocation(const QList<IoSerialPort> &ports, const IoSerialPort &first, const ModemProfile &profile)
{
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

ModemPorts findIoRegistry()
{
    const QList<IoSerialPort> ports = ioSerialPorts();
    for (const IoSerialPort &first : ports) {
        const ModemProfile profile = ModemProfiles::findByUsb(first.vendorId, first.productId);
        if (profile.isValid()) return portsForLocation(ports, first, profile);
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

// The tty a USB interface directory carries: ttyUSB* (option, qcserial) or
// ttyACM* (cdc_acm, under tty/ on current kernels).
QString interfaceTty(const QString &ifDir)
{
    QString tty = firstChildMatching(ifDir, QStringLiteral("ttyUSB*"));
    if (tty.isEmpty()) tty = firstChildMatching(ifDir + QStringLiteral("/tty"), QStringLiteral("ttyACM*"));
    if (tty.isEmpty()) tty = firstChildMatching(ifDir, QStringLiteral("ttyACM*"));
    return tty;
}

// Role of a USB interface in a profile's "ports" map ("at", "nmea", "dm", …).
QString roleFor(const ModemProfile &profile, int interfaceNumber)
{
    for (auto it = profile.ports.cbegin(); it != profile.ports.cend(); ++it) {
        bool ok = false;
        if (it.value().toInt(&ok) == interfaceNumber && ok) return it.key();
    }
    return {};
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

        const QString tty = interfaceTty(ifDir);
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
#ifdef Q_OS_WIN
    if (sysfsRoot == QLatin1String(SysfsUsbDevices)) return findIn(windowsSerialPorts());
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

QVariantList usbSerialPorts(const QString &sysfsRoot)
{
    QVariantList out;
#ifdef Q_OS_MACOS
    if (sysfsRoot == QLatin1String(SysfsUsbDevices)) {
        for (const IoSerialPort &port : ioSerialPorts()) {
            const ModemProfile profile = ModemProfiles::findByUsb(port.vendorId, port.productId);
            const QString location = QStringLiteral("0x%1").arg(port.location, 8, 16, QLatin1Char('0'));
            out << QVariantMap{
                { QStringLiteral("path"), port.path },
                { QStringLiteral("device"), location },
                { QStringLiteral("vendorId"), port.vendorId },
                { QStringLiteral("productId"), port.productId },
                { QStringLiteral("interface"), port.interfaceNumber },
                { QStringLiteral("interfaceClass"), port.interfaceClass },
                { QStringLiteral("profileInterface"), profileInterface(port) },
                { QStringLiteral("location"), location },
                { QStringLiteral("manufacturer"), port.manufacturer },
                { QStringLiteral("product"), port.product },
                { QStringLiteral("serial"), port.serial },
                { QStringLiteral("profileId"), profile.id },
                { QStringLiteral("profileName"), profile.isValid() ? profile.vendor + u' ' + profile.name : QString() },
                { QStringLiteral("role"), profile.isValid() ? roleFor(profile, profileInterface(port)) : QString() },
            };
        }
        return out;
    }
#endif
#ifdef Q_OS_WIN
    if (sysfsRoot == QLatin1String(SysfsUsbDevices)) return usbSerialPortsIn(windowsSerialPorts());
#endif
    const QDir root(sysfsRoot);
    const QStringList devices = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &name : devices) {
        if (name.contains(u':')) continue; // interfaces, not devices
        const QString dev = root.absoluteFilePath(name);
        const QString vid = readAttr(dev, QStringLiteral("idVendor"));
        if (vid.isEmpty()) continue;
        const QString pid = readAttr(dev, QStringLiteral("idProduct"));
        const ModemProfile profile = ModemProfiles::findByUsb(vid, pid);
        QList<QVariantMap> ports;
        const QStringList ifaces = QDir(dev).entryList({ name + QStringLiteral(":*") }, QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString &iface : ifaces) {
            const QString ifDir = dev + u'/' + iface;
            const QString tty = interfaceTty(ifDir);
            if (tty.isEmpty()) continue;
            bool ok = false;
            const int number = readAttr(ifDir, QStringLiteral("bInterfaceNumber")).toInt(&ok, 16);
            ports << QVariantMap{
                { QStringLiteral("path"), QStringLiteral("/dev/") + tty },
                { QStringLiteral("device"), name },
                { QStringLiteral("usbPath"), dev },
                { QStringLiteral("vendorId"), vid },
                { QStringLiteral("productId"), pid },
                { QStringLiteral("interface"), ok ? number : -1 },
                { QStringLiteral("manufacturer"), readAttr(dev, QStringLiteral("manufacturer")) },
                { QStringLiteral("product"), readAttr(dev, QStringLiteral("product")) },
                { QStringLiteral("serial"), readAttr(dev, QStringLiteral("serial")) },
                { QStringLiteral("driver"), driverName(ifDir) },
                { QStringLiteral("profileId"), profile.id },
                { QStringLiteral("profileName"), profile.isValid() ? profile.vendor + u' ' + profile.name : QString() },
                { QStringLiteral("role"), profile.isValid() && ok ? roleFor(profile, number) : QString() },
            };
        }
        std::sort(ports.begin(), ports.end(), [](const QVariantMap &a, const QVariantMap &b) {
            return a.value(QStringLiteral("interface")).toInt() < b.value(QStringLiteral("interface")).toInt();
        });
        for (const QVariantMap &p : ports) out << p;
    }
    return out;
}

ModemPorts findByPort(const QString &path, const QString &sysfsRoot)
{
    ModemPorts p;
    p.found = true;
    p.at = path;
#ifdef Q_OS_MACOS
    if (sysfsRoot == QLatin1String(SysfsUsbDevices)) {
        const QList<IoSerialPort> ports = ioSerialPorts();
        for (const IoSerialPort &port : ports) {
            if (port.path != path) continue;
            const ModemProfile profile = ModemProfiles::findByUsb(port.vendorId, port.productId);
            if (profile.isValid()) p = portsForLocation(ports, port, profile);
            p.vendorId = port.vendorId;
            p.productId = port.productId;
            p.manufacturer = port.manufacturer;
            p.product = port.product;
            p.serial = port.serial;
            p.at = path;
            return p;
        }
        return p;
    }
#endif
#ifdef Q_OS_WIN
    if (sysfsRoot == QLatin1String(SysfsUsbDevices)) return findByPortIn(path, windowsSerialPorts());
#endif
    for (const QVariant &v : usbSerialPorts(sysfsRoot)) {
        const QVariantMap port = v.toMap();
        if (port.value(QStringLiteral("path")).toString() != path) continue;
        const ModemProfile profile = ModemProfiles::byId(port.value(QStringLiteral("profileId")).toString());
        if (profile.isValid()) {
            p = portsFor(port.value(QStringLiteral("usbPath")).toString(), profile);
        } else {
            p.usbPath = port.value(QStringLiteral("usbPath")).toString();
            p.vendorId = port.value(QStringLiteral("vendorId")).toString();
            p.productId = port.value(QStringLiteral("productId")).toString();
            p.manufacturer = port.value(QStringLiteral("manufacturer")).toString();
            p.product = port.value(QStringLiteral("product")).toString();
            p.serial = port.value(QStringLiteral("serial")).toString();
            p.serialDriver = port.value(QStringLiteral("driver")).toString();
        }
        p.at = path; // the chosen port, even when the profile names another
        break;
    }
    return p;
}

#ifdef Q_OS_WIN

QStringList windowsNetworkAdapters(const QString &usbDevice)
{
    QStringList adapters;
    if (usbDevice.isEmpty()) return adapters;
    const HDEVINFO set = SetupDiGetClassDevsW(&GUID_DEVCLASS_NET, nullptr, nullptr, DIGCF_PRESENT);
    if (set == INVALID_HANDLE_VALUE) return adapters;
    SP_DEVINFO_DATA info{};
    info.cbSize = sizeof info;
    for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &info); ++i) {
        DEVINST node = info.DevInst;
        bool matches = false;
        for (int depth = 0; depth < 8; ++depth) {
            if (devnodeId(node).compare(usbDevice, Qt::CaseInsensitive) == 0) {
                matches = true;
                break;
            }
            DEVINST parent = 0;
            if (CM_Get_Parent(&parent, node, 0) != CR_SUCCESS) break;
            node = parent;
        }
        if (!matches) continue;
        const HKEY key = SetupDiOpenDevRegKey(set, &info, DICS_FLAG_GLOBAL, 0, DIREG_DRV, KEY_READ);
        if (key == INVALID_HANDLE_VALUE) continue;
        wchar_t id[64] = {};
        DWORD size = sizeof id;
        const LSTATUS status = RegGetValueW(key, nullptr, L"NetCfgInstanceId", RRF_RT_REG_SZ, nullptr, id, &size);
        RegCloseKey(key);
        if (status == ERROR_SUCCESS && id[0]) adapters << QString::fromWCharArray(id);
    }
    SetupDiDestroyDeviceInfoList(set);
    return adapters;
}

// COM ports of the Ports class (USB serial, vendor serial drivers) and of the
// Modem class (vendor drivers that present the modem function as a modem),
// each with its node chain up to the root.
QList<WinSerialPort> windowsSerialPorts()
{
    QList<WinSerialPort> out;
    QSet<QString> seen;
    for (const GUID &cls : { GUID_DEVCLASS_PORTS, GUID_DEVCLASS_MODEM }) {
        const HDEVINFO set = SetupDiGetClassDevsW(&cls, nullptr, nullptr, DIGCF_PRESENT);
        if (set == INVALID_HANDLE_VALUE) continue;
        SP_DEVINFO_DATA info{};
        info.cbSize = sizeof info;
        for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &info); ++i) {
            const QString path = devicePortName(set, info);
            if (!path.startsWith(QLatin1String("COM"), Qt::CaseInsensitive) || seen.contains(portName(path))) continue;
            seen.insert(portName(path));
            WinSerialPort port;
            port.path = path;
            DEVINST node = info.DevInst;
            for (int depth = 0; depth < 8; ++depth) {
                port.nodes << WinDeviceNode{ devnodeId(node), devnodeString(node, DEVPKEY_Device_BusReportedDeviceDesc),
                                             devnodeString(node, DEVPKEY_Device_LocationInfo),
                                             devnodeString(node, DEVPKEY_Device_Service) };
                DEVINST parent = 0;
                if (CM_Get_Parent(&parent, node, 0) != CR_SUCCESS) break;
                node = parent;
            }
            out << port;
        }
        SetupDiDestroyDeviceInfoList(set);
    }
    return out;
}

QVariantList usbSerialPortsIn(const QList<WinSerialPort> &ports)
{
    QVariantList out;
    for (const WinUsbPort &port : winUsbPorts(ports)) {
        const ModemProfile profile = ModemProfiles::findByUsb(port.vendorId, port.productId);
        out << QVariantMap{
            { QStringLiteral("path"), port.path },
            { QStringLiteral("device"), port.device },
            { QStringLiteral("usbPath"), port.device },
            { QStringLiteral("vendorId"), port.vendorId },
            { QStringLiteral("productId"), port.productId },
            { QStringLiteral("interface"), port.interfaceNumber },
            { QStringLiteral("location"), port.location },
            // Windows keeps the driver's manufacturer, not the device's string.
            { QStringLiteral("manufacturer"), QString() },
            { QStringLiteral("product"), port.product },
            { QStringLiteral("serial"), port.serial },
            { QStringLiteral("driver"), port.driver },
            { QStringLiteral("profileId"), profile.id },
            { QStringLiteral("profileName"), profile.isValid() ? profile.vendor + u' ' + profile.name : QString() },
            { QStringLiteral("role"), profile.isValid() ? roleFor(profile, port.interfaceNumber) : QString() },
        };
    }
    return out;
}

ModemPorts findIn(const QList<WinSerialPort> &ports)
{
    const QList<WinUsbPort> usb = winUsbPorts(ports);
    for (const WinUsbPort &first : usb) {
        const ModemProfile profile = ModemProfiles::findByUsb(first.vendorId, first.productId);
        if (profile.isValid()) return portsForDevice(usb, first, profile);
    }
    return {};
}

ModemPorts findByPortIn(const QString &path, const QList<WinSerialPort> &ports)
{
    ModemPorts p;
    p.found = true;
    p.at = path;
    const QList<WinUsbPort> usb = winUsbPorts(ports);
    for (const WinUsbPort &port : usb) {
        if (portName(port.path) != portName(path)) continue;
        const ModemProfile profile = ModemProfiles::findByUsb(port.vendorId, port.productId);
        if (profile.isValid()) p = portsForDevice(usb, port, profile);
        p.usbPath = port.device;
        p.vendorId = port.vendorId;
        p.productId = port.productId;
        p.product = port.product;
        p.serial = port.serial;
        p.serialDriver = port.driver;
        p.at = path; // the chosen port, even when the profile names another
        break;
    }
    return p;
}

#endif // Q_OS_WIN

} // namespace Discovery
