#include "library/CommandLibrary.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>

CommandLibrary::CommandLibrary(QObject *parent)
    : QObject(parent)
{
}

int CommandLibrary::riskLevel(const QString &risk)
{
    if (risk == QLatin1String("!")) return Dangerous;
    if (risk == QLatin1String("W")) return Write;
    return Read;
}

QString CommandLibrary::riskName(int level)
{
    switch (level) {
    case Dangerous: return QStringLiteral("!");
    case Write: return QStringLiteral("W");
    default: return QStringLiteral("R");
    }
}

bool CommandLibrary::loadFile(const QString &path, QString *error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) *error = f.errorString();
        return false;
    }
    return loadJson(f.readAll(), error);
}

bool CommandLibrary::loadJson(const QByteArray &json, QString *error)
{
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &pe);
    if (!doc.isObject()) {
        if (error) *error = pe.errorString();
        return false;
    }
    const QJsonObject root = doc.object();

    // Later files extend earlier ones; entries with an existing id replace it.
    auto merge = [](QVariantList &target, const QJsonArray &source, bool commands = false) {
        for (const QJsonValue &v : source) {
            QVariantMap m = v.toObject().toVariantMap();
            if (commands) normalize(m);
            const QString id = m.value(QStringLiteral("id")).toString();
            bool replaced = false;
            for (QVariant &existing : target) {
                if (existing.toMap().value(QStringLiteral("id")).toString() == id) {
                    existing = m;
                    replaced = true;
                    break;
                }
            }
            if (!replaced) target << m;
        }
    };
    merge(m_areas, root.value(QStringLiteral("areas")).toArray());
    merge(m_commands, root.value(QStringLiteral("commands")).toArray(), true);
    merge(m_macros, root.value(QStringLiteral("macros")).toArray());
    compile();
    emit loaded();
    return true;
}

QString CommandLibrary::vendorOf(const QString &command)
{
    const QString c = command.trimmed().toUpper();
    if (c.startsWith(QLatin1String("AT!"))) return QStringLiteral("sierra");
    if (c.startsWith(QLatin1String("AT^"))) return QStringLiteral("cinterion");
    if (c.startsWith(QLatin1String("AT%"))) return QStringLiteral("nordic");
    if (c.startsWith(QLatin1String("AT#"))) return QStringLiteral("nordic-slm");
    if (c.startsWith(QLatin1String("AT$QC"))) return QStringLiteral("qualcomm");
    if (c.startsWith(QLatin1String("AT+Q"))) return QStringLiteral("quectel");
    return QStringLiteral("3gpp");
}

void CommandLibrary::normalize(QVariantMap &entry)
{
    if (!entry.contains(QStringLiteral("vendor")))
        entry.insert(QStringLiteral("vendor"), vendorOf(entry.value(QStringLiteral("template")).toString()));
    // v1.0 files: "ec25": "verified" | "unsupported".
    if (entry.contains(QStringLiteral("ec25"))) {
        QVariantMap support = entry.value(QStringLiteral("support")).toMap();
        if (!support.contains(QStringLiteral("quectel-ec25")))
            support.insert(QStringLiteral("quectel-ec25"), entry.value(QStringLiteral("ec25")));
        entry.insert(QStringLiteral("support"), support);
        entry.remove(QStringLiteral("ec25"));
    }
}

void CommandLibrary::loadDefaults()
{
    loadFile(QStringLiteral(":/qmodem/commands.json"));
    const QString user = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
                         + QStringLiteral("/qmodem/commands.json");
    if (QFile::exists(user)) loadFile(user);
}

