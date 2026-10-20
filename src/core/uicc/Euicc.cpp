#include "uicc/Euicc.h"

#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>

namespace Tlv {

const Node *Node::find(quint32 t) const
{
    for (const Node &c : children)
        if (c.tag == t) return &c;
    return nullptr;
}

const Node *Node::findDeep(quint32 t) const
{
    for (const Node &c : children) {
        if (c.tag == t) return &c;
        if (const Node *n = c.findDeep(t)) return n;
    }
    return nullptr;
}

QList<const Node *> Node::findAll(quint32 t) const
{
    QList<const Node *> out;
    for (const Node &c : children)
        if (c.tag == t) out << &c;
    return out;
}

bool parse(const QByteArray &data, QList<Node> *out)
{
    int i = 0;
    const int n = data.size();
    while (i < n) {
        const quint8 first = quint8(data.at(i));
        if (first == 0x00 || first == 0xFF) { ++i; continue; } // padding
        Node node;
        node.constructed = first & 0x20;
        quint32 tag = first;
        ++i;
        if ((first & 0x1F) == 0x1F) {
            int guard = 0;
            for (;;) {
                if (i >= n || ++guard > 3) return false;
                const quint8 b = quint8(data.at(i++));
                tag = (tag << 8) | b;
                if (!(b & 0x80)) break;
            }
        }
        node.tag = tag;
        if (i >= n) return false;
        int len = quint8(data.at(i++));
        if (len & 0x80) {
            const int count = len & 0x7F;
            if (count < 1 || count > 3 || i + count > n) return false;
            len = 0;
            for (int k = 0; k < count; ++k) len = (len << 8) | quint8(data.at(i++));
        }
        if (i + len > n) return false;
        node.value = data.mid(i, len);
        i += len;
        if (node.constructed && !parse(node.value, &node.children)) {
            out->append(node);
            return false;
        }
        out->append(node);
    }
    return true;
}

QString tagHex(quint32 tag)
{
    return QString::number(tag, 16).toUpper();
}

} // namespace Tlv

