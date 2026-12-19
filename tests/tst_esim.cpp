// eSIM bridge: APDU/ES10 helpers, the Kigen SDK TCP transport against a fake
// link, end to end through ModemController and qmodem-sim, and the real
// `lpa --tcp` when it is installed.

#include "controller/ModemController.h"
#include "esim/ApduBridge.h"
#include "esim/EsimService.h"
#include "esim/LpaRunner.h"
#include "esim/Ndxml.h"
#include "uicc/Euicc.h"
#include "uicc/EuiccLink.h"
#include "util/Settings.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QElapsedTimer>
#include <QProcess>
#include <QStandardPaths>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>

// ApduBridge authenticates its TCP clients through Linux /proc or Windows' TCP
// table (and fails closed on macOS), so tests that connect a client run there only.
#if defined(Q_OS_LINUX) || defined(Q_OS_WIN)
#define REQUIRE_PEER_CHECK()
#else
#define REQUIRE_PEER_CHECK() QSKIP("the APDU bridge authenticates TCP peers through Linux /proc")
#endif

// Windows has no /bin/sh for the stand-in tools: those cases skip there.
// qmodem-sim serves named pipes there, so its cases run.
#define REQUIRE_SIM()
#ifdef Q_OS_WIN
#define REQUIRE_SHELL() QSKIP("the stand-in tools are POSIX shell scripts")
#else
#define REQUIRE_SHELL()
#endif

namespace {

const QByteArray kIsdr = QByteArray::fromHex("A0000005591010FFFFFFFF8900000100");
const QString kEid = QStringLiteral("89049032123451234512345678901235");

QByteArray hex(const char *h)
{
    return QByteArray::fromHex(h);
}

// A link that answers asynchronously, like the modem queue, and records calls.
// A card reset (resetCard) ends its channels: APDUs on them are refused, as
// the EC25 answers ERROR, and opening fails `failOpens` times while it restarts.
// With `hold`, answers wait in `held` until release(), like AT commands queued
// behind a slow one.
class FakeLink : public EuiccLink
{
public:
    bool ready = true;
    int nextChannel = 7;
    QList<QByteArray> opened;
    QList<int> closed;
    QSet<int> live;
    QList<QPair<int, QByteArray>> sent;
    QString failWith;
    bool failRefused = false;
    int failOpens = 0;
    bool hold = false;
    QList<std::function<void()>> held;
    std::function<QByteArray(const QByteArray &)> respond = [](const QByteArray &) { return hex("9000"); };

    void resetCard() { live.clear(); }
    // Answers what was held; returns how many.
    qsizetype release()
    {
        const QList<std::function<void()>> answers = std::exchange(held, {});
        for (const auto &answer : answers) answer();
        return answers.size();
    }
    bool linkReady() const override { return ready; }
    void openLogicalChannel(const QByteArray &aid, std::function<void(int, const QByteArray &, const QString &)> done) override
    {
        opened << aid;
        int ch = 0;
        if (failOpens > 0) --failOpens;
        else if (aid == kIsdr) ch = nextChannel++;
        if (ch) live.insert(ch);
        answer([done, ch] { done(ch, {}, ch ? QString() : QStringLiteral("not present")); });
    }
    void closeLogicalChannel(int channel, std::function<void()> done) override
    {
        closed << channel;
        live.remove(channel);
        answer([done] { if (done) done(); });
    }
    void transmitApdu(int channel, const QByteArray &apdu, std::function<void(const QByteArray &, const QString &, bool)> done) override
    {
        sent << qMakePair(channel, apdu);
        QString err = failWith;
        bool refused = failRefused;
        if (err.isEmpty() && !live.contains(channel)) {
            err = QStringLiteral("ERROR");
            refused = true;
        }
        const QByteArray r = err.isEmpty() ? respond(apdu) : QByteArray();
        answer([done, r, err, refused] { done(r, err, refused); });
    }

private:
    void answer(std::function<void()> f)
    {
        if (hold) held << std::move(f);
        else QTimer::singleShot(0, std::move(f));
    }
};

// The bridge authenticates its clients through Linux /proc; these tests are
// about what comes after, so they trust their own connection on every system.
class TrustingBridge : public ApduBridge
{
public:
    using ApduBridge::ApduBridge;

protected:
    QString checkPeer(QTcpSocket *) const override { return {}; }
};

// The client side of the SDK's TCP transport.
class SdkClient
{
public:
    QTcpSocket socket;

    bool connectTo(quint16 port)
    {
        socket.connectToHost(QHostAddress::LocalHost, port);
        QElapsedTimer t;
        t.start();
        while (socket.state() != QAbstractSocket::ConnectedState && t.elapsed() < 3000)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        return socket.state() == QAbstractSocket::ConnectedState;
    }

    // Sends one frame and returns the payload of the 'R' answer ("<timeout>" otherwise).
    QByteArray frame(char type, const QByteArray &payload = {}, int timeoutMs = 10000)
    {
        QByteArray f;
        f += type;
        f += char(payload.size() >> 8);
        f += char(payload.size() & 0xff);
        f += payload;
        socket.write(f);
        QByteArray rx;
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < timeoutMs) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            rx += socket.readAll();
            if (rx.size() >= 3) {
                const int len = (quint8(rx.at(1)) << 8) | quint8(rx.at(2));
                if (rx.size() >= 3 + len) return rx.at(0) == 'R' ? rx.mid(3, len) : QByteArray("<bad frame>");
            }
            if (socket.state() != QAbstractSocket::ConnectedState) return "<closed>";
        }
        return "<timeout>";
    }
    QByteArray apdu(const QByteArray &command, int timeoutMs = 10000) { return frame('A', command, timeoutMs); }

    // What the SDK does over TCP to reach the ISD-R: close channel 1, MANAGE
    // CHANNEL, SELECT on the channel it got. Returns the channel (0 on failure).
    int openIsdr()
    {
        if (frame('C').size() != 1) return 0;
        if (apdu(hex("0070800100")) != hex("9000")) return 0;
        const QByteArray mc = apdu(hex("0070000001"));
        if (mc.size() != 3 || mc.right(2) != hex("9000")) return 0;
        const int ch = quint8(mc.at(0));
        const QByteArray sel = apdu(QByteArray(1, char(ch)) + hex("A4040010") + kIsdr + hex("00"));
        return sel.right(2) == hex("9000") ? ch : 0;
    }

    // An ES10 request with GET RESPONSE chaining, as the SDK runs it.
    QByteArray es10(int ch, const QByteArray &request)
    {
        QByteArray cmd = QByteArray(1, char(0x80 | ch)) + hex("E29100") + QByteArray(1, char(request.size())) + request + hex("00");
        QByteArray r = apdu(cmd);
        QByteArray data;
        for (int guard = 0; guard < 20 && r.size() >= 2 && quint8(r.at(r.size() - 2)) == 0x61; ++guard) {
            data += r.left(r.size() - 2);
            r = apdu(QByteArray(1, char(ch)) + hex("C00000") + r.right(1));
        }
        return data + r;
    }
};

// A stand-in for `lpa`: a shell script printing what the tool prints.
QString script(const QTemporaryDir &dir, const QString &name, const QByteArray &body)
{
    const QString path = dir.filePath(name);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return {};
    f.write("#!/bin/sh\n" + body);
    f.close();
    f.setPermissions(f.permissions() | QFileDevice::ExeOwner);
    return path;
}

LpaResult runTool(LpaRunner &runner, const QStringList &args, std::function<void(const QString &, const QString &)> onPrompt = {})
{
    LpaResult result;
    bool done = false;
    QObject ctx;
    QObject::connect(&runner, &LpaRunner::finished, &ctx, [&](const LpaResult &r) { result = r; done = true; });
    QObject::connect(&runner, &LpaRunner::promptRequested, &ctx, [&](const QString &id, const QString &, const QString &text) {
        if (onPrompt) onPrompt(id, text);
    });
    if (!runner.start(args, 1)) return result;
    QElapsedTimer t;
    t.start();
    while (!done && t.elapsed() < 15000) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return result;
}

QString simPort(QProcess &sim, const QStringList &args)
{
    sim.setProgram(QStringLiteral(QMODEM_SIM_PATH));
    sim.setArguments(args);
    sim.start();
    if (!sim.waitForStarted(3000)) return {};
    QElapsedTimer t;
    t.start();
    while (sim.bytesAvailable() < 10 && t.elapsed() < 3000) sim.waitForReadyRead(100);
    QTest::qWait(100);
    for (const QString &line : QString::fromLatin1(sim.readAll()).split(u'\n', Qt::SkipEmptyParts))
        if (line.startsWith(QLatin1String("AT="))) return line.mid(3);
    return {};
}

} // namespace

