#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>

class QSocketNotifier;
class QWinEventNotifier;

// Minimal raw termios port. The Quectel `option` driver rejects some termios
// changes (minicom's "Failed to set baud rate"), so settings are best effort:
// the port is usable as long as open() succeeds. USB serial ignores the baud
// rate anyway.
//
// On Windows the same interface sits on a Win32 handle with overlapped I/O:
// `COMn` opens `\\.\COMn`, and a path that already starts with `\\` (a named
// pipe, `\\.\pipe\name`) opens as it is. Comm settings are best effort there
// too, since a pipe has none.
class SerialPort : public QObject
{
    Q_OBJECT
public:
    explicit SerialPort(QObject *parent = nullptr);
    ~SerialPort() override;

    // `exclusive` sets TIOCEXCL so other non-root programs cannot open the
    // port and interleave with our commands. Windows opens every port without
    // sharing, so it has no effect there.
    bool open(const QString &path, bool exclusive, QString *error = nullptr);
    void close();
#ifdef Q_OS_WIN
    bool isOpen() const { return m_io != nullptr; }
#else
    bool isOpen() const { return m_fd >= 0; }
#endif
    QString path() const { return m_path; }

    bool write(const QByteArray &data, QString *error = nullptr);

signals:
    void dataReceived(const QByteArray &data);
    // Device vanished (module reboot, unplug) or a read error occurred.
    void lost(const QString &reason);

private:
    void onReadable();

    QString m_path;
#ifdef Q_OS_WIN
    struct WinIo;
    bool startRead(QString *error);
    WinIo *m_io = nullptr;
    QWinEventNotifier *m_notifier = nullptr;
#else
    int m_fd = -1;
    QSocketNotifier *m_notifier = nullptr;
#endif
};