void CommandLibrary::compile()
{
    m_compiled.clear();
    static const QRegularExpression placeholder(QStringLiteral("\\{[a-zA-Z_]+\\}"));
    for (const QVariant &v : std::as_const(m_commands)) {
        const QVariantMap m = v.toMap();
        Compiled c;
        c.id = m.value(QStringLiteral("id")).toString();
        c.risk = riskLevel(m.value(QStringLiteral("risk")).toString());
        QString pattern = m.value(QStringLiteral("match")).toString();
        if (pattern.isEmpty()) {
            const QString tpl = m.value(QStringLiteral("template")).toString();
            QString rx = QStringLiteral("^");
            int last = 0;
            auto it = placeholder.globalMatch(tpl);
            while (it.hasNext()) {
                const auto match = it.next();
                rx += QRegularExpression::escape(tpl.mid(last, match.capturedStart() - last));
                rx += QStringLiteral(".*?");
                last = match.capturedEnd();
            }
            rx += QRegularExpression::escape(tpl.mid(last)) + u'$';
            pattern = rx;
        }
        c.re = QRegularExpression(pattern, QRegularExpression::CaseInsensitiveOption);
        if (c.re.isValid()) m_compiled << c;
    }
}

QVariantMap CommandLibrary::entry(const QString &id) const
{
    for (const QVariant &v : m_commands) {
        const QVariantMap m = v.toMap();
        if (m.value(QStringLiteral("id")).toString() == id) return m;
    }
    return {};
}

QVariantMap CommandLibrary::macro(const QString &id) const
{
    for (const QVariant &v : m_macros) {
        const QVariantMap m = v.toMap();
        if (m.value(QStringLiteral("id")).toString() == id) return m;
    }
    return {};
}

QString CommandLibrary::build(const QString &id, const QVariantMap &params) const
{
    const QVariantMap e = entry(id);
    QString out = e.value(QStringLiteral("template")).toString();
    const QVariantList defs = e.value(QStringLiteral("params")).toList();
    for (const QVariant &d : defs) {
        const QVariantMap p = d.toMap();
        const QString name = p.value(QStringLiteral("name")).toString();
        const QString value = params.contains(name) ? params.value(name).toString()
                                                    : p.value(QStringLiteral("default")).toString();
        out.replace(u'{' + name + u'}', value);
    }
    return out;
}

QVariantMap CommandLibrary::classify(const QString &command) const
{
    const QString cmd = command.trimmed();
    QVariantMap result;
    int best = -1;
    QString bestId;
    for (const Compiled &c : m_compiled) {
        if (!c.re.match(cmd).hasMatch()) continue;
        if (c.risk > best) {
            best = c.risk;
            bestId = c.id;
        }
    }
    if (best < 0) {
        // Unknown: queries and tests are reads, anything assigning is a write.
        const bool assigns = cmd.contains(u'=') && !cmd.endsWith(QLatin1String("=?"));
        best = assigns ? Write : Read;
        result.insert(QStringLiteral("known"), false);
    } else {
        const QVariantMap e = entry(bestId);
        result.insert(QStringLiteral("known"), true);
        result.insert(QStringLiteral("id"), bestId);
        result.insert(QStringLiteral("summary"), e.value(QStringLiteral("summary")));
        result.insert(QStringLiteral("notes"), e.value(QStringLiteral("notes")));
        result.insert(QStringLiteral("timeoutMs"), e.value(QStringLiteral("timeoutMs")));
        result.insert(QStringLiteral("urc"), e.value(QStringLiteral("urc")));
        result.insert(QStringLiteral("sensitive"), e.value(QStringLiteral("sensitive")).toBool());
    }
    result.insert(QStringLiteral("risk"), riskName(best));
    result.insert(QStringLiteral("riskLevel"), best);
    return result;
}

QStringList CommandLibrary::complete(const QString &prefix, int max) const
{
    QStringList out;
    const QString p = prefix.trimmed();
    if (p.size() < 2) return out;
    for (const QVariant &v : m_commands) {
        const QString tpl = v.toMap().value(QStringLiteral("template")).toString();
        if (tpl.startsWith(p, Qt::CaseInsensitive) && !out.contains(tpl)) out << tpl;
        if (out.size() >= max) break;
    }
    return out;
}
