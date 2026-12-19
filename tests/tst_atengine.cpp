// AtEngine against a pseudo terminal: the test plays the modem on the master side.
// On Windows the modem's side is a named pipe server (serial/PipePort).

#include "at/AtEngine.h"
#include "controller/ModemController.h"
#include "ec25/Ec25Parsers.h"
#include "serial/PipePort.h"
#include "serial/Pty.h"

#include <QSocketNotifier>
#include <QtTest>

#ifndef Q_OS_WIN
#include <unistd.h>
#endif

#ifdef Q_OS_WIN
class FakeModem : public QObject
{
    Q_OBJECT
public:
    FakeModem()
    {
        if (m_port.open()) path = m_port.path();
        m_port.onData = [this](const QByteArray &b) {
            m_rx.append(b);
            int cr;
            while ((cr = m_rx.indexOf('\r')) >= 0) {
                const QString cmd = QString::fromLatin1(m_rx.left(cr)).trimmed();
                m_rx.remove(0, cr + 1);
                received << cmd;
                if (onCommand) onCommand(cmd);
            }
        };
    }

    void write(const QByteArray &b) { m_port.write(b); }
    // The server sees the client a turn of the event loop after it opened.
    bool connected() const { return m_port.isConnected(); }

    QString path;
    QStringList received;
    std::function<void(const QString &)> onCommand;

private:
    PipePort m_port;
    QByteArray m_rx;
};
#else
class FakeModem : public QObject
{
    Q_OBJECT
public:
    FakeModem()
    {
        if (openRawPty(m_master, m_slaveFd, path)) {
            auto *n = new QSocketNotifier(m_master, QSocketNotifier::Read, this);
            connect(n, &QSocketNotifier::activated, this, &FakeModem::readable);
        }
    }
    ~FakeModem() override
    {
        if (m_master >= 0) ::close(m_master);
        if (m_slaveFd >= 0) ::close(m_slaveFd);
    }

    void write(const QByteArray &b)
    {
        if (::write(m_master, b.constData(), b.size()) < 0) { }
    }
    bool connected() const { return true; }

    QString path;
    QStringList received;
    std::function<void(const QString &)> onCommand;

private:
    void readable()
    {
        char buf[512];
        for (;;) {
            const ssize_t n = ::read(m_master, buf, sizeof buf);
            if (n <= 0) break;
            m_rx.append(buf, n);
        }
        int cr;
        while ((cr = m_rx.indexOf('\r')) >= 0) {
            const QString cmd = QString::fromLatin1(m_rx.left(cr)).trimmed();
            m_rx.remove(0, cr + 1);
            received << cmd;
            if (onCommand) onCommand(cmd);
        }
    }

    int m_master = -1;
    int m_slaveFd = -1;
    QByteArray m_rx;
};
#endif

class TstAtEngine : public QObject
{
    Q_OBJECT

private slots:
    void init()
    {
        modem = std::make_unique<FakeModem>();
        QVERIFY(!modem->path.isEmpty());
        engine = std::make_unique<AtEngine>();
        // The engine resyncs with a bare "AT" right after opening.
        modem->onCommand = [this](const QString &cmd) {
            if (cmd == QLatin1String("AT")) modem->write("\r\nOK\r\n");
            else if (handler) handler(cmd);
        };
        QString err;
        QVERIFY2(engine->open(modem->path, true, &err), qPrintable(err));
        QTRY_VERIFY(modem->connected());
    }
    void cleanup()
    {
        handler = nullptr;
        engine.reset();
        modem.reset();
    }

    void simpleCommand()
    {
        handler = [this](const QString &cmd) {
            if (cmd == QLatin1String("AT+CSQ")) modem->write("\r\n+CSQ: 18,99\r\n\r\nOK\r\n");
        };
        AtResult result;
        bool done = false;
        engine->send(QStringLiteral("AT+CSQ"), AtRequest::Poll, [&](const AtResult &r) { result = r; done = true; });
        QTRY_VERIFY(done);
        QVERIFY(result.ok());
        QCOMPARE(result.lines, QStringList({ "+CSQ: 18,99" }));
    }

