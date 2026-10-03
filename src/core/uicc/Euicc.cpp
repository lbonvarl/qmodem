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

} // namespace Euicc
