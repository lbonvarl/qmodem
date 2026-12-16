#include "terminal/TerminalModel.h"

#include "at/AtEngine.h"
#include "controller/ModemController.h"
#include "library/CommandLibrary.h"
#include "util/Paths.h"
#include "util/Settings.h"

#include <QDir>
#include <QFile>
#include <QTextStream>

namespace {

constexpr int kMaxLines = 5000;
constexpr int kMaxHistory = 300;

} // namespace

TerminalModel::TerminalModel(ModemController *modem, CommandLibrary *library, Settings *settings, QObject *parent)
    : QAbstractListModel(parent)
    , m_modem(modem)
    , m_library(library)
    , m_settings(settings)
{
    loadHistory();
    AtEngine *engine = m_modem->engine();
    connect(engine, &AtEngine::urc, this, [this](const QString &line) {
        if (!m_settings || m_settings->showUrcs()) append(QStringLiteral("urc"), line.trimmed());
    });
    connect(engine, &AtEngine::commandFinished, this, [this](const AtResult &r) {
        if (r.tag == QLatin1String("terminal")) return; // rendered by execute()
        if (m_settings && m_settings->showBackgroundTraffic()) appendResult(r, true);
    });
    connect(engine, &AtEngine::openChanged, this, [this, engine] {
        append(QStringLiteral("info"), engine->isOpen() ? tr("Port %1 open").arg(engine->portPath()) : tr("Port closed"));
    });
}

int TerminalModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_lines.size());
}

QVariant TerminalModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_lines.size()) return {};
    const Line &l = m_lines.at(index.row());
    switch (role) {
    case TimeRole: return l.time.toString(QStringLiteral("HH:mm:ss.zzz"));
    case KindRole: return l.kind;
    case TextRole: return l.text;
    case DetailRole: return l.detail;
    default: return {};
    }
}

QHash<int, QByteArray> TerminalModel::roleNames() const
{
    return { { TimeRole, "time" }, { KindRole, "kind" }, { TextRole, "text" }, { DetailRole, "detail" } };
}

void TerminalModel::append(const QString &kind, const QString &text, const QString &detail)
{
    if (m_lines.size() >= kMaxLines) {
        const int drop = int(m_lines.size()) - kMaxLines + 500;
        beginRemoveRows({}, 0, drop - 1);
        m_lines.remove(0, drop);
        endRemoveRows();
    }
    beginInsertRows({}, int(m_lines.size()), int(m_lines.size()));
    m_lines.append({ QDateTime::currentDateTime(), kind, text, detail });
    endInsertRows();
    emit countChanged();
}

void TerminalModel::appendInfo(const QString &text)
{
    append(QStringLiteral("info"), text);
}

void TerminalModel::appendResult(const AtResult &r, bool background)
{
    if (background) {
        append(QStringLiteral("bg"), r.command, r.tag);
        for (const QString &l : r.lines) append(QStringLiteral("bg"), QStringLiteral("  ") + l);
        for (const QString &l : r.urcLines) append(QStringLiteral("bg"), QStringLiteral("  ") + l);
        append(QStringLiteral("bg"), QStringLiteral("  ") + r.finalLine(), QStringLiteral("%1 ms").arg(r.elapsedMs));
        return;
    }
    for (const QString &l : r.lines) append(QStringLiteral("line"), l);
    for (const QString &l : r.urcLines) append(QStringLiteral("urc"), l);
    const QString elapsed = QStringLiteral("%1 ms").arg(r.elapsedMs);
    if (r.ok()) {
        append(QStringLiteral("ok"), r.finalLine(), elapsed);
    } else {
        QString text = r.finalLine();
        if (!r.errorText.isEmpty() && r.status != AtResult::Status::Error) text += QStringLiteral("  — ") + r.errorText;
        append(QStringLiteral("error"), text, elapsed);
    }
}

