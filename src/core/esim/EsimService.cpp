#include "esim/EsimService.h"

#include "controller/ModemController.h"
#include "esim/ApduBridge.h"
#include "uicc/Euicc.h"
#include "util/Paths.h"
#include "util/Settings.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTemporaryDir>

#include <algorithm>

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
    case 0xBF34: case 0xBF64: return QObject::tr("Resetting the eUICC");
    case 0xBF3F: case 0xBF65: return QObject::tr("Setting the default SM-DP+");
    case 0xBF28: case 0xBF2B: return QObject::tr("Reading notifications");
    case 0xBF30: return QObject::tr("Removing a delivered notification");
    case 0xBF2D: return QObject::tr("Listing profiles");
    case 0xBF3E: return QObject::tr("Reading the EID");
    case 0xBF42: return QObject::tr("Requesting activation");
    // SGP.32
    case 0xBF51: return QObject::tr("Running the eIM's eUICC package");
    case 0xBF52: return QObject::tr("Reading eUICC data for the eIM");
    case 0xBF55: return QObject::tr("Reading the eIM configuration");
    case 0xBF56: return QObject::tr("Reading the certificates");
    case 0xBF57: return QObject::tr("Adding the eIM");
    case 0xBF58: return QObject::tr("Rolling back to the previous profile");
    case 0xBF59: return QObject::tr("Configuring immediate profile enabling");
    case 0xBF5A: return QObject::tr("Enabling the profile at once");
    case 0xBF5B: return QObject::tr("Enabling the emergency profile");
    case 0xBF5C: return QObject::tr("Disabling the emergency profile");
    case 0xBF5D: return QObject::tr("Switching to the fallback profile");
    case 0xBF5E: return QObject::tr("Returning from fallback");
    case 0xBF5F: return QObject::tr("Reading the connectivity parameters");
    default: return Euicc::es10Name(tag);
    }
}

// Full matches: `$` would also match before a final newline.
bool validIccid(const QString &iccid)
{
    static const QRegularExpression re(QRegularExpression::anchoredPattern(QStringLiteral("[0-9]{18,20}F?")));
    return re.match(iccid).hasMatch();
}

bool validHost(const QString &fqdn)
{
    static const QRegularExpression re(QRegularExpression::anchoredPattern(QStringLiteral("[A-Za-z0-9.-]{1,253}")));
    return re.match(fqdn).hasMatch();
}

// "1$fqdn$matchingId[$oid[$ccFlag]]" without "LPA:"; empty when it is not one.
QString activationCode(const QString &text)
{
    QString code = text.trimmed();
    if (code.startsWith(QLatin1String("LPA:"), Qt::CaseInsensitive)) code = code.mid(4);
    if (!code.startsWith(QLatin1String("1$")) || code.count(u'$') < 2 || code.section(u'$', 1, 1).isEmpty()) return {};
    return code;
}

