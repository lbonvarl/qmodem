#include "serial/SerialPort.h"

#include <QSocketNotifier>

#ifdef Q_OS_WIN
#include <QDeadlineTimer>
#include <QWinEventNotifier>
#include <windows.h>
#else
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

// Win32 backend. One overlapped ReadFile is always in flight; its event wakes
// a QWinEventNotifier on this object's thread, which collects the bytes and
// starts the next read, so data arrives through the event loop as with the
// POSIX notifier. close() cancels the read and waits for it before the buffer
// and the OVERLAPPED go away.

struct SerialPort::WinIo
{
    HANDLE handle = INVALID_HANDLE_VALUE;
    OVERLAPPED readOv{};
    OVERLAPPED writeOv{};
    bool reading = false; // a ReadFile was started and its result not yet collected
    char buffer[4096];
};

namespace {

constexpr int writeTimeoutMs = 1000;

QString systemError(DWORD code)
{
    return QStringLiteral("%1 (error %2)").arg(qt_error_string(int(code))).arg(code);
}

// ModemController reads "busy" as port-busy: a COM port is never shared, so
// another program holding it shows as "access denied" (usbser) or as
// ERROR_BUSY (Quectel's qcusbser).
QString openError(DWORD code)
{
    switch (code) {
    case ERROR_ACCESS_DENIED:
    case ERROR_SHARING_VIOLATION:
    case ERROR_BUSY:
    case ERROR_PIPE_BUSY:
        return QStringLiteral("port busy: another program has it open (%1)").arg(systemError(code));
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
        return QStringLiteral("no such port (%1)").arg(systemError(code));
    default:
        return systemError(code);
    }
}

// The device went away: the peer closed its end of a pipe, or the USB serial
// driver cancelled the read on unplug.
QString lossReason(DWORD code)
{
    switch (code) {
    case ERROR_BROKEN_PIPE:
    case ERROR_PIPE_NOT_CONNECTED:
    case ERROR_NO_DATA:
    case ERROR_OPERATION_ABORTED:
    case ERROR_DEVICE_NOT_CONNECTED:
    case ERROR_DEVICE_REMOVED:
        return QStringLiteral("device closed");
    default:
        return systemError(code);
    }
}

// Best effort, as tcsetattr is on POSIX: a named pipe has no comm state and
// every call below fails there, which is fine.
void configureComm(HANDLE handle)
{
    DCB dcb{};
    dcb.DCBlength = sizeof dcb;
    if (GetCommState(handle, &dcb)) {
        dcb.BaudRate = CBR_115200;
        dcb.ByteSize = 8;
        dcb.Parity = NOPARITY;
        dcb.StopBits = ONESTOPBIT;
        dcb.fBinary = TRUE;
        dcb.fParity = FALSE;
        dcb.fOutxCtsFlow = FALSE;
        dcb.fOutxDsrFlow = FALSE;
        dcb.fDsrSensitivity = FALSE;
        dcb.fOutX = FALSE;
        dcb.fInX = FALSE;
        dcb.fErrorChar = FALSE;
        dcb.fNull = FALSE;
        dcb.fAbortOnError = FALSE;
        // Raised, as a POSIX open raises them: CDC ACM firmware may wait for DTR.
        dcb.fDtrControl = DTR_CONTROL_ENABLE;
        dcb.fRtsControl = RTS_CONTROL_ENABLE;
        SetCommState(handle, &dcb);
    }
    // A read returns as soon as any byte is there, or empty after a minute
    // without data (it is then started again).
    COMMTIMEOUTS timeouts{};
    timeouts.ReadIntervalTimeout = MAXDWORD;
    timeouts.ReadTotalTimeoutMultiplier = MAXDWORD;
    timeouts.ReadTotalTimeoutConstant = 60000;
    SetCommTimeouts(handle, &timeouts);
    PurgeComm(handle, PURGE_RXABORT | PURGE_RXCLEAR | PURGE_TXABORT | PURGE_TXCLEAR);
}

} // namespace

