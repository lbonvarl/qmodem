#pragma once

#include "esim/LpaRunner.h"

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

class ApduBridge;
class ModemController;
class Settings;

// eSIM operations for the GUI: runs the Kigen SDK's `lpa` through the APDU
// bridge, one job at a time, and reports its progress from the ES10 requests
// the bridge sees. Card state (EID, profiles, addresses, notifications) comes
// from the modem session's own eUICC read-out, refreshed after every change.
class EsimService : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool toolAvailable READ toolAvailable NOTIFY toolChanged)
    Q_PROPERTY(QString toolPath READ toolPath NOTIFY toolChanged)
    Q_PROPERTY(QString toolVersion READ toolVersion NOTIFY toolChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY jobChanged)
    // action, title, write, stage, progress (0-1, or -1 while unknown), apdus, elapsedMs
    Q_PROPERTY(QVariantMap job READ job NOTIFY jobChanged)
    // id, expects, text while the tool waits for an answer; empty otherwise.
    Q_PROPERTY(QVariantMap prompt READ prompt NOTIFY promptChanged)
    // Newest first: time, action, title, ok, summary, exitDescription, apdus, durationMs.
    Q_PROPERTY(QVariantList activity READ activity NOTIFY activityChanged)
    Q_PROPERTY(QVariantMap lastResult READ lastResult NOTIFY activityChanged)

public:
    EsimService(ModemController *modem, Settings *settings, QObject *parent = nullptr);
    ~EsimService() override;

    bool toolAvailable() const { return !m_toolPath.isEmpty(); }
    QString toolPath() const { return m_toolPath; }
    QString toolVersion() const { return m_toolVersion; }
    bool busy() const { return m_runner.isRunning() || m_bridge; }
    QVariantMap job() const;
    QVariantMap prompt() const { return m_prompt; }
    QVariantList activity() const { return m_activity; }
    QVariantMap lastResult() const { return m_lastResult; }

    Q_INVOKABLE void detectTool();
    // "GSMA CI (live)", "GSMA test CI (SGP.26)" for a certificate issuer key id; empty when unknown.
    Q_INVOKABLE QString ciName(const QString &keyId) const;
    // Reads the card through the modem session (EID, profiles, info, addresses, notifications).
    Q_INVOKABLE void refresh();

    // ---- operations through `lpa` (writes respect read-only mode; QML confirms first)
    Q_INVOKABLE bool readInfo();   // lpa info + rat: EuiccInfo1/2 and the RAT, as the SDK decodes them
    Q_INVOKABLE bool enableProfile(const QString &iccid);
    Q_INVOKABLE bool disableProfile(const QString &iccid);
    Q_INVOKABLE bool deleteProfile(const QString &iccid);
    Q_INVOKABLE bool setNickname(const QString &iccid, const QString &nickname);
    // activationCode "1$fqdn$matchingId…" or "LPA:1$…"; empty with useDefault for the default SM-DP+.
    Q_INVOKABLE bool download(const QString &activationCode, const QString &confirmationCode, bool useDefault = false);
    // Asks the SM-DS for pending events and downloads each one (lpa does not confirm them).
    Q_INVOKABLE bool discover();
    Q_INVOKABLE bool setDefaultDp(const QString &fqdn);
    // Delivers pending notifications to their servers, then removes them from the card.
    Q_INVOKABLE bool sendNotifications();
    // options: operational, test, defaultDp
    Q_INVOKABLE bool memoryReset(const QStringList &options);
    Q_INVOKABLE bool activateLpae();

    Q_INVOKABLE void answerPrompt(const QString &answer);
    Q_INVOKABLE void cancel();

    // Any tool command; `write` lets it change the card.
    // `stage` is shown until the card or the tool reports progress.
    bool run(const QString &action, const QString &title, const QStringList &args, bool write, int timeoutMs = 120000,
             const QString &stage = {});

signals:
    void toolChanged();
    void jobChanged();
    void promptChanged();
    void activityChanged();
    void finished(const QString &action, bool ok, const QString &summary);

private:
    void onBridgeRequest(quint32 tag);
    void onFinished(const LpaResult &result);
    void reconcile(int attempt = 0);
    void setStage(const QString &stage);

    ModemController *m_modem;
    Settings *m_settings;
    LpaRunner m_runner;
    QPointer<ApduBridge> m_bridge;
    QString m_toolPath, m_toolVersion;

    QString m_action, m_title, m_stage;
    bool m_write = false;
    bool m_initialStage = false; // the stage given by the operation, until the card takes over
    double m_progress = -1;
    int m_apdus = 0;
    QElapsedTimer m_clock;
    QVariantMap m_prompt;
    QVariantList m_activity;
    QVariantMap m_lastResult;
    QTimer m_reconcile;
};
