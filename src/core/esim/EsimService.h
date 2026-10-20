#pragma once

#include "esim/LpaRunner.h"

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include <memory>

class ApduBridge;
class ModemController;
class QTemporaryDir;
class Settings;

// eSIM operations for the GUI: runs the Kigen SDK's `lpa` (SGP.22) or `ipa`
// (SGP.32) through the APDU bridge, one job at a time, and reports its
// progress from the ES10 requests the bridge sees. Card state (EID, profiles,
// addresses, notifications, eIMs) comes from the modem session's own eUICC
// read-out, refreshed after every change.
class EsimService : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool toolAvailable READ toolAvailable NOTIFY toolChanged)
    Q_PROPERTY(QString toolPath READ toolPath NOTIFY toolChanged)
    Q_PROPERTY(QString toolVersion READ toolVersion NOTIFY toolChanged)
    Q_PROPERTY(bool ipaAvailable READ ipaAvailable NOTIFY toolChanged)
    Q_PROPERTY(QString ipaPath READ ipaPath NOTIFY toolChanged)
    Q_PROPERTY(QString ipaVersion READ ipaVersion NOTIFY toolChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY jobChanged)
    // tool, action, title, write, stage, progress (0-1, or -1 while unknown), apdus, elapsedMs
    Q_PROPERTY(QVariantMap job READ job NOTIFY jobChanged)
    // id, expects, text while the tool waits for an answer; empty otherwise.
    Q_PROPERTY(QVariantMap prompt READ prompt NOTIFY promptChanged)
    // Newest first: time, tool, action, title, ok, summary, exitDescription, apdus, durationMs.
    Q_PROPERTY(QVariantList activity READ activity NOTIFY activityChanged)
    Q_PROPERTY(QVariantMap lastResult READ lastResult NOTIFY activityChanged)
    // Where exports (EIS file, certificates, eIM keys) are written.
    Q_PROPERTY(QString exportDir READ exportDir CONSTANT)

public:
    EsimService(ModemController *modem, Settings *settings, QObject *parent = nullptr);
    ~EsimService() override;

    bool toolAvailable() const { return !m_toolPath.isEmpty(); }
    QString toolPath() const { return m_toolPath; }
    QString toolVersion() const { return m_toolVersion; }
    bool ipaAvailable() const { return !m_ipaPath.isEmpty(); }
    QString ipaPath() const { return m_ipaPath; }
    QString ipaVersion() const { return m_ipaVersion; }
    bool busy() const { return m_runner.isRunning() || !m_bridge.isNull(); }
    QVariantMap job() const;
    QVariantMap prompt() const { return m_prompt; }
    QVariantList activity() const { return m_activity; }
    QVariantMap lastResult() const { return m_lastResult; }
    static QString exportDir();

    Q_INVOKABLE void detectTool();
    // "GSMA CI (live)", "GSMA test CI (SGP.26)" for a certificate issuer key id; empty when unknown.
    Q_INVOKABLE QString ciName(const QString &keyId) const;
    // Reads the card through the modem session (EID, profiles, info, addresses, notifications, eIMs).
    Q_INVOKABLE void refresh();

    // ---- SGP.22 operations through `lpa` (writes respect read-only mode; QML confirms first)
    Q_INVOKABLE bool readInfo();   // lpa info: EuiccInfo1/2, as the SDK decodes them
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

    // ---- SGP.32 operations through `ipa` (IoT eUICC managed by an eIM)
    // ipa info: adds the connectivity parameters, eIM configuration and certificates.
    Q_INVOKABLE bool readIotInfo();
    // Asks the eIM for pending eUICC packages and runs them (profile download,
    // enable, disable, delete, eIM changes), then reports the results.
    // eimId: empty for the only eIM. options: rplmn ("MCCMNC"), stateChange
    // (SGP.32 cause, -1: none), directDownload (ES9+ instead of ESipa), fqdn.
    Q_INVOKABLE bool pollEim(const QString &eimId, const QVariantMap &options = {});
    // The first eIM of an eUICC that has none. config: eimId, eimFqdn,
    // eimIdType (1 OID, 2 FQDN, 3 proprietary), counterValue,
    // indirectProfileDownload, key and tlsKey (hex DER or PEM: a public key or
    // a certificate), euiccCiPKId, protocols (hex BIT STRING).
    Q_INVOKABLE bool addInitialEim(const QVariantMap &config);
    // An eIM package as ESipa.GetEimPackage returns it: JSON text, or the path of a JSON file.
    Q_INVOKABLE bool processPackage(const QString &jsonOrPath);
    // A direct download (ES9+) triggered locally: from an activation code,
    // from the default SM-DP+ (empty code), or by SM-DS discovery (smds).
    Q_INVOKABLE bool downloadIot(const QString &activationCode, bool smds = false);
    Q_INVOKABLE bool emergencyProfile(bool enable);
    Q_INVOKABLE bool fallback(bool execute);
    Q_INVOKABLE bool rollback();
    // options: operational, fieldTest, preloadedTest, provisioning, defaultDp, eim, immediateEnable
    Q_INVOKABLE bool memoryResetIot(const QStringList &options);
    Q_INVOKABLE bool activateIpae();
    // eUICC Information Set for registering the eUICC with an eIM: <exportDir>/<EID>.xml.
    Q_INVOKABLE bool exportEis(const QString &ownerId, bool autoEnable = false, bool autoDelete = false);
    // The eUICC and EUM certificates as PEM: <exportDir>/<EID>-euicc.pem, -eum.pem.
    Q_INVOKABLE bool exportCertificates();
    // The keys of a configured eIM (qmodem's read-out) as PEM; the files written, or empty.
    Q_INVOKABLE QStringList saveEimKeys(int index);

    Q_INVOKABLE void answerPrompt(const QString &answer);
    Q_INVOKABLE void cancel();

    // Any tool command ("lpa" or "ipa"); `write` lets it change the card.
    // `stage` is shown until the card or the tool reports progress.
    bool run(const QString &tool, const QString &action, const QString &title, const QStringList &args, bool write,
             int timeoutMs = 120000, const QString &stage = {});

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
    // A file for the tool in the job's private directory; empty on failure.
    QString jobFile(const QString &name, const QByteArray &contents);
    QString refusal(const QString &tool, bool write) const;

    ModemController *m_modem;
    Settings *m_settings;
    LpaRunner m_runner;
    QPointer<ApduBridge> m_bridge;
    QString m_toolPath, m_toolVersion;
    QString m_ipaPath, m_ipaVersion;
    std::unique_ptr<QTemporaryDir> m_jobDir;

    QString m_tool, m_action, m_title, m_stage;
    QString m_rejection; // why the bridge refused a connection, until the tool connects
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