    void echoIsIgnored()
    {
        handler = [this](const QString &cmd) {
            modem->write(cmd.toLatin1() + "\r\r\nQuectel\r\nEC25\r\nRevision: EC25EFAR08A07M4G\r\n\r\nOK\r\n");
        };
        AtResult result;
        bool done = false;
        engine->send(QStringLiteral("ATI"), AtRequest::Poll, [&](const AtResult &r) { result = r; done = true; });
        QTRY_VERIFY(done);
        QCOMPARE(result.lines.size(), 3);
        QCOMPARE(result.lines.first(), QStringLiteral("Quectel"));
    }

    void cmeError()
    {
        handler = [this](const QString &) { modem->write("\r\n+CME ERROR: 516\r\n"); };
        AtResult result;
        bool done = false;
        engine->send(QStringLiteral("AT+QGPSLOC=2"), AtRequest::Poll, [&](const AtResult &r) { result = r; done = true; });
        QTRY_VERIFY(done);
        QCOMPARE(result.status, AtResult::Status::CmeError);
        QCOMPARE(result.errorCode, 516);
        QCOMPARE(result.errorText, QStringLiteral("GNSS: no fix yet"));
        QCOMPARE(result.finalLine(), QStringLiteral("+CME ERROR: 516"));
    }

    void urcDuringCommand()
    {
        handler = [this](const QString &) {
            modem->write("\r\n+CEREG: 5\r\n\r\n^SCTM_B: -1\r\n\r\n+COPS: 0,0,\"SFR Kigen\",7\r\n\r\nOK\r\n");
        };
        QSignalSpy urcs(engine.get(), &AtEngine::urc);
        AtResult result;
        bool done = false;
        engine->send(QStringLiteral("AT+COPS?"), AtRequest::Poll, [&](const AtResult &r) { result = r; done = true; });
        QTRY_VERIFY(done);
        QCOMPARE(result.lines, QStringList({ "+COPS: 0,0,\"SFR Kigen\",7" }));
        QCOMPARE(urcs.count(), 2);
        QCOMPARE(urcs.at(0).at(0).toString(), QStringLiteral("+CEREG: 5"));
        QCOMPARE(urcs.at(1).at(0).toString(), QStringLiteral("^SCTM_B: -1"));
    }

    void ownPrefixIsNotUrc()
    {
        handler = [this](const QString &) { modem->write("\r\n+CEREG: 0,5\r\n\r\nOK\r\n"); };
        QSignalSpy urcs(engine.get(), &AtEngine::urc);
        AtResult result;
        bool done = false;
        engine->send(QStringLiteral("AT+CEREG?"), AtRequest::Poll, [&](const AtResult &r) { result = r; done = true; });
        QTRY_VERIFY(done);
        QCOMPARE(result.lines.size(), 1);
        QCOMPARE(urcs.count(), 0);
    }

    void urcCompletedPing()
    {
        handler = [this](const QString &) {
            modem->write("\r\nOK\r\n");
            QTimer::singleShot(50, this, [this] { modem->write("\r\n+QPING: 0,\"8.8.8.8\",32,72,255\r\n"); });
            QTimer::singleShot(100, this, [this] { modem->write("\r\n+QPING: 0,1,1,0,72,72,72\r\n"); });
        };
        AtRequest req;
        req.command = QStringLiteral("AT+QPING=1,\"8.8.8.8\",4,1");
        req.timeoutMs = 3000;
        req.urcPrefix = QStringLiteral("+QPING");
        req.urcDone = &Ec25Parsers::qpingComplete;
        AtResult result;
        bool done = false;
        req.callback = [&](const AtResult &r) { result = r; done = true; };
        engine->send(std::move(req));
        QTRY_VERIFY(done);
        QVERIFY(result.ok());
        QCOMPARE(result.urcLines.size(), 2);
        QCOMPARE(Ec25Parsers::qping(result.urcLines).value("received").toInt(), 1);
    }

