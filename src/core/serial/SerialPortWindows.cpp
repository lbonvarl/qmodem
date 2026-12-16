#include "serial/SerialPort.h"

#ifdef Q_OS_WIN
#include <QSerialPort>

SerialPort::SerialPort(QObject *parent)
    : QObject(parent)
    , m_serial(new QSerialPort(this))
{
    connect(m_serial, &QSerialPort::readyRead, this, [this] {
        const QByteArray bytes = m_serial->readAll();
        if (!bytes.isEmpty()) emit dataReceived(bytes);
    });
    // Defer cleanup so a synchronous error during write() cannot invalidate the
    // request that the AT engine is still processing.
    connect(m_serial, &QSerialPort::errorOccurred, this, [this](QSerialPort::SerialPortError code) {
        if (!isOpen() || m_serial->error() != code) return;
        if (code != QSerialPort::ResourceError && code != QSerialPort::ReadError &&
            code != QSerialPort::WriteError) return;
        const QString reason = m_serial->errorString();
        close();
        emit lost(reason);
    }, Qt::QueuedConnection);
}

SerialPort::~SerialPort() { close(); }

bool SerialPort::open(const QString &path, bool exclusive, QString *error)
{
    Q_UNUSED(exclusive); // Windows COM devices always open exclusively.
    close();
    m_serial->setPortName(path);
    m_serial->setBaudRate(QSerialPort::Baud115200);
    m_serial->setDataBits(QSerialPort::Data8);
    m_serial->setParity(QSerialPort::NoParity);
    m_serial->setStopBits(QSerialPort::OneStop);
    m_serial->setFlowControl(QSerialPort::NoFlowControl);
    if (!m_serial->open(QIODevice::ReadWrite)) {
        if (error) *error = m_serial->errorString();
        return false;
    }
    m_serial->clear();
    m_serial->clearError();
    m_path = path;
    return true;
}

void SerialPort::close()
{
    if (m_serial->isOpen()) m_serial->close();
    m_path.clear();
}

bool SerialPort::isOpen() const { return m_serial->isOpen(); }

bool SerialPort::write(const QByteArray &data, QString *error)
{
    if (m_serial->write(data) == data.size()) return true;
    if (error) *error = m_serial->errorString();
    return false;
}
#endif
