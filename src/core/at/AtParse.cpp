#include "at/AtParse.h"

#include <QRegularExpression>

namespace AtParse {

QStringList splitChain(const QString &command)
{
    // "AT+A?;+B=1" is two commands; a ';' inside a quoted string is not a separator.
    QStringList parts;
    QString current;
    bool quoted = false;
    for (const QChar c : command) {
        if (c == u'"') quoted = !quoted;
        if (c == u';' && !quoted) {
            parts << current.trimmed();
            current.clear();
        } else {
            current += c;
        }
    }
    parts << current.trimmed();
    QStringList out;
    for (QString &p : parts) {
        if (p.isEmpty()) continue;
        if (!out.isEmpty() && !p.startsWith(QLatin1String("AT"), Qt::CaseInsensitive)) p.prepend(QStringLiteral("AT"));
        out << p;
    }
    return out;
}

QString prefixOf(const QString &line)
{
    if (line.isEmpty()) return {};
    const QChar first = line.at(0);
    if (first != u'+' && first != u'$' && first != u'^' && first != u'!' && first != u'%' && first != u'#') return {};
    const int colon = line.indexOf(u':');
    if (colon <= 1) return {};
    const QString prefix = line.left(colon);
    for (int i = 1; i < prefix.size(); ++i) {
        const QChar c = prefix.at(i);
        if (!c.isLetterOrNumber() && c != u'_') return {};
    }
    return prefix;
}

QStringList fields(const QString &line, QList<bool> *quoted)
{
    QString body = line;
    const QString prefix = prefixOf(line);
    if (!prefix.isEmpty()) body = line.mid(prefix.size() + 1);
    body = body.trimmed();

    QStringList out;
    QString current;
    bool inQuote = false;
    bool wasQuoted = false;
    for (int i = 0; i < body.size(); ++i) {
        const QChar c = body.at(i);
        if (inQuote) {
            if (c == u'"') inQuote = false;
            else current += c;
            continue;
        }
        if (c == u'"') {
            inQuote = true;
            wasQuoted = true;
            // Modules that print ", " between fields (Cinterion ^SISX) leave a space before the quote.
            if (current.trimmed().isEmpty()) current.clear();
            continue;
        }
        if (c == u',') {
            out << (wasQuoted ? current : current.trimmed());
            if (quoted) quoted->append(wasQuoted);
            current.clear();
            wasQuoted = false;
            continue;
        }
        current += c;
    }
    if (!body.isEmpty()) {
        out << (wasQuoted ? current : current.trimmed());
        if (quoted) quoted->append(wasQuoted);
    }
    return out;
}

QStringList fields(const QString &line)
{
    return fields(line, nullptr);
}

QStringList firstFields(const QStringList &lines, const QString &prefix, bool *found)
{
    for (const QString &l : lines) {
        if (prefixOf(l) == prefix) {
            if (found) *found = true;
            return fields(l);
        }
    }
    if (found) *found = false;
    return {};
}

QList<QStringList> allFields(const QStringList &lines, const QString &prefix)
{
    QList<QStringList> out;
    for (const QString &l : lines)
        if (prefixOf(l) == prefix) out << fields(l);
    return out;
}

QString responsePrefixFor(const QString &command)
{
    QString c = command.trimmed();
    if (c.size() < 3 || c.left(2).compare(QLatin1String("AT"), Qt::CaseInsensitive) != 0)
        return {};
    c = c.mid(2);
    if (c.isEmpty()) return {};
    const QChar lead = c.at(0);
    if (lead != u'+' && lead != u'$' && lead != u'^' && lead != u'!' && lead != u'%' && lead != u'#') return {};
    int end = 1;
    while (end < c.size() && (c.at(end).isLetterOrNumber() || c.at(end) == u'_')) ++end;
    return c.left(end).toUpper();
}

Final classifyFinal(const QString &line, int *code, QString *text)
{
    const QString l = line.trimmed();
    if (l == QLatin1String("OK")) return Final::Ok;
    if (l == QLatin1String("ERROR")) return Final::Error;
    if (l.startsWith(QLatin1String("CONNECT"))) return Final::Connect;
    if (l == QLatin1String("NO CARRIER")) return Final::NoCarrier;
    if (l == QLatin1String("BUSY")) return Final::Busy;
    if (l == QLatin1String("NO ANSWER")) return Final::NoAnswer;
    if (l == QLatin1String("NO DIALTONE")) return Final::NoDialtone;

    const bool cme = l.startsWith(QLatin1String("+CME ERROR:"));
    const bool cms = l.startsWith(QLatin1String("+CMS ERROR:"));
    if (cme || cms) {
        const QString rest = l.mid(11).trimmed();
        bool ok = false;
        const int n = rest.toInt(&ok);
        if (code) *code = ok ? n : -1;
        if (text) *text = ok ? QString() : rest;
        return cme ? Final::CmeError : Final::CmsError;
    }
    return Final::None;
}

int toInt(const QString &s, bool *ok, int base)
{
    bool good = false;
    const int v = s.trimmed().toInt(&good, base);
    if (ok) *ok = good;
    return good ? v : 0;
}

} // namespace AtParse
