#pragma once

#include <QString>
#include <QStringList>

// Helpers for the textual shape of AT responses: "+PREFIX: a,"b",c".
namespace AtParse {

// Call on trimmed input. A queued request must fit one serial command line.
inline bool isSingleLine(const QString &command)
{
    return !command.contains(u'\r') && !command.contains(u'\n') && !command.contains(u'\0');
}

// Semicolon-separated commands, including implied AT prefixes.
QStringList splitChain(const QString &command);

// "+QENG" for "+QENG: ...", "" for lines without a "+X:" prefix.
QString prefixOf(const QString &line);

// Comma-separated fields after "+PREFIX:", quotes removed, quoted commas kept.
QStringList fields(const QString &line);

// Same as fields(), but also reports which fields were quoted.
QStringList fields(const QString &line, QList<bool> *quoted);

// First line in `lines` starting with `prefix` (e.g. "+CSQ"), parsed with fields().
QStringList firstFields(const QStringList &lines, const QString &prefix, bool *found = nullptr);

// All lines starting with `prefix`, each parsed with fields().
QList<QStringList> allFields(const QStringList &lines, const QString &prefix);

// The response prefix a command is expected to produce: "AT+CEREG?" -> "+CEREG",
// "AT$QCRMCALL?" -> "$QCRMCALL", "ATI" -> "".
QString responsePrefixFor(const QString &command);

// Final result codes that end a command.
enum class Final { None, Ok, Error, CmeError, CmsError, NoCarrier, Connect, Busy, NoAnswer, NoDialtone };
Final classifyFinal(const QString &line, int *code = nullptr, QString *text = nullptr);

int toInt(const QString &s, bool *ok = nullptr, int base = 10);

} // namespace AtParse