namespace Euicc {
namespace {

QString hex(const QByteArray &b)
{
    return QString::fromLatin1(b.toHex()).toUpper();
}

QString utf8(const Tlv::Node *n)
{
    return n ? QString::fromUtf8(n->value) : QString();
}

int intValue(const Tlv::Node *n, int fallback = -1)
{
    if (!n || n->value.isEmpty()) return fallback;
    int v = 0;
    for (char c : n->value) v = (v << 8) | quint8(c);
    return v;
}

QString version(const Tlv::Node *n)
{
    if (!n || n->value.size() < 3) return {};
    return QStringLiteral("%1.%2.%3").arg(quint8(n->value.at(0))).arg(quint8(n->value.at(1))).arg(quint8(n->value.at(2)));
}

} // namespace

QString storeDataApdu(const QByteArray &es10Request)
{
    const QString lc = QStringLiteral("%1").arg(es10Request.size(), 2, 16, QLatin1Char('0')).toUpper();
    return QStringLiteral("80E29100") + lc + hex(es10Request);
}

QString getEidApdu()
{
    return storeDataApdu(QByteArray::fromHex("BF3E035C015A"));
}

QString euiccInfo1Apdu()
{
    return storeDataApdu(QByteArray::fromHex("BF2000"));
}

QString euiccInfo2Apdu()
{
    return storeDataApdu(QByteArray::fromHex("BF2200"));
}

QString profilesInfoApdu()
{
    return storeDataApdu(QByteArray::fromHex("BF2D00"));
}

QString configuredAddressesApdu()
{
    return storeDataApdu(QByteArray::fromHex("BF3C00"));
}

QString listNotificationApdu()
{
    return storeDataApdu(QByteArray::fromHex("BF2800"));
}

QString eimConfigurationApdu()
{
    return storeDataApdu(QByteArray::fromHex("BF5500"));
}

QString connectivityParametersApdu()
{
    return storeDataApdu(QByteArray::fromHex("BF5F00"));
}

QString euiccPackageResultsApdu()
{
    return storeDataApdu(QByteArray::fromHex("BF2B04A0028200"));
}

QString getResponseApdu(int le)
{
    return QStringLiteral("00C00000%1").arg(le & 0xff, 2, 16, QLatin1Char('0')).toUpper();
}

QString manageChannelCloseApdu(int channel)
{
    return QStringLiteral("007080") + QStringLiteral("%1").arg(channel & 0xff, 2, 16, QLatin1Char('0')).toUpper()
           + QStringLiteral("00");
}

QString selectAidApdu(const QString &aid)
{
    return QStringLiteral("00A40400%1%2").arg(int(aid.size() / 2), 2, 16, QLatin1Char('0')).arg(aid).toUpper();
}

QString withChannel(const QString &apdu, int channel)
{
    if (channel < 0 || channel > 19 || apdu.size() < 2) return {};
    bool ok = false;
    const int cla = apdu.left(2).toInt(&ok, 16);
    if (!ok) return {};
    const int out = channel <= 3 ? (cla & 0xFC) | channel : claWithChannel(quint8(cla), channel);
    return QStringLiteral("%1").arg(out, 2, 16, QLatin1Char('0')).toUpper() + apdu.mid(2);
}

QString withLe(const QString &apdu, int le)
{
    const QByteArray bytes = QByteArray::fromHex(apdu.toLatin1());
    const Apdu a = parseApdu(bytes);
    if (!a.valid) return {};
    const QByteArray command = a.le >= 0 ? bytes.left(bytes.size() - 1) : bytes;
    return QString::fromLatin1((command + char(le & 0xff)).toHex()).toUpper();
}

ApduResponse splitResponse(const QString &hexText)
{
    ApduResponse r;
    const QByteArray bytes = QByteArray::fromHex(hexText.trimmed().toLatin1());
    if (bytes.size() < 2) return r;
    r.sw = quint16((quint8(bytes.at(bytes.size() - 2)) << 8) | quint8(bytes.at(bytes.size() - 1)));
    r.data = bytes.left(bytes.size() - 2);
    r.valid = true;
    return r;
}

QString decodeIccid(const QByteArray &bcd)
{
    QString out;
    for (char c : bcd) {
        const quint8 b = quint8(c);
        const quint8 lo = b & 0x0F;
        const quint8 hi = b >> 4;
        if (lo <= 9) out += QChar(u'0' + lo);
        if (hi <= 9) out += QChar(u'0' + hi);
    }
    return out;
}

QString decodeEid(const QByteArray &es10Response)
{
    QList<Tlv::Node> nodes;
    Tlv::parse(es10Response, &nodes);
    for (const Tlv::Node &n : nodes) {
        if (n.tag != 0xBF3E) continue;
        if (const Tlv::Node *eid = n.find(0x5A)) return hex(eid->value);
    }
    return {};
}

QVariantList decodeProfiles(const QByteArray &es10Response, QString *error)
{
    QVariantList out;
    QList<Tlv::Node> nodes;
    if (!Tlv::parse(es10Response, &nodes) && error) *error = QStringLiteral("truncated response");
    for (const Tlv::Node &root : nodes) {
        if (root.tag != 0xBF2D) continue;
        const Tlv::Node *list = root.find(0xA0);
        if (!list) {
            if (const Tlv::Node *err = root.find(0x81); err && error)
                *error = QStringLiteral("profileInfoListError %1").arg(intValue(err));
            continue;
        }
        for (const Tlv::Node *p : list->findAll(0xE3)) {
            QVariantMap m;
            if (const Tlv::Node *iccid = p->find(0x5A)) m.insert(QStringLiteral("iccid"), decodeIccid(iccid->value));
            if (const Tlv::Node *aid = p->find(0x4F)) m.insert(QStringLiteral("isdpAid"), hex(aid->value));
            const int state = intValue(p->find(0x9F70));
            m.insert(QStringLiteral("state"), state);
            m.insert(QStringLiteral("stateText"), profileStateText(state));
            m.insert(QStringLiteral("enabled"), state == 1);
            m.insert(QStringLiteral("nickname"), utf8(p->find(0x90)));
            m.insert(QStringLiteral("provider"), utf8(p->find(0x91)));
            m.insert(QStringLiteral("name"), utf8(p->find(0x92)));
            const int cls = intValue(p->find(0x95));
            if (cls >= 0) {
                m.insert(QStringLiteral("class"), cls);
                m.insert(QStringLiteral("classText"), profileClassText(cls));
            }
            // SGP.32: emergency (eCall) profile, fallback profile, fallback allowed.
            if (const Tlv::Node *ecall = p->find(0x9F7B)) m.insert(QStringLiteral("ecall"), intValue(ecall, 0) != 0);
            if (const Tlv::Node *fallback = p->find(0x9F26)) m.insert(QStringLiteral("fallback"), intValue(fallback, 0) != 0);
            if (const Tlv::Node *allowed = p->find(0x9F67)) m.insert(QStringLiteral("fallbackAllowed"), intValue(allowed, 0) != 0);
            out << m;
        }
    }
    return out;
}

QVariantMap decodeEuiccInfo2(const QByteArray &es10Response)
{
    QVariantMap m;
    QList<Tlv::Node> nodes;
    Tlv::parse(es10Response, &nodes);
    for (const Tlv::Node &root : nodes) {
        if (root.tag != 0xBF22) continue;
        m.insert(QStringLiteral("profileVersion"), version(root.find(0x81)));
        m.insert(QStringLiteral("svn"), version(root.find(0x82)));
        m.insert(QStringLiteral("firmwareVersion"), version(root.find(0x83)));
        if (const Tlv::Node *res = root.find(0x84)) {
            // extCardResource: 81 installed apps, 82 free NVM, 83 free RAM
            QList<Tlv::Node> inner;
            Tlv::parse(res->value, &inner);
            for (const Tlv::Node &r : inner) {
                if (r.tag == 0x81) m.insert(QStringLiteral("installedApps"), intValue(&r));
                if (r.tag == 0x82) m.insert(QStringLiteral("freeNvmBytes"), intValue(&r));
                if (r.tag == 0x83) m.insert(QStringLiteral("freeRamBytes"), intValue(&r));
            }
        }
        if (const Tlv::Node *ppVersion = root.find(0x04)) m.insert(QStringLiteral("ppVersion"), version(ppVersion));
        m.insert(QStringLiteral("sasAcreditationNumber"), utf8(root.find(0x0C)));
        // SGP.32: where the IPA runs, and the IoT version and features.
        if (const Tlv::Node *mode = root.find(0x90)) {
            const int v = intValue(mode);
            m.insert(QStringLiteral("ipaMode"), v == 0 ? QStringLiteral("IPAd") : v == 1 ? QStringLiteral("IPAe") : QString::number(v));
        }
        if (const Tlv::Node *iot = root.find(0xB4)) {
            QStringList versions;
            if (const Tlv::Node *list = iot->find(0xA0))
                for (const Tlv::Node *v : list->findAll(0x04)) versions << version(v);
            m.insert(QStringLiteral("iotVersions"), versions);
            m.insert(QStringLiteral("ecallSupported"), iot->find(0x81) != nullptr);
            m.insert(QStringLiteral("fallbackSupported"), iot->find(0x82) != nullptr);
        }
    }
    return m;
}

QVariantMap decodeEuiccInfo1(const QByteArray &es10Response)
{
    QVariantMap m;
    QList<Tlv::Node> nodes;
    Tlv::parse(es10Response, &nodes);
    for (const Tlv::Node &root : nodes) {
        if (root.tag != 0xBF20) continue;
        m.insert(QStringLiteral("svn"), version(root.find(0x82)));
        auto keyIds = [&root](quint32 tag) {
            QStringList ids;
            if (const Tlv::Node *list = root.find(tag))
                for (const Tlv::Node *k : list->findAll(0x04)) ids << hex(k->value);
            return ids;
        };
        m.insert(QStringLiteral("ciVerification"), keyIds(0xA9));
        m.insert(QStringLiteral("ciSigning"), keyIds(0xAA));
    }
    return m;
}

QVariantMap decodeConfiguredAddresses(const QByteArray &es10Response)
{
    QVariantMap m;
    QList<Tlv::Node> nodes;
    Tlv::parse(es10Response, &nodes);
    for (const Tlv::Node &root : nodes) {
        if (root.tag != 0xBF3C) continue;
        m.insert(QStringLiteral("defaultDp"), utf8(root.find(0x80)));
        m.insert(QStringLiteral("rootDs"), utf8(root.find(0x81)));
    }
    return m;
}

QStringList notificationEvents(const QByteArray &bitString)
{
    static const char *const names[] = { "install", "enable", "disable", "delete" };
    QStringList out;
    if (bitString.size() < 2) return out;
    const int bits = (bitString.size() - 1) * 8 - quint8(bitString.at(0));
    for (int i = 0; i < bits && i < 4; ++i)
        if (quint8(bitString.at(1 + i / 8)) & (0x80 >> (i % 8))) out << QLatin1String(names[i]);
    return out;
}

QVariantList decodeNotifications(const QByteArray &es10Response, QString *error)
{
    QVariantList out;
    QList<Tlv::Node> nodes;
    if (!Tlv::parse(es10Response, &nodes) && error) *error = QStringLiteral("truncated response");
    for (const Tlv::Node &root : nodes) {
        if (root.tag != 0xBF28) continue;
        const Tlv::Node *list = root.find(0xA0);
        if (!list) {
            if (const Tlv::Node *err = root.find(0x81); err && error)
                *error = QStringLiteral("listNotificationsResultError %1").arg(intValue(err));
            continue;
        }
        for (const Tlv::Node *n : list->findAll(0xBF2F)) {
            QVariantMap m;
            m.insert(QStringLiteral("seqNumber"), intValue(n->find(0x80)));
            const Tlv::Node *op = n->find(0x81);
            m.insert(QStringLiteral("operation"), op ? notificationEvents(op->value).join(u',') : QString());
            m.insert(QStringLiteral("address"), utf8(n->find(0x0C)));
            if (const Tlv::Node *iccid = n->find(0x5A)) m.insert(QStringLiteral("iccid"), decodeIccid(iccid->value));
            out << m;
        }
    }
    return out;
}

QString ciName(const QString &keyId)
{
    const QString k = keyId.toUpper();
    // The certificate issuers among the Kigen SDK's trust anchors.
    if (k == QLatin1String("81370F5125D0B1D408D4C3B232E6D25E795BEBFB")) return QStringLiteral("GSMA CI (live)");
    if (k == QLatin1String("F54172BDF98A95D65CBEB88A38A1C11D800A85C3")) return QStringLiteral("GSMA test CI (SGP.26)");
    if (k == QLatin1String("665A1433D67C1A2C5DB8B52C967F10A057BA5CB2")) return QStringLiteral("Symantec test CI");
    return {};
}

QString profileStateText(int state)
{
    switch (state) {
    case 0: return QStringLiteral("Disabled");
    case 1: return QStringLiteral("Enabled");
    default: return QStringLiteral("Unknown");
    }
}

QString profileClassText(int cls)
{
    switch (cls) {
    case 0: return QStringLiteral("Test");
    case 1: return QStringLiteral("Provisioning");
    case 2: return QStringLiteral("Operational");
    default: return QStringLiteral("Unknown");
    }
}

// ---- SGP.32

namespace {

QByteArray encodeTlv(quint32 tag, const QByteArray &value)
{
    QByteArray out;
    for (int shift = 24; shift >= 0; shift -= 8)
        if ((tag >> shift) || shift == 0) out += char((tag >> shift) & 0xff);
    const int n = int(value.size());
    if (n < 0x80) {
        out += char(n);
    } else if (n < 0x100) {
        out += char(0x81);
        out += char(n);
    } else {
        out += char(0x82);
        out += char(n >> 8);
        out += char(n & 0xff);
    }
    return out + value;
}

// An IMPLICIT [n] SubjectPublicKeyInfo or Certificate back to its universal SEQUENCE.
QByteArray asSequence(const Tlv::Node &n)
{
    return encodeTlv(0x30, n.value);
}

// ProfileInstallationResult errorReason.
QString installErrorText(int reason)
{
    switch (reason) {
    case 1: return QStringLiteral("incorrect input values");
    case 2: return QStringLiteral("invalid signature");
    case 3: return QStringLiteral("invalid transaction id");
    case 4: return QStringLiteral("unsupported CRT values");
    case 5: return QStringLiteral("unsupported remote operation type");
    case 6: return QStringLiteral("unsupported profile class");
    case 7: return QStringLiteral("SCP03t structure error");
    case 8: return QStringLiteral("SCP03t security error");
    case 9: return QStringLiteral("the ICCID is already on the eUICC");
    case 10: return QStringLiteral("not enough memory for the profile");
    case 11: return QStringLiteral("installation interrupted");
    case 12: return QStringLiteral("profile element processing error");
    case 13: return QStringLiteral("data mismatch");
    case 14: return QStringLiteral("invalid NAA key in the test profile");
    case 15: return QStringLiteral("profile policy rule not allowed");
    case 31: return QStringLiteral("insufficient minimum security level");
    case 32: return QStringLiteral("server address not in the eUICC allow list");
    default: return QStringLiteral("unknown error (%1)").arg(reason);
    }
}

QString packageErrorText(int code)
{
    switch (code) {
    case 3: return QStringLiteral("invalid EID");
    case 4: return QStringLiteral("replay error");
    case 6: return QStringLiteral("counter value out of range");
    case 15: return QStringLiteral("size overflow");
    case 104: return QStringLiteral("eCall active");
    case 127: return QStringLiteral("undefined error");
    default: return QStringLiteral("error %1").arg(code);
    }
}

} // namespace

QString eimIdTypeText(int type)
{
    switch (type) {
    case 1: return QStringLiteral("OID");
    case 2: return QStringLiteral("FQDN");
    case 3: return QStringLiteral("proprietary");
    default: return {};
    }
}

QStringList eimProtocols(const QByteArray &bitString)
{
    static const char *const names[] = { "https-retrieve", "coaps-retrieve", "https-inject", "coaps-inject", "proprietary" };
    QStringList out;
    if (bitString.size() < 2) return out;
    const int bits = (int(bitString.size()) - 1) * 8 - quint8(bitString.at(0));
    for (int i = 0; i < bits && i < 5; ++i)
        if (quint8(bitString.at(1 + i / 8)) & (0x80 >> (i % 8))) out << QLatin1String(names[i]);
    return out;
}

QVariantList decodeEimConfiguration(const QByteArray &es10Response, bool *ok)
{
    QVariantList out;
    if (ok) *ok = false;
    QList<Tlv::Node> nodes;
    Tlv::parse(es10Response, &nodes);
    for (const Tlv::Node &root : nodes) {
        if (root.tag != 0xBF55) continue;
        if (ok) *ok = true;
        const Tlv::Node *list = root.find(0xA0);
        if (!list) continue;
        for (const Tlv::Node *c : list->findAll(0x30)) {
            QVariantMap m;
            m.insert(QStringLiteral("eimId"), utf8(c->find(0x80)));
            if (const Tlv::Node *fqdn = c->find(0x81)) m.insert(QStringLiteral("eimFqdn"), utf8(fqdn));
            if (const Tlv::Node *type = c->find(0x82)) {
                m.insert(QStringLiteral("eimIdType"), intValue(type));
                m.insert(QStringLiteral("eimIdTypeText"), eimIdTypeText(intValue(type)));
            }
            if (const Tlv::Node *counter = c->find(0x83)) m.insert(QStringLiteral("counterValue"), intValue(counter));
            if (const Tlv::Node *token = c->find(0x84)) m.insert(QStringLiteral("associationToken"), intValue(token));
            auto keyData = [&m, c](quint32 tag, const QString &prefix, const char *keyName, const char *certName) {
                const Tlv::Node *choice = c->find(tag);
                if (!choice || choice->children.isEmpty()) return;
                const Tlv::Node &k = choice->children.first();
                const QByteArray der = asSequence(k);
                m.insert(prefix + QStringLiteral("Type"), QLatin1String(k.tag == 0xA1 ? certName : keyName));
                m.insert(prefix, hex(der));
                m.insert(prefix + QStringLiteral("Fingerprint"),
                         hex(QCryptographicHash::hash(der, QCryptographicHash::Sha256).left(8)));
            };
            keyData(0xA5, QStringLiteral("key"), "publicKey", "certificate");
            keyData(0xA6, QStringLiteral("tlsKey"), "publicKey", "certificate");
            if (const Tlv::Node *proto = c->find(0x87)) m.insert(QStringLiteral("protocols"), eimProtocols(proto->value));
            if (const Tlv::Node *ci = c->find(0x88)) m.insert(QStringLiteral("euiccCiPKId"), hex(ci->value));
            m.insert(QStringLiteral("indirectProfileDownload"), c->find(0x89) != nullptr);
            out << m;
        }
    }
    return out;
}

QVariantMap decodeConnectivityParameters(const QByteArray &es10Response)
{
    QVariantMap m;
    QList<Tlv::Node> nodes;
    Tlv::parse(es10Response, &nodes);
    for (const Tlv::Node &root : nodes) {
        if (root.tag != 0xBF5F) continue;
        if (const Tlv::Node *params = root.find(0xA0)) {
            m.insert(QStringLiteral("available"), true);
            if (const Tlv::Node *http = params->find(0x81)) m.insert(QStringLiteral("httpParams"), hex(http->value));
        } else if (const Tlv::Node *err = root.find(0x81)) {
            const int code = intValue(err);
            m.insert(QStringLiteral("available"), false);
            m.insert(QStringLiteral("error"), code);
            m.insert(QStringLiteral("errorText"), code == 1 ? QStringLiteral("not available") : QStringLiteral("undefined error"));
        }
    }
    return m;
}

QString euiccResultText(quint32 tag, int code)
{
    QString op;
    switch (tag) {
    case 0x83: op = QStringLiteral("enable"); break;
    case 0x84: op = QStringLiteral("disable"); break;
    case 0x85: op = QStringLiteral("delete"); break;
    case 0xBF2D: return QStringLiteral("list profiles");
    case 0xA6: case 0x86: return QStringLiteral("get RAT");
    case 0x87: op = QStringLiteral("configure immediate enable"); break;
    case 0xA8: op = QStringLiteral("add eIM"); break;
    case 0x89: op = QStringLiteral("delete eIM"); break;
    case 0x8A: op = QStringLiteral("update eIM"); break;
    case 0xAB: return QStringLiteral("list eIMs");
    case 0x8C: op = QStringLiteral("rollback"); break;
    case 0x8D: op = QStringLiteral("set fallback attribute"); break;
    case 0x8E: op = QStringLiteral("unset fallback attribute"); break;
    case 0x02: op = QStringLiteral("processing terminated"); break;
    case 0xBF65: op = QStringLiteral("set default SM-DP+"); break;
    default: return Tlv::tagHex(tag);
    }
    if (code < 0) return op;
    if (code == 0 && tag != 0x02) return op + QStringLiteral(": ok");
    static const QMap<int, QString> reasons{
        { 1, QStringLiteral("ICCID or AID not found") }, { 2, QStringLiteral("profile not in the expected state") },
        { 3, QStringLiteral("disallowed by policy") }, { 5, QStringLiteral("CAT busy") },
        { 7, QStringLiteral("command error") }, { 20, QStringLiteral("rollback not available") },
        { 21, QStringLiteral("returns from fallback") }, { 127, QStringLiteral("undefined error") }
    };
    if (tag == 0x02) {
        static const QMap<int, QString> terminated{ { 1, QStringLiteral("result size overflow") },
                                                    { 2, QStringLiteral("unknown or damaged command") },
                                                    { 3, QStringLiteral("interruption") } };
        return op + QStringLiteral(": ") + terminated.value(code, QStringLiteral("undefined error"));
    }
    return op + QStringLiteral(": ") + reasons.value(code, QStringLiteral("error %1").arg(code));
}

QVariantList decodeEuiccPackageResults(const QByteArray &es10Response, QString *error)
{
    QVariantList out;
    QList<Tlv::Node> nodes;
    if (!Tlv::parse(es10Response, &nodes) && error) *error = QStringLiteral("truncated response");
    for (const Tlv::Node &root : nodes) {
        if (root.tag != 0xBF2B) continue;
        if (const Tlv::Node *err = root.find(0x81); err && error)
            *error = QStringLiteral("notificationsListResultError %1").arg(intValue(err));
        const Tlv::Node *list = root.find(0xA2);
        if (!list) continue;
        for (const Tlv::Node *epr : list->findAll(0xBF51)) {
            if (epr->children.isEmpty()) continue;
            const Tlv::Node &choice = epr->children.first();
            QVariantMap m;
            const Tlv::Node *data = choice.tag == 0xA2 ? &choice : choice.find(0x30);
            if (!data) continue;
            m.insert(QStringLiteral("eimId"), utf8(data->find(0x80)));
            if (const Tlv::Node *counter = data->find(0x81)) m.insert(QStringLiteral("counterValue"), intValue(counter));
            if (const Tlv::Node *tid = data->find(0x82)) m.insert(QStringLiteral("eimTransactionId"), hex(tid->value));
            if (choice.tag == 0xA0) {
                m.insert(QStringLiteral("kind"), QStringLiteral("result"));
                m.insert(QStringLiteral("seqNumber"), intValue(data->find(0x83)));
                QStringList results;
                if (const Tlv::Node *seq = data->find(0x30))
                    for (const Tlv::Node &r : seq->children)
                        results << euiccResultText(r.tag, r.constructed ? -1 : intValue(&r));
                m.insert(QStringLiteral("results"), results);
            } else {
                const bool signedError = choice.tag == 0xA1;
                m.insert(QStringLiteral("kind"), signedError ? QStringLiteral("error") : QStringLiteral("unsignedError"));
                const int code = intValue(data->find(signedError ? 0x02 : 0x8F), 127);
                m.insert(QStringLiteral("errorCode"), code);
                m.insert(QStringLiteral("errorText"), packageErrorText(code));
            }
            out << m;
        }
    }
    return out;
}

QByteArray profileDownloadTrigger(const QString &code, bool smds)
{
    QByteArray data;
    if (smds) {
        data = encodeTlv(0xA2, code.isEmpty() ? QByteArray() : encodeTlv(0x80, code.toUtf8()));
    } else if (code.isEmpty()) {
        data = encodeTlv(0x81, {});
    } else {
        QString ac = code.trimmed();
        if (ac.startsWith(QLatin1String("LPA:"), Qt::CaseInsensitive)) ac = ac.mid(4);
        data = encodeTlv(0x80, ac.toUtf8());
    }
    // profileDownloadData [0] EXPLICIT ProfileDownloadData
    return encodeTlv(0xBF54, encodeTlv(0xA0, data));
}

QByteArray eimPackageJson(const QByteArray &der)
{
    const quint32 tag = es10Tag(der);
    const QString field = tag == 0xBF51 ? QStringLiteral("euiccPackageRequest")
                          : tag == 0xBF52 ? QStringLiteral("ipaEuiccDataRequest")
                                          : QStringLiteral("profileDownloadTriggerRequest");
    const QJsonObject json{
        { QStringLiteral("header"),
          QJsonObject{ { QStringLiteral("functionExecutionStatus"),
                         QJsonObject{ { QStringLiteral("status"), QStringLiteral("Executed-Success") } } } } },
        { field, QString::fromLatin1(der.toBase64()) }
    };
    return QJsonDocument(json).toJson(QJsonDocument::Compact);
}

QVariantMap decodeProfileInstallationResult(const Tlv::Node &pir)
{
    QVariantMap m;
    const Tlv::Node *data = pir.find(0xBF27);
    if (!data) return m;
    if (const Tlv::Node *meta = data->find(0xBF2F))
        if (const Tlv::Node *iccid = meta->find(0x5A)) m.insert(QStringLiteral("iccid"), decodeIccid(iccid->value));
    const Tlv::Node *finalResult = data->find(0xA2);
    if (!finalResult) return m;
    if (const Tlv::Node *success = finalResult->find(0xA0)) {
        m.insert(QStringLiteral("ok"), true);
        if (const Tlv::Node *aid = success->find(0x4F)) m.insert(QStringLiteral("aid"), hex(aid->value));
    } else if (const Tlv::Node *failure = finalResult->find(0xA1)) {
        const int reason = intValue(failure->find(0x81));
        m.insert(QStringLiteral("ok"), false);
        m.insert(QStringLiteral("bppCommandId"), intValue(failure->find(0x80)));
        m.insert(QStringLiteral("errorReason"), reason);
        m.insert(QStringLiteral("errorText"), installErrorText(reason));
    }
    return m;
}

QVariantMap decodeEimPackageResult(const QByteArray &der)
{
    QVariantMap m;
    QList<Tlv::Node> nodes;
    Tlv::parse(der, &nodes);
    if (nodes.isEmpty()) return m;
    const Tlv::Node &root = nodes.first();
    switch (root.tag) {
    case 0xBF54: {
        m.insert(QStringLiteral("type"), QStringLiteral("profileDownloadTriggerResult"));
        if (const Tlv::Node *pir = root.find(0xBF37)) {
            m.insert(decodeProfileInstallationResult(*pir));
        } else if (const Tlv::Node *err = root.find(0x30)) {
            m.insert(QStringLiteral("ok"), false);
            const QString response = utf8(err->find(0x04));
            const int reason = intValue(err->find(0x80));
            m.insert(QStringLiteral("errorReason"), reason);
            m.insert(QStringLiteral("errorText"), !response.isEmpty() ? response
                                                   : reason == 104 ? QStringLiteral("eCall active")
                                                                   : QStringLiteral("undefined error"));
        }
        break;
    }
    case 0xBF51: {
        m.insert(QStringLiteral("type"), QStringLiteral("euiccPackageResult"));
        const QVariantList results = decodeEuiccPackageResults(encodeTlv(0xBF2B, encodeTlv(0xA2, der)));
        if (!results.isEmpty()) m.insert(results.first().toMap());
        m.insert(QStringLiteral("ok"), m.value(QStringLiteral("kind")) == QLatin1String("result"));
        break;
    }
    case 0xBF52:
        m.insert(QStringLiteral("type"), QStringLiteral("ipaEuiccDataResponse"));
        m.insert(QStringLiteral("ok"), root.find(0xA0) != nullptr);
        break;
    case 0x80:
        m.insert(QStringLiteral("type"), QStringLiteral("eimPackageError"));
        m.insert(QStringLiteral("ok"), false);
        m.insert(QStringLiteral("errorReason"), intValue(&root));
        break;
    default:
        m.insert(QStringLiteral("type"), Tlv::tagHex(root.tag));
        break;
    }
    return m;
}

Apdu parseApdu(const QByteArray &bytes)
{
    Apdu a;
    const int n = bytes.size();
    if (n < 4) return a;
    a.cla = quint8(bytes.at(0));
    a.ins = quint8(bytes.at(1));
    a.p1 = quint8(bytes.at(2));
    a.p2 = quint8(bytes.at(3));
    if (n == 4) {                       // case 1
        a.valid = true;
    } else if (n == 5) {                // case 2
        a.le = quint8(bytes.at(4));
        a.valid = true;
    } else {
        const int lc = quint8(bytes.at(4));
        if (lc == 0) return a;          // extended length: not carried over AT
        if (n == 5 + lc) {              // case 3
            a.data = bytes.mid(5, lc);
            a.valid = true;
        } else if (n == 6 + lc) {       // case 4
            a.data = bytes.mid(5, lc);
            a.le = quint8(bytes.at(n - 1));
            a.valid = true;
        }
    }
    return a;
}

int claChannel(quint8 cla)
{
    return (cla & 0x40) ? 4 + (cla & 0x0F) : (cla & 0x03);
}

quint8 claWithChannel(quint8 cla, int channel)
{
    const bool further = cla & 0x40;
    // Secure messaging: b4b3 in the first interindustry class, b6 in the
    // further one, which has only "SM, header not processed" (b4b3 = 10).
    const bool sm = further ? (cla & 0x20) : (cla & 0x0C);
    if (channel <= 3) {
        // First interindustry: b8 proprietary, b5 chaining, b4b3 secure messaging.
        const quint8 keep = further ? quint8((cla & 0x90) | (sm ? 0x08 : 0)) : quint8(cla & 0x9C);
        return quint8(keep | (channel & 0x03));
    }
    // Further interindustry: b8 proprietary, b7 set, b6 secure messaging, b5 chaining.
    const quint8 keep = further ? quint8(cla & 0xB0) : quint8((cla & 0x90) | (sm ? 0x20 : 0));
    return quint8(keep | 0x40 | ((channel - 4) & 0x0F));
}

bool tlvHeader(const QByteArray &data, quint32 *tag, int *headerSize, qint64 *valueSize)
{
    const int n = data.size();
    int i = 0;
    if (n < 2) return false;
    quint32 t = quint8(data.at(i++));
    if ((t & 0x1F) == 0x1F) {
        for (int guard = 0;; ++guard) {
            if (i >= n || guard > 2) return false;
            const quint8 b = quint8(data.at(i++));
            t = (t << 8) | b;
            if (!(b & 0x80)) break;
        }
    }
    if (i >= n) return false;
    qint64 len = quint8(data.at(i++));
    if (len & 0x80) {
        const int count = int(len & 0x7F);
        if (count < 1 || count > 3 || i + count > n) return false;
        len = 0;
        for (int k = 0; k < count; ++k) len = (len << 8) | quint8(data.at(i++));
    }
    if (tag) *tag = t;
    if (headerSize) *headerSize = i;
    if (valueSize) *valueSize = len;
    return true;
}

quint32 es10Tag(const QByteArray &data)
{
    // The tag alone: a first STORE DATA block may end right after it.
    if (data.isEmpty()) return 0;
    quint32 tag = quint8(data.at(0));
    if ((tag & 0x1F) != 0x1F) return tag;
    for (int i = 1; i < data.size() && i <= 3; ++i) {
        const quint8 b = quint8(data.at(i));
        tag = (tag << 8) | b;
        if (!(b & 0x80)) return tag;
    }
    return 0;
}

QString es10Name(quint32 tag)
{
    switch (tag) {
    case 0xBF20: return QStringLiteral("GetEuiccInfo1");
    case 0xBF21: return QStringLiteral("PrepareDownload");
    case 0xBF22: return QStringLiteral("GetEuiccInfo2");
    case 0xBF23: return QStringLiteral("InitialiseSecureChannel");
    case 0xBF24: return QStringLiteral("ConfigureISDP");
    case 0xBF25: return QStringLiteral("StoreMetadata");
    case 0xBF26: return QStringLiteral("ReplaceSessionKeys");
    case 0xBF28: return QStringLiteral("ListNotification");
    case 0xBF29: return QStringLiteral("SetNickname");
    case 0xBF2A: return QStringLiteral("UpdateMetadata");
    case 0xBF2B: return QStringLiteral("RetrieveNotificationsList");
    case 0xBF2D: return QStringLiteral("GetProfilesInfo");
    case 0xBF2E: return QStringLiteral("GetEuiccChallenge");
    case 0xBF30: return QStringLiteral("RemoveNotificationFromList");
    case 0xBF31: return QStringLiteral("EnableProfile");
    case 0xBF32: return QStringLiteral("DisableProfile");
    case 0xBF33: return QStringLiteral("DeleteProfile");
    case 0xBF34: return QStringLiteral("eUICCMemoryReset");
    case 0xBF35: return QStringLiteral("LoadCRL");
    case 0xBF36: return QStringLiteral("LoadBoundProfilePackage");
    case 0xBF38: return QStringLiteral("AuthenticateServer");
    case 0xBF3C: return QStringLiteral("GetEuiccConfiguredAddresses");
    case 0xBF3E: return QStringLiteral("GetEID");
    case 0xBF3F: return QStringLiteral("SetDefaultDpAddress");
    case 0xBF41: return QStringLiteral("CancelSession");
    case 0xBF42: return QStringLiteral("LpaeActivation/IpaeActivation");
    case 0xBF43: return QStringLiteral("GetRAT");
    case 0xBF51: return QStringLiteral("LoadEuiccPackage");
    case 0xBF52: return QStringLiteral("GetIpaEuiccData");
    case 0xBF54: return QStringLiteral("ProfileDownloadTrigger");
    case 0xBF55: return QStringLiteral("GetEimConfigurationData");
    case 0xBF56: return QStringLiteral("GetCerts");
    case 0xBF57: return QStringLiteral("AddInitialEim");
    case 0xBF58: return QStringLiteral("ProfileRollback");
    case 0xBF59: return QStringLiteral("ConfigureImmediateProfileEnabling");
    case 0xBF5A: return QStringLiteral("ImmediateEnable");
    case 0xBF5B: return QStringLiteral("EnableEmergencyProfile");
    case 0xBF5C: return QStringLiteral("DisableEmergencyProfile");
    case 0xBF5D: return QStringLiteral("ExecuteFallbackMechanism");
    case 0xBF5E: return QStringLiteral("ReturnFromFallback");
    case 0xBF5F: return QStringLiteral("GetConnectivityParameters");
    case 0xBF64: return QStringLiteral("eUICCMemoryReset (SGP.32)");
    case 0xBF65: return QStringLiteral("SetDefaultDpAddress (SGP.32)");
    default: return tag ? Tlv::tagHex(tag) : QStringLiteral("?");
    }
}

bool es10IsRead(quint32 tag)
{
    switch (tag) {
    case 0xBF20: case 0xBF22: case 0xBF28: case 0xBF2B: case 0xBF2D:
    case 0xBF3C: case 0xBF3E: case 0xBF43:
    case 0xBF52: case 0xBF55: case 0xBF56: case 0xBF5F:
        return true;
    default:
        return false;
    }
}

} // namespace Euicc
