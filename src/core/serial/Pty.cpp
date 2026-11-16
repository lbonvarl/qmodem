#include "serial/Pty.h"

#include <cerrno>

#ifdef Q_OS_WIN

bool openRawPty(int &master, int &slave, QString &path)
{
    master = slave = -1;
    path.clear();
    errno = ENOSYS;
    return false;
}

#else

#include <cstdlib>
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>

#ifdef __APPLE__
#include <util.h>
#endif

bool openRawPty(int &master, int &slave, QString &path)
{
    master = slave = -1;
    path.clear();
    auto fail = [&] {
        const int error = errno;
        if (master >= 0) ::close(master);
        if (slave >= 0) ::close(slave);
        master = slave = -1;
        errno = error;
        return false;
    };
    char name[1024];
#ifdef __APPLE__
    // macOS's posix_openpt accepts only O_RDWR | O_NOCTTY and it has no
    // ptsname_r: open the pair, then set the flags (below) and resolve the name.
    if (::openpty(&master, &slave, nullptr, nullptr, nullptr) != 0) return fail();
    const int error = ::ttyname_r(slave, name, sizeof name);
    if (error) { errno = error; return fail(); }
    for (int fd : {master, slave}) {
        const int flags = ::fcntl(fd, F_GETFL);
        const int fdFlags = ::fcntl(fd, F_GETFD);
        if (flags < 0 || fdFlags < 0 || ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0
            || ::fcntl(fd, F_SETFD, fdFlags | FD_CLOEXEC) < 0) return fail();
    }
#else
    // Atomic close-on-exec: a process started meanwhile must not inherit the pair.
    master = ::posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (master < 0 || ::grantpt(master) || ::unlockpt(master)) return fail();
    const int error = ::ptsname_r(master, name, sizeof name);
    if (error) { errno = error; return fail(); }
    slave = ::open(name, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (slave < 0) return fail();
#endif
    termios attrs{};
    if (::tcgetattr(slave, &attrs)) return fail();
    ::cfmakeraw(&attrs);
    if (::tcsetattr(slave, TCSANOW, &attrs)) return fail();
    path = QString::fromLocal8Bit(name);
    return true;
}

#endif // Q_OS_WIN
