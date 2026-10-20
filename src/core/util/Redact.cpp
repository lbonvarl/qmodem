#include "util/Redact.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace Redact {

namespace {

const QString kMask = QString(4, QChar(0x2022));

// Splits "a,\"b,c\",d" on the commas outside quotes, keeping the raw tokens.
QStringList splitFields(const QString &s)
{
    QStringList out;
    QString cur;
    bool quoted = false;
    for (const QChar c : s) {
        if (c == u'"') quoted = !quoted;
        if (c == u',' && !quoted) {
            out << cur;
            cur.clear();
        } else {
            cur += c;
        }
    }
    out << cur;
    return out;
}

// A cell id, TAC or LAC: 4 to 8 hex digits (not the "-" placeholders), quoted or not.
bool isHexId(const QString &token, bool quotedOnly)
{
    QString t = token.trimmed();
    const bool quoted = t.size() >= 2 && t.startsWith(u'"') && t.endsWith(u'"');
    if (quoted) t = t.mid(1, t.size() - 2);
    else if (quotedOnly) return false;
    static const QRegularExpression hex(QStringLiteral("^[0-9A-Fa-f]{4,8}$"));
    return hex.match(t).hasMatch();
}

QString maskToken(const QString &token)
{
    const QString t = token.trimmed();
    const QString lead = token.left(token.indexOf(t));
    return lead + (t.startsWith(u'"') ? QLatin1Char('"') + kMask + QLatin1Char('"') : kMask);
}

// Field positions (0-based after the colon) of the cell identity and the TAC/LAC.
QSet<int> identityFields(const QString &prefix, const QStringList &f)
{
    if (prefix == QLatin1String("%XMONITOR")) return { 4, 7 };            // tac, cell id
    if (prefix == QLatin1String("%NCELLMEAS")) return { 1, 3 };           // cell id, tac
    if (prefix == QLatin1String("+QENG") && f.value(0).trimmed() == QLatin1String("\"servingcell\"")) {
        static const QHash<QString, QSet<int>> byRat = {
            { QStringLiteral("LTE"), { 6, 12 } },  { QStringLiteral("WCDMA"), { 5, 6 } },
            { QStringLiteral("GSM"), { 5, 6 } },   { QStringLiteral("NR5G-SA"), { 6, 8 } },
        };
        QString rat = f.value(2).trimmed();
        rat.remove(u'"');
        return byRat.value(rat);
    }
    if (prefix == QLatin1String("^SMONI")) {
        const QString rat = f.value(0).trimmed();
        if (rat == QLatin1String("4G")) return { 8, 9 };                  // tac, cid
        if (rat == QLatin1String("3G")) return { 7, 8 };                  // lac, cid
        if (rat == QLatin1String("2G")) return { 5, 6 };
    }
    return {};
}

QString maskCellFields(const QString &line)
{
    static const QRegularExpression head(QStringLiteral("^(\\s*(\\+CEREG|\\+CGREG|\\+CREG|%XMONITOR|%NCELLMEAS|\\+QENG|\\^SMONI):\\s*)(.*)$"));
    const QRegularExpressionMatch m = head.match(line);
    if (!m.hasMatch()) return line;
    const QString prefix = m.captured(2);
    QStringList f = splitFields(m.captured(3));
    if (prefix.endsWith(QLatin1String("REG"))) {
        // [<n>,]<stat>,"<tac|lac>",["<rac>",]"<ci>"…: the first two quoted ids, not the
        // quoted 8-bit timers of the extended forms after them.
        int seen = 0;
        for (QString &t : f) {
            if (seen < 2 && isHexId(t, true)) {
                t = maskToken(t);
                ++seen;
            }
        }
    } else {
        for (int i : identityFields(prefix, f))
            if (i < f.size() && isHexId(f.at(i), false)) f[i] = maskToken(f.at(i));
    }
    return m.captured(1) + f.join(u',');
}

// First octet kept, as AppContext::redact("ip"); unassigned (all-zero) addresses stay.
QString maskDotted(const QString &s, const QRegularExpression &re)
{
    QString out;
    qsizetype last = 0;
    auto it = re.globalMatch(s);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        out += s.mid(last, m.capturedStart() - last);
        const QString addr = m.captured();
        const QStringList octets = addr.split(u'.');
        const bool zero = std::all_of(octets.cbegin(), octets.cend(), [](const QString &o) { return o == QLatin1String("0"); });
        out += zero ? addr : octets.first() + QStringLiteral(".•.•.•");
        last = m.capturedEnd();
    }
    return out + s.mid(last);
}

} // namespace

