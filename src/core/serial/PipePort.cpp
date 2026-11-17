#include "serial/PipePort.h"

#ifdef Q_OS_WIN

#include <QTimer>
#include <QWinEventNotifier>

#include <atomic>

#include <windows.h>

namespace {
constexpr qsizetype keep = 65536;
}

// One OVERLAPPED serves the connection and then the reads, the other the writes.
struct PipePort::Io
{
    enum Op { None, Connecting, Reading };
    HANDLE pipe = INVALID_HANDLE_VALUE;
    OVERLAPPED readOv{};
    OVERLAPPED writeOv{};
    Op op = None;
    bool writing = false;
    QByteArray inFlight; // the bytes of the write in flight
    char buffer[4096];
};

PipePort::PipePort(QObject *parent)
    : QObject(parent)
{
}

PipePort::~PipePort()
{
    close();
}

bool PipePort::open(QString *error)
{
    close();
    static std::atomic<int> counter{0};
    HANDLE pipe = INVALID_HANDLE_VALUE;
    QString path;
    for (int attempt = 0; attempt < 16 && pipe == INVALID_HANDLE_VALUE; ++attempt) {
        path = QStringLiteral("\\\\.\\pipe\\qmodem-%1-%2").arg(GetCurrentProcessId()).arg(++counter);
        pipe = CreateNamedPipeW(reinterpret_cast<const wchar_t *>(path.utf16()),
                                PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                                1, DWORD(keep), DWORD(keep), 0, nullptr);
        if (pipe == INVALID_HANDLE_VALUE && GetLastError() != ERROR_ACCESS_DENIED) break; // not a name clash
    }
    if (pipe == INVALID_HANDLE_VALUE) {
        if (error) *error = qt_error_string(int(GetLastError()));
        return false;
    }
    const HANDLE readHandle = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    const HANDLE writeHandle = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!readHandle || !writeHandle) {
        if (error) *error = qt_error_string(int(GetLastError()));
        if (readHandle) CloseHandle(readHandle);
        if (writeHandle) CloseHandle(writeHandle);
        CloseHandle(pipe);
        return false;
    }
    m_io = new Io;
    m_io->pipe = pipe;
    m_io->readOv.hEvent = readHandle;
    m_io->writeOv.hEvent = writeHandle;
    m_path = path;
    // The notifiers may outlive close() by a turn of the event loop: they own the events.
    m_readNotifier = new QWinEventNotifier(readHandle, this);
    connect(m_readNotifier, &QObject::destroyed, [readHandle] { CloseHandle(readHandle); });
    connect(m_readNotifier, &QWinEventNotifier::activated, this, [this] { readEvent(); });
    m_writeNotifier = new QWinEventNotifier(writeHandle, this);
    connect(m_writeNotifier, &QObject::destroyed, [writeHandle] { CloseHandle(writeHandle); });
    connect(m_writeNotifier, &QWinEventNotifier::activated, this, [this] { writeEvent(); });
    listen();
    return true;
}

void PipePort::close()
{
    for (QWinEventNotifier *n : { m_readNotifier, m_writeNotifier }) {
        if (!n) continue;
        n->setEnabled(false);
        n->deleteLater();
    }
    m_readNotifier = m_writeNotifier = nullptr;
    if (m_io) {
        CancelIoEx(m_io->pipe, nullptr);
        DWORD n = 0;
        if (m_io->op != Io::None) GetOverlappedResult(m_io->pipe, &m_io->readOv, &n, TRUE);
        if (m_io->writing) GetOverlappedResult(m_io->pipe, &m_io->writeOv, &n, TRUE);
        CloseHandle(m_io->pipe);
        delete m_io;
        m_io = nullptr;
    }
    m_connected = false;
    m_out.clear();
}

void PipePort::listen()
{
    m_connected = false;
    m_io->op = Io::Connecting;
    if (ConnectNamedPipe(m_io->pipe, &m_io->readOv)) return; // the event is set: readEvent() takes it
    switch (GetLastError()) {
    case ERROR_IO_PENDING:
        return;
    case ERROR_PIPE_CONNECTED: // a client opened the pipe in between
        m_io->op = Io::None;
        QTimer::singleShot(0, this, [this] { if (m_io && !m_connected && m_io->op == Io::None) connectedNow(); });
        return;
    default: // ERROR_NO_DATA: a client came and went already
        m_io->op = Io::None;
        DisconnectNamedPipe(m_io->pipe);
        QTimer::singleShot(10, this, [this] { if (m_io && m_io->op == Io::None && !m_connected) listen(); });
        return;
    }
}

