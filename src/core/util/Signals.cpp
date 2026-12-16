#include "util/Signals.h"

#include <QCoreApplication>
#include <QSocketNotifier>
#include <QTimer>

#include <csignal>

#ifdef Q_OS_WIN

namespace {

volatile std::sig_atomic_t exitRequested = 0;

void onSignal(int)
{
    exitRequested = 1;
}

} // namespace

void quitOnSignals(QObject *context)
{
    for (int signal : { SIGINT, SIGTERM }) std::signal(signal, onSignal);
    auto *timer = new QTimer(context);
    QObject::connect(timer, &QTimer::timeout, context, [] {
        if (exitRequested) QCoreApplication::quit();
    });
    timer->start(100);
}

#else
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

#endif
