// The Win32 SerialPort backend, without hardware: a named pipe server stands in
// for the modem, and SerialPort opens the client end as it opens \\.\COMn (the
// comm calls fail on a pipe and are best effort). Windows only; the POSIX
// backend is exercised on PTYs by tst_atengine and the session suites.

#include "serial/PipePort.h"
#include "serial/SerialPort.h"

#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QSignalSpy>
#include <QTest>

#include <memory>

#include <windows.h>

namespace {

// One pipe instance, served from the test's thread. Its I/O is overlapped and
// pumps the event loop while it waits, so SerialPort's reads keep running.
class PipeServer
{
public:
    explicit PipeServer(DWORD bufferSize = 65536)
    {
        static int counter = 0;
        m_name = QStringLiteral("\\\\.\\pipe\\qmodem-tst-serialport-%1-%2").arg(GetCurrentProcessId()).arg(++counter);
        m_handle = CreateNamedPipeW(reinterpret_cast<const wchar_t *>(m_name.utf16()),
                                    PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                    PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                                    1, bufferSize, bufferSize, 0, nullptr);
        m_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    }
    ~PipeServer()
    {
        if (m_handle != INVALID_HANDLE_VALUE) {
            CancelIoEx(m_handle, nullptr);
            CloseHandle(m_handle);
        }
        if (m_event) CloseHandle(m_event);
    }
    PipeServer(const PipeServer &) = delete;
    PipeServer &operator=(const PipeServer &) = delete;

    bool valid() const { return m_handle != INVALID_HANDLE_VALUE && m_event; }
    QString name() const { return m_name; }

    // A new instance takes a client at once; after disconnect() it does again
    // only once listen() ran. accept() completes the connection.
    void listen()
    {
        m_connect = overlapped();
        m_listening = true;
        if (ConnectNamedPipe(m_handle, &m_connect)) { m_state = Connected; return; }
        const DWORD code = GetLastError();
        m_state = code == ERROR_PIPE_CONNECTED ? Connected : code == ERROR_IO_PENDING ? Pending : Failed;
    }

    bool accept()
    {
        if (!m_listening) listen();
        m_listening = false;
        return m_state == Connected || (m_state == Pending && finish(m_connect));
    }

    bool write(const QByteArray &data)
    {
        qsizetype written = 0;
        while (written < data.size()) {
            OVERLAPPED ov = overlapped();
            if (!WriteFile(m_handle, data.constData() + written, DWORD(data.size() - written), nullptr, &ov)
                && GetLastError() != ERROR_IO_PENDING)
                return false;
            DWORD n = 0;
            if (!finish(ov, &n)) return false;
            written += n;
        }
        return true;
    }

    QByteArray read(qsizetype size)
    {
        QByteArray out;
        char buffer[8192];
        while (out.size() < size) {
            OVERLAPPED ov = overlapped();
            const DWORD want = DWORD(qMin<qsizetype>(size - out.size(), sizeof buffer));
            if (!ReadFile(m_handle, buffer, want, nullptr, &ov) && GetLastError() != ERROR_IO_PENDING) break;
            DWORD n = 0;
            if (!finish(ov, &n)) break;
            out.append(buffer, n);
        }
        return out;
    }

    void disconnect() { DisconnectNamedPipe(m_handle); }

private:
    OVERLAPPED overlapped()
    {
        OVERLAPPED ov{};
        ov.hEvent = m_event;
        return ov;
    }

    // Waits for the operation while SerialPort's notifier keeps being served.
    bool finish(OVERLAPPED &ov, DWORD *transferred = nullptr)
    {
        const QDeadlineTimer deadline(10000);
        while (!HasOverlappedIoCompleted(&ov)) {
            if (deadline.hasExpired()) {
                CancelIoEx(m_handle, &ov);
                DWORD ignored = 0;
                GetOverlappedResult(m_handle, &ov, &ignored, TRUE);
                return false;
            }
            QTest::qWait(1);
        }
        DWORD n = 0;
        const bool ok = GetOverlappedResult(m_handle, &ov, &n, FALSE);
        if (transferred) *transferred = n;
        return ok;
    }