class TstEsim : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QVERIFY(home.isValid());
        qputenv("XDG_CONFIG_HOME", home.filePath(QStringLiteral("config")).toLocal8Bit());
        qputenv("XDG_STATE_HOME", home.filePath(QStringLiteral("state")).toLocal8Bit());
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, home.filePath(QStringLiteral("config")));
    }

    // ---- helpers

    void apduParsing()
    {
        Euicc::Apdu a = Euicc::parseApdu(hex("81E2910006BF3E035C015A00"));
        QVERIFY(a.valid);
        QCOMPARE(a.cla, quint8(0x81));
        QCOMPARE(a.ins, quint8(0xE2));
        QCOMPARE(a.p1, quint8(0x91));
        QCOMPARE(a.data, hex("BF3E035C015A"));
        QCOMPARE(a.le, 0);
        a = Euicc::parseApdu(hex("0070000001"));
        QVERIFY(a.valid);
        QCOMPARE(a.le, 1);
        QVERIFY(a.data.isEmpty());
        QVERIFY(Euicc::parseApdu(hex("00A40400")).valid);
        QVERIFY(!Euicc::parseApdu(hex("00A404")).valid);
        QVERIFY(!Euicc::parseApdu(hex("00A4040010A000")).valid); // Lc says 16, 2 given
    }

    void classByte()
    {
        QCOMPARE(Euicc::claChannel(0x00), 0);
        QCOMPARE(Euicc::claChannel(0x81), 1);
        QCOMPARE(Euicc::claChannel(0x03), 3);
        QCOMPARE(Euicc::claChannel(0x40), 4);
        QCOMPARE(Euicc::claChannel(0xCF), 19);
        QCOMPARE(Euicc::claWithChannel(0x81, 0), quint8(0x80));
        QCOMPARE(Euicc::claWithChannel(0x02, 0), quint8(0x00));
        QCOMPARE(Euicc::claWithChannel(0x80, 2), quint8(0x82));
        QCOMPARE(Euicc::claWithChannel(0x80, 5), quint8(0xC1));
        QCOMPARE(Euicc::claWithChannel(0xC1, 0), quint8(0x80));
        QCOMPARE(Euicc::claWithChannel(0x11, 0), quint8(0x10)); // chaining kept
        // Secure messaging: b4b3 in the first interindustry class, b6 in the further one.
        QCOMPARE(Euicc::claWithChannel(0x84, 5), quint8(0xE1));
        QCOMPARE(Euicc::claWithChannel(0xE1, 2), quint8(0x8A));
    }

    void es10Tags()
    {
        QCOMPARE(Euicc::es10Tag(hex("BF3E035C015A")), quint32(0xBF3E));
        QCOMPARE(Euicc::es10Tag(hex("BF2D00")), quint32(0xBF2D));
        QCOMPARE(Euicc::es10Tag(hex("A0820100")), quint32(0xA0));
        QCOMPARE(Euicc::es10Tag(hex("BF")), quint32(0));
        quint32 tag = 0;
        int header = 0;
        qint64 size = 0;
        QVERIFY(Euicc::tlvHeader(hex("BF3682123400"), &tag, &header, &size));
        QCOMPARE(tag, quint32(0xBF36));
        QCOMPARE(header, 5);
        QCOMPARE(size, qint64(0x1234));
        QVERIFY(Euicc::es10IsRead(0xBF3E));
        QVERIFY(Euicc::es10IsRead(0xBF2D));
        QVERIFY(Euicc::es10IsRead(0xBF55));
        QVERIFY(!Euicc::es10IsRead(0xBF31));
        QVERIFY(!Euicc::es10IsRead(0xBF36));
        QVERIFY(!Euicc::es10IsRead(0xBF2E));
        QCOMPARE(Euicc::es10Name(0xBF31), QStringLiteral("EnableProfile"));
        QCOMPARE(Euicc::es10Name(0xBF99), QStringLiteral("BF99"));
    }

    // ---- bridge against a fake link

    void bridgeChannels()
    {
        REQUIRE_PEER_CHECK();
        FakeLink link;
        link.respond = [](const QByteArray &apdu) {
            return apdu.mid(5, 2) == hex("BF3E") ? hex("BF3E125A1089049032123451234512345678901235") + hex("9000") : hex("9000");
        };
        ApduBridge bridge(&link);
        bridge.setExpectedPid(QCoreApplication::applicationPid());
        QVERIFY(bridge.listen());
        SdkClient c;
        QVERIFY(c.connectTo(bridge.port()));
        QTRY_VERIFY(bridge.hasClient());

        QCOMPARE(c.frame('C').size(), 1);                              // placeholder ATR
        QCOMPARE(c.apdu(hex("0070800100")), hex("9000"));               // blind close: not ours
        QVERIFY(link.closed.isEmpty());
        QCOMPARE(c.apdu(hex("0070000001")), hex("019000"));             // virtual channel 1
        QVERIFY(link.opened.isEmpty());                                 // nothing opened yet
        QCOMPARE(c.apdu(hex("01E2910003BF2D00")), hex("6985"));        // no SELECT yet
        QCOMPARE(c.apdu(hex("01A4040010") + kIsdr + hex("00")), hex("9000"));
        QCOMPARE(link.opened, QList<QByteArray>{ kIsdr });
        QCOMPARE(bridge.channelCount(), 1);

        // The class byte goes to the link without channel bits, on the real channel (7).
        QSignalSpy requests(&bridge, &ApduBridge::es10Request);
        const QByteArray eid = c.apdu(hex("81E2910006BF3E035C015A00"));
        QCOMPARE(eid.right(2), hex("9000"));
        QCOMPARE(link.sent.last().first, 7);
        QCOMPARE(link.sent.last().second, hex("80E2910006BF3E035C015A00"));
        QCOMPARE(requests.count(), 1);
        QCOMPARE(requests.at(0).at(0).toUInt(), 0xBF3Eu);

        // The basic channel and unknown channels are refused without reaching the modem.
        const int sent = int(link.sent.size());
        QCOMPARE(c.apdu(hex("00A40004023F00")), hex("6881"));
        QCOMPARE(c.apdu(hex("80AA00000AA9088100820101830107")), hex("6881")); // TERMINAL CAPABILITY
        QCOMPARE(c.apdu(hex("02E2910003BF2D00")), hex("6881"));
        QCOMPARE(int(link.sent.size()), sent);

        // Modem errors become 6F00.
        QSignalSpy failed(&bridge, &ApduBridge::linkFailed);
        link.failWith = QStringLiteral("+CME ERROR: 13");
        QCOMPARE(c.apdu(hex("81E2910003BF2D00")), hex("6F00"));
        QCOMPARE(failed.count(), 1);
        link.failWith.clear();

        // Closing the virtual channel closes the real one.
        QCOMPARE(c.apdu(hex("0070800100")), hex("9000"));
        QCOMPARE(link.closed, QList<int>{ 7 });
        QCOMPARE(bridge.channelCount(), 0);

        // A client that goes away leaves no channel open.
        QVERIFY(c.apdu(hex("0070000001")).right(2) == hex("9000"));
        QCOMPARE(c.apdu(hex("01A4040010") + kIsdr + hex("00")), hex("9000"));
        c.socket.disconnectFromHost();
        QTRY_VERIFY(!bridge.hasClient());
        QTRY_COMPARE(link.closed, (QList<int>{ 7, 8 }));
    }

    void bridgeReadOnly()
    {
        REQUIRE_PEER_CHECK();
        FakeLink link;
        ApduBridge bridge(&link);
        QVERIFY(bridge.readOnly());
        QVERIFY(bridge.listen());
        SdkClient c;
        QVERIFY(c.connectTo(bridge.port()));
        QCOMPARE(c.openIsdr(), 1);

        QSignalSpy blocked(&bridge, &ApduBridge::blocked);
        // EnableProfile (BF31) and a profile package (BF36) are refused.
        QCOMPARE(c.apdu(hex("81E291000FBF310C5A0A98880112000000000000")), hex("6982"));
        QCOMPARE(c.apdu(hex("81E2110004BF368201")), hex("6982"));
        QCOMPARE(blocked.count(), 2);
        QVERIFY(blocked.at(0).at(0).toString().contains(QLatin1String("EnableProfile")));
        // A read split over two blocks keeps the tag of its first block.
        QCOMPARE(c.apdu(hex("81E2110002BF2D")), hex("9000"));
        QCOMPARE(c.apdu(hex("81E291010100")), hex("9000"));
        // GET RESPONSE and SELECT always pass.
        QCOMPARE(c.apdu(hex("81C0000010")), hex("9000"));
        const QList<QByteArray> sent = [&] { QList<QByteArray> l; for (const auto &p : link.sent) l << p.second; return l; }();
        QCOMPARE(sent, (QList<QByteArray>{ hex("80E2110002BF2D"), hex("80E291010100"), hex("80C0000010") }));

        // Once writes are allowed, they go through.
        bridge.setReadOnly(false);
        QCOMPARE(c.apdu(hex("81E291000FBF310C5A0A98880112000000000000")), hex("9000"));
        QCOMPARE(link.sent.last().second.left(6), hex("80E291000FBF"));
    }

    void bridgeBppProgress()
    {
        REQUIRE_PEER_CHECK();
        FakeLink link;
        ApduBridge bridge(&link);
        bridge.setReadOnly(false);
        QVERIFY(bridge.listen());
        SdkClient c;
        QVERIFY(c.connectTo(bridge.port()));
        QCOMPARE(c.openIsdr(), 1);
        QSignalSpy progress(&bridge, &ApduBridge::bppProgress);
        QSignalSpy requests(&bridge, &ApduBridge::es10Request);
        // BF36 announces 0x20 bytes of value (+3 header); later segments start with A0, 88…
        c.apdu(hex("81E2910009BF3620BF2303800102"));
        c.apdu(hex("81E2910004A0028701"));
        c.apdu(hex("81E2910004880201FF"));
        QCOMPARE(progress.count(), 3);
        QCOMPARE(progress.last().at(0).toLongLong(), qint64(9 + 4 + 4));
        QCOMPARE(progress.last().at(1).toLongLong(), qint64(0x23));
        // The next ES10 request ends the package.
        c.apdu(hex("81E2910003BF2800"));
        QCOMPARE(progress.count(), 3);
        QCOMPARE(requests.count(), 2);
        QCOMPARE(requests.at(1).at(0).toUInt(), 0xBF28u);
    }

    void bridgePeerCheck()
    {
        REQUIRE_PEER_CHECK();
        FakeLink link;
        ApduBridge bridge(&link);
        bridge.setExpectedPid(1); // not us
        QVERIFY(bridge.listen());
        QSignalSpy rejected(&bridge, &ApduBridge::clientRejected);
        SdkClient c;
        c.socket.connectToHost(QHostAddress::LocalHost, bridge.port()); // accepted, then dropped
        QTRY_COMPARE(rejected.count(), 1);
        QVERIFY(rejected.at(0).at(0).toString().contains(QLatin1String("process 1")));
        QVERIFY(!bridge.hasClient());

        bridge.setExpectedPid(0);
        SdkClient first, second;
        QVERIFY(first.connectTo(bridge.port()));
        QTRY_VERIFY(bridge.hasClient());
        second.socket.connectToHost(QHostAddress::LocalHost, bridge.port());
        QTRY_COMPARE(rejected.count(), 2); // one client at a time
        QCOMPARE(first.frame('C').size(), 1);
    }

    // A REFRESH resets the card: the modem refuses APDUs on the lost channel.
    // The bridge opens the ISD-R again and resends what starts a new command.
    void bridgeResetRecovery()
    {
        REQUIRE_PEER_CHECK();
        FakeLink link;
        ApduBridge bridge(&link);
        bridge.setReadOnly(false);
        QVERIFY(bridge.listen());
        SdkClient c;
        QVERIFY(c.connectTo(bridge.port()));
        const int ch = c.openIsdr();
        QCOMPARE(ch, 1);
        QSignalSpy reopened(&bridge, &ApduBridge::channelReopened);

        // The card resets; the SIM needs two tries to come back.
        link.resetCard();
        link.failOpens = 2;
        QCOMPARE(c.es10(ch, hex("BF2B04A0028200")), hex("9000"));
        QCOMPARE(reopened.count(), 1);
        QCOMPARE(reopened.at(0).at(1).toInt(), 8);
        QVERIFY(link.closed.contains(7)); // the lost channel leaves the tracking
        QCOMPARE(link.opened.size(), 4);   // the first SELECT, two failures, the new channel
        QCOMPARE(link.sent.last().first, 8);
        QCOMPARE(link.sent.last().second, hex("80E2910007BF2B04A002820000"));

        // A GET RESPONSE fetched an answer that went with the reset: 6F00, but the channel is back.
        link.resetCard();
        QCOMPARE(c.apdu(QByteArray(1, char(ch)) + hex("C0000010")), hex("6F00"));
        QCOMPARE(reopened.count(), 2);
        QCOMPARE(c.es10(ch, hex("BF2D00")), hex("9000"));
        QCOMPARE(link.sent.last().first, 9);

        // A timeout may have reached the card: no resend, no reopening.
        link.failWith = QStringLiteral("Timeout");
        link.failRefused = false;
        const qsizetype opens = link.opened.size();
        QCOMPARE(c.es10(ch, hex("BF2D00")), hex("6F00"));
        QCOMPARE(link.opened.size(), opens);
        link.failWith.clear();

        // The client's close reaches the channel it has now.
        QCOMPARE(c.apdu(hex("007080") + QByteArray(1, char(ch)) + hex("00")), hex("9000"));
        QTRY_VERIFY(link.live.isEmpty());
        QCOMPARE(bridge.channelCount(), 0);
    }

    // The tool can end (cancelled, killed, crashed) while the modem still has
    // an AT command queued for the bridge: an AT+CCHO for its SELECT, an
    // APDU, or the reopening after a card reset. The service deletes the
    // bridge at once; the late answer must not reach it, and a channel opened
    // for it is closed through the link.
    void bridgeLateAnswers()
    {
        auto connectClient = [](ApduBridge *bridge) {
            auto client = std::make_unique<SdkClient>();
            if (!bridge->listen() || !client->connectTo(bridge->port())
                || !QTest::qWaitFor([bridge] { return bridge->hasClient(); }, 3000))
                return std::unique_ptr<SdkClient>();
            return client;
        };
        // What EsimService::onFinished does once the tool has gone.
        auto dropBridge = [](QPointer<ApduBridge> bridge) {
            bridge->stop([bridge] { if (bridge) bridge->deleteLater(); });
            return QTest::qWaitFor([bridge] { return bridge.isNull(); }, 3000);
        };

        // SELECT: the AT+CCHO answers after the bridge is gone.
        {
            FakeLink link;
            QPointer<ApduBridge> bridge = new TrustingBridge(&link);
            std::unique_ptr<SdkClient> c = connectClient(bridge);
            QVERIFY(c);
            QCOMPARE(c->frame('C').size(), 1);
            QCOMPARE(c->apdu(hex("0070000001")), hex("019000"));
            link.hold = true;
            QCOMPARE(c->apdu(hex("01A4040010") + kIsdr + hex("00"), 200), QByteArray("<timeout>"));
            QCOMPARE(link.held.size(), 1);
            c.reset(); // the tool is killed
            QTRY_VERIFY(!bridge->hasClient());
            QVERIFY(dropBridge(bridge));
            link.release();
            QCOMPARE(link.closed, QList<int>{ 7 });
            QVERIFY(link.live.isEmpty());
            link.release();
        }

        // An APDU in flight.
        {
            FakeLink link;
            QPointer<ApduBridge> bridge = new TrustingBridge(&link);
            std::unique_ptr<SdkClient> c = connectClient(bridge);
            QVERIFY(c);
            QCOMPARE(c->openIsdr(), 1);
            link.hold = true;
            QCOMPARE(c->apdu(hex("81E2910003BF2D00"), 200), QByteArray("<timeout>"));
            c.reset();
            QTRY_VERIFY(!bridge->hasClient());
            QVERIFY(dropBridge(bridge));
            while (link.release()) {}
            QVERIFY(link.live.isEmpty());
        }

        // Opening the ISD-R again after a card reset.
        {
            FakeLink link;
            QPointer<ApduBridge> bridge = new TrustingBridge(&link);
            std::unique_ptr<SdkClient> c = connectClient(bridge);
            QVERIFY(c);
            QCOMPARE(c->openIsdr(), 1);
            link.resetCard();
            link.hold = true;
            QCOMPARE(c->apdu(hex("81E2910003BF2D00"), 200), QByteArray("<timeout>"));
            QCOMPARE(link.release(), 1);         // refused: the channel went with the reset
            QCOMPARE(link.release(), 1);         // the lost channel closed
            QCOMPARE(link.opened.size(), 2);     // AT+CCHO queued for the new one
            c.reset();
            QTRY_VERIFY(!bridge->hasClient());
            QVERIFY(dropBridge(bridge));
            while (link.release()) {}
            QCOMPARE(link.closed, (QList<int>{ 7, 8 }));
            QVERIFY(link.live.isEmpty());
        }
    }

    // A STORE DATA series ends with its last block (P1 b8): a block numbered
    // as a continuation cannot pass for the rest of a read.
    void bridgeReadOnlySeries()
    {
        FakeLink link;
        TrustingBridge bridge(&link);
        QVERIFY(bridge.listen());
        SdkClient c;
        QVERIFY(c.connectTo(bridge.port()));
        QCOMPARE(c.openIsdr(), 1);
        QSignalSpy blocked(&bridge, &ApduBridge::blocked);
        // No series open on the channel.
        QCOMPARE(c.apdu(hex("81E291010FBF310C5A0A98880112000000000000")), hex("6982"));
        // A whole read in one block, then an EnableProfile numbered as its second block.
        QCOMPARE(c.apdu(hex("81E2910003BF2D00")), hex("9000"));
        QCOMPARE(c.apdu(hex("81E291010FBF310C5A0A98880112000000000000")), hex("6982"));
        // The same after a read in two blocks.
        QCOMPARE(c.apdu(hex("81E2110002BF2D")), hex("9000"));
        QCOMPARE(c.apdu(hex("81E291010100")), hex("9000"));
        QCOMPARE(c.apdu(hex("81E291020FBF310C5A0A98880112000000000000")), hex("6982"));
        QCOMPARE(blocked.count(), 3);
        QVERIFY(blocked.at(0).at(0).toString().contains(QLatin1String("STORE DATA")));
        QList<QByteArray> sent;
        for (const auto &p : std::as_const(link.sent)) sent << p.second;
        QCOMPARE(sent, (QList<QByteArray>{ hex("80E2910003BF2D00"), hex("80E2110002BF2D"), hex("80E291010100") }));
    }

    // Only an error at once means the card never saw the command. The EC25
    // answers ERROR after about 6 s when the card is slow: that one reached it.
    void apduRefusal()
    {
        AtResult r;
        r.status = AtResult::Status::Error;
        r.elapsedMs = 20;
        QVERIFY(ModemController::apduRefused(r));
        r.status = AtResult::Status::CmeError;
        QVERIFY(ModemController::apduRefused(r));
        r.elapsedMs = 6000;
        QVERIFY(!ModemController::apduRefused(r));
        r.status = AtResult::Status::Timeout;
        r.elapsedMs = 20;
        QVERIFY(!ModemController::apduRefused(r));
    }

    // SGP.32: the eIM and IPA data are reads; packages and local switches are writes.
    void bridgeReadOnlySgp32()
    {
        REQUIRE_PEER_CHECK();
        FakeLink link;
        ApduBridge bridge(&link);
        QVERIFY(bridge.listen());
        SdkClient c;
        QVERIFY(c.connectTo(bridge.port()));
        const int ch = c.openIsdr();
        QVERIFY(ch > 0);
        for (const char *read : { "BF5500", "BF5F00", "BF2B04A0028200", "BF5600", "BF5203DF1C00" })
            QVERIFY2(c.es10(ch, hex(read)) == hex("9000"), read);
        for (const char *write : { "BF510400000000", "BF5703A00100", "BF5B03800101", "BF5D03800101", "BF58038001FF",
                                   "BF6403820100", "BF4204800207" })
            QVERIFY2(c.es10(ch, hex(write)) == hex("6982"), write);
    }

    // ---- NDXML and the runner

    void ndxmlReader()
    {
        Ndxml::Reader out;
        QList<Ndxml::Record> recs;
        // Split anywhere, including inside an element.
        const QByteArray stream =
            "<request program=\"lpa\" command=\"info\" sdkVersion=\"0.7.0\"/>\n"
            "<log level=\"INFO\" module=\"HTTP\">a < b & c</log>\n"
            "<data><EUICCInfo1><svn>020300</svn></EUICCInfo1>\n<EUICCInfo2><svn>020300</svn></EUICCInfo2></data>\n"
            "<data index=\"1\"><ProfileInfo><iccid>89</iccid></ProfileInfo></data>\n"
            "Failed: something\n"
            "<response result=\"FAIL\" message=\"x &amp; y&#10;z\"/>\n"
            "<exit code=\"22\" description=\"APDU\"/>\n";
        for (int i = 0; i < stream.size(); i += 7) recs += out.feed(stream.mid(i, 7));
        recs += out.finish();
        QCOMPARE(recs.size(), 7);
        QCOMPARE(recs.at(0).element, QStringLiteral("request"));
        QCOMPARE(recs.at(0).attribute(QStringLiteral("sdkVersion")), QStringLiteral("0.7.0"));
        QCOMPARE(recs.at(1).content, QStringLiteral("a < b & c"));
        QCOMPARE(recs.at(1).attribute(QStringLiteral("module")), QStringLiteral("HTTP"));
        QVERIFY(recs.at(2).content.contains(QLatin1String("EUICCInfo2")));
        QCOMPARE(recs.at(3).attribute(QStringLiteral("index")), QStringLiteral("1"));
        QCOMPARE(recs.at(4).element, QStringLiteral("text"));
        QCOMPARE(recs.at(4).content, QStringLiteral("Failed: something"));
        QCOMPARE(recs.at(5).attribute(QStringLiteral("message")), QStringLiteral("x & y\nz"));
        QCOMPARE(recs.at(6).attribute(QStringLiteral("code")), QStringLiteral("22"));

        // A prompt without newline stays pending.
        Ndxml::Reader prompt;
        QVERIFY(prompt.feed("Enter confirmation code: ").isEmpty());
        QCOMPARE(prompt.pendingText(), QStringLiteral("Enter confirmation code: "));
    }

    void ndxmlDecoders()
    {
        QList<Ndxml::Record> recs;
        Ndxml::Reader r;
        recs = r.feed(
            "<data index=\"1\"><ProfileInfo><iccid>8988211000000000003</iccid><isdpAid>A0000005591010FFFFFFFF8900001000</isdpAid>"
            "<profileState>1</profileState><serviceProviderName>Kigen</serviceProviderName><profileName>KigenDefaultFileSystem</profileName>"
            "<profileClass>2</profileClass><fallbackAttribute><false/></fallbackAttribute></ProfileInfo></data>\n"
            "<data index=\"2\"><ProfileInfo><iccid>8988211000000000004</iccid><profileState><disabled/></profileState>"
            "<profileNickname>Test &amp; Co</profileNickname><profileClass><test/></profileClass></ProfileInfo></data>\n"
            "<data>Default SM-DP+: smdp.example.com</data>\n<data>Root DS: lpa.ds.gsma.com</data>\n"
            "<data><EUICCInfo1><svn>020300</svn><euiccCiPKIdListForVerification><SubjectKeyIdentifier>81370F51</SubjectKeyIdentifier>"
            "<SubjectKeyIdentifier>F54172BD</SubjectKeyIdentifier></euiccCiPKIdListForVerification></EUICCInfo1>\n"
            "<EUICCInfo2><profileVersion>020301</profileVersion></EUICCInfo2></data>\n");
        const QVariantList profiles = Ndxml::profiles(recs);
        QCOMPARE(profiles.size(), 2);
        const QVariantMap p1 = profiles.at(0).toMap();
        QCOMPARE(p1.value("iccid").toString(), QStringLiteral("8988211000000000003"));
        QVERIFY(p1.value("enabled").toBool());
        QCOMPARE(p1.value("provider").toString(), QStringLiteral("Kigen"));
        QCOMPARE(p1.value("classText").toString(), QStringLiteral("Operational"));
        QCOMPARE(p1.value("fallback").toBool(), false);
        const QVariantMap p2 = profiles.at(1).toMap();
        QCOMPARE(p2.value("state").toInt(), 0);
        QCOMPARE(p2.value("class").toInt(), 0);
        QCOMPARE(p2.value("nickname").toString(), QStringLiteral("Test & Co"));

        const QVariantMap addresses = Ndxml::configuredAddresses(recs);
        QCOMPARE(addresses.value("defaultDp").toString(), QStringLiteral("smdp.example.com"));
        QCOMPARE(addresses.value("rootDs").toString(), QStringLiteral("lpa.ds.gsma.com"));

        const QVariantMap info = Ndxml::euiccInfo(recs);
        const QVariantMap info1 = info.value("EUICCInfo1").toMap();
        QCOMPARE(info1.value("svn").toString(), QStringLiteral("020300"));
        const QVariantList cis = Ndxml::list(info1.value("euiccCiPKIdListForVerification").toMap().value("SubjectKeyIdentifier"));
        QCOMPARE(cis, (QVariantList{ QStringLiteral("81370F51"), QStringLiteral("F54172BD") }));
        QCOMPARE(info.value("EUICCInfo2").toMap().value("profileVersion").toString(), QStringLiteral("020301"));
    }

    // What `ipa` 0.7.0 prints (recorded on the EC25's IoT eUICC, with test values).
    void ndxmlIpa()
    {
        auto records = [](const QByteArray &text) {
            Ndxml::Reader r;
            return r.feed(text) + r.finish();
        };
        // getEid: the EID is the response message.
        QList<Ndxml::Record> recs = records(
            "<request program=\"ipa\" command=\"getEid\" sdkVersion=\"0.7.0\"/>\n"
            "<response result=\"OK\" message=\"89049032123451234512345678901235\"/>\n"
            "<log level=\"INFO\">Operation took 0 ms</log>\n<exit code=\"0\" description=\"OK\"/>\n");
        QCOMPARE(Ndxml::program(recs), QStringLiteral("ipa"));
        QCOMPARE(Ndxml::decode(QStringLiteral("getEid"), recs).value("eid").toString(), kEid);
        // ipa 0.7.2 (the Windows build) prints it as data, as lpa does.
        recs = records(
            "<request program=\"ipa\" command=\"getEid\" sdkVersion=\"0.7.2\"/>\n"
            "<data>89049032123451234512345678901235</data>\n<response result=\"OK\"/>\n"
            "<log level=\"INFO\">Operation took 15 ms</log>\n<exit code=\"0\" description=\"OK\"/>\n");
        QCOMPARE(Ndxml::decode(QStringLiteral("getEid"), recs).value("eid").toString(), kEid);
        recs = records("<request program=\"ipa\" command=\"getEid\" sdkVersion=\"0.7.2\"/>\n"
                       "<data>89049032123451234512345678901235</data>\n<response result=\"ERROR\" message=\"no card\"/>\n");
        QVERIFY(!Ndxml::decode(QStringLiteral("getEid"), recs).contains("eid"));

        recs = records(
            "<request program=\"ipa\" command=\"getEid\" sdkVersion=\"0.7.2\"/>\n"
            "<data>89049032123451234512345678901235</data>\n<response result=\"OK\"/>\n");
        QCOMPARE(Ndxml::decode(QStringLiteral("getEid"), recs).value("eid").toString(), kEid);
        recs = records(
            "<request program=\"ipa\" command=\"getEid\" sdkVersion=\"0.7.2\"/>\n"
            "<data>89049032123451234512345678901235</data>\n<response result=\"ERROR\"/>\n");
        QVERIFY(!Ndxml::decode(QStringLiteral("getEid"), recs).contains("eid"));

        // list: one EimConfigurationData per <data>; a NULL is an empty element.
        recs = records(
            "<request program=\"ipa\" command=\"list\" sdkVersion=\"0.7.0\"/>\n"
            "<data index=\"1\"><EimConfigurationData><eimId>eim.example.com</eimId><eimIdType>2</eimIdType><eimPublicKeyData>"
            "<eimPublicKey><ANY>3013</ANY><ANY>0342</ANY></eimPublicKey></eimPublicKeyData><trustedPublicKeyDataTls><trustedEimPkTls>"
            "<ANY>3013</ANY><ANY>0342</ANY></trustedEimPkTls></trustedPublicKeyDataTls><eimSupportedProtocol>11</eimSupportedProtocol>"
            "<euiccCiPKId>81370F5125D0B1D408D4C3B232E6D25E795BEBFB</euiccCiPKId><indirectProfileDownload></indirectProfileDownload>"
            "</EimConfigurationData></data>\n<response result=\"OK\"/>\n<exit code=\"0\" description=\"OK\"/>\n");
        const QVariantList eims = Ndxml::decode(QStringLiteral("list"), recs).value("eims").toList();
        QCOMPARE(eims.size(), 1);
        const QVariantMap e = eims.at(0).toMap();
        QCOMPARE(e.value("eimId").toString(), QStringLiteral("eim.example.com"));
        QCOMPARE(e.value("eimIdTypeText").toString(), QStringLiteral("FQDN"));
        QCOMPARE(e.value("protocols").toStringList(), QStringList({ "https-retrieve", "coaps-retrieve" }));
        QCOMPARE(e.value("keyType").toString(), QStringLiteral("publicKey"));
        QVERIFY(e.value("indirectProfileDownload").toBool());

        // info: six blocks in one <data>, a missing one left out.
        recs = records(
            "<request program=\"ipa\" command=\"info\" sdkVersion=\"0.7.0\"/>\n"
            "<data><EUICCInfo1><svn>020300</svn></EUICCInfo1><EUICCInfo2><svn>020300</svn></EUICCInfo2>"
            "<GetEimConfigurationDataResponse><eimConfigurationDataList><EimConfigurationData><eimId>e</eimId></EimConfigurationData>"
            "</eimConfigurationDataList></GetEimConfigurationDataResponse><EuiccConfiguredAddressesResponse><defaultDpAddress>"
            "smdp.example.com</defaultDpAddress></EuiccConfiguredAddressesResponse><GetCertsResponse><certs><eumCertificate>"
            "<ANY>3082</ANY></eumCertificate></certs></GetCertsResponse></data>\n<response result=\"OK\"/>\n");
        const QVariantMap info = Ndxml::decode(QStringLiteral("info"), recs).value("info").toMap();
        QCOMPARE(info.keys(), QStringList({ "EUICCInfo1", "EUICCInfo2", "EuiccConfiguredAddressesResponse", "GetCertsResponse",
                                            "GetEimConfigurationDataResponse" }));

        // poll: the package count.
        recs = records("<request program=\"ipa\" command=\"poll\" sdkVersion=\"0.7.0\"/>\n"
                       "<response result=\"OK\" message=\"2 packages received from eIM\" value=\"2\"/>\n");
        QCOMPARE(Ndxml::decode(QStringLiteral("poll"), recs).value("packages").toInt(), 2);

        // process: the connection helper reports twice before the result.
        recs = records(
            "<request program=\"ipa\" command=\"process\" sdkVersion=\"0.7.0\"/>\n"
            "<log level=\"INFO\">Starting direct download over ES9+</log>\n"
            "<error code=\"-0x00000804\" strerrLow=\"NETWORK - Network connection to server failed\"/>\n"
            "<response result=\"FAIL\" message=\"Failed to connect to server\"/>\n"
            "<error code=\"-0x00000804\" strerrLow=\"NETWORK - Network connection to server failed\"/>\n"
            "<response result=\"FAIL\" message=\"Failed to connect to server\"/>\n"
            "<data>{\"eimPackageResult\":\"v1QFMAOAAX8=\"}</data>\n<response result=\"OK\" message=\"OK\"/>\n"
            "<exit code=\"0\" description=\"OK\"/>\n");
        const QVariantMap process = Ndxml::decode(QStringLiteral("process"), recs);
        QCOMPARE(process.value("output").toMap().value("eimPackageResult").toString(), QStringLiteral("v1QFMAOAAX8="));
        QCOMPARE(process.value("result").toMap().value("type").toString(), QStringLiteral("profileDownloadTriggerResult"));
        QCOMPARE(process.value("result").toMap().value("ok").toBool(), false);

        // A local operation refused by the eUICC: its SGP.32 result code.
        recs = records(
            "<request program=\"ipa\" command=\"emergency\" sdkVersion=\"0.7.0\"/>\n"
            "<error code=\"-0x01080000\" strerrHigh=\"ES10 - ISD-R responded with an error\"/>\n"
            "<response result=\"FAIL\" message=\"ECALL not available\" value=\"8\"/>\n<exit code=\"22\" description=\"APDU\"/>\n");
        const QVariantMap emergency = Ndxml::decode(QStringLiteral("emergency"), recs);
        QCOMPARE(emergency.value("code").toInt(), 8);
        QCOMPARE(emergency.value("text").toString(), QStringLiteral("ECALL not available"));

        // addInitialEim: an association token when the eIM asked for one.
        recs = records("<request program=\"ipa\" command=\"addInitialEim\" sdkVersion=\"0.7.0\"/>\n"
                       "<data index=\"1\">1:[OK, 42]</data>\n<response result=\"OK\"/>\n");
        QCOMPARE(Ndxml::decode(QStringLiteral("addInitialEim"), recs).value("associationToken").toInt(), 42);

        // lpa's getEid is unchanged: the EID is <data>.
        recs = records("<request program=\"lpa\" command=\"getEid\" sdkVersion=\"0.7.0\"/>\n<data>" + kEid.toLatin1()
                       + "</data>\n<response result=\"OK\"/>\n");
        QCOMPARE(Ndxml::decode(QStringLiteral("getEid"), recs).value("eid").toString(), kEid);
        QVERIFY(LpaRunner::takesNoNotifications(QStringLiteral("/usr/bin/lpa"), QStringLiteral("info")));
        QVERIFY(!LpaRunner::takesNoNotifications(QStringLiteral("/usr/bin/ipa"), QStringLiteral("info")));
        QVERIFY(LpaRunner::takesNoNotifications(QStringLiteral("ipa"), QStringLiteral("listProfiles")));
    }

    void runnerPrompts()
    {
        REQUIRE_SHELL();
        QTemporaryDir dir;
        const QString tool = script(dir, QStringLiteral("lpa"),
            "echo '<request program=\"lpa\" command=\"download\" sdkVersion=\"0.7.0\"/>'\n"
            "echo '<prompt id=\"confirm-download\" expects=\"Y/n\" text=\"ICCID: 8988&#10;Profile: Test &amp; Co\"/>' >&2\n"
            "read answer\n"
            "if [ \"$answer\" = Y ]; then echo '<response result=\"OK\"/>'; echo '<exit code=\"0\" description=\"OK\"/>';\n"
            "else echo '<error code=\"-0x0A130000\" stage=\"user confirmation\" strerrHigh=\"LPAd cancelled profile download\"/>';\n"
            "echo '<response result=\"FAIL\" message=\"End user rejection\"/>'; echo '<exit code=\"15\" description=\"CANCELLED\"/>'; fi\n");
        LpaRunner runner;
        runner.setProgram(tool);
        QString promptText;
        LpaResult r = runTool(runner, { QStringLiteral("download"), QStringLiteral("1$smdp.example$X") },
                              [&](const QString &id, const QString &text) {
            QCOMPARE(id, QStringLiteral("confirm-download"));
            promptText = text;
            runner.answer(QStringLiteral("Y"));
        });
        QVERIFY(r.ok);
        QCOMPARE(r.sdkVersion, QStringLiteral("0.7.0"));
        QCOMPARE(promptText, QStringLiteral("ICCID: 8988\nProfile: Test & Co"));
        QVERIFY(r.arguments.contains(QStringLiteral("--no-terminal-emulation")));
        QVERIFY(r.arguments.contains(QStringLiteral("--tcp=127.0.0.1:1")));

        // Cancelling at the prompt declines it.
        r = runTool(runner, { QStringLiteral("download") }, [&](const QString &, const QString &) { runner.cancel(); });
        QVERIFY(!r.ok);
        QVERIFY(r.cancelled);
        QCOMPARE(r.exitDescription, QStringLiteral("CANCELLED"));
        QCOMPARE(r.summary(), QStringLiteral("Cancelled"));
    }

    void runnerConfirmationCode()
    {
        REQUIRE_SHELL();
        QTemporaryDir dir;
        const QString tool = script(dir, QStringLiteral("lpa"),
            "echo '<request program=\"lpa\" command=\"download\" sdkVersion=\"0.7.0\"/>'\n"
            "printf 'Enter confirmation code: '\n"
            "read cc\n"
            "echo \"<data>cc=$cc</data>\"\n"
            "echo '<response result=\"OK\"/>'; echo '<exit code=\"0\" description=\"OK\"/>'\n");
        LpaRunner runner;
        runner.setProgram(tool);
        QString id;
        const LpaResult r = runTool(runner, { QStringLiteral("download") }, [&](const QString &prompt, const QString &) {
            id = prompt;
            runner.answer(QStringLiteral("1234"));
        });
        QCOMPARE(id, QStringLiteral("confirmation-code"));
        QVERIFY(r.ok);
        QCOMPARE(r.recordsOf(QStringLiteral("data")).value(0).content, QStringLiteral("cc=1234"));
    }

    // The tool gets the codes; the result (event log, lastResult, qmodemctl's
    // JSON) shows them redacted.
    void runnerRedaction()
    {
        REQUIRE_SHELL();
        QCOMPARE(LpaRunner::redactedArguments({ QStringLiteral("download"), QStringLiteral("1$smdp.example.com$SECRET"),
                                                QStringLiteral("--confirmation-code=1234"), QStringLiteral("--confirmation-code"),
                                                QStringLiteral("5678"), QStringLiteral("--all") }),
                 QStringList({ "download", "<activation code>", "--confirmation-code=…", "--confirmation-code", "…", "--all" }));

        QTemporaryDir dir;
        LpaRunner runner;
        runner.setProgram(script(dir, QStringLiteral("lpa"),
            "echo '<request program=\"lpa\" command=\"download\" sdkVersion=\"0.7.0\"/>'\n"
            "echo \"<data>$2 $3</data>\"\n"
            "echo '<response result=\"OK\"/>'; echo '<exit code=\"0\" description=\"OK\"/>'\n"));
        const LpaResult r = runTool(runner, { QStringLiteral("download"), QStringLiteral("LPA:1$smdp.example.com$SECRET"),
                                              QStringLiteral("--confirmation-code=1234") });
        QVERIFY(r.ok);
        QCOMPARE(r.recordsOf(QStringLiteral("data")).value(0).content,
                 QStringLiteral("LPA:1$smdp.example.com$SECRET --confirmation-code=1234"));
        const QStringList expected = { "download", "<activation code>", "--confirmation-code=…", "--tcp=127.0.0.1:1",
                                       "--no-terminal-emulation" };
        QCOMPARE(r.arguments, expected);
        QCOMPARE(r.toMap().value("arguments").toStringList(), expected);
    }

    void runnerFailures()
    {
        REQUIRE_SHELL();
        QTemporaryDir dir;
        LpaRunner runner;
        runner.setProgram(script(dir, QStringLiteral("crash"), "echo '<request program=\"lpa\" command=\"getEid\" sdkVersion=\"0.7.0\"/>'\nexit 3\n"));
        LpaResult r = runTool(runner, { QStringLiteral("getEid") });
        QVERIFY(r.crashed);
        QCOMPARE(r.exitCode, 3);
        QVERIFY(!r.ok);

        runner.setProgram(script(dir, QStringLiteral("slow"), "sleep 10\n"));
        runner.setTimeout(300);
        r = runTool(runner, { QStringLiteral("getEid") });
        QVERIFY(r.timedOut);
        QVERIFY(!r.ok);

        runner.setProgram(dir.filePath(QStringLiteral("missing")));
        QString error;
        QVERIFY(!runner.start({ QStringLiteral("getEid") }, 1, &error));
        QVERIFY(!error.isEmpty());
    }


    // ---- the service behind the eSIM page

    void serviceReadOnly()
    {
        REQUIRE_SIM();
        QProcess sim;
        const QString at = simPort(sim, {});
        QVERIFY(!at.isEmpty());
        Settings settings;
        settings.setReadOnly(true);
        ModemController modem(&settings);
        modem.setPortOverrides(at, QString());
        modem.start();
        QTRY_VERIFY_WITH_TIMEOUT(modem.ready(), 5000);

        EsimService service(&modem, &settings);
        QSignalSpy finished(&service, &EsimService::finished);
        QVERIFY(!service.enableProfile(QStringLiteral("8988211000000000002")));
        if (service.toolAvailable()) {
            QCOMPARE(finished.count(), 1);
            QCOMPARE(finished.at(0).at(1).toBool(), false);
            QVERIFY(finished.at(0).at(2).toString().contains(QLatin1String("Read-only")));
        }
        QVERIFY(!service.busy());
        // Malformed input never reaches lpa.
        settings.setReadOnly(false);
        QVERIFY(!service.enableProfile(QStringLiteral("89; rm -rf")));
        QVERIFY(!service.download(QStringLiteral("not a code"), {}));
        QVERIFY(!service.setDefaultDp(QStringLiteral("bad host!")));
        modem.shutdown();
        sim.kill();
        sim.waitForFinished(2000);
    }

    // A whole job with a prompt, against a stand-in lpa on PATH.
    void serviceJob()
    {
        REQUIRE_SIM();
        REQUIRE_SHELL();
        QTemporaryDir bin;
        script(bin, QStringLiteral("lpa"),
            "if [ \"$1\" = --version ]; then echo 'Kigen SDK for Embedded-C version 9.9.9 (test)'; exit 0; fi\n"
            "echo '<request program=\"lpa\" command=\"download\" sdkVersion=\"9.9.9\"/>'\n"
            "echo '<info>Connecting to smdp.example</info>'\n"
            "echo '<prompt id=\"confirm-download\" expects=\"Y/n\" text=\"ICCID: 8988&#10;Profile: Test\"/>' >&2\n"
            "read answer\n"
            "echo \"<data>Profile successfully downloaded and installed ($answer)</data>\"\n"
            "echo '<response result=\"OK\"/>'; echo '<exit code=\"0\" description=\"OK\"/>'\n");
        const QByteArray path = qgetenv("PATH");
        qputenv("PATH", bin.path().toLocal8Bit() + ':' + path);

        QProcess sim;
        const QString at = simPort(sim, {});
        QVERIFY(!at.isEmpty());
        Settings settings;
        settings.setReadOnly(false);
        ModemController modem(&settings);
        modem.setPortOverrides(at, QString());
        modem.start();
        QTRY_VERIFY_WITH_TIMEOUT(modem.ready(), 5000);

        EsimService service(&modem, &settings);
        qputenv("PATH", path);
        QVERIFY(service.toolAvailable());
        QCOMPARE(service.toolVersion(), QStringLiteral("9.9.9"));
        QSignalSpy finished(&service, &EsimService::finished);
        QVERIFY(service.download(QStringLiteral("LPA:1$smdp.example$MATCH"), {}));
        QVERIFY(service.busy());
        QCOMPARE(service.job().value("action").toString(), QStringLiteral("download"));
        QVERIFY(!service.download(QStringLiteral("1$a$b"), {})); // one job at a time
        QCOMPARE(finished.count(), 1);
        QVERIFY(finished.at(0).at(2).toString().contains(QLatin1String("Another")));
        QTRY_COMPARE_WITH_TIMEOUT(service.prompt().value("id").toString(), QStringLiteral("confirm-download"), 5000);
        QCOMPARE(service.prompt().value("text").toString(), QStringLiteral("ICCID: 8988\nProfile: Test"));
        service.answerPrompt(QStringLiteral("Y"));
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 2, 10000);
        QVERIFY2(finished.last().at(1).toBool(), qPrintable(finished.last().at(2).toString()));
        QVERIFY(!service.busy());
        QVERIFY(service.prompt().isEmpty());
        QCOMPARE(service.activity().size(), 1);
        QCOMPARE(service.activity().at(0).toMap().value("ok").toBool(), true);
        // The activation code went to lpa only.
        const QStringList arguments = service.lastResult().value("arguments").toStringList();
        QVERIFY(arguments.contains(QStringLiteral("<activation code>")));
        QVERIFY(!arguments.join(u' ').contains(QLatin1String("MATCH")));
        // A write re-reads the card afterwards.
        QTRY_VERIFY_WITH_TIMEOUT(!modem.uicc().value("readAt").toString().isEmpty(), 15000);
        QVERIFY(modem.openChannels().isEmpty());
        modem.shutdown();
        sim.kill();
        sim.waitForFinished(2000);
    }

    // Input is checked whole before it reaches lpa or ipa: QRegularExpression's
    // `$` matches before a final newline, and a positional argument starting
    // with '-' would be read as an option.
    void serviceInputs()
    {
        REQUIRE_SIM();
        REQUIRE_SHELL();
        QTemporaryDir bin;
        for (const QString &tool : { QStringLiteral("lpa"), QStringLiteral("ipa") })
            script(bin, tool,
                "if [ \"$1\" = --version ]; then echo 'Kigen SDK for Embedded-C version 9.9.9 (test)'; exit 0; fi\n"
                "echo '<response result=\"OK\"/>'; echo '<exit code=\"0\" description=\"OK\"/>'\n");
        const QByteArray path = qgetenv("PATH");
        qputenv("PATH", bin.path().toLocal8Bit() + ':' + path);

        QProcess sim;
        const QString at = simPort(sim, {});
        QVERIFY(!at.isEmpty());
        Settings settings;
        settings.setReadOnly(false);
        ModemController modem(&settings);
        modem.setPortOverrides(at, QString());
        modem.start();
        QTRY_VERIFY_WITH_TIMEOUT(modem.ready(), 5000);

        EsimService service(&modem, &settings);
        qputenv("PATH", path);
        QVERIFY(service.toolAvailable());
        QVERIFY(service.ipaAvailable());
        QSignalSpy finished(&service, &EsimService::finished);

        const QString iccid = QStringLiteral("8988211000000000002");
        QVERIFY(!service.enableProfile(iccid + u'\n'));
        QVERIFY(!service.setNickname(iccid + u'\n', QStringLiteral("spare")));
        QVERIFY(!service.setDefaultDp(QStringLiteral("smdp.example.com\n")));
        QVERIFY(!service.pollEim({}, { { "rplmn", "23415\n" } }));
        QVERIFY(!service.pollEim({}, { { "fqdn", "eim.example.com\n" } }));
        QVERIFY(!service.exportEis(QStringLiteral("owner\n")));
        QVERIFY(!service.busy());
        QCOMPARE(finished.count(), 0);

        QVERIFY(!service.setNickname(iccid, QStringLiteral("--refresh")));
        QVERIFY(!service.busy());
        QCOMPARE(finished.count(), 1);
        QCOMPARE(finished.last().at(1).toBool(), false);
        QVERIFY2(finished.last().at(2).toString().contains(QLatin1String("'-'")), qPrintable(finished.last().at(2).toString()));

        // Valid input runs.
        QVERIFY(service.setNickname(iccid, QStringLiteral("spare - 2")));
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 2, 10000);
        QVERIFY2(finished.last().at(1).toBool(), qPrintable(finished.last().at(2).toString()));
        modem.shutdown();
        sim.kill();
        sim.waitForFinished(2000);
    }

    // A connection the bridge refuses (another process, or a system without
    // /proc) leaves the tool with a bare transport error: the reason goes to
    // the result and the event log.
    void serviceBridgeRejected()
    {
        REQUIRE_SIM();
        REQUIRE_SHELL();
        QTemporaryDir bin;
        const QString portFile = bin.filePath(QStringLiteral("port"));
        const QString goFile = bin.filePath(QStringLiteral("go"));
        script(bin, QStringLiteral("lpa"),
            "if [ \"$1\" = --version ]; then echo 'Kigen SDK for Embedded-C version 9.9.9 (test)'; exit 0; fi\n"
            "for a in \"$@\"; do case \"$a\" in --tcp=*) echo \"${a##*:}\" > '" + portFile.toLocal8Bit() + "';; esac; done\n"
            "i=0; while [ ! -f '" + goFile.toLocal8Bit() + "' ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i+1)); done\n"
            "echo '<request program=\"lpa\" command=\"info\" sdkVersion=\"9.9.9\"/>'\n"
            "echo '<error code=\"-0x00000101\" strerrLow=\"TRANSPORT - Connection closed\"/>'\n"
            "echo '<response result=\"FAIL\"/>'; echo '<exit code=\"21\" description=\"TRANSPORT\"/>'\n");
        const QByteArray path = qgetenv("PATH");
        qputenv("PATH", bin.path().toLocal8Bit() + ':' + path);

        QProcess sim;
        const QString at = simPort(sim, {});
        QVERIFY(!at.isEmpty());
        Settings settings;
        ModemController modem(&settings);
        modem.setPortOverrides(at, QString());
        modem.start();
        QTRY_VERIFY_WITH_TIMEOUT(modem.ready(), 5000);

        EsimService service(&modem, &settings);
        qputenv("PATH", path);
        QVERIFY(service.toolAvailable());
        QSignalSpy finished(&service, &EsimService::finished);
        QVERIFY(service.readInfo());

        // This process is not the tool's.
        auto toolPort = [&portFile] {
            QFile f(portFile);
            return f.open(QIODevice::ReadOnly) ? quint16(f.readAll().trimmed().toUInt()) : quint16(0);
        };
        QTRY_VERIFY_WITH_TIMEOUT(toolPort() > 0, 5000);
        const quint16 port = toolPort();
        QTcpSocket intruder;
        intruder.connectToHost(QHostAddress::LocalHost, port);
        auto logged = [&] {
            for (const QVariant &e : modem.events())
                if (e.toMap().value("text").toString().contains(QLatin1String("refused"))) return true;
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(logged(), 5000);
        QFile go(goFile);
        QVERIFY(go.open(QIODevice::WriteOnly));
        go.close();

        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 10000);
        QCOMPARE(finished.last().at(1).toBool(), false);
        const QString summary = finished.last().at(2).toString();
        QVERIFY2(summary.contains(QLatin1String("TRANSPORT")) && summary.contains(QLatin1String("refused")), qPrintable(summary));
        QCOMPARE(service.lastResult().value("summary").toString(), summary);
        modem.shutdown();
        sim.kill();
        sim.waitForFinished(2000);
    }

    // SGP.32 jobs against a stand-in ipa that prints its arguments and the file it got.
    void serviceIpa()
    {
        REQUIRE_SIM();
        REQUIRE_SHELL();
        QTemporaryDir bin;
        script(bin, QStringLiteral("ipa"),
            "if [ \"$1\" = --version ]; then echo 'Kigen SDK for Embedded-C version 9.9.9 (test)'; exit 0; fi\n"
            "echo \"<request program=\\\"ipa\\\" command=\\\"$1\\\" sdkVersion=\\\"9.9.9\\\"/>\"\n"
            "for a in \"$@\"; do case \"$a\" in /*.json) echo \"<data>$(cat \"$a\")</data>\";; esac; done\n"
            "case \"$1\" in\n"
            "  process) echo '<response result=\"FAIL\" message=\"Failed to connect to server\"/>'\n"
            "           echo '<data>{\"eimPackageResult\":\"v1QFMAOAAX8=\"}</data>'; echo '<response result=\"OK\" message=\"OK\"/>';;\n"
            "  poll) echo '<response result=\"OK\" message=\"1 packages received from eIM\" value=\"1\"/>';;\n"
            "  *) echo '<response result=\"OK\" message=\"OK\" value=\"0\"/>';;\n"
            "esac\n"
            "echo '<exit code=\"0\" description=\"OK\"/>'\n");
        const QByteArray path = qgetenv("PATH");
        qputenv("PATH", bin.path().toLocal8Bit() + ':' + path);

        QProcess sim;
        const QString at = simPort(sim, { QStringLiteral("--euicc"), QStringLiteral("sgp32") });
        QVERIFY(!at.isEmpty());
        Settings settings;
        settings.setReadOnly(true);
        ModemController modem(&settings);
        modem.setPortOverrides(at, QString());
        modem.start();
        QTRY_VERIFY_WITH_TIMEOUT(modem.ready(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!modem.identity().value("imei").toString().isEmpty(), 5000);

        EsimService service(&modem, &settings);
        qputenv("PATH", path);
        QVERIFY(service.ipaAvailable());
        QCOMPARE(service.ipaVersion(), QStringLiteral("9.9.9"));
        QSignalSpy finished(&service, &EsimService::finished);
        auto runJob = [&](std::function<bool()> start) {
            const qsizetype before = finished.size();
            if (!start()) return false;
            return QTest::qWaitFor([&] { return finished.size() > before; }, 10000);
        };
        auto args = [&] { return service.lastResult().value("arguments").toStringList(); };

        // Reads run in read-only mode; `ipa info` takes no --no-notifications.
        QVERIFY(runJob([&] { return service.readIotInfo(); }));
        QVERIFY(finished.last().at(1).toBool());
        QCOMPARE(args().first(), QStringLiteral("info"));
        QVERIFY(!args().contains(QStringLiteral("--no-notifications")));
        QVERIFY(runJob([&] { return service.exportEis(QStringLiteral("owner.example")); }));
        QVERIFY(args().contains(QStringLiteral("--output=%1").arg(EsimService::exportDir())));

        // Writes are refused in read-only mode, and bad input never reaches ipa.
        QVERIFY(!service.pollEim({}));
        QVERIFY(finished.last().at(2).toString().contains(QLatin1String("Read-only")));
        settings.setReadOnly(false);
        QVERIFY(!service.pollEim(QStringLiteral("--fqdn=evil")));
        QVERIFY(!service.pollEim({}, { { "rplmn", "2341" } }));
        QVERIFY(!service.addInitialEim({ { "eimId", "eim.example.com" }, { "key", "not a key" } }));
        QVERIFY(!service.downloadIot(QStringLiteral("not a code")));
        QVERIFY(!service.processPackage(QStringLiteral("/no/such/file.json")));

        // Poll: the TAC of the modem's IMEI, the rPLMN; the package count.
        QVERIFY(runJob([&] { return service.pollEim({}, { { "rplmn", "23415" } }); }));
        QVERIFY2(finished.last().at(1).toBool(), qPrintable(finished.last().at(2).toString()));
        QCOMPARE(finished.last().at(2).toString(), QStringLiteral("1 eIM package(s) received"));
        QVERIFY(args().contains(QStringLiteral("--rplmn=23415")));
        QVERIFY(!args().contains(QStringLiteral("--no-notifications"))); // the eIM gets the notifications
        const QString imei = args().filter(QStringLiteral("--imei=")).value(0);
        QCOMPARE(imei.size(), 7 + 8);

        // The first eIM: JSON in a private file, removed after the run; a PEM key becomes hex DER.
        const QByteArray spki = QByteArray::fromHex("3059301306072A8648CE3D020106082A8648CE3D03010703420004") + QByteArray(64, '\x33');
        const QString pemKey = QStringLiteral("-----BEGIN PUBLIC KEY-----\n%1\n-----END PUBLIC KEY-----\n").arg(QString::fromLatin1(spki.toBase64()));
        QVERIFY(runJob([&] {
            return service.addInitialEim({ { "eimId", "eim.example.com" }, { "eimIdType", 2 }, { "counterValue", 7 },
                                           { "indirectProfileDownload", true }, { "key", pemKey } });
        }));
        const QString file = args().value(1);
        QVERIFY(file.endsWith(QLatin1String("eim.json")));
        QVERIFY(!QFileInfo::exists(file));
        QString json;
        for (const QVariant &r : service.lastResult().value("records").toList())
            if (r.toMap().value("element") == QLatin1String("data")) json = r.toMap().value("content").toString();
        const QJsonObject eim = QJsonDocument::fromJson(json.toUtf8()).object();
        QCOMPARE(eim.value("eimId").toString(), QStringLiteral("eim.example.com"));
        QCOMPARE(eim.value("counterValue").toInt(), 7);
        QCOMPARE(eim.value("indirectProfileDownload").toBool(), true);
        QCOMPARE(eim.value("eimPublicKey").toString(), QString::fromLatin1(spki.toHex().toUpper()));

        // A local download: a ProfileDownloadTriggerRequest for `ipa process`; its result decides.
        QVERIFY(runJob([&] { return service.downloadIot(QStringLiteral("LPA:1$smdp.example.com$MATCH")); }));
        QCOMPARE(args().first(), QStringLiteral("process"));
        QCOMPARE(finished.last().at(1).toBool(), false);
        QCOMPARE(finished.last().at(2).toString(), QStringLiteral("Download failed: Failed to connect to server"));
        QVERIFY(service.lastResult().value("decoded").toMap().contains("result"));

        // Local switches ask for a REFRESH and leave the notifications.
        QVERIFY(runJob([&] { return service.fallback(true); }));
        QCOMPARE(args().mid(0, 4), QStringList({ "fallback", "execute", "--refresh", "--no-notifications" }));
        QVERIFY(runJob([&] { return service.memoryResetIot({ QStringLiteral("fieldTest"), QStringLiteral("eim") }); }));
        QCOMPARE(args().mid(0, 4), QStringList({ "reset", "--ftp", "--eim", "--no-notifications" }));
        QCOMPARE(service.activity().size(), 7);
        QCOMPARE(service.activity().at(0).toMap().value("tool").toString(), QStringLiteral("ipa"));

        // A write re-reads the card: an IoT eUICC with its eIM.
        QTRY_VERIFY_WITH_TIMEOUT(modem.uicc().value("sgp32").toBool(), 15000);
        QCOMPARE(modem.uicc().value("eims").toList().value(0).toMap().value("eimId").toString(), QStringLiteral("eim.example.com"));
        const QStringList keys = service.saveEimKeys(0);
        QCOMPARE(keys.size(), 1);
        QFile pemFile(keys.first());
        QVERIFY(pemFile.open(QIODevice::ReadOnly));
        QVERIFY(pemFile.readAll().startsWith("-----BEGIN PUBLIC KEY-----\nMFkw"));
        QTRY_VERIFY(modem.openChannels().isEmpty());
        modem.shutdown();
        sim.kill();
        sim.waitForFinished(2000);
    }

    // A Finder-launched app has a minimal PATH: the tool is still found in the fallback directories.
    void locateFallsBackOffPath()
    {
        REQUIRE_SHELL();
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QFile tool(dir.filePath(QStringLiteral("qmodem-fake-lpa")));
        QVERIFY(tool.open(QIODevice::WriteOnly));
        tool.write("#!/bin/sh\n");
        tool.close();
        tool.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        const QByteArray oldPath = qgetenv("PATH");
        qputenv("PATH", "/usr/bin:/bin");
        const QString found = LpaRunner::locate(QStringLiteral("qmodem-fake-lpa"), { dir.path() });
        const QString missing = LpaRunner::locate(QStringLiteral("qmodem-fake-lpa"), { dir.path() + QStringLiteral("/none") });
        qputenv("PATH", oldPath);
        QCOMPARE(found, tool.fileName());
        QVERIFY(missing.isEmpty());
    }

    // The real lpa through the service: `info` decoded from the SDK.
    void serviceRealLpa()
    {
        REQUIRE_PEER_CHECK();
        if (LpaRunner::locate(QStringLiteral("lpa")).isEmpty()) QSKIP("lpa (kigen-sdk) is not installed");
        QProcess sim;
        const QString at = simPort(sim, {});
        QVERIFY(!at.isEmpty());
        Settings settings;
        settings.setReadOnly(true);
        ModemController modem(&settings);
        modem.setPortOverrides(at, QString());
        modem.start();
        QTRY_VERIFY_WITH_TIMEOUT(modem.ready(), 5000);
        EsimService service(&modem, &settings);
        QSignalSpy finished(&service, &EsimService::finished);
        QVERIFY(service.readInfo());
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 30000);
        QVERIFY2(finished.at(0).at(1).toBool(), qPrintable(finished.at(0).at(2).toString()));
        const QVariantMap info = service.lastResult().value("decoded").toMap().value("info").toMap();
        QCOMPARE(info.value("EUICCInfo1").toMap().value("svn").toString(), QStringLiteral("020300"));
        QVERIFY(service.lastResult().value("arguments").toStringList().contains(QStringLiteral("--no-notifications")));
        QVERIFY(service.activity().at(0).toMap().value("apdus").toInt() > 4);
        QTRY_VERIFY(modem.openChannels().isEmpty());
        modem.shutdown();
        sim.kill();
        sim.waitForFinished(2000);
    }

    // ---- end to end through the modem session

    void sessionCcho()
    {
        REQUIRE_PEER_CHECK();
        QProcess sim;
        const QString at = simPort(sim, {});
        QVERIFY(!at.isEmpty());
        runSession(at, QStringLiteral("quectel-ec25"));
        sim.kill();
        sim.waitForFinished(2000);
    }

    void sessionCsim()
    {
        REQUIRE_PEER_CHECK();
        QProcess sim;
        const QString at = simPort(sim, { QStringLiteral("--model"), QStringLiteral("wp76") });
        QVERIFY(!at.isEmpty());
        runSession(at, QStringLiteral("sierra-wp76"));
        sim.kill();
        sim.waitForFinished(2000);
    }

    // ELS61: opaque session 257 and STORE DATA answered by a bare 9000.
    void sessionCinterion()
    {
        REQUIRE_PEER_CHECK();
        QProcess sim;
        const QString at = simPort(sim, { QStringLiteral("--model"), QStringLiteral("els61") });
        QVERIFY(!at.isEmpty());
        runSession(at, QStringLiteral("cinterion-els61"));
        sim.kill();
        sim.waitForFinished(2000);
    }

    // qmodem's own read-out tells an IoT eUICC from a consumer one.
    void sessionSgp32()
    {
        REQUIRE_SIM();
        for (const bool iot : { true, false }) {
            QProcess sim;
            const QString at = simPort(sim, iot ? QStringList{ QStringLiteral("--euicc"), QStringLiteral("sgp32") } : QStringList{});
            QVERIFY(!at.isEmpty());
            Settings settings;
            ModemController modem(&settings);
            modem.setPortOverrides(at, QString());
            modem.start();
            QTRY_VERIFY_WITH_TIMEOUT(modem.ready(), 5000);
            modem.readEuicc();
            QTRY_VERIFY_WITH_TIMEOUT(!modem.uicc().value("readAt").toString().isEmpty(), 10000);
            const QVariantMap uicc = modem.uicc();
            QCOMPARE(uicc.value("sgp32").toBool(), iot);
            if (iot) {
                QCOMPARE(uicc.value("eims").toList().size(), 1);
                QCOMPARE(uicc.value("connectivity").toMap().value("available").toBool(), false);
                const QVariantList results = uicc.value("packageResults").toList();
                QCOMPARE(results.size(), 1);
                QCOMPARE(results.at(0).toMap().value("results").toStringList(), QStringList{ QStringLiteral("enable: ok") });
                QCOMPARE(uicc.value("info2").toMap().value("ipaMode").toString(), QStringLiteral("IPAd"));
                QVERIFY(uicc.value("profiles").toList().value(1).toMap().value("fallback").toBool());
            } else {
                QVERIFY(!uicc.contains("eims"));
            }
            QVERIFY(uicc.value("error").toString().isEmpty());
            QTRY_VERIFY(modem.openChannels().isEmpty());
            modem.shutdown();
            sim.kill();
            sim.waitForFinished(2000);
        }
    }

    // The real Kigen ipa through the bridge, against the simulated IoT eUICC.
    void realIpa()
    {
        REQUIRE_PEER_CHECK();
        const QString ipa = QStandardPaths::findExecutable(QStringLiteral("ipa"));
        if (ipa.isEmpty()) QSKIP("ipa (kigen-sdk) is not installed");
        QProcess sim;
        const QString at = simPort(sim, { QStringLiteral("--euicc"), QStringLiteral("sgp32") });
        QVERIFY(!at.isEmpty());
        Settings settings;
        ModemController modem(&settings);
        modem.setPortOverrides(at, QString());
        modem.start();
        QTRY_VERIFY_WITH_TIMEOUT(modem.ready(), 5000);

        auto run = [&](const QStringList &args, bool write = false) {
            ApduBridge bridge(&modem);
            bridge.setReadOnly(!write);
            bridge.setSingleClient(true);
            LpaRunner runner;
            runner.setProgram(ipa);
            LpaResult result;
            bool done = false;
            connect(&runner, &LpaRunner::started, this, [&](qint64 pid) { bridge.setExpectedPid(pid); });
            connect(&runner, &LpaRunner::finished, this, [&](const LpaResult &r) { result = r; done = true; });
            if (!bridge.listen() || !runner.start(args, bridge.port())) return result;
            if (!QTest::qWaitFor([&] { return done; }, 30000)) runner.cancel();
            bridge.stop();
            return result;
        };
        LpaResult r = run({ QStringLiteral("getEid"), QStringLiteral("--no-notifications") });
        QVERIFY2(r.ok, qPrintable(r.summary()));
        QCOMPARE(Ndxml::decode(r.command, r.records).value("eid").toString(), kEid);
        r = run({ QStringLiteral("list") });
        QVERIFY2(r.ok, qPrintable(r.summary()));
        QCOMPARE(Ndxml::decode(r.command, r.records).value("eims").toList().value(0).toMap().value("eimId").toString(),
                 QStringLiteral("eim.example.com"));
        r = run({ QStringLiteral("listProfiles"), QStringLiteral("--all"), QStringLiteral("--no-notifications") });
        QVERIFY2(r.ok, qPrintable(r.summary()));
        const QVariantList profiles = Ndxml::decode(r.command, r.records).value("profiles").toList();
        QCOMPARE(profiles.size(), 2);
        QVERIFY(profiles.at(1).toMap().value("fallback").toBool());
        r = run({ QStringLiteral("info") });
        QVERIFY2(r.ok, qPrintable(r.summary()));
        QVERIFY(Ndxml::decode(r.command, r.records).value("info").toMap().contains("GetEimConfigurationDataResponse"));
        // A local switch: the simulated card has a fallback profile, but no emergency one.
        r = run({ QStringLiteral("fallback"), QStringLiteral("execute"), QStringLiteral("--no-notifications") }, true);
        QVERIFY2(r.ok, qPrintable(r.summary()));
        r = run({ QStringLiteral("emergency"), QStringLiteral("enable"), QStringLiteral("--no-notifications") }, true);
        QVERIFY(!r.ok);
        QCOMPARE(Ndxml::decode(r.command, r.records).value("code").toInt(), 8);
        // Read-only: the switch never reaches the card.
        r = run({ QStringLiteral("fallback"), QStringLiteral("execute"), QStringLiteral("--no-notifications") });
        QVERIFY(!r.ok);
        QTRY_VERIFY(modem.openChannels().isEmpty());
        modem.shutdown();
        sim.kill();
        sim.waitForFinished(2000);
    }

    // The real Kigen tool through the bridge, when installed.
    void realLpa()
    {
        REQUIRE_PEER_CHECK();
        const QString lpa = QStandardPaths::findExecutable(QStringLiteral("lpa"));
        if (lpa.isEmpty()) QSKIP("lpa (kigen-sdk) is not installed");
        QProcess sim;
        const QString at = simPort(sim, {});
        QVERIFY(!at.isEmpty());

        Settings settings;
        settings.setReadOnly(true);
        ModemController modem(&settings);
        modem.setPortOverrides(at, QString());
        modem.start();
        QTRY_VERIFY_WITH_TIMEOUT(modem.ready(), 5000);
        ApduBridge bridge(&modem);
        QVERIFY(bridge.listen());
        QStringList trace;
        connect(&bridge, &ApduBridge::exchanged, this, [&trace](const QByteArray &cmd, const QByteArray &rsp, const QString &note) {
            trace << QStringLiteral("%1 -> %2 %3").arg(QString::fromLatin1(cmd.toHex()), QString::fromLatin1(rsp.toHex()), note);
        });

        auto run = [&](const QStringList &args) {
            QProcess p;
            QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
            env.insert(QStringLiteral("KDM_OUTPUT_FORMAT"), QStringLiteral("xml"));
            env.insert(QStringLiteral("KIGEN_APDU_TRACE"), QStringLiteral("1"));
            p.setProcessEnvironment(env);
            p.start(lpa, args + QStringList{ QStringLiteral("--tcp=127.0.0.1:%1").arg(bridge.port()),
                                             QStringLiteral("--no-terminal-emulation"),
                                             QStringLiteral("--no-notifications") });
            if (!p.waitForStarted(3000)) return QString();
            bridge.setExpectedPid(p.processId());
            QElapsedTimer t;
            t.start();
            while (p.state() != QProcess::NotRunning && t.elapsed() < 30000)
                QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            return QString::fromUtf8(p.readAllStandardOutput() + p.readAllStandardError()) + u'\n' + trace.join(u'\n');
        };
        const QString eid = run({ QStringLiteral("getEid") });
        QVERIFY2(eid.contains(kEid), qPrintable(eid));
        const QString list = run({ QStringLiteral("listProfiles"), QStringLiteral("--all") });
        QVERIFY2(list.contains(QLatin1String("8988211000000000001")), qPrintable(list));
        QVERIFY2(list.contains(QLatin1String("8988211000000000002")), qPrintable(list));
        QTRY_VERIFY(modem.openChannels().isEmpty());

        // The same through LpaRunner, decoded.
        LpaRunner runner;
        runner.setProgram(lpa);
        QCOMPARE(LpaRunner::versionOf(lpa).section(u'.', 0, 0).isEmpty(), false);
        bridge.setExpectedPid(0);
        LpaResult result;
        bool done = false;
        connect(&runner, &LpaRunner::started, this, [&](qint64 pid) { bridge.setExpectedPid(pid); });
        connect(&runner, &LpaRunner::finished, this, [&](const LpaResult &r) { result = r; done = true; });
        QVERIFY(runner.start({ QStringLiteral("listProfiles"), QStringLiteral("--all"), QStringLiteral("--no-notifications") }, bridge.port()));
        QTRY_VERIFY_WITH_TIMEOUT(done, 30000);
        QVERIFY2(result.ok, qPrintable(result.summary()));
        const QVariantList profiles = Ndxml::profiles(result.records);
        QCOMPARE(profiles.size(), 2);
        QCOMPARE(profiles.at(0).toMap().value("iccid").toString(), QStringLiteral("8988211000000000001"));
        QCOMPARE(profiles.at(0).toMap().value("nickname").toString(), QStringLiteral("work"));
        QVERIFY(profiles.at(0).toMap().value("enabled").toBool());
        QTRY_VERIFY(modem.openChannels().isEmpty());
        modem.shutdown();
        sim.kill();
        sim.waitForFinished(2000);
    }

