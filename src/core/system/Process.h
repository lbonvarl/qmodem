#pragma once

#include <QObject>
#include <QStringList>

#include <functional>

struct ProcessResult
{
    int exitCode = -1;
    bool started = false;
    bool timedOut = false;
    QByteArray out;
    QByteArray err;
    bool ok() const { return started && !timedOut && exitCode == 0; }
    QString errorText() const;
};

namespace Process {

// Runs a program asynchronously; the callback is invoked on `context`'s thread
// unless `context` was destroyed first.
void run(QObject *context, const QString &program, const QStringList &args,
         std::function<void(const ProcessResult &)> callback, int timeoutMs = 15000);

ProcessResult runSync(const QString &program, const QStringList &args, int timeoutMs = 5000);

bool exists(const QString &program);

} // namespace Process
