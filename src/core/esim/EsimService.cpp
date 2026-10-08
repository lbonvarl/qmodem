#include "esim/EsimService.h"

#include "controller/ModemController.h"
#include "esim/ApduBridge.h"
#include "uicc/Euicc.h"
#include "util/Settings.h"

#include <QDateTime>
#include <QRegularExpression>

namespace {

constexpr int kMaxActivity = 50;

// What the card is doing, from the ES10 request the tool sent.
QString stageFor(quint32 tag)
{
    switch (tag) {
    case 0xBF20: case 0xBF22: return QObject::tr("Reading eUICC information");
    case 0xBF2E: return QObject::tr("Authenticating with the server");
    case 0xBF38: return QObject::tr("eUICC checking the server");
    case 0xBF21: return QObject::tr("Preparing the download");
    case 0xBF36: return QObject::tr("Installing the profile");
    case 0xBF41: return QObject::tr("Cancelling the session");
    case 0xBF31: return QObject::tr("Enabling the profile");
    case 0xBF32: return QObject::tr("Disabling the profile");
    case 0xBF33: return QObject::tr("Deleting the profile");
    case 0xBF29: return QObject::tr("Setting the nickname");
    case 0xBF34: return QObject::tr("Resetting the eUICC");
    case 0xBF3F: return QObject::tr("Setting the default SM-DP+");
    case 0xBF28: case 0xBF2B: return QObject::tr("Reading notifications");
    case 0xBF30: return QObject::tr("Removing a delivered notification");
    case 0xBF2D: return QObject::tr("Listing profiles");
    case 0xBF3E: return QObject::tr("Reading the EID");
    default: return Euicc::es10Name(tag);
    }
}

bool validIccid(const QString &iccid)
{
    static const QRegularExpression re(QStringLiteral("^[0-9]{18,20}F?$"));
    return re.match(iccid).hasMatch();
}

} // namespace

EsimService::EsimService(ModemController *modem, Settings *settings, QObject *parent)
    : QObject(parent)
    , m_modem(modem)
    , m_settings(settings)
{
    connect(&m_runner, &LpaRunner::finished, this, &EsimService::onFinished);
    connect(&m_runner, &LpaRunner::promptRequested, this, [this](const QString &id, const QString &expects, const QString &text) {
        m_prompt = { { QStringLiteral("id"), id }, { QStringLiteral("expects"), expects }, { QStringLiteral("text"), text } };
        setStage(id == QLatin1String("confirmation-code") ? tr("Waiting for the confirmation code") : tr("Waiting for your confirmation"));
        emit promptChanged();
    });
    connect(&m_runner, &LpaRunner::recordReceived, this, [this](const Ndxml::Record &r) {
        // The tool's own progress notes (connecting to the server…), until the card takes over.
        if (r.element == QLatin1String("info") && m_progress < 0) setStage(r.content.trimmed());
    });
    m_reconcile.setSingleShot(true);
    detectTool();
}

EsimService::~EsimService()
{
    m_runner.disconnect(this);
}

QVariantMap EsimService::job() const
{
    if (!busy()) return {};
    return { { QStringLiteral("action"), m_action },
             { QStringLiteral("title"), m_title },
             { QStringLiteral("write"), m_write },
             { QStringLiteral("stage"), m_stage },
             { QStringLiteral("progress"), m_progress },
             { QStringLiteral("apdus"), m_apdus },
             { QStringLiteral("elapsedMs"), m_clock.isValid() ? m_clock.elapsed() : 0 } };
}

void EsimService::detectTool()
{
    const QString path = LpaRunner::locate(QStringLiteral("lpa"));
    const QString version = LpaRunner::versionOf(path);
    if (path == m_toolPath && version == m_toolVersion) return;
    m_toolPath = path;
    m_toolVersion = version;
    m_runner.setProgram(path);
    emit toolChanged();
}

QString EsimService::ciName(const QString &keyId) const
{
    return Euicc::ciName(keyId);
}

void EsimService::refresh()
{
    if (busy()) return;
    m_modem->readEuicc();
}

bool EsimService::readInfo()
{
    return run(QStringLiteral("info"), tr("Read eUICC information"), { QStringLiteral("info") }, false);
}

bool EsimService::enableProfile(const QString &iccid)
{
    if (!validIccid(iccid)) return false;
    // --refresh: the card asks the modem to reset it, so the new profile is used at once.
    return run(QStringLiteral("enable"), tr("Enable profile %1").arg(iccid),
               { QStringLiteral("enable"), iccid, QStringLiteral("--refresh"), QStringLiteral("--no-notifications") }, true);
}

bool EsimService::disableProfile(const QString &iccid)
{
    if (!validIccid(iccid)) return false;
    return run(QStringLiteral("disable"), tr("Disable profile %1").arg(iccid),
               { QStringLiteral("disable"), iccid, QStringLiteral("--refresh"), QStringLiteral("--no-notifications") }, true);
}

