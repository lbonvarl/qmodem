#include "esim/Ndxml.h"

#include "uicc/Euicc.h"

#include <QRegularExpression>
#include <QXmlStreamReader>

namespace Ndxml {

QVariantMap Record::toMap() const
{
    QVariantMap m{ { QStringLiteral("element"), element } };
    QVariantMap attrs;
    for (auto it = attributes.cbegin(); it != attributes.cend(); ++it) attrs.insert(it.key(), it.value());
    if (!attrs.isEmpty()) m.insert(QStringLiteral("attributes"), attrs);
    if (!content.isEmpty()) m.insert(QStringLiteral("content"), content);
    if (fromStderr) m.insert(QStringLiteral("stderr"), true);
    return m;
}

namespace {

QMap<QString, QString> parseAttributes(const QString &startTag)
{
    static const QRegularExpression re(QStringLiteral("([A-Za-z_][\\w:.-]*)=\"([^\"]*)\""));
    QMap<QString, QString> attrs;
    for (auto it = re.globalMatch(startTag); it.hasNext();) {
        const auto m = it.next();
        attrs.insert(m.captured(1), unescape(m.captured(2)));
    }
    return attrs;
}

// Index just past the element's end tag, counting nested elements of the
// same name; -1 while the end tag has not arrived.
qsizetype elementEnd(const QString &buffer, const QString &name, qsizetype from)
{
    const QString open = u'<' + name;
    const QString close = QStringLiteral("</") + name + u'>';
    int depth = 1;
    qsizetype pos = from;
    while (depth > 0) {
        const qsizetype c = buffer.indexOf(close, pos);
        if (c < 0) return -1;
        qsizetype o = buffer.indexOf(open, pos);
        while (o >= 0 && o < c) {
            const QChar next = o + open.size() < buffer.size() ? buffer.at(o + open.size()) : QChar();
            if (next == u'>' || next == u' ') {
                const qsizetype gt = buffer.indexOf(u'>', o);
                if (gt > 0 && buffer.at(gt - 1) != u'/') ++depth;
            }
            o = buffer.indexOf(open, o + 1);
        }
        --depth;
        pos = c + close.size();
    }
    return pos;
}

} // namespace

QList<Record> Reader::feed(const QByteArray &bytes)
{
    m_buffer += m_decoder.decode(bytes);
    QList<Record> out;
    static const QRegularExpression nameRe(QStringLiteral("^<([A-Za-z][\\w-]*)"));
    for (;;) {
        qsizetype start = 0;
        while (start < m_buffer.size() && m_buffer.at(start).isSpace()) ++start;
        if (start) m_buffer.remove(0, start);
        if (m_buffer.isEmpty()) break;

        const auto m = nameRe.match(m_buffer);
        if (!m_buffer.startsWith(u'<') || (!m.hasMatch() && m_buffer.size() > 1)) {
            const qsizetype nl = m_buffer.indexOf(u'\n');
            if (nl < 0) break; // a partial line: maybe a prompt
            Record r;
            r.element = QStringLiteral("text");
            r.content = m_buffer.left(nl).trimmed();
            r.fromStderr = m_stderr;
            m_buffer.remove(0, nl + 1);
            if (!r.content.isEmpty()) out << r;
            continue;
        }
        if (!m.hasMatch()) break;
        const qsizetype gt = m_buffer.indexOf(u'>');
        if (gt < 0) break;
        Record r;
        r.element = m.captured(1);
        r.fromStderr = m_stderr;
        const QString startTag = m_buffer.left(gt + 1);
        r.attributes = parseAttributes(startTag);
        if (startTag.endsWith(QLatin1String("/>"))) {
            m_buffer.remove(0, gt + 1);
            out << r;
            continue;
        }
        const qsizetype end = elementEnd(m_buffer, r.element, gt + 1);
        if (end < 0) break;
        r.content = m_buffer.mid(gt + 1, end - (gt + 1) - (r.element.size() + 3));
        m_buffer.remove(0, end);
        out << r;
    }
    return out;
}

QList<Record> Reader::finish()
{
    QList<Record> out = feed(QByteArray("\n"));
    const QString rest = m_buffer.trimmed();
    if (!rest.isEmpty()) {
        Record r;
        r.element = QStringLiteral("text");
        r.content = rest;
        r.fromStderr = m_stderr;
        out << r;
    }
    m_buffer.clear();
    return out;
}

QString Reader::pendingText() const
{
    return m_buffer.startsWith(u'<') ? QString() : m_buffer;
}

void Reader::dropPendingText()
{
    if (!m_buffer.startsWith(u'<')) m_buffer.clear();
}

QString unescape(const QString &text)
{
    if (!text.contains(u'&')) return text;
    QString out;
    out.reserve(text.size());
    for (qsizetype i = 0; i < text.size(); ++i) {
        if (text.at(i) != u'&') {
            out += text.at(i);
            continue;
        }
        const qsizetype semi = text.indexOf(u';', i);
        if (semi < 0 || semi - i > 10) {
            out += text.at(i);
            continue;
        }
        const QString entity = text.mid(i + 1, semi - i - 1);
        if (entity == QLatin1String("amp")) out += u'&';
        else if (entity == QLatin1String("lt")) out += u'<';
        else if (entity == QLatin1String("gt")) out += u'>';
        else if (entity == QLatin1String("quot")) out += u'"';
        else if (entity == QLatin1String("apos")) out += u'\'';
        else if (entity.startsWith(u'#')) {
            bool ok = false;
            const uint code = entity.startsWith(QLatin1String("#x")) ? entity.mid(2).toUInt(&ok, 16) : entity.mid(1).toUInt(&ok);
            if (!ok) {
                out += text.mid(i, semi - i + 1);
            } else {
                const char32_t c = code;
                out += QString::fromUcs4(&c, 1);
            }
        } else {
            out += text.mid(i, semi - i + 1);
        }
        i = semi;
    }
    return out;
}

namespace {

QVariant readElement(QXmlStreamReader &r)
{
    QVariantMap children;
    QString text;
    int childCount = 0;
    while (!r.atEnd()) {
        r.readNext();
        if (r.isStartElement()) {
            const QString name = r.name().toString();
            const QVariant v = readElement(r);
            ++childCount;
            if (children.contains(name)) {
                QVariant &slot = children[name];
                QVariantList l = slot.typeId() == QMetaType::QVariantList ? slot.toList() : QVariantList{ slot };
                l << v;
                slot = l;
            } else {
                children.insert(name, v);
            }
        } else if (r.isCharacters()) {
            text += r.text();
        } else if (r.isEndElement()) {
            break;
        }
    }
    if (children.isEmpty()) return text.trimmed();
    if (childCount == 1 && text.trimmed().isEmpty()) {
        const QVariant only = children.first();
        if (only.typeId() == QMetaType::QString && only.toString().isEmpty()) return children.firstKey();
    }
    return children;
}

int number(const QVariant &v, const QMap<QString, int> &names, int fallback = -1)
{
    const QString s = v.toString();
    bool ok = false;
    const int n = s.toInt(&ok);
    if (ok) return n;
    return names.value(s, fallback);
}

QString text(const QVariant &v)
{
    return v.typeId() == QMetaType::QString ? v.toString() : QString();
}

} // namespace

QVariant xer(const QString &xml)
{
    QXmlStreamReader r(QStringLiteral("<qmodem>") + xml + QStringLiteral("</qmodem>"));
    while (!r.atEnd() && !r.isStartElement()) r.readNext();
    if (r.atEnd()) return {};
    const QVariant v = readElement(r);
    if (r.hasError()) return {};
    return v;
}

QVariantList list(const QVariant &value)
{
    if (!value.isValid()) return {};
    return value.typeId() == QMetaType::QVariantList ? value.toList() : QVariantList{ value };
}

QVariantMap profile(const QVariant &profileInfo)
{
    const QVariantMap p = profileInfo.toMap();
    QVariantMap m;
    m.insert(QStringLiteral("iccid"), text(p.value(QStringLiteral("iccid"))));
    m.insert(QStringLiteral("isdpAid"), text(p.value(QStringLiteral("isdpAid"))));
    const int state = number(p.value(QStringLiteral("profileState")),
                             { { QStringLiteral("disabled"), 0 }, { QStringLiteral("enabled"), 1 } });
    m.insert(QStringLiteral("state"), state);
    m.insert(QStringLiteral("stateText"), Euicc::profileStateText(state));
    m.insert(QStringLiteral("enabled"), state == 1);
    m.insert(QStringLiteral("nickname"), text(p.value(QStringLiteral("profileNickname"))));
    m.insert(QStringLiteral("provider"), text(p.value(QStringLiteral("serviceProviderName"))));
    m.insert(QStringLiteral("name"), text(p.value(QStringLiteral("profileName"))));
    if (p.contains(QStringLiteral("profileClass"))) {
        const int cls = number(p.value(QStringLiteral("profileClass")),
                               { { QStringLiteral("test"), 0 }, { QStringLiteral("provisioning"), 1 },
                                 { QStringLiteral("operational"), 2 } });
        m.insert(QStringLiteral("class"), cls);
        m.insert(QStringLiteral("classText"), Euicc::profileClassText(cls));
    }
    if (p.contains(QStringLiteral("iconType"))) m.insert(QStringLiteral("iconType"), p.value(QStringLiteral("iconType")).toString());
    if (p.contains(QStringLiteral("icon"))) m.insert(QStringLiteral("icon"), text(p.value(QStringLiteral("icon"))));
    if (p.contains(QStringLiteral("profilePolicyRules"))) m.insert(QStringLiteral("policyRules"), text(p.value(QStringLiteral("profilePolicyRules"))));
    if (p.contains(QStringLiteral("fallbackAttribute")))
        m.insert(QStringLiteral("fallback"), p.value(QStringLiteral("fallbackAttribute")).toString() == QLatin1String("true"));
    return m;
}

QVariantList profiles(const QList<Record> &records)
{
    QVariantList out;
    for (const Record &r : records) {
        if (r.element != QLatin1String("data") || !r.content.contains(QLatin1String("<ProfileInfo"))) continue;
        out << profile(xer(r.content).toMap().value(QStringLiteral("ProfileInfo")));
    }
    return out;
}

QVariantMap configuredAddresses(const QList<Record> &records)
{
    QVariantMap m;
    for (const Record &r : records) {
        if (r.element != QLatin1String("data")) continue;
        const QString line = r.content.trimmed();
        if (line.startsWith(QLatin1String("Default SM-DP+:"))) m.insert(QStringLiteral("defaultDp"), line.section(u':', 1).trimmed());
        else if (line.startsWith(QLatin1String("Root DS:"))) m.insert(QStringLiteral("rootDs"), line.section(u':', 1).trimmed());
    }
    return m;
}

QVariantMap euiccInfo(const QList<Record> &records)
{
    QVariantMap m;
    for (const Record &r : records) {
        if (r.element != QLatin1String("data")) continue;
        const QVariantMap v = xer(r.content).toMap();
        for (const char *key : { "EUICCInfo1", "EUICCInfo2" })
            if (v.contains(QLatin1String(key))) m.insert(QLatin1String(key), v.value(QLatin1String(key)));
    }
    return m;
}

QVariantList events(const QList<Record> &records)
{
    QVariantList out;
    for (const Record &r : records) {
        if (r.element != QLatin1String("data") || r.attribute(QStringLiteral("index")).isEmpty()) continue;
        const QString line = r.content.trimmed();
        const qsizetype colon = line.indexOf(u':');
        if (colon <= 0 || line.contains(u'<')) continue;
        out << QVariantMap{ { QStringLiteral("index"), r.attribute(QStringLiteral("index")).toInt() },
                            { QStringLiteral("eventId"), line.left(colon) },
                            { QStringLiteral("server"), line.mid(colon + 1).trimmed() } };
    }
    return out;
}

QVariantMap decode(const QString &command, const QList<Record> &records)
{
    QVariantMap m;
    if (command == QLatin1String("getEid")) {
        for (const Record &r : records)
            if (r.element == QLatin1String("data")) m.insert(QStringLiteral("eid"), r.content.trimmed());
    } else if (command == QLatin1String("listProfiles")) {
        m.insert(QStringLiteral("profiles"), profiles(records));
    } else if (command == QLatin1String("config")) {
        m.insert(QStringLiteral("addresses"), configuredAddresses(records));
    } else if (command == QLatin1String("info")) {
        m.insert(QStringLiteral("info"), euiccInfo(records));
    } else if (command == QLatin1String("rat")) {
        for (const Record &r : records)
            if (r.element == QLatin1String("data")) m.insert(QStringLiteral("rat"), xer(r.content));
    } else if (command == QLatin1String("discover")) {
        m.insert(QStringLiteral("events"), events(records));
    }
    return m;
}

} // namespace Ndxml