private:
    void runSession(const QString &at, const QString &profile)
    {
        Settings settings;
        settings.setReadOnly(true);
        ModemController modem(&settings);
        modem.setPortOverrides(at, QString());
        modem.start();
        QTRY_VERIFY_WITH_TIMEOUT(modem.ready(), 5000);
        QCOMPARE(modem.profile().value("id").toString(), profile);

        ApduBridge bridge(&modem);
        QVERIFY(bridge.listen());
        SdkClient c;
        QVERIFY(c.connectTo(bridge.port()));
        const int ch = c.openIsdr();
        QVERIFY(ch > 0);
        QTRY_COMPARE(modem.openChannels().size(), 1);

        const QByteArray eid = c.es10(ch, hex("BF3E035C015A"));
        QCOMPARE(eid.right(2), hex("9000"));
        QCOMPARE(Euicc::decodeEid(eid.left(eid.size() - 2)), kEid);

        const QByteArray profiles = c.es10(ch, hex("BF2D00"));
        QCOMPARE(profiles.right(2), hex("9000"));
        QCOMPARE(Euicc::decodeProfiles(profiles.left(profiles.size() - 2)).size(), 2);

        // Read-only follows the bridge setting, not the modem's.
        QCOMPARE(c.es10(ch, hex("BF310C5A0A98880112000000000000")), hex("6982"));

        QCOMPARE(c.apdu(hex("007080") + QByteArray(1, char(ch)) + hex("00")), hex("9000"));
        QTRY_VERIFY_WITH_TIMEOUT(modem.openChannels().isEmpty(), 5000);
        modem.shutdown();
    }

    QTemporaryDir home;
};

QTEST_GUILESS_MAIN(TstEsim)
#include "tst_esim.moc"
