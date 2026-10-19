#include "serial/Pty.h"

#include <QScopeGuard>
#include <QtTest>
#include <cerrno>
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>

class TstPty : public QObject
{
    Q_OBJECT

private slots:
    void rawPair()
    {
        int master = -1, slave = -1;
        QString path;
        QVERIFY(openRawPty(master, slave, path));
        const auto cleanup = qScopeGuard([&] { ::close(master); ::close(slave); });
        QVERIFY(!path.isEmpty());
        QCOMPARE(path, QString::fromLocal8Bit(::ttyname(slave)));
        for (int fd : {master, slave}) {
            const int flags = ::fcntl(fd, F_GETFL), fdFlags = ::fcntl(fd, F_GETFD);
            QVERIFY(flags >= 0 && (flags & O_NONBLOCK));
            QVERIFY(fdFlags >= 0 && (fdFlags & FD_CLOEXEC));
        }
        termios attrs{};
        QCOMPARE(::tcgetattr(slave, &attrs), 0);
        QVERIFY(!(attrs.c_lflag & (ICANON | ECHO | ISIG)));
        QVERIFY(!(attrs.c_oflag & OPOST));
        QVERIFY(!(attrs.c_iflag & (ICRNL | INLCR | IXON)));

        // Binary CMUX/PPP bytes, including CR/LF, XON/XOFF, NUL and 0xff,
        // must survive in both directions without echo or line processing.
        const QByteArray payload = QByteArray::fromHex("000a0d11137ef9ff");
        auto readAvailable = [](int fd, QByteArray &out) {
            char buffer[64];
            const ssize_t n = ::read(fd, buffer, sizeof buffer);
            if (n > 0) out.append(buffer, n);
            return out;
        };
        QByteArray received;
        QCOMPARE(::write(master, payload.constData(), payload.size()), payload.size());
        QTRY_COMPARE(readAvailable(slave, received), payload);
        received.clear();
        QCOMPARE(::write(slave, payload.constData(), payload.size()), payload.size());
        QTRY_COMPARE(readAvailable(master, received), payload);

        // A client can disconnect and reopen while the retained slave keeps
        // the master alive (simulator startup and CMUX PPP reconnects).
        for (int i = 0; i < 2; ++i) {
            const int client = ::open(path.toLocal8Bit().constData(), O_RDWR | O_NOCTTY | O_NONBLOCK);
            QVERIFY(client >= 0);
            QCOMPARE(::close(client), 0);
        }
        char byte;
        const ssize_t n = ::read(master, &byte, 1);
        const int error = errno; // before QTest's reporting can change it
        QCOMPARE(n, ssize_t(-1));
        QVERIFY(error == EAGAIN || error == EWOULDBLOCK);
    }
};

QTEST_GUILESS_MAIN(TstPty)
#include "tst_pty.moc"
