#include "device/SerialPorts.h"

SerialPorts::SerialPorts(QObject *parent)
    : QObject(parent)
{
    // udev creates and names the nodes over a few hundred milliseconds.
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(400);
    connect(&m_debounce, &QTimer::timeout, this, &SerialPorts::refresh);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_debounce.start(); });
    watch();
    refresh();
}

void SerialPorts::setRoots(const QString &sysfsRoot, const QString &devDir)
{
    m_sysfsRoot = sysfsRoot;
    m_devDir = devDir;
    watch();
    refresh();
}

void SerialPorts::watch()
{
    if (!m_watcher.directories().isEmpty()) m_watcher.removePaths(m_watcher.directories());
#ifdef Q_OS_WIN
    if (m_sysfsRoot == QLatin1String(Discovery::SysfsUsbDevices)) {
        m_poll.setInterval(2000);
        connect(&m_poll, &QTimer::timeout, this, &SerialPorts::refresh, Qt::UniqueConnection);
        m_poll.start();
        return;
    }
    m_poll.stop();
#endif
    m_watcher.addPath(m_devDir);
}

void SerialPorts::refresh()
{
    const QVariantList ports = Discovery::usbSerialPorts(m_sysfsRoot);
    if (ports == m_ports) return;
    m_ports = ports;
    emit portsChanged();
}