QVariantMap TerminalModel::submitLine(const QString &text)
{
    const QString cmd = text.trimmed();
    QVariantMap out;
    if (cmd.isEmpty()) {
        out.insert(QStringLiteral("status"), QStringLiteral("empty"));
        return out;
    }
    const QVariantMap cls = m_library->classify(cmd);
    if (cls.value(QStringLiteral("invalid")).toBool()) {
        append(QStringLiteral("warn"), tr("Expected a single AT command line"));
        out.insert(QStringLiteral("status"), QStringLiteral("invalid"));
        return out;
    }
    const QString shown = cls.value(QStringLiteral("sensitiveInput")).toBool() ? AtEngine::maskSecrets(cmd) : cmd;
    out.insert(QStringLiteral("command"), shown);
    const int level = cls.value(QStringLiteral("riskLevel")).toInt();
    out.insert(QStringLiteral("risk"), cls.value(QStringLiteral("risk")));
    out.insert(QStringLiteral("summary"), cls.value(QStringLiteral("summary")));
    out.insert(QStringLiteral("notes"), cls.value(QStringLiteral("notes")));
    out.insert(QStringLiteral("known"), cls.value(QStringLiteral("known")));

    if (level >= CommandLibrary::Write && m_modem->readOnly()) {
        append(QStringLiteral("warn"), tr("Blocked by read-only mode: %1").arg(shown));
        out.insert(QStringLiteral("status"), QStringLiteral("blocked"));
        return out;
    }
    // Read-only mode is the guard for AT commands; with writes enabled they
    // are sent as typed, without a confirmation step.
    execute(cmd, cls);
    out.insert(QStringLiteral("status"), QStringLiteral("sent"));
    return out;
}

void TerminalModel::execute(const QString &cmd, const QVariantMap &cls)
{
    const bool sensitive = cls.value(QStringLiteral("sensitiveInput")).toBool();
    const int timeout = cls.value(QStringLiteral("timeoutMs")).toInt() > 0 ? cls.value(QStringLiteral("timeoutMs")).toInt() : 15000;
    const QString urc = cls.value(QStringLiteral("urc")).toString();

    if (!sensitive) {
        m_history.removeAll(cmd);
        m_history.append(cmd);
        while (m_history.size() > kMaxHistory) m_history.removeFirst();
        saveHistory();
        emit historyChanged();
    }
    append(QStringLiteral("cmd"), sensitive ? AtEngine::maskSecrets(cmd) : cmd);
    ++m_pending;
    emit pendingChanged();
    m_modem->sendRaw(cmd, QStringLiteral("terminal"), timeout, [this](const AtResult &r) {
        --m_pending;
        emit pendingChanged();
        appendResult(r, false);
    }, sensitive, urc);
}

void TerminalModel::runMacro(const QString &id)
{
    const QVariantMap macro = m_library->macro(id);
    const QStringList commands = macro.value(QStringLiteral("commands")).toStringList();
    if (commands.isEmpty()) return;
    append(QStringLiteral("info"), tr("Macro: %1").arg(macro.value(QStringLiteral("title")).toString()));
    for (const QString &c : commands) {
        const QVariantMap cls = m_library->classify(c);
        if (cls.value(QStringLiteral("invalid")).toBool()) {
            append(QStringLiteral("warn"), tr("Skipped invalid macro command"));
            continue;
        }
        if (cls.value(QStringLiteral("riskLevel")).toInt() >= CommandLibrary::Write && m_modem->readOnly()) {
            const bool sensitive = cls.value(QStringLiteral("sensitiveInput")).toBool();
            append(QStringLiteral("warn"), tr("Skipped (read-only): %1").arg(sensitive ? AtEngine::maskSecrets(c) : c));
            continue;
        }
        if (!c.trimmed().isEmpty()) execute(c.trimmed(), cls);
    }
}

void TerminalModel::clear()
{
    beginResetModel();
    m_lines.clear();
    endResetModel();
    emit countChanged();
}

QString TerminalModel::exportLog(const QString &path)
{
    const QString target = path.isEmpty()
        ? Paths::privateStateDir() + QStringLiteral("/terminal-") + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss")) + QStringLiteral(".log")
        : path;
    QFile f(target);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) return {};
    Paths::restrictFile(target);
    QTextStream out(&f);
    for (const Line &l : std::as_const(m_lines)) {
        out << l.time.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")) << "  " << l.kind.leftJustified(5) << "  " << l.text;
        if (!l.detail.isEmpty()) out << "  (" << l.detail << ')';
        out << '\n';
    }
    return target;
}

void TerminalModel::loadHistory()
{
    QFile f(Paths::privateStateDir() + QStringLiteral("/history"));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return;
    const QStringList stored = QString::fromUtf8(f.readAll()).split(u'\n', Qt::SkipEmptyParts);
    f.close();
    m_history.clear();
    for (const QString &cmd : stored) {
        const QVariantMap cls = m_library->classify(cmd);
        if (!cls.value(QStringLiteral("sensitiveInput")).toBool() && !cls.value(QStringLiteral("invalid")).toBool())
            m_history.append(cmd);
    }
    if (m_history.size() != stored.size()) saveHistory();
}

void TerminalModel::saveHistory()
{
    QFile f(Paths::privateStateDir() + QStringLiteral("/history"));
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) return;
    Paths::restrictFile(f.fileName());
    f.write(m_history.join(u'\n').toUtf8());
}
