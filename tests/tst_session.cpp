// End-to-end: ModemController + GnssController + TerminalModel against qmodem-sim.

#include "controller/GnssController.h"
#include "controller/ModemController.h"
#include "library/CommandLibrary.h"
#include "terminal/TerminalModel.h"
#include "uicc/Euicc.h"
#include "util/Settings.h"
#include "util/Paths.h"

#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#ifdef Q_OS_WIN
#include <windows.h>
#include <tlhelp32.h>
#else
#include <csignal>
#include <sys/stat.h>
#endif

namespace {

// A modem that stops answering with its port still open: SIGSTOP and SIGCONT.
// Windows has no signals: suspending every thread of the simulator keeps its
// pipes open and answers nothing, as a stopped process keeps its PTY.
void freeze(qint64 pid, bool on)
{
#ifdef Q_OS_WIN
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return;
    THREADENTRY32 entry{};
    entry.dwSize = sizeof entry;
    for (BOOL more = Thread32First(snapshot, &entry); more; more = Thread32Next(snapshot, &entry)) {
        if (entry.th32OwnerProcessID != DWORD(pid)) continue;
        const HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME, FALSE, entry.th32ThreadID);
        if (!thread) continue;
        if (on) SuspendThread(thread);
        else ResumeThread(thread);
        CloseHandle(thread);
    }
    CloseHandle(snapshot);
#else
    ::kill(pid_t(pid), on ? SIGSTOP : SIGCONT);
#endif
}

} // namespace

class TstSession : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // Keep settings/state of the developer untouched.
        QVERIFY(home.isValid());
        qputenv("XDG_CONFIG_HOME", home.filePath(QStringLiteral("config")).toLocal8Bit());
        qputenv("XDG_STATE_HOME", home.filePath(QStringLiteral("state")).toLocal8Bit());
        QStandardPaths::setTestModeEnabled(false);
#ifndef Q_OS_WIN
        ::umask(022);
