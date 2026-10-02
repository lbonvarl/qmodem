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
        { QStringLiteral("serialDriver"), serialDriver },
    };
}

namespace Discovery {

ModemPorts findEc25(const QString &sysfsRoot)
{
    ModemPorts p;
    const QDir root(sysfsRoot);
    const QStringList entries = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &name : entries) {
        if (name.contains(u':')) continue; // interfaces, not devices
        const QString dev = root.absoluteFilePath(name);
        if (readAttr(dev, QStringLiteral("idVendor")) != QLatin1String(QuectelVendor)) continue;
        if (readAttr(dev, QStringLiteral("idProduct")) != QLatin1String(Ec25Product)) continue;

        p.found = true;
        p.usbPath = dev;
        p.vendorId = QString::fromLatin1(QuectelVendor);
        p.productId = QString::fromLatin1(Ec25Product);
        p.manufacturer = readAttr(dev, QStringLiteral("manufacturer"));
        p.product = readAttr(dev, QStringLiteral("product"));
        p.serial = readAttr(dev, QStringLiteral("serial"));

        const QStringList ifaces = QDir(dev).entryList({ name + QStringLiteral(":*") },
                                                       QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        for (const QString &iface : ifaces) {
            const QString ifDir = dev + u'/' + iface;
            bool ok = false;
            const int num = readAttr(ifDir, QStringLiteral("bInterfaceNumber")).toInt(&ok, 16);
            if (!ok) continue;

            const QString tty = firstChildMatching(ifDir, QStringLiteral("ttyUSB*"));
            if (!tty.isEmpty()) {
                const QString path = QStringLiteral("/dev/") + tty;
                if (p.serialDriver.isEmpty()) p.serialDriver = driverName(ifDir);
                switch (num) {
                case 0: p.dm = path; break;
                case 1: p.nmea = path; break;
                case 2: p.at = path; break;
                case 3: p.modem = path; break;
                default: break;
                }
                continue;
            }
            const QString wdm = firstChildMatching(ifDir + QStringLiteral("/usbmisc"), QStringLiteral("cdc-wdm*"));
            if (!wdm.isEmpty()) p.qmi = QStringLiteral("/dev/") + wdm;
            const QString net = firstChildMatching(ifDir + QStringLiteral("/net"), QStringLiteral("*"));
            if (!net.isEmpty()) {
                p.netdev = net;
                p.netDriver = driverName(ifDir);
            }
        }
        break;
    }
    return p;
}

} // namespace Discovery