// A key or certificate as ipa's JSON wants it: DER in hex. Accepts hex or
// PEM; `certificate` tells a Certificate from a SubjectPublicKeyInfo.
QString keyHex(const QString &text, bool *certificate)
{
    QString t = text.trimmed();
    QByteArray der;
    if (t.startsWith(QLatin1String("-----BEGIN"))) {
        *certificate = t.contains(QLatin1String("CERTIFICATE"));
        QStringList lines = t.split(u'\n', Qt::SkipEmptyParts);
        lines.erase(std::remove_if(lines.begin(), lines.end(), [](const QString &l) { return l.startsWith(QLatin1String("-----")); }),
                    lines.end());
        der = QByteArray::fromBase64(lines.join(QString()).remove(u'\r').toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    } else {
        t.remove(QRegularExpression(QStringLiteral("[\\s:]")));
        static const QRegularExpression hexRe(QRegularExpression::anchoredPattern(QStringLiteral("([0-9A-Fa-f]{2})+")));
        if (!hexRe.match(t).hasMatch()) return {};
        der = QByteArray::fromHex(t.toLatin1());
        // SubjectPublicKeyInfo: AlgorithmIdentifier + BIT STRING; a certificate has three parts.
        QList<Tlv::Node> nodes;
        Tlv::parse(der, &nodes);
        *certificate = !nodes.isEmpty() && nodes.first().children.size() == 3;
    }
    QList<Tlv::Node> nodes;
    if (der.size() < 16 || !Tlv::parse(der, &nodes) || nodes.size() != 1 || nodes.first().tag != 0x30) return {};
    return QString::fromLatin1(der.toHex()).toUpper();
}

QString pem(const QString &type, const QByteArray &der)
{
    QString out = QStringLiteral("-----BEGIN %1-----\n").arg(type);
    const QString b64 = QString::fromLatin1(der.toBase64());
    for (qsizetype i = 0; i < b64.size(); i += 64) out += b64.mid(i, 64) + u'\n';
    return out + QStringLiteral("-----END %1-----\n").arg(type);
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
        // The tool's own progress notes (connecting to the server…), until the card takes over:
        // lpa writes them as <info>, ipa as INFO log lines.
        if (m_progress >= 0) return;
        if (r.element == QLatin1String("info")) {
            setStage(r.content.trimmed());
        } else if (m_tool == QLatin1String("ipa") && r.element == QLatin1String("log")
                   && r.attribute(QStringLiteral("level")) == QLatin1String("INFO")) {
            // Not the lines that name the IMEI or an activation code.
            const QString line = r.content.trimmed();
            if (!r.content.startsWith(u' ') && line.size() <= 100 && !line.startsWith(QLatin1String("Operation took"))
                && !line.endsWith(u':') && !line.contains(u'$') && !line.contains(QLatin1String("IMEI")))
                setStage(line);
        }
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
    return { { QStringLiteral("tool"), m_tool },
             { QStringLiteral("action"), m_action },
             { QStringLiteral("title"), m_title },
             { QStringLiteral("write"), m_write },
             { QStringLiteral("stage"), m_stage },
             { QStringLiteral("progress"), m_progress },
             { QStringLiteral("apdus"), m_apdus },
             { QStringLiteral("elapsedMs"), m_clock.isValid() ? m_clock.elapsed() : 0 } };
}

QString EsimService::exportDir()
{
    return Paths::genericStateLocation() + QStringLiteral("/qmodem/esim");
}

void EsimService::detectTool()
{
    const QString lpa = LpaRunner::locate(QStringLiteral("lpa"));
    const QString lpaVersion = LpaRunner::versionOf(lpa);
    const QString ipa = LpaRunner::locate(QStringLiteral("ipa"));
    const QString ipaVersion = LpaRunner::versionOf(ipa);
    if (lpa == m_toolPath && lpaVersion == m_toolVersion && ipa == m_ipaPath && ipaVersion == m_ipaVersion) return;
    m_toolPath = lpa;
    m_toolVersion = lpaVersion;
    m_ipaPath = ipa;
    m_ipaVersion = ipaVersion;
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

// ---- SGP.22 through lpa

bool EsimService::readInfo()
{
    return run(QStringLiteral("lpa"), QStringLiteral("info"), tr("Read eUICC information"), { QStringLiteral("info") }, false);
}

bool EsimService::enableProfile(const QString &iccid)
{
    if (!validIccid(iccid)) return false;
    // --refresh: the card asks the modem to reset it, so the new profile is used at once.
    return run(QStringLiteral("lpa"), QStringLiteral("enable"), tr("Enable profile %1").arg(iccid),
               { QStringLiteral("enable"), iccid, QStringLiteral("--refresh"), QStringLiteral("--no-notifications") }, true);
}

bool EsimService::disableProfile(const QString &iccid)
{
    if (!validIccid(iccid)) return false;
    return run(QStringLiteral("lpa"), QStringLiteral("disable"), tr("Disable profile %1").arg(iccid),
               { QStringLiteral("disable"), iccid, QStringLiteral("--refresh"), QStringLiteral("--no-notifications") }, true);
}

bool EsimService::deleteProfile(const QString &iccid)
{
    if (!validIccid(iccid)) return false;
    return run(QStringLiteral("lpa"), QStringLiteral("delete"), tr("Delete profile %1").arg(iccid),
               { QStringLiteral("delete"), iccid, QStringLiteral("--non-interactive"), QStringLiteral("--no-notifications") }, true);
}

bool EsimService::setNickname(const QString &iccid, const QString &nickname)
{
    if (!validIccid(iccid) || nickname.size() > 64) return false;
    // A positional argument: one starting with '-' would be taken for an option.
    if (nickname.startsWith(u'-')) {
        emit finished(QStringLiteral("setNick"), false, tr("A nickname cannot start with '-'"));
        return false;
    }
    return run(QStringLiteral("lpa"), QStringLiteral("setNick"), tr("Rename profile %1").arg(iccid),
               { QStringLiteral("setNick"), iccid, nickname }, true);
}

bool EsimService::download(const QString &activationCodeText, const QString &confirmationCode, bool useDefault)
{
    QStringList args{ QStringLiteral("download") };
    QString server;
    if (useDefault) {
        args << QStringLiteral("--default");
        server = m_modem->uicc().value(QStringLiteral("addresses")).toMap().value(QStringLiteral("defaultDp")).toString();
    } else {
        const QString code = activationCode(activationCodeText);
        if (code.isEmpty()) return false;
        args << code;
        server = code.section(u'$', 1, 1);
    }
    if (!confirmationCode.isEmpty()) args << QStringLiteral("--confirmation-code=%1").arg(confirmationCode);
    // lpa retries an unreachable server for about four minutes before giving up.
    return run(QStringLiteral("lpa"), QStringLiteral("download"),
               useDefault ? tr("Download from the default SM-DP+") : tr("Download a profile"), args, true, 360000,
               tr("Connecting to %1 (an unreachable server is retried for a few minutes)").arg(server.isEmpty() ? tr("the SM-DP+") : server));
}

bool EsimService::discover()
{
    const QString ds = m_modem->uicc().value(QStringLiteral("addresses")).toMap().value(QStringLiteral("rootDs")).toString();
    return run(QStringLiteral("lpa"), QStringLiteral("discover"), tr("Discover and download pending profiles"), { QStringLiteral("discover") },
               true, 360000, tr("Asking %1 for pending events").arg(ds.isEmpty() ? tr("the SM-DS") : ds));
}

bool EsimService::setDefaultDp(const QString &fqdn)
{
    if (!validHost(fqdn)) return false;
    return run(QStringLiteral("lpa"), QStringLiteral("config"), tr("Set the default SM-DP+"),
               { QStringLiteral("config"), QStringLiteral("--set-default-dp=%1").arg(fqdn) }, true);
}

bool EsimService::sendNotifications()
{
    // Any command delivers the pending notifications when it ends; getEid changes nothing else.
    return run(QStringLiteral("lpa"), QStringLiteral("notifications"), tr("Send pending notifications"), { QStringLiteral("getEid") }, true);
}

bool EsimService::memoryReset(const QStringList &options)
{
    QStringList args{ QStringLiteral("reset") };
    if (options.contains(QStringLiteral("operational"))) args << QStringLiteral("--operational-profiles");
    if (options.contains(QStringLiteral("test"))) args << QStringLiteral("--test-profiles");
    if (options.contains(QStringLiteral("defaultDp"))) args << QStringLiteral("--default-dp");
    if (args.size() == 1) return false;
    args << QStringLiteral("--no-notifications");
    return run(QStringLiteral("lpa"), QStringLiteral("reset"), tr("eUICC memory reset"), args, true);
}

bool EsimService::activateLpae()
{
    return run(QStringLiteral("lpa"), QStringLiteral("activate"), tr("Request LPAe activation"), { QStringLiteral("activate") }, true);
}

// ---- SGP.32 through ipa

bool EsimService::readIotInfo()
{
    return run(QStringLiteral("ipa"), QStringLiteral("iotInfo"), tr("Read IoT eUICC information"), { QStringLiteral("info") }, false);
}

bool EsimService::pollEim(const QString &eimId, const QVariantMap &options)
{
    // A positional argument: one starting with '-' would be taken for an option.
    if (eimId.startsWith(u'-') || eimId.size() > 128 || eimId.contains(u'\n')) return false;
    QStringList args{ QStringLiteral("poll") };
    if (!eimId.isEmpty()) args << eimId;
    const QString fqdn = options.value(QStringLiteral("fqdn")).toString();
    if (!fqdn.isEmpty()) {
        if (!validHost(fqdn)) return false;
        args << QStringLiteral("--fqdn=%1").arg(fqdn);
    }
    const QString rplmn = options.value(QStringLiteral("rplmn")).toString();
    if (!rplmn.isEmpty()) {
        static const QRegularExpression re(QRegularExpression::anchoredPattern(QStringLiteral("[0-9]{5,6}")));
        if (!re.match(rplmn).hasMatch()) return false;
        args << QStringLiteral("--rplmn=%1").arg(rplmn);
    }
    const int stateChange = options.value(QStringLiteral("stateChange"), -1).toInt();
    if (stateChange >= 0) {
        if (stateChange > 127) return false;
        args << QStringLiteral("--state-change=%1").arg(stateChange);
    }
    if (options.value(QStringLiteral("directDownload")).toBool()) args << QStringLiteral("--direct-download");
    // The TAC (first 8 digits of the IMEI) names the device model to the
    // servers, not the device; ipa sends a dummy one otherwise.
    const QString imei = m_modem->identity().value(QStringLiteral("imei")).toString().trimmed();
    static const QRegularExpression imeiRe(QRegularExpression::anchoredPattern(QStringLiteral("[0-9]{14,16}")));
    if (imeiRe.match(imei).hasMatch()) args << QStringLiteral("--imei=%1").arg(imei.left(8));

    QString server = fqdn;
    if (server.isEmpty()) {
        for (const QVariant &v : m_modem->uicc().value(QStringLiteral("eims")).toList()) {
            const QVariantMap e = v.toMap();
            if (eimId.isEmpty() || e.value(QStringLiteral("eimId")).toString() == eimId) {
                server = e.value(QStringLiteral("eimFqdn")).toString();
                if (server.isEmpty() && e.value(QStringLiteral("eimIdType")).toInt() == 2) server = e.value(QStringLiteral("eimId")).toString();
                break;
            }
        }
    }
    // A package can download a profile: allow as long as lpa's download.
    return run(QStringLiteral("ipa"), QStringLiteral("poll"), tr("Poll the eIM"), args, true, 600000,
               tr("Connecting to the eIM %1").arg(server.isEmpty() ? QString() : server).trimmed());
}

bool EsimService::addInitialEim(const QVariantMap &config)
{
    const QString eimId = config.value(QStringLiteral("eimId")).toString().trimmed();
    if (eimId.isEmpty() || eimId.size() > 128) return false;
    bool counterOk = false;
    const qlonglong counter = config.value(QStringLiteral("counterValue"), 1).toLongLong(&counterOk);
    if (!counterOk || counter < 0) return false;
    QJsonObject json{ { QStringLiteral("eimId"), eimId }, { QStringLiteral("counterValue"), counter } };
    const QString fqdn = config.value(QStringLiteral("eimFqdn")).toString().trimmed();
    if (!fqdn.isEmpty()) {
        if (!validHost(fqdn)) return false;
        json.insert(QStringLiteral("eimFqdn"), fqdn);
    }
    const int type = config.value(QStringLiteral("eimIdType"), 0).toInt();
    if (type < 0 || type > 3) return false;
    if (type > 0) json.insert(QStringLiteral("eimIdType"), type);
    if (config.contains(QStringLiteral("indirectProfileDownload")))
        json.insert(QStringLiteral("indirectProfileDownload"), config.value(QStringLiteral("indirectProfileDownload")).toBool());
    bool certificate = false;
    const QString key = keyHex(config.value(QStringLiteral("key")).toString(), &certificate);
    if (key.isEmpty()) return false;
    json.insert(certificate ? QStringLiteral("eimCertificate") : QStringLiteral("eimPublicKey"), key);
    const QString tlsText = config.value(QStringLiteral("tlsKey")).toString();
    if (!tlsText.trimmed().isEmpty()) {
        bool tlsCertificate = false;
        const QString tls = keyHex(tlsText, &tlsCertificate);
        if (tls.isEmpty()) return false;
        json.insert(tlsCertificate ? QStringLiteral("trustedCertificateTls") : QStringLiteral("trustedEimPkTls"), tls);
    }
    static const QRegularExpression hexRe(QRegularExpression::anchoredPattern(QStringLiteral("([0-9A-Fa-f]{2})+")));
    const QList<QPair<QString, QString>> hexFields = { { QStringLiteral("euiccCiPKId"), QStringLiteral("euiccCiPKId") },
                                                       { QStringLiteral("protocols"), QStringLiteral("eimSupportedProtocol") } };
    for (const auto &[option, field] : hexFields) {
        const QString v = config.value(option).toString().trimmed();
        if (v.isEmpty()) continue;
        if (!hexRe.match(v).hasMatch()) return false;
        json.insert(field, v.toUpper());
    }
    const QString path = jobFile(QStringLiteral("eim.json"), QJsonDocument(json).toJson());
    if (path.isEmpty()) return false;
    return run(QStringLiteral("ipa"), QStringLiteral("addInitialEim"), tr("Add the eIM %1").arg(eimId),
               { QStringLiteral("addInitialEim"), path }, true);
}

bool EsimService::processPackage(const QString &jsonOrPath)
{
    QByteArray text = jsonOrPath.trimmed().toUtf8();
    if (!text.startsWith('{')) {
        QString path = QString::fromUtf8(text);
        if (path.startsWith(QLatin1String("~/"))) path = QDir::homePath() + path.mid(1);
        const QFileInfo info(path);
        QFile f(info.absoluteFilePath());
        if (!info.isFile() || info.size() > 1024 * 1024 || !f.open(QIODevice::ReadOnly)) return false;
        text = f.readAll();
    }
    const QJsonObject json = QJsonDocument::fromJson(text).object();
    if (json.isEmpty()) return false;
    // Only a request for eUICC data leaves the card as it is.
    const bool write = json.contains(QStringLiteral("euiccPackageRequest")) || json.contains(QStringLiteral("profileDownloadTriggerRequest"))
                       || json.contains(QStringLiteral("eimAcknowledgements")) || !json.contains(QStringLiteral("ipaEuiccDataRequest"));
    const QString path = jobFile(QStringLiteral("package.json"), text);
    if (path.isEmpty()) return false;
    return run(QStringLiteral("ipa"), QStringLiteral("process"), tr("Process an eIM package"), { QStringLiteral("process"), path },
               write, 600000);
}

bool EsimService::downloadIot(const QString &activationCodeText, bool smds)
{
    QString code;
    QString server;
    QString title;
    if (smds) {
        code = activationCodeText.trimmed();
        if (!code.isEmpty() && !validHost(code)) return false;
        server = code.isEmpty() ? m_modem->uicc().value(QStringLiteral("addresses")).toMap().value(QStringLiteral("rootDs")).toString() : code;
        title = tr("Discover and download a profile (SGP.32)");
    } else if (!activationCodeText.trimmed().isEmpty()) {
        code = activationCode(activationCodeText);
        if (code.isEmpty()) return false;
        server = code.section(u'$', 1, 1);
        title = tr("Download a profile (SGP.32)");
    } else {
        server = m_modem->uicc().value(QStringLiteral("addresses")).toMap().value(QStringLiteral("defaultDp")).toString();
        title = tr("Download from the default SM-DP+ (SGP.32)");
    }
    const QString path = jobFile(QStringLiteral("trigger.json"), Euicc::eimPackageJson(Euicc::profileDownloadTrigger(code, smds)));
    if (path.isEmpty()) return false;
    return run(QStringLiteral("ipa"), QStringLiteral("downloadIot"), title, { QStringLiteral("process"), path }, true, 360000,
               tr("Connecting to %1").arg(server.isEmpty() ? tr("the server") : server));
}

bool EsimService::emergencyProfile(bool enable)
{
    return run(QStringLiteral("ipa"), QStringLiteral("emergency"),
               enable ? tr("Enable the emergency profile") : tr("Disable the emergency profile"),
               { QStringLiteral("emergency"), enable ? QStringLiteral("enable") : QStringLiteral("disable"), QStringLiteral("--refresh"),
                 QStringLiteral("--no-notifications") },
               true);
}

bool EsimService::fallback(bool execute)
{
    return run(QStringLiteral("ipa"), QStringLiteral("fallback"),
               execute ? tr("Switch to the fallback profile") : tr("Return from fallback"),
               { QStringLiteral("fallback"), execute ? QStringLiteral("execute") : QStringLiteral("return"), QStringLiteral("--refresh"),
                 QStringLiteral("--no-notifications") },
               true);
}

bool EsimService::rollback()
{
    return run(QStringLiteral("ipa"), QStringLiteral("rollback"), tr("Roll back to the previous profile"),
               { QStringLiteral("rollback"), QStringLiteral("--refresh"), QStringLiteral("--no-notifications") }, true);
}

bool EsimService::memoryResetIot(const QStringList &options)
{
    static const QList<QPair<QString, QString>> flags = {
        { QStringLiteral("operational"), QStringLiteral("--operational") },
        { QStringLiteral("fieldTest"), QStringLiteral("--ftp") },
        { QStringLiteral("preloadedTest"), QStringLiteral("--ptp") },
        { QStringLiteral("provisioning"), QStringLiteral("--pp") },
        { QStringLiteral("defaultDp"), QStringLiteral("--address") },
        { QStringLiteral("eim"), QStringLiteral("--eim") },
        { QStringLiteral("immediateEnable"), QStringLiteral("--iec") },
    };
    QStringList args{ QStringLiteral("reset") };
    for (const auto &[option, flag] : flags)
        if (options.contains(option)) args << flag;
    if (args.size() == 1) return false;
    args << QStringLiteral("--no-notifications");
    return run(QStringLiteral("ipa"), QStringLiteral("resetIot"), tr("eUICC memory reset"), args, true);
}

bool EsimService::activateIpae()
{
    return run(QStringLiteral("ipa"), QStringLiteral("activateIpae"), tr("Request IPAe activation"), { QStringLiteral("activate") }, true);
}

bool EsimService::exportEis(const QString &ownerId, bool autoEnable, bool autoDelete)
{
    static const QRegularExpression re(QRegularExpression::anchoredPattern(QStringLiteral("[A-Za-z0-9][A-Za-z0-9._:-]{0,127}")));
    if (!re.match(ownerId).hasMatch() || !QDir().mkpath(exportDir())) return false;
    QStringList args{ QStringLiteral("eis"), ownerId, QStringLiteral("--output=%1").arg(exportDir()) };
    if (autoEnable) args << QStringLiteral("--auto-enable");
    if (autoDelete) args << QStringLiteral("--auto-delete");
    return run(QStringLiteral("ipa"), QStringLiteral("eis"), tr("Export the eUICC Information Set"), args, false);
}

bool EsimService::exportCertificates()
{
    const QString eid = m_modem->uicc().value(QStringLiteral("eid")).toString();
    if (eid.isEmpty() || !QDir().mkpath(exportDir())) return false;
    const QString euicc = exportDir() + u'/' + eid + QStringLiteral("-euicc.pem");
    const QString eum = exportDir() + u'/' + eid + QStringLiteral("-eum.pem");
    // ipa appends to the files.
    QFile::remove(euicc);
    QFile::remove(eum);
    return run(QStringLiteral("ipa"), QStringLiteral("certificates"), tr("Export the eUICC certificates"),
               { QStringLiteral("info"), QStringLiteral("--euicc=%1").arg(euicc), QStringLiteral("--eum=%1").arg(eum) }, false);
}

QStringList EsimService::saveEimKeys(int index)
{
    const QVariantMap eim = m_modem->uicc().value(QStringLiteral("eims")).toList().value(index).toMap();
    if (eim.isEmpty() || !QDir().mkpath(exportDir())) return {};
    QString base = eim.value(QStringLiteral("eimId")).toString();
    base.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9._-]")), QStringLiteral("_"));
    QStringList written;
    for (const char *field : { "key", "tlsKey" }) {
        const QByteArray der = QByteArray::fromHex(eim.value(QLatin1String(field)).toString().toLatin1());
        if (der.isEmpty()) continue;
        const bool certificate = eim.value(QLatin1String(field) + QStringLiteral("Type")).toString() == QLatin1String("certificate");
        const QString path = exportDir() + u'/' + base + (QByteArrayView(field) == "key" ? QStringLiteral("-eim.pem") : QStringLiteral("-tls.pem"));
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) continue;
        f.write(pem(certificate ? QStringLiteral("CERTIFICATE") : QStringLiteral("PUBLIC KEY"), der).toLatin1());
        written << path;
    }
    return written;
}