    void timeoutThenResync()
    {
        handler = [this](const QString &cmd) {
            if (cmd == QLatin1String("AT+SLOW")) return; // never answers
            modem->write("\r\nOK\r\n");
        };
        AtResult first;
        AtResult second;
        int done = 0;
        engine->send(QStringLiteral("AT+SLOW"), AtRequest::Poll, [&](const AtResult &r) { first = r; ++done; }, 300);
        engine->send(QStringLiteral("AT+NEXT"), AtRequest::Poll, [&](const AtResult &r) { second = r; ++done; }, 1000);
        QTRY_COMPARE(done, 2);
        QCOMPARE(first.status, AtResult::Status::Timeout);
        QVERIFY(second.ok());
        // A resync "AT" was sent between the two commands.
        const int slow = int(modem->received.indexOf(QStringLiteral("AT+SLOW")));
        QCOMPARE(modem->received.value(slow + 1), QStringLiteral("AT"));
        QCOMPARE(modem->received.value(slow + 2), QStringLiteral("AT+NEXT"));
    }

    void earlyNordicNotification()
    {
        handler = [this](const QString &) {
            modem->write("\r\n%NCELLMEAS: 1\r\n");
            QTimer::singleShot(80, this, [this] { modem->write("\r\nOK\r\n"); });
        };
        AtRequest req;
        req.command = QStringLiteral("AT%NCELLMEAS");
        req.urcPrefix = QStringLiteral("%NCELLMEAS");
        bool done = false;
        req.callback = [&](const AtResult &r) {
            QVERIFY(r.ok());
            QVERIFY(r.lines.isEmpty());
            QCOMPARE(r.urcLines, QStringList{ "%NCELLMEAS: 1" });
            done = true;
        };
        engine->send(std::move(req));
        QTRY_VERIFY(modem->received.contains(QStringLiteral("AT%NCELLMEAS")));
        QVERIFY(!done); // A notification alone cannot replace the final OK.
        QTRY_VERIFY(done);
    }

    void sharedPortGnss()
    {
        const QString pvt = "#XGPS: 48.858370,2.294480,82,5,1,90,\"2026-10-04 12:30:00\"";
        handler = [this, pvt](const QString &) {
            modem->write("\r\n$GPGGA,123000,4851.5022,N,00217.6688,E,1,08,1.0,47,M,35,M,,*00\r\n"
                         + pvt.toLatin1() + "\r\n#XGPS: 1,1\r\nOK\r\n");
        };
        QSignalSpy nmea(engine.get(), &AtEngine::nmeaSentence);
        QSignalSpy urcs(engine.get(), &AtEngine::urc);
        bool done = false;
        engine->send(QStringLiteral("AT#XGPS?"), AtRequest::Poll, [&](const AtResult &r) {
            QVERIFY(r.ok());
            QCOMPARE(r.lines, QStringList{ "#XGPS: 1,1" });
            done = true;
        });
        QTRY_VERIFY(done);
        QCOMPARE(nmea.size(), 1);
        QCOMPARE(urcs.size(), 1);
        QCOMPARE(urcs[0][0].toString(), pvt);
    }

    void cancellationCallbacksCanChangeQueue()
    {
        handler = [this](const QString &) {
            QTimer::singleShot(100, this, [this] { modem->write("\r\nOK\r\n"); });
        };
        engine->send(QStringLiteral("AT+BUSY"), AtRequest::Poll, nullptr);
        QTRY_VERIFY(modem->received.contains(QStringLiteral("AT+BUSY")));
        int cancelled = 0;
        bool newDone = false;
        engine->send(QStringLiteral("AT+FIRST"), AtRequest::Poll, [&](const AtResult &r) {
            QCOMPARE(r.status, AtResult::Status::Aborted);
            ++cancelled;
            engine->cancelTag(QStringLiteral("other"));
            engine->send(QStringLiteral("AT+NEW"), AtRequest::Interactive, [&](const AtResult &r) { newDone = r.ok(); });
        }, 1000, QStringLiteral("cancel"));
        for (const auto &tag : { "other", "cancel" }) {
            engine->send(QStringLiteral("AT+OLD"), AtRequest::Poll, [&](const AtResult &r) {
                QCOMPARE(r.status, AtResult::Status::Aborted);
                ++cancelled;
            }, 1000, QLatin1String(tag));
        }
        engine->cancelTag(QStringLiteral("cancel"));
        QCOMPARE(cancelled, 3);
        QTRY_VERIFY(newDone);
        QVERIFY(!modem->received.contains(QStringLiteral("AT+OLD")));
    }

