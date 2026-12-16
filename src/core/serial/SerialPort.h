#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>

class QSocketNotifier;
class QSerialPort;

// Raw serial port using termios on Unix and Qt Serial Port on Windows. The Quectel `option` driver rejects some termios
// changes (minicom's "Failed to set baud rate"), so settings are best effort:
// the port is usable as long as open() succeeds. USB serial ignores the baud
// rate anyway.
class SerialPort : public QObject
{
    Q_OBJECT
public:
    explicit SerialPort(QObject *parent = nullptr);
    ~SerialPort() override;

    // `exclusive` sets TIOCEXCL so other non-root programs cannot open the
    // port and interleave with our commands. Windows opens COM ports exclusively.
    bool open(const QString &path, bool exclusive, QString *error = nullptr);
    void close();
    bool isOpen() const;
    QString path() const { return m_path; }

    bool write(const QByteArray &data, QString *error = nullptr);

signals:
    void dataReceived(const QByteArray &data);
    // Device vanished (module reboot, unplug) or a read error occurred.
    void lost(const QString &reason);

private:
    QString m_path;
#ifdef Q_OS_WIN
    QSerialPort *m_serial;
#else
    void onReadable();
    int m_fd = -1;
    QSocketNotifier *m_notifier = nullptr;
#endif
};