bool EsimService::deleteProfile(const QString &iccid)
{
    if (!validIccid(iccid)) return false;
    return run(QStringLiteral("delete"), tr("Delete profile %1").arg(iccid),
               { QStringLiteral("delete"), iccid, QStringLiteral("--non-interactive"), QStringLiteral("--no-notifications") }, true);
}

bool EsimService::setNickname(const QString &iccid, const QString &nickname)
{
    if (!validIccid(iccid) || nickname.size() > 64) return false;
    return run(QStringLiteral("setNick"), tr("Rename profile %1").arg(iccid),
               { QStringLiteral("setNick"), iccid, nickname }, true);
}

bool EsimService::download(const QString &activationCode, const QString &confirmationCode, bool useDefault)
{
    QStringList args{ QStringLiteral("download") };
    QString server;
    if (useDefault) {
        args << QStringLiteral("--default");
        server = m_modem->uicc().value(QStringLiteral("addresses")).toMap().value(QStringLiteral("defaultDp")).toString();
    } else {
        QString code = activationCode.trimmed();
        if (code.startsWith(QLatin1String("LPA:"), Qt::CaseInsensitive)) code = code.mid(4);
        if (!code.startsWith(QLatin1String("1$")) || code.count(u'$') < 2) return false;
        args << code;
        server = code.section(u'$', 1, 1);
    }
    if (!confirmationCode.isEmpty()) args << QStringLiteral("--confirmation-code=%1").arg(confirmationCode);
    // lpa retries an unreachable server for about four minutes before giving up.
    return run(QStringLiteral("download"), useDefault ? tr("Download from the default SM-DP+") : tr("Download a profile"),
               args, true, 360000,
               tr("Connecting to %1 (an unreachable server is retried for a few minutes)").arg(server.isEmpty() ? tr("the SM-DP+") : server));
}

bool EsimService::discover()
{
    const QString ds = m_modem->uicc().value(QStringLiteral("addresses")).toMap().value(QStringLiteral("rootDs")).toString();
    return run(QStringLiteral("discover"), tr("Discover and download pending profiles"), { QStringLiteral("discover") }, true, 360000,
               tr("Asking %1 for pending events").arg(ds.isEmpty() ? tr("the SM-DS") : ds));
}

bool EsimService::setDefaultDp(const QString &fqdn)
{
    static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9.-]{1,253}$"));
    if (!re.match(fqdn).hasMatch()) return false;
    return run(QStringLiteral("config"), tr("Set the default SM-DP+"),
               { QStringLiteral("config"), QStringLiteral("--set-default-dp=%1").arg(fqdn) }, true);
}

bool EsimService::sendNotifications()
{
    // Any command delivers the pending notifications when it ends; getEid changes nothing else.
    return run(QStringLiteral("notifications"), tr("Send pending notifications"), { QStringLiteral("getEid") }, true);
}

bool EsimService::memoryReset(const QStringList &options)
{
    QStringList args{ QStringLiteral("reset") };
    if (options.contains(QStringLiteral("operational"))) args << QStringLiteral("--operational-profiles");
    if (options.contains(QStringLiteral("test"))) args << QStringLiteral("--test-profiles");
    if (options.contains(QStringLiteral("defaultDp"))) args << QStringLiteral("--default-dp");
    if (args.size() == 1) return false;
    args << QStringLiteral("--no-notifications");
    return run(QStringLiteral("reset"), tr("eUICC memory reset"), args, true);
}

bool EsimService::activateLpae()
{
    return run(QStringLiteral("activate"), tr("Request LPAe activation"), { QStringLiteral("activate") }, true);
}