    void priorityOrder()
    {
        handler = [this](const QString &) { QTimer::singleShot(20, this, [this] { modem->write("\r\nOK\r\n"); }); };
        QStringList order;
        // First command occupies the line; the rest queue by priority.
        engine->send(QStringLiteral("AT+BUSY"), AtRequest::Poll, [&](const AtResult &) { order << "busy"; });
        QTRY_VERIFY(modem->received.contains(QStringLiteral("AT+BUSY")));
        engine->send(QStringLiteral("AT+POLL"), AtRequest::Poll, [&](const AtResult &) { order << "poll"; });
        engine->send(QStringLiteral("AT+USER"), AtRequest::Interactive, [&](const AtResult &) { order << "user"; });
        QTRY_COMPARE(order.size(), 3);
        QCOMPARE(order, QStringList({ "busy", "user", "poll" }));
    }

    void activityStates()
    {
        handler = [this](const QString &) { QTimer::singleShot(80, this, [this] { modem->write("\r\n+CSQ: 18,99\r\n\r\nOK\r\n"); }); };
        QTRY_COMPARE(engine->activity(), int(AtEngine::Idle)); // after the open-time resync settles
        QList<int> seen;
        connect(engine.get(), &AtEngine::activityChanged, this, [&] { seen << engine->activity(); });
        bool done = false;
        engine->send(QStringLiteral("AT+CSQ"), AtRequest::Poll, [&](const AtResult &) { done = true; });
        QTRY_VERIFY(done);
        QTRY_COMPARE(engine->activity(), int(AtEngine::Idle));
        QCOMPARE(seen, QList<int>({ AtEngine::Sending, AtEngine::Receiving, AtEngine::Idle }));
    }

    void secretsAreMasked()
    {
        QCOMPARE(AtEngine::maskSecrets(QStringLiteral("AT+CPIN=\"1234\"")), QStringLiteral("AT+CPIN=\"****\""));
        QCOMPARE(AtEngine::maskSecrets(QStringLiteral("AT+CPWD=\"SC\",\"1111\",\"2222\"")), QStringLiteral("AT+CPWD=\"****\",\"****\",\"****\""));
        handler = [this](const QString &) { modem->write("\r\nOK\r\n"); };
        QSignalSpy sent(engine.get(), &AtEngine::lineSent);
        AtRequest req;
        req.command = QStringLiteral("AT+CPIN=\"1234\"");
        req.sensitive = true;
        bool done = false;
        req.callback = [&](const AtResult &r) { QCOMPARE(r.command, QStringLiteral("AT+CPIN=\"****\"")); done = true; };
        engine->send(std::move(req));
        QTRY_VERIFY(done);
        QCOMPARE(sent.last().at(0).toString(), QStringLiteral("AT+CPIN=\"****\""));
        QVERIFY(modem->received.contains(QStringLiteral("AT+CPIN=\"1234\"")));
    }

    void masksAllSensitiveArguments()
    {
        for (const QString &cmd : { QStringLiteral("AT+CPIN=1234"),
                                    QStringLiteral("AT+CLCK=\"SC\",1,1234"),
                                    QStringLiteral("AT+CPWD=\"SC\",1234,\"1234\""),
                                    QStringLiteral("AT!ENTERCND=\"1234"),
                                    QStringLiteral("AT+CFUN=1;+CPIN=1234;+CSQ?") }) {
            const QString shown = AtEngine::maskSecrets(cmd);
            QVERIFY(shown.contains(QStringLiteral("****")));
            QVERIFY(!shown.contains(QStringLiteral("1234")));
        }
    }

