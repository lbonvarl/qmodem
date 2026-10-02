#include "system/Process.h"

#include <QPointer>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>

#include <memory>

QString ProcessResult::errorText() const
{
    if (!started) return QStringLiteral("could not start");
    if (timedOut) return QStringLiteral("timed out");
    const QString e = QString::fromUtf8(err).trimmed();
    if (!e.isEmpty()) return e;
    const QString o = QString::fromUtf8(out).trimmed();
    return o.isEmpty() ? QStringLiteral("exit code %1").arg(exitCode) : o;
}

namespace Process {

void run(QObject *context, const QString &program, const QStringList &args,
         std::function<void(const ProcessResult &)> callback, int timeoutMs)
{
    auto *proc = new QProcess(context);
    auto *timer = new QTimer(proc);
    timer->setSingleShot(true);
    auto finished = std::make_shared<bool>(false);
    auto timedOut = std::make_shared<bool>(false);
    QPointer<QObject> guard(context);

    auto complete = [proc, callback, finished, timedOut, guard](bool started) {
        if (*finished) return;
        *finished = true;
        ProcessResult r;
        r.started = started;
        r.timedOut = *timedOut;
        r.exitCode = proc->exitStatus() == QProcess::NormalExit ? proc->exitCode() : -1;
        r.out = proc->readAllStandardOutput();
        r.err = proc->readAllStandardError();
        proc->deleteLater();
        if (guard && callback) callback(r);
    };

    QObject::connect(proc, &QProcess::finished, proc, [complete](int, QProcess::ExitStatus) { complete(true); });
    QObject::connect(proc, &QProcess::errorOccurred, proc, [proc, complete](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) complete(false);
        else if (proc->state() == QProcess::NotRunning) complete(true);
    });
    QObject::connect(timer, &QTimer::timeout, proc, [proc, timedOut]() {
        *timedOut = true;
        proc->kill();
    });
    timer->start(timeoutMs);
    proc->start(program, args);
}

ProcessResult runSync(const QString &program, const QStringList &args, int timeoutMs)
{
    QProcess proc;
    ProcessResult r;
    proc.start(program, args);
    if (!proc.waitForStarted(timeoutMs)) return r;
    r.started = true;
    if (!proc.waitForFinished(timeoutMs)) {
        proc.kill();
        proc.waitForFinished(500);
        r.timedOut = true;
    }
    r.exitCode = proc.exitStatus() == QProcess::NormalExit ? proc.exitCode() : -1;
    r.out = proc.readAllStandardOutput();
    r.err = proc.readAllStandardError();
    return r;
}

bool exists(const QString &program)
{
    return !QStandardPaths::findExecutable(program).isEmpty();
}

} // namespace Process