bool SerialPort::open(const QString &path, bool exclusive, QString *error)
{
    Q_UNUSED(exclusive); // CreateFileW below never shares the port
    close();
    const QString native = path.startsWith(QLatin1String("\\\\")) ? path : QStringLiteral("\\\\.\\") + path;
    const HANDLE handle = CreateFileW(reinterpret_cast<const wchar_t *>(native.utf16()),
                                      GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                      FILE_FLAG_OVERLAPPED, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        if (error) *error = openError(GetLastError());
        return false;
    }
    configureComm(handle);

    const HANDLE readEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    const HANDLE writeEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!readEvent || !writeEvent) {
        if (error) *error = systemError(GetLastError());
        if (readEvent) CloseHandle(readEvent);
        if (writeEvent) CloseHandle(writeEvent);
        CloseHandle(handle);
        return false;
    }
    m_io = new WinIo;
    m_io->handle = handle;
    m_io->readOv.hEvent = readEvent;
    m_io->writeOv.hEvent = writeEvent;
    m_path = path;

    // The notifier may outlive close() by a turn of the event loop (deleteLater,
    // when close() runs inside its own signal), so it owns the read event.
    m_notifier = new QWinEventNotifier(readEvent, this);
    connect(m_notifier, &QObject::destroyed, [readEvent] { CloseHandle(readEvent); });
    connect(m_notifier, &QWinEventNotifier::activated, this, &SerialPort::onReadable);

    QString readError;
    if (!startRead(&readError)) {
        close();
        if (error) *error = readError;
        return false;
    }
    return true;
}

bool SerialPort::startRead(QString *error)
{
    m_io->reading = false;
    if (!ReadFile(m_io->handle, m_io->buffer, DWORD(sizeof m_io->buffer), nullptr, &m_io->readOv)) {
        const DWORD code = GetLastError();
        if (code != ERROR_IO_PENDING) {
            if (error) *error = lossReason(code);
            return false;
        }
    }
    // Pending or already complete: either way the event is set when it is done,
    // and onReadable() collects it.
    m_io->reading = true;
    return true;
}

void SerialPort::close()
{
    if (m_notifier) {
        m_notifier->setEnabled(false);
        m_notifier->deleteLater();
        m_notifier = nullptr;
    }
    if (m_io) {
        if (m_io->reading) {
            CancelIoEx(m_io->handle, &m_io->readOv);
            DWORD n = 0;
            GetOverlappedResult(m_io->handle, &m_io->readOv, &n, TRUE);
        }
        CloseHandle(m_io->handle);
        CloseHandle(m_io->writeOv.hEvent);
        delete m_io;
        m_io = nullptr;
    }
}

bool SerialPort::write(const QByteArray &data, QString *error)
{
    if (!m_io) {
        if (error) *error = QStringLiteral("port not open");
        return false;
    }
    const QDeadlineTimer deadline(writeTimeoutMs);
    qsizetype written = 0;
    while (written < data.size()) {
        const DWORD size = DWORD(qMin<qsizetype>(data.size() - written, 1 << 20));
        if (!WriteFile(m_io->handle, data.constData() + written, size, nullptr, &m_io->writeOv)) {
            const DWORD code = GetLastError();
            if (code != ERROR_IO_PENDING) {
                if (error) *error = systemError(code);
                return false;
            }
        }
        DWORD n = 0;
        const DWORD wait = WaitForSingleObject(m_io->writeOv.hEvent, DWORD(deadline.remainingTime()));
        if (wait != WAIT_OBJECT_0) {
            // The device stopped taking data: give the write up, as POSIX does
            // after its EAGAIN retries.
            CancelIoEx(m_io->handle, &m_io->writeOv);
            GetOverlappedResult(m_io->handle, &m_io->writeOv, &n, TRUE);
            if (error) *error = QStringLiteral("write timed out");
            return false;
        }
        if (!GetOverlappedResult(m_io->handle, &m_io->writeOv, &n, FALSE)) {
            if (error) *error = systemError(GetLastError());
            return false;
        }
        written += n;
    }
    return true;
}

void SerialPort::onReadable()
{
    if (!m_io || !m_io->reading) return;
    QByteArray chunk;
    QString failure;
    // Bounded, so a fast sender cannot hold the event loop: when the bound is
    // reached a read is complete, its event is set and the notifier fires again.
    for (int i = 0; i < 64; ++i) {
        DWORD n = 0;
        if (!GetOverlappedResult(m_io->handle, &m_io->readOv, &n, FALSE)) {
            const DWORD code = GetLastError();
            if (code == ERROR_IO_INCOMPLETE) break; // still pending
            if (code != ERROR_MORE_DATA) { // message-mode pipe: more of the message follows
                m_io->reading = false;
                failure = lossReason(code);
                break;
            }
        }
        chunk.append(m_io->buffer, qsizetype(n));
        if (!startRead(&failure)) break;
        // Empty: a comm timeout or a zero-length pipe write. Wait for the event.
        if (n == 0 || !HasOverlappedIoCompleted(&m_io->readOv)) break;
    }
    if (!failure.isEmpty()) {
        if (!chunk.isEmpty()) emit dataReceived(chunk);
        close();
        emit lost(failure);
        return;
    }
    if (!chunk.isEmpty()) emit dataReceived(chunk);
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
