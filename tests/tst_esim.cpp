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
#include <QElapsedTimer>
#include <QProcess>
#include <QStandardPaths>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>

namespace {

const QByteArray kIsdr = QByteArray::fromHex("A0000005591010FFFFFFFF8900000100");
const QString kEid = QStringLiteral("89049032123451234512345678901235");

QByteArray hex(const char *h)
{
    return QByteArray::fromHex(h);
}

// A link that answers asynchronously, like the modem queue, and records calls.
class FakeLink : public EuiccLink
{
public:
    bool ready = true;
    int nextChannel = 7;
    QList<QByteArray> opened;
    QList<int> closed;
    QList<QPair<int, QByteArray>> sent;
    QString failWith;
    std::function<QByteArray(const QByteArray &)> respond = [](const QByteArray &) { return hex("9000"); };

    bool linkReady() const override { return ready; }
    void openLogicalChannel(const QByteArray &aid, std::function<void(int, const QByteArray &, const QString &)> done) override
    {
        opened << aid;
        const int ch = aid == kIsdr ? nextChannel++ : 0;
        QTimer::singleShot(0, [done, ch] { done(ch, {}, ch ? QString() : QStringLiteral("not present")); });
    }
    void closeLogicalChannel(int channel, std::function<void()> done) override
    {
        closed << channel;
        QTimer::singleShot(0, [done] { if (done) done(); });
    }
    void transmitApdu(int channel, const QByteArray &apdu, std::function<void(const QByteArray &, const QString &)> done) override
    {
        sent << qMakePair(channel, apdu);
        const QByteArray r = failWith.isEmpty() ? respond(apdu) : QByteArray();
        const QString err = failWith;
        QTimer::singleShot(0, [done, r, err] { done(r, err); });
    }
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
            "<data index=\"2\"><ProfileInfo><iccid>89000123456789012341</iccid><profileState><disabled/></profileState>"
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

    void runnerPrompts()
    {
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

    void runnerFailures()
    {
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
        QVERIFY(service.lastResult().value("arguments").toStringList().contains(QStringLiteral("1$smdp.example$MATCH")));
        // A write re-reads the card afterwards.
        QTRY_VERIFY_WITH_TIMEOUT(!modem.uicc().value("readAt").toString().isEmpty(), 15000);
        QVERIFY(modem.openChannels().isEmpty());
        modem.shutdown();
        sim.kill();
        sim.waitForFinished(2000);
    }

    // The real lpa through the service: `info` decoded from the SDK.
    void serviceRealLpa()
    {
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
        QProcess sim;
        const QString at = simPort(sim, {});
        QVERIFY(!at.isEmpty());
        runSession(at, QStringLiteral("quectel-ec25"));
        sim.kill();
        sim.waitForFinished(2000);
    }

    void sessionCsim()
    {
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
        QProcess sim;
        const QString at = simPort(sim, { QStringLiteral("--model"), QStringLiteral("els61") });
        QVERIFY(!at.isEmpty());
        runSession(at, QStringLiteral("cinterion-els61"));
        sim.kill();
        sim.waitForFinished(2000);
    }

    // The real Kigen tool through the bridge, when installed.
    void realLpa()
    {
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
