#include "serial/SerialPort.h"

#include <QSocketNotifier>

#ifndef Q_OS_WIN
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#endif

SerialPort::SerialPort(QObject *parent)
    : QObject(parent)
{
}

SerialPort::~SerialPort()
{
    close();
}

#ifdef Q_OS_WIN

// Windows stub until the Win32 backend (docs/WINDOWS-PORT.md, phase 2): every
// open fails, so the port stays closed and nothing else is reached.
bool SerialPort::open(const QString &path, bool exclusive, QString *error)
{
    Q_UNUSED(path);
    Q_UNUSED(exclusive);
    close();
    if (error) *error = QStringLiteral("serial ports are not supported on Windows yet");
    return false;
}

void SerialPort::close()
{
}

bool SerialPort::write(const QByteArray &data, QString *error)
{
    Q_UNUSED(data);
    if (error) *error = QStringLiteral("port not open");
    return false;
}

void SerialPort::onReadable()
{
}

#else

bool SerialPort::open(const QString &path, bool exclusive, QString *error)
{
    close();
    const QByteArray native = path.toLocal8Bit();
    const int fd = ::open(native.constData(), O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        if (error) *error = QString::fromLocal8Bit(strerror(errno));
        return false;
    }

    if (exclusive && ::ioctl(fd, TIOCEXCL) != 0) {
        // Not fatal: some pseudo terminals refuse it.
    }

    termios tio{};
    if (::tcgetattr(fd, &tio) == 0) {
        cfmakeraw(&tio);
        tio.c_cflag |= CLOCAL | CREAD;
        tio.c_cflag &= ~CRTSCTS;
        tio.c_cc[VMIN] = 0;
        tio.c_cc[VTIME] = 0;
        cfsetispeed(&tio, B115200);
        cfsetospeed(&tio, B115200);
        ::tcsetattr(fd, TCSANOW, &tio); // best effort, see header
    }
    ::tcflush(fd, TCIOFLUSH);

    m_fd = fd;
    m_path = path;
    m_notifier = new QSocketNotifier(fd, QSocketNotifier::Read, this);
    connect(m_notifier, &QSocketNotifier::activated, this, &SerialPort::onReadable);
    return true;
}

void SerialPort::close()
{
    if (m_notifier) {
        m_notifier->setEnabled(false);
        m_notifier->deleteLater();
        m_notifier = nullptr;
    }
    if (m_fd >= 0) {
        ::ioctl(m_fd, TIOCNXCL);
        ::close(m_fd);
        m_fd = -1;
    }
}

bool SerialPort::write(const QByteArray &data, QString *error)
{
    if (m_fd < 0) {
        if (error) *error = QStringLiteral("port not open");
        return false;
    }
    qsizetype written = 0;
    int spins = 0;
    while (written < data.size()) {
        const ssize_t n = ::write(m_fd, data.constData() + written, size_t(data.size() - written));
        if (n > 0) {
            written += n;
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EINTR) && ++spins < 200) {
            ::usleep(1000);
            continue;
        }
        if (error) *error = QString::fromLocal8Bit(strerror(errno));
        return false;
    }
    return true;
}

void SerialPort::onReadable()
{
    QByteArray chunk;
    char buf[4096];
    for (;;) {
        const ssize_t n = ::read(m_fd, buf, sizeof buf);
        if (n > 0) {
            chunk.append(buf, n);
            continue;
        }
        // With VMIN=0 a drained tty reads 0; only a 0 on the very first read
        // of a readable notification means hang-up (device gone).
        const bool hangup = n == 0 && chunk.isEmpty();
        if (hangup || (n < 0 && errno != EAGAIN && errno != EINTR)) {
            const QString reason = hangup ? QStringLiteral("device closed")
                                          : QString::fromLocal8Bit(strerror(errno));
            if (!chunk.isEmpty()) emit dataReceived(chunk);
            close();
            emit lost(reason);
            return;
        }
        break;
    }
    if (!chunk.isEmpty()) emit dataReceived(chunk);
}

#endif // Q_OS_WIN
