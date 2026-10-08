#include "uicc/Euicc.h"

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
    if (channel < 0 || channel > 3 || apdu.size() < 2) return {};
    bool ok = false;
    const int cla = apdu.left(2).toInt(&ok, 16);
    if (!ok) return {};
    return QStringLiteral("%1").arg((cla & 0xFC) | channel, 2, 16, QLatin1Char('0')).toUpper() + apdu.mid(2);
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
    if (channel <= 3) {
        // First interindustry: b8 proprietary, b5 chaining, b4b3 secure messaging.
        const quint8 keep = further ? quint8(cla & 0x90) : quint8(cla & 0x9C);
        return quint8(keep | (channel & 0x03));
    }
    // Further interindustry: b8 proprietary, b7 set, b6 secure messaging, b5 chaining.
    const quint8 keep = further ? quint8(cla & 0xB0) : quint8(cla & 0x90);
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
    case 0xBF42: return QStringLiteral("LpaeActivation");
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