void PipePort::connectedNow()
{
    m_connected = true;
    startRead();
    if (onConnected) onConnected();
}

void PipePort::clientGone()
{
    const bool was = m_connected;
    m_connected = false;
    m_io->op = Io::None;
    if (m_io->writing) {
        CancelIoEx(m_io->pipe, &m_io->writeOv);
        DWORD n = 0;
        GetOverlappedResult(m_io->pipe, &m_io->writeOv, &n, TRUE);
        m_io->writing = false;
    }
    m_io->inFlight.clear();
    m_out.clear();
    DisconnectNamedPipe(m_io->pipe);
    if (was && onDisconnected) onDisconnected();
    if (m_io) listen();
}

void PipePort::startRead()
{
    m_io->op = Io::Reading;
    if (!ReadFile(m_io->pipe, m_io->buffer, DWORD(sizeof m_io->buffer), nullptr, &m_io->readOv)
        && GetLastError() != ERROR_IO_PENDING) {
        m_io->op = Io::None;
        QTimer::singleShot(0, this, [this] { if (m_io && m_connected && m_io->op == Io::None) clientGone(); });
    }
}

void PipePort::readEvent()
{
    if (!m_io) return;
    DWORD n = 0;
    if (m_io->op == Io::Connecting) {
        const bool ok = GetOverlappedResult(m_io->pipe, &m_io->readOv, &n, FALSE);
        if (!ok && GetLastError() == ERROR_IO_INCOMPLETE) return;
        m_io->op = Io::None;
        if (ok) connectedNow();
        else clientGone();
        return;
    }
    if (m_io->op != Io::Reading) return;
    QByteArray chunk;
    bool gone = false;
    for (int i = 0; i < 64; ++i) {
        if (!GetOverlappedResult(m_io->pipe, &m_io->readOv, &n, FALSE)) {
            const DWORD code = GetLastError();
            if (code == ERROR_IO_INCOMPLETE) break;
            if (code != ERROR_MORE_DATA) { gone = true; break; }
        }
        chunk.append(m_io->buffer, qsizetype(n));
        startRead();
        if (m_io->op != Io::Reading || n == 0 || !HasOverlappedIoCompleted(&m_io->readOv)) break;
    }
    if (!chunk.isEmpty() && onData) onData(chunk);
    if (gone && m_io) clientGone();
}

void PipePort::write(const QByteArray &data)
{
    if (!m_io || !m_connected) return;
    m_out += data;
    if (m_out.size() > keep) m_out.remove(0, m_out.size() - keep);
    flush();
}

qsizetype PipePort::pending() const
{
    return m_out.size() + (m_io ? m_io->inFlight.size() : 0);
}

void PipePort::flush()
{
    if (!m_io || !m_connected || m_io->writing || m_out.isEmpty()) return;
    m_io->inFlight = m_out;
    m_out.clear();
    if (!WriteFile(m_io->pipe, m_io->inFlight.constData(), DWORD(m_io->inFlight.size()), nullptr, &m_io->writeOv)
        && GetLastError() != ERROR_IO_PENDING) {
        m_io->inFlight.clear(); // the client is gone: the read side notices and listens again
        return;
    }
    m_io->writing = true; // done or not, the event is set when it completes
}

void PipePort::writeEvent()
{
    if (!m_io || !m_io->writing) return;
    DWORD n = 0;
    const bool ok = GetOverlappedResult(m_io->pipe, &m_io->writeOv, &n, FALSE);
    if (!ok && GetLastError() == ERROR_IO_INCOMPLETE) return;
    m_io->writing = false;
    if (ok && qsizetype(n) < m_io->inFlight.size()) m_out.prepend(m_io->inFlight.mid(qsizetype(n)));
    m_io->inFlight.clear();
    flush();
}

#endif // Q_OS_WIN
