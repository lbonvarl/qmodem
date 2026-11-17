#include "util/Signals.h"

#include <QCoreApplication>
#include <QSocketNotifier>

#ifdef Q_OS_WIN

#include <atomic>

#include <windows.h>

namespace {

std::atomic<bool> g_installed{false};
HANDLE g_finished = nullptr; // set when the context, and so the event loop, is gone

// Runs on a thread of its own. Ctrl+C and Ctrl+Break: quit the event loop, as
// SIGINT does. Closing the console, logging off or shutting down: Windows ends
// the process when this returns, so quit and wait for the shutdown first (it
// allows about five seconds).
BOOL WINAPI onConsoleEvent(DWORD event)
{
    QMetaObject::invokeMethod(QCoreApplication::instance(), &QCoreApplication::quit, Qt::QueuedConnection);
    if (event == CTRL_CLOSE_EVENT || event == CTRL_LOGOFF_EVENT || event == CTRL_SHUTDOWN_EVENT)
        WaitForSingleObject(g_finished, 4500);
    return TRUE;
}

} // namespace

void quitOnSignals(QObject *context)
{
    if (g_installed.exchange(true)) return;
    g_finished = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    QObject::connect(context, &QObject::destroyed, [] { SetEvent(g_finished); });
    SetConsoleCtrlHandler(onConsoleEvent, TRUE);
}

#else

#include <csignal>

#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

namespace {

int g_signalFd[2] = { -1, -1 };

// Only async-signal-safe calls here: the event loop does the rest.
void onSignal(int)
{
    const char b = 1;
    [[maybe_unused]] const ssize_t n = ::write(g_signalFd[0], &b, 1);
}

} // namespace

void quitOnSignals(QObject *context)
{
    if (g_signalFd[0] >= 0 || ::socketpair(AF_UNIX, SOCK_STREAM, 0, g_signalFd) != 0) return;
    for (int fd : g_signalFd) ::fcntl(fd, F_SETFD, FD_CLOEXEC);
    auto *notifier = new QSocketNotifier(g_signalFd[1], QSocketNotifier::Read, context);
    QObject::connect(notifier, &QSocketNotifier::activated, context, [] {
        char b;
        [[maybe_unused]] const ssize_t n = ::read(g_signalFd[1], &b, 1);
        QCoreApplication::quit();
    });
    struct sigaction sa = {};
    sa.sa_handler = onSignal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    for (int sig : { SIGINT, SIGTERM, SIGHUP }) ::sigaction(sig, &sa, nullptr);
}

#endif // Q_OS_WIN
