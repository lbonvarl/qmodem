#pragma once

#include <QFileSystemWatcher>
#include <QObject>
#include <QTimer>
#include <QVariantList>

#include "device/Discovery.h"

// The USB serial ports on the machine (Discovery::usbSerialPorts), refreshed when
// a port appears in or leaves /dev (plug, unplug, driver bind). Backs the port picker.
// Windows has no /dev: a device interface arriving or leaving triggers the refresh.
class SerialPorts : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList ports READ ports NOTIFY portsChanged)

public:
    explicit SerialPorts(QObject *parent = nullptr);
#ifdef Q_OS_WIN
    ~SerialPorts() override;
#endif
    // Tests: read this sysfs tree and watch this directory instead of /dev.
    void setRoots(const QString &sysfsRoot, const QString &devDir);

    QVariantList ports() const { return m_ports; }
    Q_INVOKABLE void refresh();

signals:
    void portsChanged();

private:
    void watch();

    QString m_sysfsRoot = QString::fromLatin1(Discovery::SysfsUsbDevices);
    QString m_devDir = QStringLiteral("/dev");
    QVariantList m_ports;
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
#ifdef Q_OS_WIN
    void *m_notification = nullptr; // HCMNOTIFICATION
#endif
};
