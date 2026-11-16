#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>

class QSocketNotifier;

// Minimal raw termios port. The Quectel `option` driver rejects some termios
// changes (minicom's "Failed to set baud rate"), so settings are best effort:
// the port is usable as long as open() succeeds. USB serial ignores the baud
// rate anyway. On Windows, open() fails until the Win32 backend exists
// (docs/WINDOWS-PORT.md, phase 2).
class SerialPort : public QObject
{
    Q_OBJECT
public:
    explicit SerialPort(QObject *parent = nullptr);
    ~SerialPort() override;

    // `exclusive` sets TIOCEXCL so other non-root programs cannot open the
    // port and interleave with our commands.
    bool open(const QString &path, bool exclusive, QString *error = nullptr);
    void close();
    bool isOpen() const { return m_fd >= 0; }
    QString path() const { return m_path; }

    bool write(const QByteArray &data, QString *error = nullptr);

signals:
    void dataReceived(const QByteArray &data);
    // Device vanished (module reboot, unplug) or a read error occurred.
    void lost(const QString &reason);

private:
    void onReadable();

    int m_fd = -1;
    QString m_path;
    QSocketNotifier *m_notifier = nullptr;
};