bool EsimService::run(const QString &action, const QString &title, const QStringList &args, bool write, int timeoutMs,
                      const QString &stage)
{
    auto refuse = [this, action](const QString &why) {
        emit finished(action, false, why);
        return false;
    };
    if (busy()) return refuse(tr("Another eSIM operation is running"));
    if (!toolAvailable()) return refuse(tr("lpa is not installed (package kigen-sdk)"));
    if (!m_modem->ready()) return refuse(tr("No modem session"));
    if (m_modem->busyActions().contains(QStringLiteral("euicc"))) return refuse(tr("The eUICC is being read; try again in a moment"));
    if (write && m_settings->readOnly()) return refuse(tr("Read-only mode is on: turn it off to change the eSIM"));

    QStringList toolArgs = args;
    // Read-only runs must not deliver (and so remove) notifications.
    if (!write && !toolArgs.contains(QStringLiteral("--no-notifications"))) toolArgs << QStringLiteral("--no-notifications");

    auto *bridge = new ApduBridge(m_modem, this);
    bridge->setReadOnly(!write);
    bridge->setSingleClient(true);
    QString error;
    if (!bridge->listen(0, &error)) {
        delete bridge;
        return refuse(tr("Cannot start the APDU bridge: %1").arg(error));
    }
    connect(bridge, &ApduBridge::es10Request, this, &EsimService::onBridgeRequest);
    connect(bridge, &ApduBridge::bppProgress, this, [this](qint64 sent, qint64 total) {
        m_progress = total > 0 ? qBound(0.0, double(sent) / double(total), 1.0) : -1;
        emit jobChanged();
    });
    connect(bridge, &ApduBridge::exchanged, this, [this] {
        ++m_apdus;
        emit jobChanged();
    });
    connect(bridge, &ApduBridge::blocked, this, [this](const QString &why) { m_modem->logEvent(QStringLiteral("esim"), why); });
    connect(bridge, &ApduBridge::linkFailed, this, [this](const QString &why) {
        m_modem->logEvent(QStringLiteral("esim"), tr("Modem error during %1: %2").arg(m_title, why));
    });
    m_bridge = bridge;

    m_action = action;
    m_title = title;
    m_write = write;
    m_stage = stage.isEmpty() ? tr("Starting lpa") : stage;
    m_initialStage = !stage.isEmpty();
    m_progress = -1;
    m_apdus = 0;
    m_clock.start();
    m_runner.setTimeout(timeoutMs);
    connect(&m_runner, &LpaRunner::started, bridge, [bridge](qint64 pid) { bridge->setExpectedPid(pid); },
            Qt::SingleShotConnection);
    if (!m_runner.start(toolArgs, bridge->port(), &error)) {
        m_bridge = nullptr;
        bridge->stop();
        bridge->deleteLater();
        return refuse(error);
    }
    m_modem->logEvent(QStringLiteral("esim"), tr("%1 started (lpa %2)").arg(title, toolArgs.join(u' ')));
    emit jobChanged();
    return true;
}

void EsimService::answerPrompt(const QString &answer)
{
    if (m_prompt.isEmpty()) return;
    m_prompt.clear();
    emit promptChanged();
    setStage(tr("Continuing"));
    m_runner.answer(answer);
}

void EsimService::cancel()
{
    if (!m_runner.isRunning()) return;
    setStage(tr("Cancelling"));
    m_runner.cancel();
    if (!m_prompt.isEmpty()) {
        m_prompt.clear();
        emit promptChanged();
    }
}

void EsimService::onBridgeRequest(quint32 tag)
{
    if (tag != 0xBF36) m_progress = -1;
    // Reading the configured addresses comes before the connection to the server: keep saying where it connects.
    if (m_initialStage && tag == 0xBF3C) return;
    m_initialStage = false;
    setStage(stageFor(tag));
}

void EsimService::setStage(const QString &stage)
{
    if (stage.isEmpty() || stage == m_stage) return;
    m_stage = stage;
    emit jobChanged();
}

void EsimService::onFinished(const LpaResult &result)
{
    const qint64 duration = m_clock.isValid() ? m_clock.elapsed() : 0;
    QVariantMap entry{ { QStringLiteral("time"), QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")) },
                       { QStringLiteral("action"), m_action },
                       { QStringLiteral("title"), m_title },
                       { QStringLiteral("ok"), result.ok },
                       { QStringLiteral("summary"), result.summary() },
                       { QStringLiteral("exitDescription"), result.exitDescription },
                       { QStringLiteral("apdus"), m_apdus },
                       { QStringLiteral("durationMs"), duration } };
    m_activity.prepend(entry);
    while (m_activity.size() > kMaxActivity) m_activity.removeLast();
    m_lastResult = result.toMap();
    const QVariantMap decoded = Ndxml::decode(result.command, result.records);
    if (!decoded.isEmpty()) m_lastResult.insert(QStringLiteral("decoded"), decoded);
    m_lastResult.insert(QStringLiteral("action"), m_action);

    const QString action = m_action;
    const bool write = m_write;
    m_modem->logEvent(QStringLiteral("esim"), tr("%1: %2").arg(m_title, result.summary()));
    if (!m_prompt.isEmpty()) {
        m_prompt.clear();
        emit promptChanged();
    }
    if (ApduBridge *bridge = m_bridge) {
        m_bridge = nullptr;
        bridge->stop([bridge] { bridge->deleteLater(); });
    }
    m_clock.invalidate();
    emit jobChanged();
    emit activityChanged();
    emit finished(action, result.ok, result.summary());
    // Whatever happened, a write may have changed the card: read it again.
    if (write) reconcile();
}

// After a change the modem may be resetting the card (REFRESH): refresh the
// SIM state, then re-read the eUICC, retrying while it is not back yet.
void EsimService::reconcile(int attempt)
{
    m_reconcile.disconnect();
    connect(&m_reconcile, &QTimer::timeout, this, [this, attempt] {
        m_modem->refresh(QStringLiteral("sim"));
        if (busy()) return;
        const bool ready = m_modem->sim().value(QStringLiteral("ready")).toBool()
                           || m_modem->sim().value(QStringLiteral("state")).toString() == QLatin1String("READY");
        if (!ready && attempt < 10) {
            reconcile(attempt + 1);
            return;
        }
        m_modem->readEuicc();
    });
    m_reconcile.start(attempt == 0 ? 1500 : 2000);
}