    void rejectsMultipleCommandsAndNul()
    {
        int callbacks = 0;
        QSignalSpy sent(engine.get(), &AtEngine::lineSent);
        for (const QString &cmd : { QStringLiteral("AT\rAT+BAD"), QStringLiteral("AT\nAT+BAD"),
                                    QStringLiteral("AT\0AT+BAD") }) {
            engine->send(cmd, AtRequest::Interactive, [&](const AtResult &r) {
                QCOMPARE(r.status, AtResult::Status::Error);
                ++callbacks;
            });
        }
        QCOMPARE(callbacks, 3);
        QCOMPARE(engine->queueLength(), 0);
        QCOMPARE(sent.count(), 0);
        QVERIFY(modem->received.isEmpty());
    }

    void reservesTransportChangesInChains()
    {
        int rejected = 0;
        for (const QString &cmd : { QStringLiteral("AT#XCMUX=1"), QStringLiteral("AT+CSQ;#XCMUXCLD"),
                                    QStringLiteral("AT+CSQ;at+cmux =0") }) {
            engine->send(cmd, AtRequest::Interactive, [&](const AtResult &r) {
                QCOMPARE(r.status, AtResult::Status::Error);
                QVERIFY(r.errorText.contains("CMUX"));
                ++rejected;
            });
        }
        QCOMPARE(rejected, 3);
        QCOMPARE(engine->queueLength(), 0);
        const QString quoted = QStringLiteral("AT+TEST=\"a;#XCMUX=1\"");
        engine->send(quoted, AtRequest::Interactive, {});
        QCOMPARE(engine->queueLength(), 1);
    }

    void sensitiveEchoIsNotPublished()
    {
        handler = [this](const QString &cmd) {
            modem->write(cmd.toLatin1() + "\r\nOK\r\n" + cmd.toLatin1() + "\r\n+DONE: 1\r\n");
        };
        QSignalSpy lines(engine.get(), &AtEngine::lineReceived);
        QSignalSpy urcs(engine.get(), &AtEngine::urc);
        AtRequest req;
        req.command = QStringLiteral("AT+CPIN=1234");
        req.urcPrefix = QStringLiteral("+DONE");
        req.sensitive = true;
        bool done = false;
        req.callback = [&](const AtResult &r) { QVERIFY(r.ok()); done = true; };
        engine->send(std::move(req));
        QTRY_VERIFY(done);
        QCOMPARE(urcs.count(), 0);
        QVERIFY(!lines.isEmpty());
        for (const auto &entry : lines)
            QVERIFY(!entry.at(0).toString().contains(QStringLiteral("1234")));
    }

    // A modem that answers the first AT, then stays silent (ATI and AT+CGMM time
    // out) must end "unresponsive", never "ready" with polling on a dead port.
    void silentModemIsNotReady()
    {
        FakeModem silent; // the fixture's engine holds `modem` exclusively
        QVERIFY(!silent.path.isEmpty());
        // Answer the engine's resync AT and the session's first AT, nothing else.
        int answered = 0;
        silent.onCommand = [&](const QString &cmd) {
            if (answered < 2 && cmd.compare(QLatin1String("AT"), Qt::CaseInsensitive) == 0) {
                ++answered;
                silent.write("\r\nOK\r\n");
            }
        };
        ModemController controller(nullptr);
        controller.setPortOverrides(silent.path, QString());
        bool wasReady = false;
        connect(&controller, &ModemController::sessionChanged, this, [&] { if (controller.ready()) wasReady = true; });
        controller.start();
        QTRY_COMPARE_WITH_TIMEOUT(controller.state(), QStringLiteral("unresponsive"), 20000);
        QVERIFY(!wasReady);
        QVERIFY(silent.received.contains(QStringLiteral("ATI")));
        controller.shutdown();
    }

private:
    std::unique_ptr<FakeModem> modem;
    std::unique_ptr<AtEngine> engine;
    std::function<void(const QString &)> handler;

};

QTEST_GUILESS_MAIN(TstAtEngine)
#include "tst_atengine.moc"
