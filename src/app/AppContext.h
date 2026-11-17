#pragma once

#include <QObject>
#include <QTimer>

#include "controller/GnssController.h"
#include "controller/ModemController.h"
#include "device/SerialPorts.h"
#include "esim/EsimService.h"
#include "library/CommandLibrary.h"
#include "system/ModemManagerClient.h"
#include "system/NetStats.h"
#include "system/NetworkManagerClient.h"
#include "system/Notifier.h"
#include "system/SystemStatus.h"
#include "terminal/TerminalModel.h"
#include "util/Settings.h"

class Theme;

struct AppOptions
{
    QString atPort;
    QString nmeaPort;
    QString replayNmea;
    bool noSystem = false; // skip ModemManager/NetworkManager integration (simulator)
    QString profile;       // forced modem profile id
};

// Builds and wires every backend object; exposed to QML as the `App` singleton.
class AppContext : public QObject
{
    Q_OBJECT
    Q_PROPERTY(Settings *settings READ settings CONSTANT)
    Q_PROPERTY(ModemController *modem READ modem CONSTANT)
    // USB serial ports for the port picker.
    Q_PROPERTY(SerialPorts *serialPorts READ serialPorts CONSTANT)
    Q_PROPERTY(EsimService *esim READ esim CONSTANT)
    Q_PROPERTY(GnssController *gnss READ gnss CONSTANT)
    Q_PROPERTY(ModemManagerClient *mm READ mm CONSTANT)
    Q_PROPERTY(NetworkManagerClient *nm READ nm CONSTANT)
    Q_PROPERTY(NetStats *net READ net CONSTANT)
    Q_PROPERTY(SystemStatus *system READ system CONSTANT)
    Q_PROPERTY(TerminalModel *terminal READ terminal CONSTANT)
    Q_PROPERTY(CommandLibrary *library READ library CONSTANT)
    Q_PROPERTY(Notifier *notifier READ notifier CONSTANT)
    Q_PROPERTY(QString version READ version CONSTANT)
    Q_PROPERTY(bool systemIntegration READ systemIntegration CONSTANT)
    Q_PROPERTY(bool mmManagesModem READ mmManagesModem NOTIFY integrationChanged)
    Q_PROPERTY(QString integrationIssue READ integrationIssue NOTIFY integrationChanged)
    // Every known modem profile (bundled + ~/.config/qmodem/modems).
    Q_PROPERTY(QVariantList modemProfiles READ modemProfiles NOTIFY modemProfilesChanged)
    Q_PROPERTY(QString modemProfileDirectory READ modemProfileDirectory CONSTANT)

public:
    AppContext(const AppOptions &options, Theme *theme, Settings *settings, QObject *parent = nullptr);
    ~AppContext() override;

    void start();
    void shutdown();

    Settings *settings() const { return m_settings; }
    ModemController *modem() const { return m_modem; }
    SerialPorts *serialPorts() const { return m_serialPorts; }
    EsimService *esim() const { return m_esim; }
    GnssController *gnss() const { return m_gnss; }
    ModemManagerClient *mm() const { return m_mm; }
    NetworkManagerClient *nm() const { return m_nm; }
    NetStats *net() const { return m_net; }
    SystemStatus *system() const { return m_system; }
    TerminalModel *terminal() const { return m_terminal; }
    CommandLibrary *library() const { return m_library; }
    Notifier *notifier() const { return m_notifier; }
    QString version() const;
    bool systemIntegration() const { return !m_options.noSystem; }
    bool mmManagesModem() const;
    QString integrationIssue() const { return m_issue; }
    QVariantList modemProfiles() const;
    QString modemProfileDirectory() const;
    // Re-reads the profile files and reconnects so the modem is recognised again.
    Q_INVOKABLE void reloadModemProfiles();

    // Masks identifiers when redaction mode is on. kind: imei, imsi, iccid,
    // eid, msisdn, ip, location, cell, serial (USB serial number).
    Q_INVOKABLE QString redact(const QString &kind, const QVariant &value) const;
    Q_INVOKABLE QString redactText(const QString &text) const;
    Q_INVOKABLE void copyToClipboard(const QString &text) const;
    Q_INVOKABLE void openUrl(const QString &url) const;
    Q_INVOKABLE QString stateDirectory() const;
    Q_INVOKABLE QString tileCacheDirectory() const;
    Q_INVOKABLE QString themeOverrideFile() const;
    // For display: the home directory shown as ~ (on Windows, %LOCALAPPDATA% and
    // %APPDATA% with backslashes).
    Q_INVOKABLE QString displayPath(const QString &path) const;

signals:
    void integrationChanged();
    void modemProfilesChanged();

private:
    void applyNmeaPort();
    void updateIntegration();

    AppOptions m_options;
    Theme *m_theme;
    Settings *m_settings;
    CommandLibrary *m_library;
    ModemController *m_modem;
    SerialPorts *m_serialPorts;
    EsimService *m_esim;
    GnssController *m_gnss;
    ModemManagerClient *m_mm;
    NetworkManagerClient *m_nm;
    NetStats *m_net;
    SystemStatus *m_system;
    Notifier *m_notifier;
    TerminalModel *m_terminal;
    QTimer m_systemTimer;
    QTimer m_startFallback;
    bool m_started = false;
    QString m_issue;
};