    QString m_name;
    HANDLE m_handle = INVALID_HANDLE_VALUE;
    HANDLE m_event = nullptr;
    OVERLAPPED m_connect{};
    bool m_listening = false;
    enum { Pending, Connected, Failed } m_state = Failed;
};

QByteArray pattern(qsizetype size)
{
    QByteArray bytes(size, Qt::Uninitialized);
    for (qsizetype i = 0; i < size; ++i) bytes[i] = char((i * 7 + i / 256) & 0xff);
    return bytes;
}

} // namespace

class TstSerialPort : public QObject
{
    Q_OBJECT

private slots:
    void missingPort()
    {
        SerialPort port;
        QString error;
        QVERIFY(!port.open(QStringLiteral("COM250"), true, &error));
        QVERIFY2(error.startsWith(QLatin1String("no such port")), qPrintable(error));
        QVERIFY(!port.isOpen());
        QVERIFY(!port.write("AT\r", &error));
        QCOMPARE(error, QStringLiteral("port not open"));
    }

    void exchange()
    {
        PipeServer server;
        QVERIFY(server.valid());
        SerialPort port;
        QString error;
        QVERIFY2(port.open(server.name(), true, &error), qPrintable(error));
        QVERIFY(port.isOpen());
        QCOMPARE(port.path(), server.name());
        QVERIFY(server.accept());

        QByteArray received;
        connect(&port, &SerialPort::dataReceived, this, [&received](const QByteArray &bytes) { received += bytes; });
        QVERIFY(port.write("AT+CGMM\r", &error));
        QCOMPARE(server.read(8), QByteArray("AT+CGMM\r"));
        QVERIFY(server.write("\r\nnRF9151-LACA\r\n\r\nOK\r\n"));
        QTRY_COMPARE(received, QByteArray("\r\nnRF9151-LACA\r\n\r\nOK\r\n"));
    }

    // Every byte value both ways, and more than the read buffer inbound.
    void binaryAndBulk()
    {
        PipeServer server;
        SerialPort port;
        QString error;
        QVERIFY2(port.open(server.name(), false, &error), qPrintable(error));
        QVERIFY(server.accept());
        QByteArray received;
        connect(&port, &SerialPort::dataReceived, this, [&received](const QByteArray &bytes) { received += bytes; });

        const QByteArray out = pattern(8192);
        QVERIFY2(port.write(out, &error), qPrintable(error));
        QCOMPARE(server.read(out.size()), out);

        const QByteArray in = pattern(1 << 20);
        QVERIFY(server.write(in));
        QTRY_COMPARE(received.size(), in.size());
        QVERIFY(received == in);
    }

    void peerGone()
    {
        PipeServer server;
        SerialPort port;
        QVERIFY(port.open(server.name(), true));
        QVERIFY(server.accept());
        QSignalSpy lost(&port, &SerialPort::lost);
        QByteArray received;
        connect(&port, &SerialPort::dataReceived, this, [&received](const QByteArray &bytes) { received += bytes; });

        QVERIFY(server.write("+CEREG: 1\r\n"));
        QTRY_COMPARE(received, QByteArray("+CEREG: 1\r\n"));
        server.disconnect();
        QTRY_COMPARE(lost.size(), 1);
        QCOMPARE(lost.at(0).at(0).toString(), QStringLiteral("device closed"));
        QVERIFY(!port.isOpen());
        QString error;
        QVERIFY(!port.write("AT\r", &error));
    }

    // One instance, like a COM port: a second opener is told the port is busy,
    // which ModemController turns into its port-busy state.
    void busy()
    {
        PipeServer server;
        SerialPort first, second;
        QVERIFY(first.open(server.name(), true));
        QString error;
        QVERIFY(!second.open(server.name(), true, &error));
        QVERIFY2(error.contains(QLatin1String("busy")), qPrintable(error));
    }

    // A peer that stops reading: write() gives up instead of blocking the thread.
    void writeTimeout()
    {
        PipeServer server(4096);
        SerialPort port;
        QVERIFY(port.open(server.name(), true));
        QVERIFY(server.accept());
        QString error;
        QElapsedTimer timer;
        timer.start();
        QVERIFY(!port.write(pattern(4 << 20), &error));
        QCOMPARE(error, QStringLiteral("write timed out"));
        QVERIFY2(timer.elapsed() < 5000, qPrintable(QString::number(timer.elapsed())));
        QVERIFY(port.isOpen());
    }

