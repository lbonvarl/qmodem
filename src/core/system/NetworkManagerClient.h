#pragma once

#include <QObject>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#ifdef Q_OS_WIN
#include "system/WinMbn.h"

#include <functional>
#endif

// Drives NetworkManager's gsm profiles through nmcli. NetworkManager (with
// ModemManager underneath) brings the data call up and configures IP, routes
// and DNS; qmodem creates/edits profiles and connects/disconnects them.
// On Windows the same interface drives the mobile broadband service
// (system/WinMbn): its profiles, connection and radio. A profile's uuid is its
// name there, and route metrics and interface binding do not apply. Profiles
// also carry "label" (what to show) and "renamable" (false for those the modem
// or Windows provisioned); without them, show the name.
class NetworkManagerClient : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(bool wwanEnabled READ wwanEnabled NOTIFY changed)
    Q_PROPERTY(QString device READ device NOTIFY changed)
    Q_PROPERTY(QString deviceState READ deviceState NOTIFY changed)
    Q_PROPERTY(int deviceStateCode READ deviceStateCode NOTIFY changed)
    Q_PROPERTY(bool connected READ connected NOTIFY changed)
    Q_PROPERTY(QString activeConnection READ activeConnection NOTIFY changed)
    Q_PROPERTY(QString ipInterface READ ipInterface NOTIFY changed)
    Q_PROPERTY(QStringList ip4 READ ip4 NOTIFY changed)
    Q_PROPERTY(QString gateway READ gateway NOTIFY changed)
    Q_PROPERTY(QStringList dns READ dns NOTIFY changed)
    Q_PROPERTY(QStringList ip6 READ ip6 NOTIFY changed)
    Q_PROPERTY(QVariantList profiles READ profiles NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY changed)

public:
    explicit NetworkManagerClient(QObject *parent = nullptr);
#ifdef Q_OS_WIN
    void setUsbDevice(const QString &usbDevice) { m_usbDevice = usbDevice; }
#endif

    bool available() const { return m_available; }
    bool wwanEnabled() const { return m_wwanEnabled; }
    QString device() const { return m_device; }
    QString deviceState() const { return m_deviceState; }
    int deviceStateCode() const { return m_deviceStateCode; }
    bool connected() const { return m_deviceStateCode == 100; }
    QString activeConnection() const { return m_activeConnection; }
    QString ipInterface() const { return m_ipInterface; }
    QStringList ip4() const { return m_ip4; }
    QString gateway() const { return m_gateway; }
    QStringList dns() const { return m_dns; }
    QStringList ip6() const { return m_ip6; }
    QVariantList profiles() const { return m_profiles; }
    bool busy() const { return m_busy > 0; }
    QString lastError() const { return m_lastError; }

    Q_INVOKABLE void refresh();
    // Profile map keys: name, apn, username, password, ipType (ipv4|ipv6|ipv4v6),
    // routeMetric, autoconnect, homeOnly.
    Q_INVOKABLE void createProfile(const QVariantMap &profile);
    Q_INVOKABLE void updateProfile(const QString &uuid, const QVariantMap &profile);
    Q_INVOKABLE void deleteProfile(const QString &uuid);
    // Clears connection.interface-name so the profile works with any modem.
    Q_INVOKABLE void unpinProfile(const QString &uuid);
    // True when the profile is bound to an interface name other than the modem's
    // NetworkManager device (cdc-wdm0 on the EC25, ttyACM0 on the ELS61, …):
    // NetworkManager then refuses to activate it.
    Q_INVOKABLE static bool interfaceMismatch(const QString &profileInterface, const QString &device);
    Q_INVOKABLE void connectProfile(const QString &uuid);
    Q_INVOKABLE void disconnectDevice();
    Q_INVOKABLE void setWwanEnabled(bool enabled);

    // Exposed for tests.
    static QStringList splitTerse(const QString &line);
    static QVariantMap parseKeyValues(const QByteArray &out);
    static QStringList profileArgs(const QVariantMap &profile, bool creating);
    // `nmcli connection add …` arguments. The profile is not bound to the modem
    // present now (ifname "*"): device names differ per modem and a profile is
    // typically reused after swapping modems.
    static QStringList createArgs(const QVariantMap &profile);

signals:
    void changed();
    void refreshed(); // a full refresh cycle completed
    void busyChanged();
    void actionFinished(const QString &action, bool ok, const QString &message);

private:
#ifdef Q_OS_WIN
    // The service answers at once and acts later: poll it every second until
    // `verdict` says 1 (done) or -1 (failed), or `timeoutMs` passes.
    void waitFor(const QString &action, std::function<int(const WinMbn::Status &)> verdict, int timeoutMs);
    void finish(const QString &action, bool ok, const QString &error);
    QString m_interfaceId;
    QString m_usbDevice;
#else
    void runAction(const QString &action, const QStringList &args, int timeoutMs = 30000);
    void loadProfileDetails(const QStringList &uuids);
#endif
    void setBusy(int delta);

    bool m_available = false;
    bool m_refreshing = false;
    bool m_wwanEnabled = false;
    QString m_device;
    QString m_deviceState;
    int m_deviceStateCode = 0;
    QString m_activeConnection;
    QString m_ipInterface;
    QStringList m_ip4;
    QString m_gateway;
    QStringList m_dns;
    QStringList m_ip6;
    QVariantList m_profiles;
    int m_busy = 0;
    QString m_lastError;
};
