#include "library/CommandLibrary.h"
#include "at/AtEngine.h"
#include "at/AtParse.h"
#include "uicc/Euicc.h"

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
    static const QRegularExpression placeholder(QStringLiteral("\\{([a-zA-Z_]+)\\}"));
    for (const QVariant &v : std::as_const(m_commands)) {
        const QVariantMap m = v.toMap();
        Compiled c;
        c.id = m.value(QStringLiteral("id")).toString();
        c.risk = riskLevel(m.value(QStringLiteral("risk")).toString());
        QString pattern = m.value(QStringLiteral("match")).toString();
        if (pattern.isEmpty()) {
            QHash<QString, QString> types;
            for (const QVariant &p : m.value(QStringLiteral("params")).toList())
                types.insert(p.toMap().value(QStringLiteral("name")).toString(), p.toMap().value(QStringLiteral("type")).toString());
            const QString tpl = m.value(QStringLiteral("template")).toString();
            QString rx = QStringLiteral("^");
            int last = 0;
            auto it = placeholder.globalMatch(tpl);
            while (it.hasNext()) {
                const auto match = it.next();
                rx += QRegularExpression::escape(tpl.mid(last, match.capturedStart() - last));
                // One parameter of its type: a read entry must not match the write form
                // that adds parameters after it (AT+QICSGP=1 vs AT+QICSGP=1,1,"apn",…).
                const QString type = types.value(match.captured(1));
                const bool quoted = match.capturedStart() > 0 && tpl.at(match.capturedStart() - 1) == u'"';
                if (quoted) rx += QStringLiteral("[^\"]*");
                else if (type == QLatin1String("int")) rx += QStringLiteral("-?\\d*");
                else if (type == QLatin1String("hex")) rx += QStringLiteral("(0x)?[0-9a-f]*");
                else if (type == QLatin1String("enum")) rx += QStringLiteral("[^,\"]*");
                else rx += QStringLiteral(".*?");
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

QStringList CommandLibrary::splitChain(const QString &command)
{
    return AtParse::splitChain(command);
}

// Raw APDUs (AT+CSIM, AT+CGLA) are rated by what they do: reads, channel management
// and ES10 read requests (the APDU bridge's read-only list) are reads, the rest is dangerous.
static bool apduReads(const QString &command)
{
    static const QRegularExpression raw(QStringLiteral("^AT\\+(CSIM|CGLA)=[^\"]*\"([0-9A-F]*)\"$"),
                                        QRegularExpression::CaseInsensitiveOption);
    const auto m = raw.match(command);
    if (!m.hasMatch()) return false;
    const QByteArray apdu = QByteArray::fromHex(m.captured(2).toLatin1());
    if (apdu.size() < 4 || m.captured(2).size() % 2) return false;
    const quint8 ins = quint8(apdu.at(1)), p2 = quint8(apdu.at(3));
    switch (ins) {
    case 0xA4: // SELECT
    case 0xC0: // GET RESPONSE
    case 0xCA: case 0xCB: // GET DATA
    case 0xB0: case 0xB2: // READ BINARY / RECORD
    case 0xF2: // STATUS
    case 0x70: // MANAGE CHANNEL
        return true;
    case 0xE2: { // STORE DATA: the first block of an ES10 read request
        if (p2 != 0 || apdu.size() < 7) return false;
        const quint32 tag = (quint32(quint8(apdu.at(5))) << 8) | quint8(apdu.at(6));
        return Euicc::es10IsRead(tag);
    }
    default:
        return false;
    }
}

QVariantMap CommandLibrary::classifyOne(const QString &cmd) const
{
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
    // A trailing question mark alone does not turn an assignment into a test.
    static const QRegularExpression query(QStringLiteral("^AT[+!%#$^]?[A-Z0-9_]+=?\\?$"),
                                          QRegularExpression::CaseInsensitiveOption);
    const bool isQuery = query.match(cmd).hasMatch();
    if (best < 0) {
        // Unknown: queries and tests are reads; assignments and actions (dialling,
        // hanging up, resets) are writes.
        best = isQuery ? Read : Write;
        result.insert(QStringLiteral("known"), false);
    } else {
        if ((bestId == QLatin1String("csim") || bestId == QLatin1String("cgla")) && apduReads(cmd)) best = Read;
        if (isQuery && cmd.contains(u'=')) best = Read; // a test command lists what the set form takes
        const QVariantMap e = entry(bestId);
        result.insert(QStringLiteral("known"), true);
        result.insert(QStringLiteral("id"), bestId);
        result.insert(QStringLiteral("summary"), e.value(QStringLiteral("summary")));
        result.insert(QStringLiteral("notes"), e.value(QStringLiteral("notes")));
        result.insert(QStringLiteral("timeoutMs"), e.value(QStringLiteral("timeoutMs")));
        result.insert(QStringLiteral("urc"), e.value(QStringLiteral("urc")));
        result.insert(QStringLiteral("sensitive"), e.value(QStringLiteral("sensitive")).toBool());
    }
    // Protect credentials even if spacing or incomplete input prevents a
    // catalogue match. A known lock-status read carries no PIN.
    static const QRegularExpression credential(
        QStringLiteral("^AT\\s*(?:\\+CPIN2?|\\+CPWD|\\+CLCK|!ENTERCND|#XMQTTCON|\\+QICSGP)\\s*="),
        QRegularExpression::CaseInsensitiveOption);
    const bool secret = result.value(QStringLiteral("sensitive")).toBool()
                        || (!result.value(QStringLiteral("known")).toBool() && credential.match(cmd).hasMatch());
    if (secret && cmd.contains(u'=') && !isQuery)
        result.insert(QStringLiteral("sensitiveInput"), true);
    result.insert(QStringLiteral("risk"), riskName(best));
    result.insert(QStringLiteral("riskLevel"), best);
    return result;
}

QVariantMap CommandLibrary::classify(const QString &command) const
{
    // A command line is as risky as its riskiest command.
    QVariantMap result;
    const QString line = command.trimmed();
    if (!AtParse::isSingleLine(line)) {
        return { { QStringLiteral("invalid"), true }, { QStringLiteral("known"), false },
                 { QStringLiteral("riskLevel"), int(Dangerous) }, { QStringLiteral("risk"), riskName(Dangerous) } };
    }
    bool sensitive = false;
    bool sensitiveInput = false;
    for (const QString &part : splitChain(line)) {
        const QVariantMap c = classifyOne(part);
        sensitiveInput = sensitiveInput || c.value(QStringLiteral("sensitiveInput")).toBool();
        sensitive = sensitive || c.value(QStringLiteral("sensitive")).toBool();
        if (result.isEmpty() || c.value(QStringLiteral("riskLevel")).toInt() > result.value(QStringLiteral("riskLevel")).toInt()
            || (c.value(QStringLiteral("riskLevel")) == result.value(QStringLiteral("riskLevel")) && !c.value(QStringLiteral("known")).toBool()))
            result = c;
    }
    if (result.isEmpty()) result = classifyOne(command.trimmed());
    if (sensitiveInput) result.insert(QStringLiteral("sensitiveInput"), true);
    if (sensitive || sensitiveInput) result.insert(QStringLiteral("sensitive"), true);
    return result;
}

QString CommandLibrary::maskSecrets(const QString &command) const
{
    return AtEngine::maskSecrets(command);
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
