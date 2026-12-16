#include "device/DiscoveryWindows.h"

#ifdef Q_OS_WIN

#include <QHash>
#include <QRegularExpression>
#include <QSerialPortInfo>
#include <qt_windows.h>
#include <cfgmgr32.h>
#include <setupapi.h>

namespace {

struct Interface
{
    QString device;
    int number = -1;
    QString vendorId;
    QString productId;
};

// Qt provides the COM names and USB IDs. SetupAPI supplies the interface
// number and parent device so two identical modems keep distinct port groups.
QHash<QString, Interface> usbInterfaces()
{
    const GUID portsClass = { 0x4d36e978, 0xe325, 0x11ce, { 0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18 } };
    const HDEVINFO devices = SetupDiGetClassDevsW(&portsClass, nullptr, nullptr, DIGCF_PRESENT);
    if (devices == INVALID_HANDLE_VALUE) return {};
    QHash<QString, Interface> result;
    static const QRegularExpression interfaceId(QStringLiteral(R"(^USB\\VID_([0-9A-F]{4})&PID_([0-9A-F]{4}).*&MI_([0-9A-F]{2})(?=\\|&))"),
                                               QRegularExpression::CaseInsensitiveOption);
    SP_DEVINFO_DATA info{};
    info.cbSize = sizeof(info);
    for (DWORD i = 0; SetupDiEnumDeviceInfo(devices, i, &info); ++i) {
        wchar_t instance[MAX_DEVICE_ID_LEN]{};
        if (!SetupDiGetDeviceInstanceIdW(devices, &info, instance, MAX_DEVICE_ID_LEN, nullptr)) continue;
        const auto match = interfaceId.match(QString::fromWCharArray(instance));
        if (!match.hasMatch()) continue;
        DEVINST parent;
        if (CM_Get_Parent(&parent, info.DevInst, 0) != CR_SUCCESS) continue;

        const HKEY key = SetupDiOpenDevRegKey(devices, &info, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_QUERY_VALUE);
        if (key == INVALID_HANDLE_VALUE) continue;
        wchar_t port[32]{};
        DWORD size = sizeof(port);
        const LSTATUS status = RegGetValueW(key, nullptr, L"PortName", RRF_RT_REG_SZ, nullptr, port, &size);
        RegCloseKey(key);
        if (status != ERROR_SUCCESS) continue;
        result.insert(QString::fromWCharArray(port).toUpper(),
                      { QStringLiteral("usb-%1").arg(parent), match.captured(3).toInt(nullptr, 16),
                        match.captured(1).toLower(), match.captured(2).toLower() });
    }
    SetupDiDestroyDeviceInfoList(devices);
    return result;
}

} // namespace

namespace Discovery {

QVariantList windowsSerialPorts()
{
    const auto interfaces = usbInterfaces();
    QVariantList ports;
    for (const QSerialPortInfo &port : QSerialPortInfo::availablePorts()) {
        const QString name = port.portName();
        const Interface info = interfaces.value(name.toUpper(), { name, -1, {}, {} });
        const QString vid = !info.vendorId.isEmpty() ? info.vendorId
            : port.hasVendorIdentifier() ? QStringLiteral("%1").arg(port.vendorIdentifier(), 4, 16, QLatin1Char('0')) : QString();
        const QString pid = !info.productId.isEmpty() ? info.productId
            : port.hasProductIdentifier() ? QStringLiteral("%1").arg(port.productIdentifier(), 4, 16, QLatin1Char('0')) : QString();
        const ModemProfile profile = ModemProfiles::findByUsb(vid, pid);
        QString role;
        for (auto it = profile.ports.cbegin(); info.number >= 0 && it != profile.ports.cend(); ++it) {
            bool ok = false;
            if (it.value().toInt(&ok) == info.number && ok) {
                role = it.key();
                break;
            }
        }
        ports << QVariantMap{
            { QStringLiteral("path"), name }, { QStringLiteral("device"), info.device },
            { QStringLiteral("usbPath"), info.device }, { QStringLiteral("vendorId"), vid },
            { QStringLiteral("productId"), pid }, { QStringLiteral("interface"), info.number },
            { QStringLiteral("manufacturer"), port.manufacturer() },
            { QStringLiteral("product"), port.description() }, { QStringLiteral("serial"), port.serialNumber() },
            { QStringLiteral("profileId"), profile.id },
            { QStringLiteral("profileName"), profile.isValid() ? profile.vendor + u' ' + profile.name : QString() },
            { QStringLiteral("role"), role },
        };
    }
    return ports;
}

ModemPorts windowsModem(const QVariantList &ports, const QString &path)
{
    for (const QVariant &entry : ports) {
        const auto candidate = entry.toMap();
        const QString name = candidate.value(QStringLiteral("path")).toString();
        if (path.isEmpty() ? candidate.value(QStringLiteral("role")).toString() != QLatin1String("at")
                           : name.compare(path, Qt::CaseInsensitive) != 0) continue;
        ModemPorts modem;
        modem.found = true;
        modem.at = name;
        modem.usbPath = candidate.value(QStringLiteral("usbPath")).toString();
        modem.profileId = candidate.value(QStringLiteral("profileId")).toString();
        modem.vendorId = candidate.value(QStringLiteral("vendorId")).toString();
        modem.productId = candidate.value(QStringLiteral("productId")).toString();
        modem.manufacturer = candidate.value(QStringLiteral("manufacturer")).toString();
        modem.product = candidate.value(QStringLiteral("product")).toString();
        modem.serial = candidate.value(QStringLiteral("serial")).toString();
        for (const QVariant &peer : ports) {
            const auto entry = peer.toMap();
            if (entry.value(QStringLiteral("usbPath")).toString() != modem.usbPath) continue;
            const QString role = entry.value(QStringLiteral("role")).toString();
            const QString port = entry.value(QStringLiteral("path")).toString();
            if (role == QLatin1String("nmea") && port != modem.at) modem.nmea = port;
            else if (role == QLatin1String("dm")) modem.dm = port;
            else if (role == QLatin1String("modem")) modem.modem = port;
        }
        return modem;
    }
    ModemPorts modem;
    modem.found = !path.isEmpty();
    modem.at = path;
    return modem;
}

} // namespace Discovery
#endif
