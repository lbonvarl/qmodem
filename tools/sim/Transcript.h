#pragma once

#include <QFile>
#include <QHash>
#include <QStringList>

// Recorded modem responses ("### <command>" followed by the response lines,
// the last one being the final result code), keyed by upper-case command.
// Shared by qmodem-sim and the tests.
struct TranscriptEntry
{
    QStringList lines; // intermediate lines, blank lines dropped
    QString final;     // "OK", "ERROR", "+CME ERROR: …"
};

inline QHash<QString, TranscriptEntry> loadTranscript(const QString &path)
{
    QHash<QString, TranscriptEntry> out;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return out;
    QString command;
    QStringList body;
    auto flush = [&] {
        if (command.isEmpty()) return;
        while (!body.isEmpty() && body.last().trimmed().isEmpty()) body.removeLast();
        TranscriptEntry e;
        e.final = body.isEmpty() ? QStringLiteral("OK") : body.takeLast().trimmed();
        for (const QString &l : std::as_const(body))
            if (!l.trimmed().isEmpty()) e.lines << l;
        out.insert(command.toUpper(), e);
    };
    for (const QString &line : QString::fromUtf8(f.readAll()).split(u'\n')) {
        if (line.startsWith(QLatin1String("### "))) {
            flush();
            command = line.mid(4).trimmed();
            body.clear();
        } else if (!command.isEmpty()) {
            body << line;
        }
    }
    flush();
    return out;
}