#endif
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, home.filePath(QStringLiteral("config")));

        sim.setProgram(QStringLiteral(QMODEM_SIM_PATH));
        sim.setArguments({ QStringLiteral("--fix-delay"), QStringLiteral("1") });
        sim.start();
        QVERIFY(sim.waitForStarted(3000));
        QTRY_VERIFY_WITH_TIMEOUT(sim.canReadLine() || sim.bytesAvailable() > 10, 3000);
        QTest::qWait(100);
        const QString out = QString::fromLatin1(sim.readAll());
        for (const QString &line : out.split(u'\n', Qt::SkipEmptyParts)) {
            if (line.startsWith(QLatin1String("AT="))) atPort = line.mid(3);
            if (line.startsWith(QLatin1String("NMEA="))) nmeaPort = line.mid(5);
        }
        QVERIFY(!atPort.isEmpty());
        QVERIFY(!nmeaPort.isEmpty());
    }

    void cleanupTestCase()
    {
        sim.kill();
        sim.waitForFinished(2000);
    }

    void sensitiveTerminalInput()
    {
        Settings settings;
        settings.setReadOnly(true);
        ModemController modem(&settings);
        CommandLibrary lib;
        QVERIFY(lib.loadFile(QStringLiteral(":/qmodem/commands.json")));
        QVERIFY(lib.loadJson(R"({"macros":[{"id":"test","commands":["AT+CPIN=912345;+CFUN?"]}]})"));
        QFile history(Paths::privateStateDir() + QStringLiteral("/history"));
        QVERIFY(history.open(QIODevice::WriteOnly));
        history.write("AT+CPIN=912345;+CFUN?\nAT+CPIN?");
        history.close();
        TerminalModel term(&modem, &lib, &settings);
        QCOMPARE(term.history(), QStringList{ "AT+CPIN?" });
        QVERIFY(history.open(QIODevice::ReadOnly));
        QCOMPARE(history.readAll(), QByteArray("AT+CPIN?"));
        history.close();

        const QString command = QStringLiteral("AT+CPIN=912345;+CFUN?");
        const auto blocked = term.submitLine(command);
        QCOMPARE(blocked.value("status").toString(), QStringLiteral("blocked"));
        QVERIFY(!blocked.value("command").toString().contains("912345"));
        term.runMacro(QStringLiteral("test"));
        settings.setReadOnly(false);
        QCOMPARE(term.submitLine(QStringLiteral("AT\rAT+CPIN=912345")).value("status").toString(), QStringLiteral("invalid"));
        QCOMPARE(term.submitLine(command).value("status").toString(), QStringLiteral("sent"));
        term.submitLine(QStringLiteral("AT+CSQ"));
        QCOMPARE(term.history(), QStringList({ "AT+CPIN?", "AT+CSQ" }));
        QVERIFY(history.open(QIODevice::ReadOnly));
        QVERIFY(!history.readAll().contains("912345"));
        QFile log(term.exportLog());
        QVERIFY(log.open(QIODevice::ReadOnly));
        const QByteArray text = log.readAll();
        QVERIFY(text.contains("****"));
        QVERIFY(!text.contains("912345"));
    }

    void fullSession()
    {
        Settings settings;
        settings.setReadOnly(true);
        settings.setPollFastMs(1000);
        ModemController modem(&settings);
        modem.setPortOverrides(atPort, nmeaPort);
        modem.start();
        QTRY_VERIFY_WITH_TIMEOUT(modem.ready(), 5000);

        QTRY_COMPARE_WITH_TIMEOUT(modem.identity().value("model").toString(), QStringLiteral("EC25"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(modem.sim().value("state").toString(), QStringLiteral("READY"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(modem.sim().value("spn").toString(), QStringLiteral("SimNet"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(modem.serving().value("pci").toInt(), 114, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(modem.network().value("registered").toBool(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(modem.neighbours().size() >= 4, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(modem.radioConfig().value("band").toMap().value("lteBands").toList().size() == 9, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(modem.rsrpSeries()->count() >= 2, 6000);
        QTRY_VERIFY_WITH_TIMEOUT(!modem.packet().value("contexts").toList().isEmpty(), 5000);

        // Read-only mode refuses writes before touching the modem.
        QSignalSpy finished(&modem, &ModemController::actionFinished);
        modem.setScanMode(3);
        QCOMPARE(finished.count(), 1);
        QCOMPARE(finished.at(0).at(1).toBool(), false);

        // eUICC: chunked GET RESPONSE, profiles, channel closed afterwards.
        modem.readEuicc();
        QTRY_VERIFY_WITH_TIMEOUT(!modem.busyActions().contains(QStringLiteral("euicc")), 8000);
        QCOMPARE(modem.uicc().value("eid").toString(), QStringLiteral("89049032123451234512345678901235"));
        QCOMPARE(modem.uicc().value("profiles").toList().size(), 2);
        QCOMPARE(modem.uicc().value("info2").toMap().value("svn").toString(), QStringLiteral("2.2.2"));
        QCOMPARE(modem.uicc().value("info1").toMap().value("ciVerification").toStringList(),
                 QStringList{ QStringLiteral("81370F5125D0B1D408D4C3B232E6D25E795BEBFB") });
        QCOMPARE(modem.uicc().value("addresses").toMap().value("defaultDp").toString(), QStringLiteral("smdp.example.com"));
        QCOMPARE(modem.uicc().value("notifications").toList().size(), 1);
        QVERIFY(modem.openChannels().isEmpty());

        // Module-side ping completes on URCs.
        modem.ping(QStringLiteral("8.8.8.8"), 3);
        QTRY_VERIFY_WITH_TIMEOUT(modem.diagnostics().contains(QStringLiteral("ping")), 8000);
        QCOMPARE(modem.diagnostics().value("ping").toMap().value("received").toInt(), 3);

        // Writes once read-only is off.
        settings.setReadOnly(false);
        finished.clear();
        modem.setScanMode(3);
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
        QVERIFY(finished.at(0).at(1).toBool());
        QTRY_COMPARE_WITH_TIMEOUT(modem.radioConfig().value("nwscanmode").toInt(), 3, 5000);

        // Terminal: writes go straight through once read-only is off.
        CommandLibrary lib;
        lib.loadDefaults();
        TerminalModel term(&modem, &lib, &settings);
        const QVariantMap dangerous = term.submitLine(QStringLiteral("AT&F"));
        QCOMPARE(dangerous.value("status").toString(), QStringLiteral("sent"));
        QCOMPARE(dangerous.value("risk").toString(), QStringLiteral("!"));
        QCOMPARE(term.submitLine(QStringLiteral("AT+CSQ")).value("status").toString(), QStringLiteral("sent"));
        QTRY_COMPARE_WITH_TIMEOUT(term.pending(), 0, 5000);
        bool sawOk = false;
        for (int i = 0; i < term.rowCount(); ++i)
            if (term.data(term.index(i), TerminalModel::KindRole).toString() == QLatin1String("ok")) sawOk = true;
        QVERIFY(sawOk);

        // The terminal history and exports are private to the user, not umask-dependent.
        const QString exported = term.exportLog();
        QVERIFY(!exported.isEmpty());
        const QString history = QFileInfo(exported).absolutePath() + QStringLiteral("/history");
#ifdef Q_OS_WIN
        // The user profile's ACLs keep them private (docs/WINDOWS-PORT.md): no modes.
        QVERIFY(QFile::exists(exported));
        QVERIFY(QFile::exists(history));
#else
        struct stat st {};
        QCOMPARE(::stat(QFile::encodeName(exported).constData(), &st), 0);
        QCOMPARE(int(st.st_mode & 0777), 0600);
        QCOMPARE(::stat(QFile::encodeName(history).constData(), &st), 0);
        QCOMPARE(int(st.st_mode & 0777), 0600);
        QCOMPARE(::stat(QFile::encodeName(QFileInfo(exported).absolutePath()).constData(), &st), 0);
        QCOMPARE(int(st.st_mode & 0777), 0700);
#endif

        settings.setReadOnly(true);
        QCOMPARE(term.submitLine(QStringLiteral("AT+QGPSEND")).value("status").toString(), QStringLiteral("blocked"));

        modem.shutdown();
    }

    void connectDisconnectAuto()
    {
        Settings settings;
        settings.setReadOnly(true); // opening and closing ports is not a write
        ModemController modem(&settings);
        QTemporaryDir noUsb; // Auto must not find the developer's modem
        modem.setDiscoveryRoot(noUsb.path());
        modem.setPortOverrides(atPort, nmeaPort);
        QCOMPARE(modem.portMode(), QStringLiteral("manual"));
        modem.start();
        QTRY_VERIFY_WITH_TIMEOUT(modem.ready(), 5000);
        QCOMPARE(modem.nmeaPort(), nmeaPort);

        // Disconnect frees the AT and NMEA ports and keeps them closed.
        QSignalSpy finished(&modem, &ModemController::actionFinished);
        modem.disconnectPort();
        QCOMPARE(modem.state(), QStringLiteral("disconnected"));
        QCOMPARE(modem.portMode(), QStringLiteral("disconnected"));
        QVERIFY(!modem.engine()->isOpen());
        QVERIFY(modem.nmeaPort().isEmpty());
        QCOMPARE(finished.count(), 1);
        QVERIFY(finished.at(0).at(1).toBool());
        modem.reconnect(); // Retry in the banner, a profile reload
        QVERIFY(!modem.engine()->isOpen());
        // ModemManager taking and releasing the port does not reopen it.
        modem.setHold(QStringLiteral("ModemManager is using it"));
        modem.setHold(QString());
        QCOMPARE(modem.state(), QStringLiteral("disconnected"));
        QTest::qWait(300);
        QVERIFY(!modem.engine()->isOpen());

        // Connect again the way it was.
        modem.resume();
        QTRY_VERIFY_WITH_TIMEOUT(modem.ready(), 5000);
        QCOMPARE(modem.atPort(), atPort);
        QCOMPARE(modem.nmeaPort(), nmeaPort);

        // Connect to a chosen port (a PTY: no USB device behind it).
        modem.disconnectPort();
        modem.connectPort(atPort);
        QTRY_VERIFY_WITH_TIMEOUT(modem.ready(), 5000);
        QCOMPARE(modem.portMode(), QStringLiteral("manual"));
        QCOMPARE(modem.ports().value("product").toString(), QStringLiteral("override"));
        QVERIFY(modem.nmeaPort().isEmpty()); // not given, and no device to take it from
        modem.connectPort(atPort, nmeaPort); // same AT port: no reconnect
        QVERIFY(modem.ready());
        QCOMPARE(modem.nmeaPort(), nmeaPort);

        // Auto goes back to discovery and lets go of the chosen port.
        modem.autoConnect();
        QCOMPARE(modem.portMode(), QStringLiteral("auto"));
        QCOMPARE(modem.state(), QStringLiteral("searching"));
        QVERIFY(!modem.engine()->isOpen());
        modem.shutdown();
    }

    void quickCommands()
    {
        Settings settings;
        settings.resetQuickCommands();
        QCOMPARE(settings.quickCommands(), Settings::defaultQuickCommands());
        QVERIFY(settings.addQuickCommand(QStringLiteral(" AT+QSPN ")));
        QVERIFY(!settings.addQuickCommand(QStringLiteral("AT+QSPN")));
        QCOMPARE(settings.quickCommands().last(), QStringLiteral("AT+QSPN"));
        settings.removeQuickCommand(QStringLiteral("ATI"));
        QVERIFY(!settings.quickCommands().contains(QStringLiteral("ATI")));
        Settings reread;
        QCOMPARE(reread.quickCommands(), settings.quickCommands());
        settings.resetQuickCommands();
        QVERIFY(settings.quickCommands().contains(QStringLiteral("ATI")));
    }

    void wp76Session()
    {
        QProcess wp;
        wp.setProgram(QStringLiteral(QMODEM_SIM_PATH));
        wp.setArguments({ QStringLiteral("--model"), QStringLiteral("wp76"), QStringLiteral("--fix-delay"), QStringLiteral("1") });
        wp.start();
        QVERIFY(wp.waitForStarted(3000));
        QTRY_VERIFY_WITH_TIMEOUT(wp.bytesAvailable() > 10, 3000);
        QTest::qWait(100);
        QString at, nmea;
        for (const QString &line : QString::fromLatin1(wp.readAll()).split(u'\n', Qt::SkipEmptyParts)) {
            if (line.startsWith(QLatin1String("AT="))) at = line.mid(3);
            if (line.startsWith(QLatin1String("NMEA="))) nmea = line.mid(5);
        }
        QVERIFY(!at.isEmpty());

        Settings settings;
        settings.setReadOnly(true);
        settings.setPollFastMs(1000);
        ModemController modem(&settings);
        QSignalSpy profileSpy(&modem, &ModemController::profileChanged);
        modem.setPortOverrides(at, nmea);
        modem.start();
        QTRY_VERIFY_WITH_TIMEOUT(modem.ready(), 5000);

        // No USB ids behind a port override: recognised from ATI.
        QCOMPARE(modem.profile().value("id").toString(), QStringLiteral("sierra-wp76"));
        QCOMPARE(modem.profile().value("resolvedBy").toString(), QStringLiteral("model"));
        QVERIFY(profileSpy.count() >= 1);
        QCOMPARE(settings.activeModem(), QStringLiteral("sierra-wp76"));
        QCOMPARE(modem.capabilities().value("bandEditor").toString(), QStringLiteral("presets"));

        QTRY_COMPARE_WITH_TIMEOUT(modem.identity().value("model").toString(), QStringLiteral("WP7607"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(modem.sim().value("eid").toString(), QStringLiteral("89049032123451234512345678901235"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(modem.serving().value("pci").toInt(), 114, 6000);
        QTRY_VERIFY_WITH_TIMEOUT(modem.signal().contains("rsrpQuality"), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(modem.rsrpSeries()->count() >= 2, 6000);
        QTRY_COMPARE_WITH_TIMEOUT(modem.radioConfig().value("bandPresets").toList().size(), 8, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(modem.capabilities().value("ratModes").toList().size(), 8, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(modem.health().value("maxTemp").toInt() > 20, 8000);
        QTRY_VERIFY_WITH_TIMEOUT(modem.gnssEngine().value("known").toBool(), 5000);

        // eUICC over AT+CSIM (MANAGE CHANNEL + SELECT, channel in the CLA).
        modem.readEuicc();
        QTRY_VERIFY_WITH_TIMEOUT(!modem.busyActions().contains(QStringLiteral("euicc")), 8000);
        QCOMPARE(modem.uicc().value("error").toString(), QString());
        QCOMPARE(modem.uicc().value("eid").toString(), QStringLiteral("89049032123451234512345678901235"));
        QCOMPARE(modem.uicc().value("profiles").toList().size(), 2);
        QVERIFY(modem.openChannels().isEmpty());

        // Quectel-only features are refused, not sent.
        QSignalSpy finished(&modem, &ModemController::actionFinished);
        settings.setReadOnly(false);
        modem.ping(QStringLiteral("8.8.8.8"), 1);
        QCOMPARE(finished.count(), 1);
        QCOMPARE(finished.at(0).at(1).toBool(), false);
        finished.clear();
        modem.lockCell(2825, 114);
        QCOMPARE(finished.count(), 1);
        QCOMPARE(finished.at(0).at(1).toBool(), false);

        // Sierra writes: RAT mode, band preset (and revert), GNSS restart.
        finished.clear();
        modem.setRatMode(QStringLiteral("06"));
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
        QVERIFY(finished.at(0).at(1).toBool());
        QTRY_COMPARE_WITH_TIMEOUT(modem.radioConfig().value("ratMode").toString(), QStringLiteral("06"), 5000);
        finished.clear();
        modem.setBandPreset(QStringLiteral("09"));
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
        QVERIFY2(finished.at(0).at(1).toBool(), qPrintable(finished.at(0).at(2).toString()));
        QTRY_COMPARE_WITH_TIMEOUT(modem.radioConfig().value("band").toMap().value("presetIndex").toString(), QStringLiteral("09"), 5000);
        QCOMPARE(modem.radioConfig().value("band").toMap().value("presetName").toString(), QStringLiteral("LTE ALL"));
        modem.revertBands();
        QTRY_COMPARE_WITH_TIMEOUT(modem.radioConfig().value("band").toMap().value("presetIndex").toString(), QStringLiteral("00"), 5000);
        finished.clear();
        modem.setGnssEnabled(true); // already running: tolerated
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
        QVERIFY(finished.at(0).at(1).toBool());
        finished.clear();
        QSignalSpy started(&modem, &ModemController::gnssEngineStarted);
        modem.gnssColdStart();
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
        QVERIFY(finished.at(0).at(1).toBool());
        QCOMPARE(started.count(), 1);

        // The WP7607's NMEA port is silent until "$GPS_START" (profile setting
        // nmeaStart, passed on by AppContext) is written to it.
        GnssController gnss;
        gnss.setGpsdEnabled(false); // read the simulator, not a gpsd on the test machine
        gnss.setNmeaPort(nmea);
        QTest::qWait(2500);
        QVERIFY(!gnss.receiving());
        const QString start = modem.profile().value("settings").toMap().value("nmeaStart").toString();
        QCOMPARE(start, QStringLiteral("$GPS_START"));
        gnss.setStartCommand(start);
        QTRY_VERIFY2_WITH_TIMEOUT(gnss.receiving(), qPrintable(gnss.source() + u' ' + gnss.sourceDetail()), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(gnss.satellitesInView() >= 10, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(gnss.fix().value("hasFix").toBool(), 8000);

        modem.shutdown();
        wp.kill();
        wp.waitForFinished(2000);
    }

    // A modem that stops answering with its port still open (reset into another
    // transport, firmware hang) is reconnected after consecutive timeouts.
    void stalledModemReconnects()
    {
        QProcess frozen;
        frozen.setProgram(QStringLiteral(QMODEM_SIM_PATH));
        frozen.start();
        QVERIFY(frozen.waitForStarted(3000));
        QTRY_VERIFY_WITH_TIMEOUT(frozen.bytesAvailable() > 10, 3000);
        QTest::qWait(100);
        QString at;
        for (const QString &line : QString::fromLatin1(frozen.readAll()).split(u'\n', Qt::SkipEmptyParts))
            if (line.startsWith(QLatin1String("AT="))) at = line.mid(3);
        QVERIFY(!at.isEmpty());

        Settings settings;
        settings.setPollFastMs(1000);
        ModemController modem(&settings);
        modem.setPortOverrides(at, QString());
        modem.start();
        QTRY_VERIFY_WITH_TIMEOUT(modem.ready(), 5000);
        QTest::qWait(1500);

        freeze(frozen.processId(), true); // keeps the pty open, answers nothing
        QTRY_VERIFY_WITH_TIMEOUT(!modem.ready(), 30000);
        bool logged = false;
        for (const QVariant &e : modem.events())
            if (e.toMap().value("text").toString().contains(QLatin1String("reconnecting"))) logged = true;
        QVERIFY(logged);

        freeze(frozen.processId(), false);
        QTRY_VERIFY_WITH_TIMEOUT(modem.ready(), 20000);
        modem.shutdown();
        frozen.kill();
        frozen.waitForFinished(2000);
    }

    // A close the modem never answered may have left the channel open: it
    // stays tracked (and persisted for the next session's sweep) until a close
    // gets an answer, OK or an error for a channel that is not there.
    void channelCloseUnanswered()
    {
        QProcess frozen;
        frozen.setProgram(QStringLiteral(QMODEM_SIM_PATH));
        frozen.start();
        QVERIFY(frozen.waitForStarted(3000));
        QTRY_VERIFY_WITH_TIMEOUT(frozen.bytesAvailable() > 10, 3000);
        QTest::qWait(100);
        QString at;
        for (const QString &line : QString::fromLatin1(frozen.readAll()).split(u'\n', Qt::SkipEmptyParts))
            if (line.startsWith(QLatin1String("AT="))) at = line.mid(3);
        QVERIFY(!at.isEmpty());

        Settings settings;
        settings.setPollFastMs(60000);
        settings.setPollMediumMs(60000);
        settings.setPollSlowMs(60000);
        ModemController modem(&settings);
        modem.setPortOverrides(at, QString());
        modem.start();
        QTRY_VERIFY_WITH_TIMEOUT(modem.ready(), 5000);
        QTest::qWait(1500);

        int ch = 0;
        modem.openLogicalChannel(QByteArray::fromHex(Euicc::IsdrAid), [&ch](int c, const QByteArray &, const QString &) { ch = c; });
        QTRY_VERIFY_WITH_TIMEOUT(ch > 0, 5000);
        QCOMPARE(modem.openChannels(), QList<int>{ ch });

        freeze(frozen.processId(), true);
        bool closed = false;
        modem.closeLogicalChannel(ch, [&closed] { closed = true; });
        QTRY_VERIFY_WITH_TIMEOUT(closed, 20000);
        QCOMPARE(modem.openChannels(), QList<int>{ ch });
        freeze(frozen.processId(), false);

        closed = false;
        modem.closeLogicalChannel(ch, [&closed] { closed = true; });
        QTRY_VERIFY_WITH_TIMEOUT(closed, 10000);
        QVERIFY(modem.openChannels().isEmpty());
        modem.shutdown();
        frozen.kill();
        frozen.waitForFinished(2000);
    }

    void els61Session()
    {
        QProcess els;
        els.setProgram(QStringLiteral(QMODEM_SIM_PATH));
        els.setArguments({ QStringLiteral("--model"), QStringLiteral("els61") });
        els.start();
        QVERIFY(els.waitForStarted(3000));
        QTRY_VERIFY_WITH_TIMEOUT(els.bytesAvailable() > 10, 3000);
        QTest::qWait(100);
        QString at;
        for (const QString &line : QString::fromLatin1(els.readAll()).split(u'\n', Qt::SkipEmptyParts))
            if (line.startsWith(QLatin1String("AT="))) at = line.mid(3);
        QVERIFY(!at.isEmpty());

        Settings settings;
        settings.setReadOnly(true);
        settings.setPollFastMs(1000);
        settings.setPollSlowMs(2000);
        ModemController modem(&settings);
        modem.setPortOverrides(at, QString());
        modem.start();
        QTRY_VERIFY_WITH_TIMEOUT(modem.ready(), 5000);

        // Recognised from the real ATI answer ("ELS61-E R2", with a space).
        QCOMPARE(modem.profile().value("id").toString(), QStringLiteral("cinterion-els61"));
        QCOMPARE(modem.profile().value("resolvedBy").toString(), QStringLiteral("model"));
        QVERIFY(modem.capabilities().value("gnss").toString().isEmpty());
        QCOMPARE(modem.capabilities().value("signalRatio").toBool(), false);
        QTRY_COMPARE_WITH_TIMEOUT(modem.sim().value("pin1").toInt(), 3, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(modem.serving().value("dlMHz").toDouble(), 1835.1, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(modem.rsrpSeries()->count() >= 2, 6000);
        // AT^SCTM=0,1 at connection makes the temperature readable.
        QTRY_VERIFY_WITH_TIMEOUT(modem.health().value("maxTemp").toInt() > 20, 8000);

        // eUICC over AT+CCHO session 257, with STORE DATA answered by a bare 9000.
        modem.readEuicc();
        QTRY_VERIFY_WITH_TIMEOUT(!modem.busyActions().contains(QStringLiteral("euicc")), 8000);
        QCOMPARE(modem.uicc().value("error").toString(), QString());
        QCOMPARE(modem.uicc().value("eid").toString(), QStringLiteral("89049032123451234512345678901235"));
        QCOMPARE(modem.uicc().value("profiles").toList().size(), 2);
        QVERIFY(modem.openChannels().isEmpty());

        // Module-side ping/DNS need an internet connection profile (AT^SICS). Without one
        // qmodem says so and sends nothing, with no statistics made up.
        modem.ping(QStringLiteral("8.8.8.8"), 4);
        QTRY_VERIFY_WITH_TIMEOUT(modem.diagnostics().contains(QStringLiteral("ping")), 8000);
        QVariantMap ping = modem.diagnostics().value("ping").toMap();
        QCOMPARE(ping.value("ok").toBool(), false);
        QVERIFY(!ping.contains("sent") && !ping.contains("lost"));
        QVERIFY2(ping.value("error").toString().contains(QLatin1String("internet connection profile")), qPrintable(ping.value("error").toString()));
        modem.dnsLookup(QStringLiteral("example.com"));
        QTRY_VERIFY_WITH_TIMEOUT(modem.diagnostics().contains(QStringLiteral("dns")), 8000);
        QCOMPARE(modem.diagnostics().value("dns").toMap().value("ok").toBool(), false);
        QVERIFY(modem.diagnostics().value("dns").toMap().value("errorText").toString().contains(QLatin1String("AT^SICS")));

        QSignalSpy actions(&modem, &ModemController::actionFinished);
        modem.setupInternetProfile(QStringLiteral("JTM2M")); // read-only mode is on
        QCOMPARE(actions.count(), 1);
        QCOMPARE(actions.at(0).at(1).toBool(), false);
        QVERIFY(modem.packet().value("moduleProfiles").toList().isEmpty());
        actions.clear();
        modem.setupInternetProfile(QStringLiteral("bad apn;")); // never reaches the module
        QCOMPARE(actions.count(), 1);
        QCOMPARE(actions.at(0).at(1).toBool(), false);

        settings.setReadOnly(false);
        actions.clear();
        modem.setupInternetProfile(QStringLiteral("JTM2M"));
        QTRY_COMPARE_WITH_TIMEOUT(actions.count(), 1, 8000);
        QVERIFY2(actions.at(0).at(1).toBool(), qPrintable(actions.at(0).at(2).toString()));
        QTRY_COMPARE_WITH_TIMEOUT(modem.packet().value("moduleProfiles").toList().size(), 1, 8000);
        const QVariantMap profile = modem.packet().value("moduleProfiles").toList().first().toMap();
        QCOMPARE(profile.value("id").toInt(), 0);
        QCOMPARE(profile.value("conType").toString(), QStringLiteral("GPRS0"));
        QCOMPARE(profile.value("apn").toString(), QStringLiteral("JTM2M"));

        // The simulator, like the module, treats a quoted IP literal as a host name.
        modem.ping(QStringLiteral("8.8.8.8"), 4);
        QTRY_VERIFY_WITH_TIMEOUT(modem.diagnostics().value("ping").toMap().value("ok").toBool(), 8000);
        ping = modem.diagnostics().value("ping").toMap();
        QCOMPARE(ping.value("sent").toInt(), 4);
        QCOMPARE(ping.value("received").toInt(), 4);
        QCOMPARE(ping.value("replies").toList().size(), 4);
        QVERIFY(ping.contains("min") && ping.contains("avg") && ping.contains("max"));
        QCOMPARE(ping.value("replies").toList().first().toMap().value("ip").toString(), QStringLiteral("8.8.8.8"));
        modem.dnsLookup(QStringLiteral("example.com"));
        QTRY_VERIFY_WITH_TIMEOUT(modem.diagnostics().value("dns").toMap().value("ok").toBool(), 8000);
        QCOMPARE(modem.diagnostics().value("dns").toMap().value("addresses").toStringList(), QStringList({ "93.184.215.14" }));

        // Its connection stays up for a while after use: the module refuses changes.
        actions.clear();
        modem.setupInternetProfile(QStringLiteral("OTHER"));
        QTRY_COMPARE_WITH_TIMEOUT(actions.count(), 1, 8000);
        QCOMPARE(actions.at(0).at(1).toBool(), false);
        QVERIFY2(actions.at(0).at(2).toString().contains(QLatin1String("operation not allowed")), qPrintable(actions.at(0).at(2).toString()));

        actions.clear();
        modem.removeInternetProfile();
        QTRY_COMPARE_WITH_TIMEOUT(actions.count(), 1, 8000);
        QVERIFY(actions.at(0).at(1).toBool());
        QTRY_VERIFY_WITH_TIMEOUT(modem.packet().value("moduleProfiles").toList().isEmpty(), 8000);
        modem.ping(QStringLiteral("8.8.8.8"), 1);
        QCOMPARE(modem.diagnostics().value("ping").toMap().value("ok").toBool(), false);
        settings.setReadOnly(true);

        // The ELS61 macros run to the end without an error line (read-only mode on).
        CommandLibrary lib;
        lib.loadDefaults();
        TerminalModel term(&modem, &lib, &settings);
        int macros = 0;
        for (const QVariant &v : lib.macros()) {
            const QVariantMap m = v.toMap();
            if (!m.value("modems").toStringList().contains(QStringLiteral("cinterion-els61"))) continue;
            ++macros;
            const int before = term.rowCount();
            term.runMacro(m.value("id").toString());
            QTRY_COMPARE_WITH_TIMEOUT(term.pending(), 0, 8000);
            int ok = 0;
            for (int i = before; i < term.rowCount(); ++i) {
                const QString kind = term.data(term.index(i), TerminalModel::KindRole).toString();
                QVERIFY2(kind != QLatin1String("error") && kind != QLatin1String("warn"),
                         qPrintable(m.value("id").toString() + ": " + term.data(term.index(i), TerminalModel::TextRole).toString()));
                if (kind == QLatin1String("ok")) ++ok;
            }
            QCOMPARE(ok, int(m.value("commands").toStringList().size()));
        }
        QCOMPARE(macros, 5);

        modem.shutdown();
        els.kill();
        els.waitForFinished(2000);
    }

    void quickCommandsPerModem()
    {
        Settings settings;
        settings.setActiveModem(QStringLiteral("sierra-wp76"));
        settings.resetQuickCommands();
        QVERIFY(settings.quickCommands().contains(QStringLiteral("AT!GSTATUS?")));
        QVERIFY(settings.addQuickCommand(QStringLiteral("AT!LTEINFO?")) == false); // already a default
        QVERIFY(settings.addQuickCommand(QStringLiteral("AT!PRIID?")));
        settings.setActiveModem(QStringLiteral("quectel-ec25"));
        QVERIFY(!settings.quickCommands().contains(QStringLiteral("AT!PRIID?")));
        settings.setActiveModem(QStringLiteral("sierra-wp76"));
        QVERIFY(settings.quickCommands().contains(QStringLiteral("AT!PRIID?")));
        settings.resetQuickCommands();
        settings.setActiveModem(QStringLiteral("quectel-ec25"));

        // v1.0 kept a single list (EC25): migrated on first start.
        {
            QSettings raw(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("qmodem"), QStringLiteral("qmodem"));
            raw.remove(QStringLiteral("quickCommands"));
            raw.setValue(QStringLiteral("terminal/quickCommands"), QStringList({ "ATI", "AT+QSPN" }));
        }
        Settings migrated;
        QCOMPARE(migrated.quickCommands(), QStringList({ "ATI", "AT+QSPN" }));
        QSettings raw(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("qmodem"), QStringLiteral("qmodem"));
        QVERIFY(!raw.contains(QStringLiteral("terminal/quickCommands")));
        migrated.resetQuickCommands();
    }

    void gnssFromNmeaPort()
    {
        GnssController gnss;
        gnss.setGpsdEnabled(false); // read the simulator, not a gpsd on the test machine
        gnss.setNmeaPort(nmeaPort);
        QTRY_VERIFY2_WITH_TIMEOUT(gnss.receiving(), qPrintable(gnss.source() + u' ' + gnss.sourceDetail()), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(gnss.satellitesInView() >= 10, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(gnss.fix().value("hasFix").toBool(), 6000);
        QVERIFY(qAbs(gnss.fix().value("lat").toDouble() - 48.858) < 0.01);
        QVERIFY(gnss.constellations().contains(QStringLiteral("GLONASS")));
        QVERIFY(gnss.satellitesUsed() > 0);

        // A recorded track lands in the state directory: the raw NMEA and its GPX.
        gnss.startRecording();
        QVERIFY(gnss.recording());
        const QString base = gnss.recordingPath();
        QVERIFY(base.startsWith(home.filePath(QStringLiteral("state/qmodem/tracks/"))));
        const qsizetype points = gnss.track().size();
        QTRY_VERIFY_WITH_TIMEOUT(gnss.track().size() >= points + 2, 5000);
        gnss.stopRecording();
        QFile gpx(base + QStringLiteral(".gpx"));
        QVERIFY(gpx.open(QIODevice::ReadOnly));
        QVERIFY(gpx.readAll().count("<trkpt") >= 2);
        QFile nmea(base + QStringLiteral(".nmea"));
        QVERIFY(nmea.open(QIODevice::ReadOnly));
        QVERIFY(nmea.readAll().contains("$GPRMC"));
    }

private:
    QTemporaryDir home;
    QProcess sim;
    QString atPort;
    QString nmeaPort;
};

QTEST_GUILESS_MAIN(TstSession)
#include "tst_session.moc"
