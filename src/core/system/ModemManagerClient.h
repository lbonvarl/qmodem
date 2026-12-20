#pragma once

#include <QObject>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

class QDBusServiceWatcher;

// Read-mostly view of ModemManager through `mmcli -J` (JSON). ModemManager owns
// the data call; qmodem only needs to know whether it runs, which ports it
// holds, and to enable/disable the modem on request.
class ModemManagerClient : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool installed READ installed CONSTANT)
    Q_PROPERTY(bool running READ running NOTIFY changed)
    Q_PROPERTY(bool hasModem READ hasModem NOTIFY changed)
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString powerState READ powerState NOTIFY changed)
    Q_PROPERTY(QString primaryPort READ primaryPort NOTIFY changed)
    Q_PROPERTY(QVariantList ports READ ports NOTIFY changed)
    Q_PROPERTY(QStringList conflicts READ conflicts NOTIFY changed)
    Q_PROPERTY(int signalPercent READ signalPercent NOTIFY changed)
    Q_PROPERTY(QString lastError READ lastError NOTIFY changed)

public:
    explicit ModemManagerClient(QObject *parent = nullptr);

    bool installed() const { return m_installed; }
    bool running() const { return m_running; }
    bool hasModem() const { return !m_modemPath.isEmpty(); }
    QString state() const { return m_state; }
    QString powerState() const { return m_powerState; }
    QString primaryPort() const { return m_primaryPort; }
    QVariantList ports() const { return m_ports; }
    QStringList conflicts() const { return m_conflicts; }
    int signalPercent() const { return m_signal; }
    QString lastError() const { return m_lastError; }

    // Ports qmodem wants for itself (basename, e.g. "ttyUSB2"); conflicts lists
    // those ModemManager currently uses.
    void setOwnPorts(const QStringList &devicePaths);
#ifdef Q_OS_WIN
    void setUsbDevice(const QString &usbDevice) { m_usbDevice = usbDevice; }
#endif

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void setEnabled(bool enabled);

    // Parses `mmcli -m any -J`; exposed for tests.
    static QVariantMap parseModemJson(const QByteArray &json);

signals:
    void changed();
    void actionFinished(const QString &action, bool ok, const QString &message);

private:
    void applyModem(const QVariantMap &modem);
    void clearModem();
    void computeConflicts();

    QDBusServiceWatcher *m_watcher = nullptr;
    bool m_installed = false;
    bool m_running = false;
    bool m_refreshing = false;
    QString m_modemPath;
#ifdef Q_OS_WIN
    QString m_usbDevice;
#endif
    QString m_state;
    QString m_powerState;
    QString m_primaryPort;
    QVariantList m_ports;
    QStringList m_ownPorts;
    QStringList m_conflicts;
    int m_signal = -1;
    QString m_lastError;
};
