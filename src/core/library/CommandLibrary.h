#pragma once

#include <QList>
#include <QObject>
#include <QRegularExpression>
#include <QVariantList>
#include <QVariantMap>

// Catalogue of AT commands (data/commands.json + ~/.config/qmodem/commands.json).
// Drives the Library page, terminal autocomplete and the risk guard. Entries
// carry a "vendor" (command set) and "support": {<modem profile id>:
// "verified" | "unsupported"}; macros may list the "modems" they apply to.
class CommandLibrary : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList commands READ commands NOTIFY loaded)
    Q_PROPERTY(QVariantList areas READ areas NOTIFY loaded)
    Q_PROPERTY(QVariantList macros READ macros NOTIFY loaded)

public:
    enum Risk { Read = 0, Write = 1, Dangerous = 2 };
    Q_ENUM(Risk)

    explicit CommandLibrary(QObject *parent = nullptr);

    bool loadFile(const QString &path, QString *error = nullptr);
    bool loadJson(const QByteArray &json, QString *error = nullptr);
    void loadDefaults(); // bundled resource + user extension

    QVariantList commands() const { return m_commands; }
    QVariantList areas() const { return m_areas; }
    QVariantList macros() const { return m_macros; }

    Q_INVOKABLE QVariantMap entry(const QString &id) const;
    // Substitute {param} placeholders; missing params fall back to defaults.
    Q_INVOKABLE QString build(const QString &id, const QVariantMap &params) const;
    Q_INVOKABLE QString maskSecrets(const QString &command) const;
    // {risk: "R"|"W"|"!", riskLevel, id, summary, timeoutMs, urc, sensitive, known}
    // sensitiveInput flags arguments to conceal, independently of response
    // sensitivity. invalid means the input cannot be sent as one AT line.
    Q_INVOKABLE QVariantMap classify(const QString &command) const;
    Q_INVOKABLE QStringList complete(const QString &prefix, int max = 12) const;
    Q_INVOKABLE QVariantMap macro(const QString &id) const;

    static int riskLevel(const QString &risk);
    static QString riskName(int level);
    // "AT+A?;+B=1" → {"AT+A?", "AT+B=1"}; quoted ';' does not split.
    static QStringList splitChain(const QString &command);
    // "sierra" (AT!), "qualcomm" (AT$QC), "quectel" (AT+Q…) or "3gpp".
    static QString vendorOf(const QString &command);
    // Adds "vendor" when missing; turns the v1.0 "ec25" flag into "support".
    static void normalize(QVariantMap &entry);

signals:
    void loaded();

private:
    struct Compiled
    {
        QString id;
        QRegularExpression re;
        int risk = 0;
    };
    void compile();
    QVariantMap classifyOne(const QString &command) const;

    QVariantList m_commands;
    QVariantList m_areas;
    QVariantList m_macros;
    QList<Compiled> m_compiled;
};
