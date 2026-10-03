#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>

// Host prerequisites shown on the Setup page, with privileged fixes run through
// `pkexec qmodem-setup <action>`.
class SystemStatus : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString user READ user CONSTANT)
    Q_PROPERTY(bool inUucpGroup READ inUucpGroup NOTIFY changed)
    Q_PROPERTY(bool uucpPending READ uucpPending NOTIFY changed)
    Q_PROPERTY(bool portRuleInstalled READ portRuleInstalled NOTIFY changed)
    Q_PROPERTY(QString helperPath READ helperPath CONSTANT)
    Q_PROPERTY(bool pkexecAvailable READ pkexecAvailable CONSTANT)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)

public:
    explicit SystemStatus(QObject *parent = nullptr);

    QString user() const { return m_user; }
    bool inUucpGroup() const { return m_inUucp; }
    // Added to /etc/group but not active in this session yet.
    bool uucpPending() const { return m_uucpPending; }
    bool portRuleInstalled() const;
    // Whether the effective rule (/etc overrides /usr/lib) lists this USB id.
    Q_INVOKABLE bool portRuleCovers(const QString &vid, const QString &pid) const;
    static bool ruleTextCovers(const QString &ruleText, const QString &vid, const QString &pid);
    QString helperPath() const { return m_helper; }
    bool pkexecAvailable() const { return m_pkexec; }
    bool busy() const { return m_busy; }

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void runHelper(const QString &action);
    Q_INVOKABLE static bool canAccess(const QString &devicePath);
    Q_INVOKABLE QString manualCommand(const QString &action) const;

    static QString findHelper();

signals:
    void changed();
    void helperFinished(const QString &action, bool ok, const QString &message);

private:
    QString m_user;
    QString m_helper;
    bool m_pkexec = false;
    bool m_inUucp = false;
    bool m_uucpPending = false;
    bool m_busy = false;
};