// ---- jobs

QString EsimService::jobFile(const QString &name, const QByteArray &contents)
{
    if (busy()) return {};
    // Private to this user: an activation code or eIM configuration stays readable by the tool only.
    m_jobDir = std::make_unique<QTemporaryDir>(QDir::tempPath() + QStringLiteral("/qmodem-esim-XXXXXX"));
    if (!m_jobDir->isValid()) {
        m_jobDir.reset();
        return {};
    }
    QFile f(m_jobDir->filePath(name));
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return {};
    f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    f.write(contents);
    return f.fileName();
}

QString EsimService::refusal(const QString &tool, bool write) const
{
    if (busy()) return tr("Another eSIM operation is running");
    if (tool == QLatin1String("ipa") ? !ipaAvailable() : !toolAvailable()) return tr("%1 is not installed (package kigen-sdk)").arg(tool);
    if (!m_modem->ready()) return tr("No modem session");
    if (m_modem->busyActions().contains(QStringLiteral("euicc"))) return tr("The eUICC is being read; try again in a moment");
    if (write && m_settings->readOnly()) return tr("Read-only mode is on: turn it off to change the eSIM");
    return {};
}

bool EsimService::run(const QString &tool, const QString &action, const QString &title, const QStringList &args, bool write,
                      int timeoutMs, const QString &stage)
{
    const QString why = refusal(tool, write);
    if (!why.isEmpty()) {
        if (!busy()) m_jobDir.reset();
        emit finished(action, false, why);
        return false;
    }

    QStringList toolArgs = args;
    // Read-only runs must not deliver (and so remove) notifications.
    if (!write && !toolArgs.contains(QStringLiteral("--no-notifications")) && LpaRunner::takesNoNotifications(tool, args.value(0)))
        toolArgs << QStringLiteral("--no-notifications");

    auto *bridge = new ApduBridge(m_modem, this);
    bridge->setReadOnly(!write);
    bridge->setSingleClient(true);
    QString error;
    if (!bridge->listen(0, &error)) {
        delete bridge;
        m_jobDir.reset();
        emit finished(action, false, tr("Cannot start the APDU bridge: %1").arg(error));
        return false;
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
    // A refused connection leaves the tool with a bare transport error: say why.
    connect(bridge, &ApduBridge::clientRejected, this, [this](const QString &why) {
        m_rejection = why;
        m_modem->logEvent(QStringLiteral("esim"), tr("The APDU bridge refused a connection during %1: %2").arg(m_title, why));
    });
    connect(bridge, &ApduBridge::clientConnected, this, [this] { m_rejection.clear(); });
    connect(bridge, &ApduBridge::channelReopened, this, [this](int, int channel) {
        m_modem->logEvent(QStringLiteral("esim"), tr("The card was reset during %1: the ISD-R is open again on channel %2").arg(m_title).arg(channel));
        setStage(tr("Card reset by the profile switch: continuing"));
    });
    m_bridge = bridge;

    m_tool = tool;
    m_action = action;
    m_title = title;
    m_write = write;
    m_stage = stage.isEmpty() ? tr("Starting %1").arg(tool) : stage;
    m_initialStage = !stage.isEmpty();
    m_progress = -1;
    m_apdus = 0;
    m_rejection.clear();
    m_clock.start();
    m_runner.setProgram(tool == QLatin1String("ipa") ? m_ipaPath : m_toolPath);
    m_runner.setTimeout(timeoutMs);
    connect(&m_runner, &LpaRunner::started, bridge, [bridge](qint64 pid) { bridge->setExpectedPid(pid); },
            Qt::SingleShotConnection);
    if (!m_runner.start(toolArgs, bridge->port(), &error)) {
        m_bridge = nullptr;
        bridge->stop();
        bridge->deleteLater();
        m_jobDir.reset();
        emit finished(action, false, error);
        return false;
    }
    // Activation and confirmation codes go to the tool only, not to the event log.
    m_modem->logEvent(QStringLiteral("esim"),
                      tr("%1 started (%2 %3)").arg(title, tool, LpaRunner::redactedArguments(toolArgs).join(u' ')));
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
    // Reading the configured addresses or the eIM configuration comes before
    // the connection to the server: keep saying where it connects.
    if (m_initialStage && (tag == 0xBF3C || tag == 0xBF55 || tag == 0xBF2B || tag == 0xBF22 || tag == 0xBF20)) return;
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
    const QVariantMap decoded = Ndxml::decode(result.command, result.records);
    QString summary = result.summary();
    bool ok = result.ok;
    // What a successful run means for the operations whose outcome is in the result.
    if (m_action == QLatin1String("downloadIot") || m_action == QLatin1String("process")) {
        const QVariantMap r = decoded.value(QStringLiteral("result")).toMap();
        if (r.contains(QStringLiteral("ok"))) {
            ok = ok && r.value(QStringLiteral("ok")).toBool();
            if (r.value(QStringLiteral("type")) == QLatin1String("profileDownloadTriggerResult")) {
                // The result says only "undefined error" when the server could not
                // be reached: the reason is in the failures ipa reported on the way.
                QString why = r.value(QStringLiteral("errorText")).toString();
                if (r.value(QStringLiteral("errorReason")).toInt() == 127) {
                    for (const Ndxml::Record &rec : result.records) {
                        if (rec.element == QLatin1String("response") && rec.attribute(QStringLiteral("result")) == QLatin1String("FAIL")
                            && !rec.attribute(QStringLiteral("message")).isEmpty()) {
                            why = rec.attribute(QStringLiteral("message"));
                            break;
                        }
                    }
                }
                summary = r.value(QStringLiteral("ok")).toBool()
                    ? tr("Profile %1 installed").arg(r.value(QStringLiteral("iccid")).toString())
                    : tr("Download failed: %1").arg(why);
            }
            else if (!r.value(QStringLiteral("ok")).toBool() && r.contains(QStringLiteral("errorText")))
                summary = r.value(QStringLiteral("errorText")).toString();
        }
    } else if (m_action == QLatin1String("poll") && decoded.contains(QStringLiteral("packages"))) {
        summary = tr("%n eIM package(s) received", "", decoded.value(QStringLiteral("packages")).toInt());
    } else if (m_action == QLatin1String("eis") && ok) {
        summary = tr("Saved %1").arg(decoded.value(QStringLiteral("file")).toString());
    } else if (m_action == QLatin1String("certificates") && ok) {
        summary = tr("Saved in %1").arg(exportDir());
    } else if (m_action == QLatin1String("addInitialEim") && ok && decoded.contains(QStringLiteral("associationToken"))) {
        summary = tr("eIM added (association token %1)").arg(decoded.value(QStringLiteral("associationToken")).toInt());
    } else if (m_tool == QLatin1String("ipa") && result.command == QLatin1String("getEid") && ok) {
        summary = tr("OK"); // the message is the EID itself
    }
    if (!ok && !m_rejection.isEmpty()) summary = tr("%1 (the APDU bridge refused the connection: %2)").arg(summary, m_rejection);

    QVariantMap entry{ { QStringLiteral("time"), QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")) },
                       { QStringLiteral("tool"), m_tool },
                       { QStringLiteral("action"), m_action },
                       { QStringLiteral("title"), m_title },
                       { QStringLiteral("ok"), ok },
                       { QStringLiteral("summary"), summary },
                       { QStringLiteral("exitDescription"), result.exitDescription },
                       { QStringLiteral("apdus"), m_apdus },
                       { QStringLiteral("durationMs"), duration } };
    m_activity.prepend(entry);
    while (m_activity.size() > kMaxActivity) m_activity.removeLast();
    m_lastResult = result.toMap();
    if (!decoded.isEmpty()) m_lastResult.insert(QStringLiteral("decoded"), decoded);
    m_lastResult.insert(QStringLiteral("action"), m_action);
    m_lastResult.insert(QStringLiteral("ok"), ok);
    m_lastResult.insert(QStringLiteral("summary"), summary);

    const QString action = m_action;
    const bool write = m_write;
    m_modem->logEvent(QStringLiteral("esim"), tr("%1: %2").arg(m_title, summary));
    if (!m_prompt.isEmpty()) {
        m_prompt.clear();
        emit promptChanged();
    }
    if (QPointer<ApduBridge> bridge = m_bridge) {
        m_bridge = nullptr;
        bridge->stop([bridge] { if (bridge) bridge->deleteLater(); });
    }
    m_jobDir.reset();
    m_clock.invalidate();
    emit jobChanged();
    emit activityChanged();
    emit finished(action, ok, summary);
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
