#pragma once

#include <QObject>
#include <QSettings>

// Persistent user settings (~/.config/qmodem/qmodem.ini).
class Settings : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool readOnly READ readOnly WRITE setReadOnly NOTIFY changed)
    Q_PROPERTY(bool redact READ redact WRITE setRedact NOTIFY changed)
    Q_PROPERTY(bool confirmWrites READ confirmWrites WRITE setConfirmWrites NOTIFY changed)
    Q_PROPERTY(bool exclusivePort READ exclusivePort WRITE setExclusivePort NOTIFY changed)
    Q_PROPERTY(bool cmuxEnabled READ cmuxEnabled WRITE setCmuxEnabled NOTIFY changed)
    Q_PROPERTY(int pollFastMs READ pollFastMs WRITE setPollFastMs NOTIFY changed)
    Q_PROPERTY(int pollMediumMs READ pollMediumMs WRITE setPollMediumMs NOTIFY changed)
    Q_PROPERTY(int pollSlowMs READ pollSlowMs WRITE setPollSlowMs NOTIFY changed)
    Q_PROPERTY(QString theme READ theme WRITE setTheme NOTIFY changed)
    Q_PROPERTY(QString tileUrl READ tileUrl WRITE setTileUrl NOTIFY changed)
    Q_PROPERTY(bool mapTint READ mapTint WRITE setMapTint NOTIFY changed)
    Q_PROPERTY(int mapZoom READ mapZoom WRITE setMapZoom NOTIFY changed)
    Q_PROPERTY(bool showBackgroundTraffic READ showBackgroundTraffic WRITE setShowBackgroundTraffic NOTIFY changed)
    Q_PROPERTY(bool showUrcs READ showUrcs WRITE setShowUrcs NOTIFY changed)
    Q_PROPERTY(bool terminalTimestamps READ terminalTimestamps WRITE setTerminalTimestamps NOTIFY changed)
    Q_PROPERTY(bool notifications READ notifications WRITE setNotifications NOTIFY changed)
    // Last page shown, by name ("overview", "esim", …).
    Q_PROPERTY(QString pageName READ pageName WRITE setPageName NOTIFY changed)
    Q_PROPERTY(QString preferredProfile READ preferredProfile WRITE setPreferredProfile NOTIFY changed)
    Q_PROPERTY(QStringList quickCommands READ quickCommands WRITE setQuickCommands NOTIFY changed)
    Q_PROPERTY(QString modemProfile READ modemProfile WRITE setModemProfile NOTIFY changed)
    Q_PROPERTY(QString activeModem READ activeModem NOTIFY changed)

public:
    explicit Settings(QObject *parent = nullptr);

    static QString defaultTileUrl();
    static QStringList defaultQuickCommands();

    bool readOnly() const;
    void setReadOnly(bool v);
    bool redact() const;
    void setRedact(bool v);
    bool confirmWrites() const;
    void setConfirmWrites(bool v);
    bool exclusivePort() const;
    void setExclusivePort(bool v);
    bool cmuxEnabled() const;
    void setCmuxEnabled(bool v);
    int pollFastMs() const;
    void setPollFastMs(int v);
    int pollMediumMs() const;
    void setPollMediumMs(int v);
    int pollSlowMs() const;
    void setPollSlowMs(int v);
    QString theme() const;
    void setTheme(const QString &v);
    QString tileUrl() const;
    void setTileUrl(const QString &v);
    bool mapTint() const;
    void setMapTint(bool v);
    int mapZoom() const;
    void setMapZoom(int v);
    bool showBackgroundTraffic() const;
    void setShowBackgroundTraffic(bool v);
    bool showUrcs() const;
    void setShowUrcs(bool v);
    bool terminalTimestamps() const;
    void setTerminalTimestamps(bool v);
    bool notifications() const;
    void setNotifications(bool v);
    QString pageName() const;
    void setPageName(const QString &v);
    QString preferredProfile() const;
    void setPreferredProfile(const QString &v);
    // Profile id forced by the user; empty = recognise the modem.
    QString modemProfile() const;
    void setModemProfile(const QString &v);
    // Profile id of the connected (or last connected) modem; quick commands
    // are kept per modem and default to the profile's list.
    QString activeModem() const;
    void setActiveModem(const QString &id);
    QStringList quickCommands() const;
    void setQuickCommands(const QStringList &v);
    // Returns false when the command is empty or already present.
    Q_INVOKABLE bool addQuickCommand(const QString &command);
    Q_INVOKABLE void removeQuickCommand(const QString &command);
    Q_INVOKABLE void resetQuickCommands();

signals:
    void changed();

private:
    QString quickCommandsKey() const;
    QVariant get(const char *key, const QVariant &def) const;
    void set(const char *key, const QVariant &v);
    mutable QSettings m_s;
};
