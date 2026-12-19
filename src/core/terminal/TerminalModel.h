#pragma once

#include <QAbstractListModel>
#include <QDateTime>
#include <QStringList>
#include <QVariantMap>

class CommandLibrary;
class ModemController;
class Settings;
struct AtResult;

// AT passthrough console: history, risk guard, macros, URC and optional
// background-traffic display. Shares the controller's AT queue so manual
// commands never interleave with polling.
class TerminalModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int pending READ pending NOTIFY pendingChanged)
    Q_PROPERTY(QStringList history READ history NOTIFY historyChanged)

public:
    enum Roles { TimeRole = Qt::UserRole + 1, KindRole, TextRole, DetailRole };

    TerminalModel(ModemController *modem, CommandLibrary *library, Settings *settings, QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return int(m_lines.size()); }
    int pending() const { return m_pending; }
    QStringList history() const { return m_history; }

    // {status: "sent" | "blocked" | "empty" | "invalid", risk, summary, notes, command}
    Q_INVOKABLE QVariantMap submitLine(const QString &text);
    Q_INVOKABLE void runMacro(const QString &id);
    Q_INVOKABLE void clear();
    Q_INVOKABLE QString exportLog(const QString &path = {});
    Q_INVOKABLE void appendInfo(const QString &text);

private:
    struct Line
    {
        QDateTime time;
        QString kind; // cmd, line, ok, error, urc, info, warn, bg
        QString text;
        QString detail;
    };
    void append(const QString &kind, const QString &text, const QString &detail = {});
    void appendResult(const AtResult &r, bool background);
    void execute(const QString &cmd, const QVariantMap &cls);
    void loadHistory();
    void saveHistory();

    ModemController *m_modem;
    CommandLibrary *m_library;
    Settings *m_settings;
    QList<Line> m_lines;
    QStringList m_history;
    int m_pending = 0;

signals:
    void countChanged();
    void pendingChanged();
    void historyChanged();
};
