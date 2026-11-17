#include "device/SerialPorts.h"

#ifdef Q_OS_WIN
#include <windows.h>
#include <cfgmgr32.h>

namespace {

// Runs on a system thread: hand the event to the debounce timer's thread.
DWORD CALLBACK onDeviceChange(HCMNOTIFICATION, PVOID context, CM_NOTIFY_ACTION action, PCM_NOTIFY_EVENT_DATA, DWORD)
{
    if (action == CM_NOTIFY_ACTION_DEVICEINTERFACEARRIVAL || action == CM_NOTIFY_ACTION_DEVICEINTERFACEREMOVAL)
        QMetaObject::invokeMethod(static_cast<QTimer *>(context), qOverload<>(&QTimer::start), Qt::QueuedConnection);
    return ERROR_SUCCESS;
}

} // namespace
#endif

SerialPorts::SerialPorts(QObject *parent)
    : QObject(parent)
{
    // udev creates and names the nodes over a few hundred milliseconds.
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(400);
    connect(&m_debounce, &QTimer::timeout, this, &SerialPorts::refresh);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_debounce.start(); });
#ifdef Q_OS_WIN
    // Every device interface class: a USB serial port brings a COM port interface,
    // but vendor drivers may not, and the USB device's own interface comes with all.
    CM_NOTIFY_FILTER filter{};
    filter.cbSize = sizeof filter;
    filter.Flags = CM_NOTIFY_FILTER_FLAG_ALL_INTERFACE_CLASSES;
    filter.FilterType = CM_NOTIFY_FILTER_TYPE_DEVICEINTERFACE;
    HCMNOTIFICATION notification = nullptr;
    if (CM_Register_Notification(&filter, &m_debounce, onDeviceChange, &notification) == CR_SUCCESS)
        m_notification = notification;
#else
    watch();
#endif
    refresh();
}

#ifdef Q_OS_WIN
SerialPorts::~SerialPorts()
{
    // Waits for a callback in flight, so none reaches m_debounce after this.
    if (m_notification) CM_Unregister_Notification(static_cast<HCMNOTIFICATION>(m_notification));
}
#endif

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
    m_watcher.addPath(m_devDir);
}

void SerialPorts::refresh()
{
    const QVariantList ports = Discovery::usbSerialPorts(m_sysfsRoot);
    if (ports == m_ports) return;
    m_ports = ports;
    emit portsChanged();
}
