#include "util/TomlLite.h"

#include <QFile>
#include <QStringList>

namespace TomlLite {
namespace {

QString stripComment(const QString &line)
{
    bool inBasic = false;
    bool inLiteral = false;
    for (int i = 0; i < line.size(); ++i) {
        const QChar c = line.at(i);
        if (inBasic) {
            if (c == u'\\') { ++i; continue; }
            if (c == u'"') inBasic = false;
        } else if (inLiteral) {
            if (c == u'\'') inLiteral = false;
        } else if (c == u'"') {
            inBasic = true;
        } else if (c == u'\'') {
            inLiteral = true;
        } else if (c == u'#') {
            return line.left(i);
        }
    }
    return line;
}

QString unescapeBasic(const QString &s)
{
    QString out;
    out.reserve(s.size());
    for (int i = 0; i < s.size(); ++i) {
        const QChar c = s.at(i);
        if (c != u'\\' || i + 1 >= s.size()) { out += c; continue; }
        const QChar n = s.at(++i);
        switch (n.unicode()) {
        case 'n': out += u'\n'; break;
        case 't': out += u'\t'; break;
        case 'r': out += u'\r'; break;
        case '"': out += u'"'; break;
        case '\\': out += u'\\'; break;
        case 'u':
        case 'U': {
            const int len = n == u'u' ? 4 : 8;
            bool ok = false;
            const uint code = s.mid(i + 1, len).toUInt(&ok, 16);
            if (ok) {
                out += QString::fromUcs4(reinterpret_cast<const char32_t *>(&code), 1);
                i += len;
            }
            break;
        }
        default: out += n; break;
        }
    }
    return out;
}

QVariant parseScalar(const QString &raw, bool *ok)
{
    const QString v = raw.trimmed();
    *ok = true;
    if (v.size() >= 2 && v.startsWith(u'"') && v.endsWith(u'"'))
        return unescapeBasic(v.mid(1, v.size() - 2));
    if (v.size() >= 2 && v.startsWith(u'\'') && v.endsWith(u'\''))
        return v.mid(1, v.size() - 2);
    if (v == QLatin1String("true")) return true;
    if (v == QLatin1String("false")) return false;

    QString num = v;
    num.remove(u'_');
    bool numOk = false;
    if (num.startsWith(QLatin1String("0x"))) {
        const qlonglong h = num.mid(2).toLongLong(&numOk, 16);
        if (numOk) return h;
    }
    const qlonglong i = num.toLongLong(&numOk);
    if (numOk) return i;
    const double d = num.toDouble(&numOk);
    if (numOk) return d;
    *ok = false;
    return {};
}

QStringList splitArrayItems(const QString &inner)
{
    QStringList items;
    QString current;
    bool inBasic = false;
    bool inLiteral = false;
    for (int i = 0; i < inner.size(); ++i) {
        const QChar c = inner.at(i);
        if (inBasic) {
            current += c;
            if (c == u'\\' && i + 1 < inner.size()) { current += inner.at(++i); continue; }
            if (c == u'"') inBasic = false;
            continue;
        }
        if (inLiteral) {
            current += c;
            if (c == u'\'') inLiteral = false;
            continue;
        }
        if (c == u'"') inBasic = true;
        else if (c == u'\'') inLiteral = true;
        if (c == u',') {
            if (!current.trimmed().isEmpty()) items << current.trimmed();
            current.clear();
            continue;
        }
        current += c;
    }
    if (!current.trimmed().isEmpty()) items << current.trimmed();
    return items;
}

QString unquoteKey(QString key)
{
    key = key.trimmed();
    if (key.size() >= 2 && ((key.startsWith(u'"') && key.endsWith(u'"'))
                            || (key.startsWith(u'\'') && key.endsWith(u'\''))))
        key = key.mid(1, key.size() - 2);
    return key;
}

} // namespace

Table parse(const QString &text)
{
    Table table;
    QString section;
    const QStringList lines = text.split(u'\n');
    for (const QString &rawLine : lines) {
        const QString line = stripComment(rawLine).trimmed();
        if (line.isEmpty()) continue;

        if (line.startsWith(u'[')) {
            if (line.startsWith(QLatin1String("[[")) || !line.endsWith(u']'))
                continue; // arrays of tables are out of scope
            section = line.mid(1, line.size() - 2).trimmed();
            continue;
        }

        const int eq = line.indexOf(u'=');
        if (eq <= 0) continue;
        const QString key = unquoteKey(line.left(eq));
        const QString value = line.mid(eq + 1).trimmed();
        const QString fullKey = section.isEmpty() ? key : section + u'.' + key;

        if (value.startsWith(u'[') && value.endsWith(u']')) {
            QVariantList list;
            const QStringList items = splitArrayItems(value.mid(1, value.size() - 2));
            for (const QString &item : items) {
                bool ok = false;
                const QVariant v = parseScalar(item, &ok);
                if (ok) list << v;
            }
            table.insert(fullKey, list);
            continue;
        }

        bool ok = false;
        const QVariant v = parseScalar(value, &ok);
        if (ok) table.insert(fullKey, v);
    }
    return table;
}

Table parseFile(const QString &path, bool *ok)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        if (ok) *ok = false;
        return {};
    }
    if (ok) *ok = true;
    return parse(QString::fromUtf8(f.readAll()));
}

} // namespace TomlLite