QString text(const QString &s)
{
    static const QRegularExpression longDigits(QStringLiteral("\\b(\\d{4})\\d{8,28}F?\\b"));
    static const QRegularExpression hexId(QStringLiteral("\\b(89[0-9A-F]{2})[0-9A-F]{15,28}\\b"));
    static const QRegularExpression coords(QStringLiteral("(-?\\d{1,3}\\.\\d{3})\\d+"));
    // !GSTATUS? "TAC:   1A2B (6699)", "Cell ID:  01A2B301 (27439873)".
    static const QRegularExpression statusId(QStringLiteral("\\b(TAC|LAC|RAC|Cell ID|CID):(\\s+)[0-9A-Fa-f]+(?:\\s+\\(\\d+\\))?"));
    // !LTEINFO? serving row: EARFCN MCC MNC TAC CID Bd …
    static const QRegularExpression lteinfo(QStringLiteral("^(\\s+\\d+\\s+\\d{3}\\s+\\d{2,3}\\s+)\\d+(\\s+)[0-9A-Fa-f]{6,8}(?=\\s+\\d+\\s+\\d+\\s+\\d+\\s)"),
                                            QRegularExpression::MultilineOption);
    // The event log's "Cell change: PCI 114 (CI 01A2B301) → …".
    static const QRegularExpression cellChange(QStringLiteral("\\bCI [0-9A-Fa-f]{5,8}\\b"));
    // Dotted decimal runs of 4 to 16 octets (IPv4, IPv4 + mask, 3GPP IPv6): canonical octets only,
    // which leaves versions such as 02.37.06.05 alone.
    static const QRegularExpression dotted(QStringLiteral(
        "(?<![\\w.])(?:(?:25[0-5]|2[0-4]\\d|1\\d\\d|[1-9]?\\d)\\.){3,15}(?:25[0-5]|2[0-4]\\d|1\\d\\d|[1-9]?\\d)(?!\\w)(?!\\.\\d)"));
    // Colon IPv6: the full form or any "::" form, so clock times (12:34:56) and MACs stay.
    static const QRegularExpression colon(QStringLiteral(
        "(?<![\\w:])(?:(?:[0-9A-Fa-f]{1,4}:){7}[0-9A-Fa-f]{1,4}"
        "|(?:[0-9A-Fa-f]{1,4}(?::[0-9A-Fa-f]{1,4}){0,6})?::(?:[0-9A-Fa-f]{1,4}(?::[0-9A-Fa-f]{1,4}){0,6})?)(?![\\w:])"));

    QStringList lines = s.split(u'\n');
    for (QString &l : lines) l = maskCellFields(l);
    QString out = lines.join(u'\n');
    out.replace(statusId, QStringLiteral("\\1:\\2") + kMask);
    out.replace(lteinfo, QStringLiteral("\\1") + kMask + QStringLiteral("\\2") + kMask);
    out.replace(cellChange, QStringLiteral("CI ") + kMask);
    out.replace(hexId, QStringLiteral("\\1••••••••"));
    out.replace(longDigits, QStringLiteral("\\1••••••••"));
    out = maskDotted(out, dotted);
    out.replace(colon, kMask + QLatin1Char(':') + kMask);
    out.replace(coords, QStringLiteral("••.•••"));
    return out;
}

} // namespace Redact