    // close() with a read in flight, from inside dataReceived, then the port
    // opens again on a fresh connection.
    void closeAndReopen()
    {
        PipeServer server;
        SerialPort port;
        QVERIFY(port.open(server.name(), true));
        QVERIFY(server.accept());
        int chunks = 0;
        connect(&port, &SerialPort::dataReceived, this, [&](const QByteArray &) { ++chunks; port.close(); });
        QVERIFY(server.write("RDY\r\n"));
        QTRY_COMPARE(chunks, 1);
        QVERIFY(!port.isOpen());
        QTest::qWait(20); // the notifier's deferred deletion runs
        QCOMPARE(chunks, 1);

        server.disconnect();
        server.listen();
        QString error;
        QVERIFY2(port.open(server.name(), true, &error), qPrintable(error));
        QVERIFY(server.accept());
        QVERIFY(server.write("OK\r\n"));
        QTRY_COMPARE(chunks, 2);
        port.close();
        port.close();
    }

    // PipePort, the server end that stands in for a PTY's master in qmodem-sim
    // and the tests: clients come and go, one at a time, and what is written
    // while none is connected is dropped, as opening a PTY flushes it.
    void pipePortClients()
    {
        PipePort server;
        QString error;
        QVERIFY2(server.open(&error), qPrintable(error));
        QVERIFY(server.path().startsWith(QLatin1String("\\\\.\\pipe\\qmodem-")));
        QByteArray fromClient;
        int connects = 0, disconnects = 0;
        server.onData = [&](const QByteArray &b) { fromClient += b; };
        server.onConnected = [&] { ++connects; };
        server.onDisconnected = [&] { ++disconnects; };

        server.write("dropped\r\n"); // nobody there
        QCOMPARE(server.pending(), 0);

        for (int round = 1; round <= 3; ++round) {
            SerialPort port;
            QByteArray received;
            connect(&port, &SerialPort::dataReceived, this, [&received](const QByteArray &b) { received += b; });
            QVERIFY2(port.open(server.path(), true, &error), qPrintable(error));
            QTRY_COMPARE(connects, round);
            SerialPort second;
            QVERIFY(!second.open(server.path(), true, &error));
            QVERIFY2(error.contains(QLatin1String("busy")), qPrintable(error));

            QVERIFY(port.write("AT\r", &error));
            QTRY_COMPARE(fromClient, QByteArray("AT\r"));
            fromClient.clear();
            server.write("\r\nOK\r\n");
            QTRY_COMPARE(received, QByteArray("\r\nOK\r\n"));

            // Written as the client reads, in pieces up to what it keeps queued.
            const QByteArray bulk = pattern(300000);
            for (qsizetype i = 0; i < bulk.size(); i += 50000) {
                server.write(bulk.mid(i, 50000));
                QTRY_COMPARE(server.pending(), 0);
            }
            QTRY_COMPARE(received.size(), 6 + bulk.size());
            QVERIFY(received.mid(6) == bulk);

            // More than 64 KiB at once: the newest 64 KiB is kept, as qmodem-sim
            // keeps for a PTY.
            received.clear();
            server.write(bulk.left(100000));
            QTRY_COMPARE(received.size(), 65536);
            QVERIFY(received == bulk.left(100000).right(65536));

            port.close();
            QTRY_COMPARE(disconnects, round);
            QVERIFY(!server.isConnected());
        }
    }

    // A peer that goes away while the server has output queued, and the
    // server closing under its client.
    void pipePortGone()
    {
        auto server = std::make_unique<PipePort>();
        QVERIFY(server->open());
        SerialPort port;
        QSignalSpy lost(&port, &SerialPort::lost);
        QVERIFY(port.open(server->path(), true));
        QTRY_VERIFY(server->isConnected());
        server->write(pattern(200000)); // the client reads it, then is told the device closed
        server.reset();
        QTRY_COMPARE(lost.size(), 1);
        QCOMPARE(lost.at(0).at(0).toString(), QStringLiteral("device closed"));
    }
};

QTEST_GUILESS_MAIN(TstSerialPort)
#include "tst_serialport.moc"
