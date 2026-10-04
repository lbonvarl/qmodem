#include "device/Discovery.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace {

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

} // namespace Discovery
