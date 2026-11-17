#pragma once

#include <QtGlobal>

#ifdef Q_OS_WIN

#include <QByteArray>
#include <QObject>
#include <QString>

#include <functional>

class QWinEventNotifier;

// Windows: the server end of a virtual serial port, where Linux and macOS use a
// PTY's master side (serial/Pty). It is a named pipe, \\.\pipe\qmodem-<pid>-<n>,
// that SerialPort opens as it opens COMn. One client at a time: a second opener
// gets "busy", as with a COM port. When the client goes, the pipe listens again.
// Output written while no client is connected is dropped, as opening a PTY
// flushes it. Callbacks rather than signals: it is used from tools/sim and the
// tests, which have no moc for core headers.
class PipePort : public QObject
{
public:
    explicit PipePort(QObject *parent = nullptr);
    ~PipePort() override;

    bool open(QString *error = nullptr);
    void close();
    bool isOpen() const { return m_io != nullptr; }
    QString path() const { return m_path; }
    bool isConnected() const { return m_connected; }

    // Queued and written as the client reads; at most 64 KiB is kept, as
    // qmodem-sim keeps for a PTY nobody reads.
    void write(const QByteArray &data);
    qsizetype pending() const;

    std::function<void(const QByteArray &)> onData;
    std::function<void()> onConnected;
    std::function<void()> onDisconnected;

private:
    struct Io;
    void listen();
    void connectedNow();
    void clientGone();
    void startRead();
    void readEvent();
    void writeEvent();
    void flush();

    Io *m_io = nullptr;
    QString m_path;
    bool m_connected = false;
    QByteArray m_out;
    QWinEventNotifier *m_readNotifier = nullptr;
    QWinEventNotifier *m_writeNotifier = nullptr;
};

#endif // Q_OS_WIN
