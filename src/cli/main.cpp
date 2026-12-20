// qmodemctl: scriptable access to the modem (JSON output).
//
//   qmodemctl ports
//   qmodemctl profiles
//   qmodemctl at 'AT+QENG="servingcell"' [--timeout 5000]
//   qmodemctl status [--profile sierra-wp76]
//   qmodemctl eid
//   qmodemctl gnss
//   qmodemctl data | connect [profile] | disconnect
//   qmodemctl profile-add <name> <apn> | profile-delete <profile>
//   qmodemctl bridge [--listen 23552] [--write] [--trace]
//   qmodemctl esim <lpa|ipa command> [options] [--tool ipa] [--write] [--trace]
//
// The AT port is opened exclusively; if the qmodem GUI holds it the command
// fails with "busy" rather than interleaving with the GUI's session.

#include "at/AtEngine.h"
#include "at/AtParse.h"
#include "controller/ModemController.h"
#include "device/Discovery.h"
#include "ec25/Ec25Parsers.h"
#include "esim/ApduBridge.h"
#include "esim/LpaRunner.h"
#include "library/CommandLibrary.h"
#include "modems/ModemDriver.h"
#include "system/NetworkManagerClient.h"
#include "util/Paths.h"
#include "util/Settings.h"
#include "util/Signals.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QEventLoop>
#include <QJsonDocument>
#include <QTextStream>
#include <QTimer>

#include <cstdio>
#include <functional>
#include <memory>
#include <utility>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <termios.h>
#include <unistd.h>
#endif

namespace P = Ec25Parsers;

namespace {

void printJson(const QVariant &v)
{
    const QByteArray out = QJsonDocument::fromVariant(v).toJson(QJsonDocument::Indented);
    fwrite(out.constData(), 1, size_t(out.size()), stdout);
}

int fail(const QString &message)
{
    fprintf(stderr, "qmodemctl: %s\n", qPrintable(message));
    return 1;
}

// Recognises the modem (USB id, then ATI), runs the driver's init commands
// and hands the driver over. A modem that answers neither ATI nor AT+CGMM
// ends the program instead of timing out on every status command.
void withDriver(AtEngine *engine, const ModemPorts &ports, const QString &forced,
                std::function<void(std::shared_ptr<ModemDriver>)> done)
{
    auto identify = [=](const AtResult &r) {
        if (r.status == AtResult::Status::Timeout || r.status == AtResult::Status::PortClosed) {
            fail(QStringLiteral("no answer from the modem on %1").arg(engine->portPath()));
            QCoreApplication::exit(1);
            return;
        }
        const ModemProfile profile = ModemProfiles::resolve(ports.vendorId, ports.productId,
                                                            r.ok() ? r.lines.join(u'\n') : QString(), forced);
        std::shared_ptr<ModemDriver> driver = createModemDriver(profile);
        const QStringList init = driver->initCommands();
        if (init.isEmpty()) {
            done(driver);
            return;
        }
        auto remaining = std::make_shared<int>(int(init.size()));
        for (const QString &c : init) {
            AtRequest req;
            req.command = c;
            req.priority = AtRequest::Interactive;
            req.sensitive = true;
            req.tag = QStringLiteral("cli");
            req.callback = [=](const AtResult &) {
                if (--*remaining == 0) done(driver);
            };
            engine->send(std::move(req));
        }
    };
    engine->send(QStringLiteral("ATI"), AtRequest::Interactive, [=](const AtResult &r) {
        // A native Nordic AT Client rejects ATI; silence means no modem.
        if (r.ok() || r.status == AtResult::Status::Timeout) identify(r);
        else engine->send(QStringLiteral("AT+CGMM"), AtRequest::Interactive, identify, 8000, QStringLiteral("cli"));
    }, 8000, QStringLiteral("cli"));
}

// Runs the driver's steps for `groups` in order and returns the state.
void collect(AtEngine *engine, std::shared_ptr<ModemDriver> driver, const QStringList &groups,
             std::function<void(const ModemState &)> done)
{
    auto state = std::make_shared<ModemState>();
    auto queue = std::make_shared<QList<DriverStep>>();
    for (const QString &g : groups) *queue += driver->steps(g);
    auto next = std::make_shared<std::function<void()>>();
    *next = [engine, state, queue, next, done]() {
        if (queue->isEmpty()) {
            done(*state);
            *next = nullptr;
            return;
        }
        const DriverStep s = queue->takeFirst();
        AtRequest req;
        req.command = s.command;
        req.priority = AtRequest::Interactive;
        req.timeoutMs = qMax(s.timeoutMs, 8000);
        req.tag = QStringLiteral("cli");
        req.urcPrefix = s.urcPrefix;
        req.urcDone = s.urcDone;
        req.callback = [s, state, next](const AtResult &r) {
            if (s.apply && r.status != AtResult::Status::Timeout) s.apply(r, *state);
            (*next)();
        };
        engine->send(std::move(req));
    };
    (*next)();
}

// Turns the terminal's echo off while it lives (a confirmation code typed at
// the prompt), when standard input is one.
#ifdef Q_OS_WIN
// The console's echo, when standard input is a console (not a pipe or a file).
class EchoOff
{
public:
    explicit EchoOff(bool wanted)
    {
        m_input = GetStdHandle(STD_INPUT_HANDLE);
        if (!wanted || m_input == INVALID_HANDLE_VALUE || !GetConsoleMode(m_input, &m_saved)) return;
        m_active = SetConsoleMode(m_input, m_saved & ~DWORD(ENABLE_ECHO_INPUT));
    }
    ~EchoOff()
    {
        if (!m_active) return;
        SetConsoleMode(m_input, m_saved);
        fputc('\n', stderr); // the newline the user typed was not echoed
    }
    EchoOff(const EchoOff &) = delete;
    EchoOff &operator=(const EchoOff &) = delete;

private:
    HANDLE m_input = INVALID_HANDLE_VALUE;
    DWORD m_saved = 0;
    bool m_active = false;
};
#else
class EchoOff
{
public:
    explicit EchoOff(bool wanted)
    {
        if (!wanted || !::isatty(STDIN_FILENO) || ::tcgetattr(STDIN_FILENO, &m_saved) != 0) return;
        termios quiet = m_saved;
        quiet.c_lflag &= ~tcflag_t(ECHO);
        m_active = ::tcsetattr(STDIN_FILENO, TCSAFLUSH, &quiet) == 0;
    }
    ~EchoOff()
    {
        if (!m_active) return;
        ::tcsetattr(STDIN_FILENO, TCSANOW, &m_saved);
        fputc('\n', stderr); // the newline the user typed was not echoed
    }
    EchoOff(const EchoOff &) = delete;
    EchoOff &operator=(const EchoOff &) = delete;

private:
    termios m_saved {};
    bool m_active = false;
};
#endif

QVariantMap stateMap(const ModemState &s)
{
    QVariantMap packet = s.packet;
    packet.insert(QStringLiteral("contexts"), Common3gpp::mergeContexts(s.packet));
    for (const char *k : { "_cgdcont", "_cgact", "_cgpaddr", "_cgcontrdp" }) packet.remove(QLatin1String(k));
    return { { QStringLiteral("identity"), s.identity }, { QStringLiteral("sim"), s.sim },
             { QStringLiteral("network"), s.network }, { QStringLiteral("serving"), s.serving },
             { QStringLiteral("signal"), s.signal }, { QStringLiteral("neighbours"), s.neighbours },
             { QStringLiteral("radioConfig"), s.radioConfig }, { QStringLiteral("packet"), packet },
             { QStringLiteral("health"), s.health }, { QStringLiteral("gnssEngine"), s.gnssEngine } };
}

} // namespace

int main(int argc, char *argv[])
{
#ifdef Q_OS_WIN
    // Keep help, version and parse errors on the console or redirected streams.
    qputenv("QT_COMMAND_LINE_PARSER_NO_GUI_MESSAGE_BOXES", "1");
#endif
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("qmodem"));
    Paths::followConfigHome();
    QCoreApplication::setOrganizationName(QStringLiteral("qmodem"));
    QCoreApplication::setApplicationVersion(QStringLiteral(QMODEM_VERSION));

    QCommandLineParser cli;
    cli.setApplicationDescription(QStringLiteral("qmodem command-line interface (JSON output)"));
    cli.addHelpOption();
    cli.addVersionOption();
    cli.addPositionalArgument(QStringLiteral("command"), QStringLiteral("ports | profiles | at <cmd> | status | eid | gnss | data | connect [profile] | disconnect | profile-add <name> <apn> | profile-delete <profile> | bridge | esim <lpa|ipa command>"));
    const QCommandLineOption portOpt(QStringLiteral("port"), QStringLiteral("AT port (default: discovered)."), QStringLiteral("device"));
    const QCommandLineOption timeoutOpt(QStringLiteral("timeout"), QStringLiteral("AT timeout in ms."), QStringLiteral("ms"), QStringLiteral("10000"));
    const QCommandLineOption profileOpt(QStringLiteral("profile"), QStringLiteral("Modem profile id (default: recognised)."), QStringLiteral("id"));
    const QCommandLineOption cmuxOpt(QStringLiteral("cmux"), QStringLiteral("Use Nordic basic CMUX for AT/GNSS, returning to plain AT on exit."));
    const QCommandLineOption listenOpt(QStringLiteral("listen"), QStringLiteral("bridge: TCP port on 127.0.0.1 (default 23552, the Kigen SDK's)."), QStringLiteral("port"), QStringLiteral("23552"));
    const QCommandLineOption writeOpt(QStringLiteral("write"), QStringLiteral("at: send commands that change the modem; bridge, esim: let the tool change the eUICC (default: read-only)."));
    const QCommandLineOption traceOpt(QStringLiteral("trace"), QStringLiteral("bridge, esim: print every APDU exchange."));
    const QCommandLineOption toolOpt(QStringLiteral("tool"), QStringLiteral("esim: the Kigen SDK tool (default lpa)."), QStringLiteral("lpa|ipa"), QStringLiteral("lpa"));
    cli.addOptions({ portOpt, timeoutOpt, profileOpt, cmuxOpt, listenOpt, writeOpt, traceOpt, toolOpt });
    // Options after "esim <command>" belong to the tool (lpa listProfiles --all).
    QStringList appArgs = app.arguments();
    QStringList toolArgs;
    if (const qsizetype at = appArgs.indexOf(QStringLiteral("esim")); at > 0) {
        toolArgs = appArgs.mid(at + 1);
        appArgs = appArgs.mid(0, at + 1);
        for (const QString &own : { QStringLiteral("--write"), QStringLiteral("--trace") })
            if (toolArgs.removeAll(own)) appArgs << own;
        for (const QString &own : { QStringLiteral("--tool"), QStringLiteral("--port"), QStringLiteral("--profile") }) {
            const qsizetype i = toolArgs.indexOf(own);
            if (i >= 0 && i + 1 < toolArgs.size()) {
                appArgs << toolArgs.at(i) << toolArgs.at(i + 1);
                toolArgs.remove(i, 2);
            }
        }
    }
    cli.process(appArgs);

    const QStringList args = cli.positionalArguments();
    if (args.isEmpty()) cli.showHelp(2);
    const QString command = args.first();

    const ModemPorts ports = cli.isSet(portOpt) ? ModemPorts() : Discovery::find();
    if (command == QLatin1String("ports")) {
        QVariantMap out = ports.toMap();
        // Every USB serial port with its profile and role (I/O Registry on macOS, sysfs on Linux).
        const QVariantList serial = Discovery::usbSerialPorts();
        if (!serial.isEmpty()) out.insert(QStringLiteral("usbSerialPorts"), serial);
        printJson(out);
        return ports.found ? 0 : 1;
    }
    if (command == QLatin1String("profiles")) {
        QVariantList list;
        for (const ModemProfile &p : ModemProfiles::all()) list << p.toMap();
        printJson(QVariantMap{ { QStringLiteral("userDirectory"), ModemProfiles::userDirectory() },
                               { QStringLiteral("profiles"), list } });
        return 0;
    }
    const QString forcedProfile = cli.value(profileOpt);

    static const QStringList dataCommands = { QStringLiteral("data"), QStringLiteral("connect"), QStringLiteral("disconnect"),
                                              QStringLiteral("profile-add"), QStringLiteral("profile-delete") };
    if (dataCommands.contains(command)) {
        NetworkManagerClient nm;
#ifdef Q_OS_WIN
        if (cli.isSet(portOpt)) {
            const QString usbDevice = Discovery::findByPort(cli.value(portOpt)).usbPath;
            if (usbDevice.isEmpty()) return fail(QStringLiteral("no USB modem matches the selected AT port"));
            nm.setUsbDevice(usbDevice);
        }
#endif
        auto dataState = [&nm] {
            return QVariantMap{ { QStringLiteral("available"), nm.available() },
                                { QStringLiteral("wwanEnabled"), nm.wwanEnabled() },
                                { QStringLiteral("device"), nm.device() },
                                { QStringLiteral("state"), nm.deviceState() },
                                { QStringLiteral("connected"), nm.connected() },
                                { QStringLiteral("connection"), nm.activeConnection() },
                                { QStringLiteral("interface"), nm.ipInterface() },
                                { QStringLiteral("ip4"), nm.ip4() },
                                { QStringLiteral("gateway"), nm.gateway() },
                                { QStringLiteral("dns"), nm.dns() },
                                { QStringLiteral("ip6"), nm.ip6() },
                                { QStringLiteral("profiles"), nm.profiles() } };
        };
        auto findProfile = [&nm](const QString &key) -> QString {
            for (const QVariant &v : nm.profiles()) {
                const QVariantMap p = v.toMap();
                if (key.isEmpty() || p.value(QStringLiteral("uuid")) == key || p.value(QStringLiteral("name")) == key)
                    return p.value(QStringLiteral("uuid")).toString();
            }
            return {};
        };
        const QString arg = args.value(1);
        auto afterAction = [&](const QString &, bool ok, const QString &message) {
            if (!ok) fail(message);
            QObject::connect(&nm, &NetworkManagerClient::refreshed, &app, [&, ok] {
                printJson(dataState());
                QCoreApplication::exit(ok ? 0 : 1);
            }, Qt::SingleShotConnection);
        };
        QObject::connect(&nm, &NetworkManagerClient::actionFinished, &app, afterAction);
        QObject::connect(&nm, &NetworkManagerClient::refreshed, &app, [&] {
            if (!nm.available()) {
#ifdef Q_OS_WIN
                fail(QStringLiteral("Windows Mobile Broadband service is unavailable"));
#else
                fail(QStringLiteral("NetworkManager is not running"));
#endif
                QCoreApplication::exit(1);
                return;
            }
            if (command == QLatin1String("data")) {
                printJson(dataState());
                QCoreApplication::exit(0);
            } else if (command == QLatin1String("connect")) {
                const QString uuid = findProfile(arg);
                if (uuid.isEmpty()) { fail(QStringLiteral("no matching gsm profile")); QCoreApplication::exit(1); return; }
                nm.connectProfile(uuid);
            } else if (command == QLatin1String("disconnect")) {
                if (nm.device().isEmpty()) { fail(QStringLiteral("no modem device")); QCoreApplication::exit(1); return; }
                nm.disconnectDevice();
            } else if (command == QLatin1String("profile-add")) {
                if (args.size() < 3) { fail(QStringLiteral("usage: qmodemctl profile-add <name> <apn>")); QCoreApplication::exit(2); return; }
                nm.createProfile({ { QStringLiteral("name"), arg }, { QStringLiteral("apn"), args.value(2) },
                                   { QStringLiteral("ipType"), QStringLiteral("ipv4v6") }, { QStringLiteral("routeMetric"), 700 },
                                   { QStringLiteral("autoconnect"), false } });
            } else if (command == QLatin1String("profile-delete")) {
                const QString uuid = arg.isEmpty() ? QString() : findProfile(arg);
                if (uuid.isEmpty()) { fail(QStringLiteral("no matching gsm profile")); QCoreApplication::exit(1); return; }
                nm.deleteProfile(uuid);
            }
        }, Qt::SingleShotConnection);
        QTimer::singleShot(120000, &app, [] { fail(QStringLiteral("timeout")); QCoreApplication::exit(1); });
        nm.refresh();
        return app.exec();
    }

    const QString atPort = cli.isSet(portOpt) ? cli.value(portOpt) : ports.at;
    if (atPort.isEmpty()) return fail(QStringLiteral("no supported modem found (use --port)"));

    if (command == QLatin1String("eid")) {
        Settings settings;
        ModemController modem(&settings);
        modem.setPortOverrides(atPort, QString());
        if (!forcedProfile.isEmpty()) modem.setProfileOverride(forcedProfile);
        else if (ports.found) modem.setProfileOverride(ports.profileId);
        int exitCode = 1;
        QObject::connect(&modem, &ModemController::sessionChanged, &app, [&] {
            static bool asked = false;
            if (modem.ready() && !asked) {
                asked = true;
                modem.readEuicc();
            } else if (modem.state() == QLatin1String("no-permission") || modem.state() == QLatin1String("port-busy")
                       || modem.state() == QLatin1String("error")) {
                fail(modem.stateDetail());
                QCoreApplication::exit(1);
            }
        });
        QObject::connect(&modem, &ModemController::actionFinished, &app, [&](const QString &action, bool ok, const QString &msg) {
            if (action != QLatin1String("euicc")) return;
            printJson(modem.uicc());
            if (!ok) fail(msg);
            exitCode = ok ? 0 : 1;
            modem.shutdown();
            QCoreApplication::exit(exitCode);
        });
        QTimer::singleShot(30000, &app, [] { fail(QStringLiteral("timeout")); QCoreApplication::exit(1); });
        modem.start();
        return app.exec();
    }

    // Serves the eUICC to the Kigen SDK tools: lpa getEid --tcp --no-terminal-emulation
    if (command == QLatin1String("bridge")) {
        Settings settings;
        ModemController modem(&settings);
        modem.setPortOverrides(atPort, QString());
        if (!forcedProfile.isEmpty()) modem.setProfileOverride(forcedProfile);
        else if (ports.found) modem.setProfileOverride(ports.profileId);
        ApduBridge bridge(&modem);
        bridge.setReadOnly(!cli.isSet(writeOpt));
        const bool trace = cli.isSet(traceOpt);
        QObject::connect(&bridge, &ApduBridge::exchanged, &app, [trace](const QByteArray &cmd, const QByteArray &rsp, const QString &note) {
            if (!trace) return;
            fprintf(stderr, "> %s\n< %s%s\n", cmd.toHex().toUpper().constData(), rsp.toHex().toUpper().constData(),
                    note.isEmpty() ? "" : qPrintable(QStringLiteral("  (%1)").arg(note)));
        });
        QObject::connect(&bridge, &ApduBridge::clientConnected, &app, [] { fprintf(stderr, "client connected\n"); });
        QObject::connect(&bridge, &ApduBridge::clientDisconnected, &app, [] { fprintf(stderr, "client disconnected\n"); });
        QObject::connect(&bridge, &ApduBridge::clientRejected, &app, [](const QString &why) {
            fprintf(stderr, "client rejected: %s\n", qPrintable(why));
        });
        QObject::connect(&bridge, &ApduBridge::blocked, &app, [](const QString &why) { fprintf(stderr, "%s\n", qPrintable(why)); });
        QObject::connect(&modem, &ModemController::sessionChanged, &app, [&] {
            if (modem.ready() && !bridge.isListening()) {
                QString error;
                if (!bridge.listen(quint16(cli.value(listenOpt).toUInt()), &error)) {
                    fail(QStringLiteral("cannot listen: %1").arg(error));
                    QCoreApplication::exit(1);
                    return;
                }
                fprintf(stderr, "Serving the eUICC of %s (%s, %s) on 127.0.0.1:%u, %s. Ctrl+C to stop.\n",
                        qPrintable(atPort), qPrintable(modem.profileId()), qPrintable(modem.profile().value(QStringLiteral("euiccMethod")).toString()),
                        bridge.port(), bridge.readOnly() ? "read-only" : "writes allowed");
                fprintf(stderr, "Example: lpa getEid --tcp=127.0.0.1:%u --no-terminal-emulation --no-notifications\n", bridge.port());
            } else if (modem.state() == QLatin1String("no-permission") || modem.state() == QLatin1String("port-busy")
                       || modem.state() == QLatin1String("error")) {
                fail(modem.stateDetail());
                QCoreApplication::exit(1);
            }
        });
        quitOnSignals(&app);
        modem.start();
        const int code = app.exec();
        bridge.stop();
        modem.shutdown(); // closes every channel still open, the bridge's included
        return code;
    }

    // Runs a Kigen SDK tool command through the bridge and prints its decoded result.
    if (command == QLatin1String("esim")) {
        if (toolArgs.isEmpty())
            return fail(QStringLiteral("usage: qmodemctl esim [--tool ipa] <command> [options], e.g. qmodemctl esim listProfiles --all"));
        const QString tool = LpaRunner::locate(cli.value(toolOpt));
        if (tool.isEmpty()) return fail(LpaRunner::notInstalled(cli.value(toolOpt)));
        const bool write = cli.isSet(writeOpt);
        // Read-only: notifications would be delivered and then removed from the card.
        if (!write && !toolArgs.contains(QStringLiteral("--no-notifications"))
            && LpaRunner::takesNoNotifications(cli.value(toolOpt), toolArgs.value(0)))
            toolArgs << QStringLiteral("--no-notifications");

        Settings settings;
        ModemController modem(&settings);
        modem.setPortOverrides(atPort, QString());
        if (!forcedProfile.isEmpty()) modem.setProfileOverride(forcedProfile);
        else if (ports.found) modem.setProfileOverride(ports.profileId);
        ApduBridge bridge(&modem);
        bridge.setReadOnly(!write);
        bridge.setSingleClient(true);
        LpaRunner runner;
        runner.setProgram(tool);
        runner.setTimeout(cli.isSet(timeoutOpt) ? cli.value(timeoutOpt).toInt() : 300000);
        int exitCode = 1;
        const bool trace = cli.isSet(traceOpt);
        QObject::connect(&bridge, &ApduBridge::exchanged, &app, [trace](const QByteArray &cmd, const QByteArray &rsp, const QString &note) {
            if (trace)
                fprintf(stderr, "> %s\n< %s%s\n", cmd.toHex().toUpper().constData(), rsp.toHex().toUpper().constData(),
                        note.isEmpty() ? "" : qPrintable(QStringLiteral("  (%1)").arg(note)));
        });
        QObject::connect(&bridge, &ApduBridge::blocked, &app, [](const QString &why) {
            fprintf(stderr, "%s (use --write to allow)\n", qPrintable(why));
        });
        QObject::connect(&runner, &LpaRunner::started, &app, [&bridge](qint64 pid) { bridge.setExpectedPid(pid); });
        QObject::connect(&runner, &LpaRunner::promptRequested, &app, [&runner](const QString &id, const QString &, const QString &text) {
            fprintf(stderr, "%s\n> ", qPrintable(text));
            fflush(stderr);
            const QString answer = [&id] {
                const EchoOff quiet(id == QLatin1String("confirmation-code"));
                return QTextStream(stdin).readLine();
            }();
            if (id == QLatin1String("confirmation-code") || !answer.isNull()) runner.answer(answer);
            else runner.cancel();
        });
        QObject::connect(&runner, &LpaRunner::finished, &app, [&](const LpaResult &r) {
            QVariantMap out = r.toMap();
            const QVariantMap decoded = Ndxml::decode(r.command, r.records);
            if (!decoded.isEmpty()) out.insert(QStringLiteral("decoded"), decoded);
            printJson(out);
            if (!r.ok) fail(r.summary());
            exitCode = r.ok ? 0 : 1;
            QCoreApplication::exit(exitCode);
        });
        QObject::connect(&modem, &ModemController::sessionChanged, &app, [&] {
            if (modem.ready() && !bridge.isListening() && !runner.isRunning()) {
                QString error;
                if (!bridge.listen(0, &error) || !runner.start(toolArgs, bridge.port(), &error)) {
                    fail(error);
                    QCoreApplication::exit(1);
                }
            } else if (modem.state() == QLatin1String("no-permission") || modem.state() == QLatin1String("port-busy")
                       || modem.state() == QLatin1String("error")) {
                fail(modem.stateDetail());
                QCoreApplication::exit(1);
            }
        });
        quitOnSignals(&app);
        modem.start();
        app.exec();
        runner.cancel();
        bridge.stop();
        modem.shutdown();
        return exitCode;
    }

    // Writes need --write, as the GUI's read-only mode would block them.
    QString at;
    bool sensitiveInput = false;
    if (command == QLatin1String("at")) {
        if (args.size() < 2) return fail(QStringLiteral("usage: qmodemctl at <command>"));
        at = args.mid(1).join(u' ');
        CommandLibrary library;
        library.loadDefaults();
        const QVariantMap risk = library.classify(at);
        if (risk.value(QStringLiteral("invalid")).toBool()) return fail(QStringLiteral("expected a single AT command line"));
        sensitiveInput = risk.value(QStringLiteral("sensitiveInput")).toBool();
        if (risk.value(QStringLiteral("riskLevel")).toInt() >= CommandLibrary::Write && !cli.isSet(writeOpt)) {
            const QString shown = sensitiveInput ? AtEngine::maskSecrets(at) : at;
            return fail(QStringLiteral("%1 changes the modem (risk %2): add --write to send it")
                            .arg(shown, risk.value(QStringLiteral("risk")).toString()));
        }
    }

    AtEngine engine;
    QString err;
    if (!engine.open(atPort, true, &err)) return fail(QStringLiteral("%1: %2").arg(atPort, err));
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &engine, &AtEngine::close);
    quitOnSignals(&app);

    // A Nordic modem keeps its CMUX link when a session ends without closing it (a
    // killed program, a lost USB connection): plain AT then times out. Attach to that
    // link as --cmux does; closing the engine on exit returns the modem to plain AT.
    bool recover = false;
    const QString profileId = !forcedProfile.isEmpty() ? forcedProfile : ports.profileId;
    if (!cli.isSet(cmuxOpt) && ModemProfiles::byId(profileId).driver == QLatin1String("nordic-nrf91")) {
        QEventLoop probe;
        engine.send(QStringLiteral("AT"), AtRequest::Interactive, [&](const AtResult &r) {
            recover = r.status == AtResult::Status::Timeout;
            probe.quit();
        }, 1500, QStringLiteral("cli"));
        probe.exec();
    }
    if (cli.isSet(cmuxOpt) || recover) {
        QEventLoop setup;
        bool connected = false;
        QString problem;
        auto complete = [&](bool ok, const QString &why) { connected = ok; problem = why; setup.quit(); };
        if (recover) {
            engine.attachCmux(1, 2, complete);
        } else {
            engine.send(QStringLiteral("AT#XCMUX?"), AtRequest::Interactive, [&](const AtResult &r) {
                const auto f = AtParse::firstFields(r.lines, QStringLiteral("#XCMUX"));
                if (r.ok() && f.size() == 2) {
                    engine.startCmux(QStringLiteral("AT#XCMUX=%1").arg(f[0]), f[0].toInt(), f[1].toInt(), complete);
                } else if (r.status == AtResult::Status::Timeout) {
                    engine.attachCmux(1, 2, complete);
                } else complete(false, QStringLiteral("This firmware does not support Nordic #XCMUX"));
            }, 3000, QStringLiteral("cli"));
        }
        QTimer::singleShot(10000, &setup, &QEventLoop::quit);
        setup.exec();
        if (!connected) { engine.close(); return fail(problem.isEmpty() ? QStringLiteral("CMUX connection timed out") : problem); }
        if (recover) fail(QStringLiteral("recovered the CMUX link an earlier session left open; the modem returns to plain AT on exit"));
    }

    if (command == QLatin1String("at")) {
        AtRequest req;
        req.command = at;
        req.priority = AtRequest::Interactive;
        req.sensitive = sensitiveInput;
        req.timeoutMs = cli.value(timeoutOpt).toInt();
        req.tag = QStringLiteral("cli");
        req.callback = [&app](const AtResult &r) {
            for (const QString &l : r.lines) printf("%s\n", qPrintable(l));
            printf("%s\n", qPrintable(r.finalLine() + (r.errorText.isEmpty() ? QString() : QStringLiteral(" (") + r.errorText + u')')));
            const int exitCode = r.ok() ? 0 : 1;
            // The engine can also reject a request synchronously before exec().
            QTimer::singleShot(0, &app, [exitCode] { QCoreApplication::exit(exitCode); });
        };
        engine.send(std::move(req));
        return app.exec();
    }

    if (command == QLatin1String("status")) {
        withDriver(&engine, ports, forcedProfile, [&](std::shared_ptr<ModemDriver> driver) {
            collect(&engine, driver, { QStringLiteral("identity"), QStringLiteral("sim"), QStringLiteral("config"),
                                       QStringLiteral("fast"), QStringLiteral("medium"), QStringLiteral("slow") },
                    [&, driver](const ModemState &s) {
                QVariantMap out = stateMap(s);
                out.insert(QStringLiteral("port"), atPort);
                out.insert(QStringLiteral("profile"), driver->profile().id);
                out.insert(QStringLiteral("transport"), engine.transport());
                printJson(out);
                QCoreApplication::exit(0);
            });
        });
        QTimer::singleShot(120000, &app, [] { fail(QStringLiteral("timeout")); QCoreApplication::exit(1); });
        return app.exec();
    }

    if (command == QLatin1String("gnss")) {
        withDriver(&engine, ports, forcedProfile, [&](std::shared_ptr<ModemDriver> driver) {
            collect(&engine, driver, { QStringLiteral("gnss") }, [&, driver](const ModemState &s) {
                if (driver->name() != QLatin1String("quectel-ec25")) {
                    printJson(QVariantMap{ { QStringLiteral("engine"), s.gnssEngine }, { QStringLiteral("transport"), engine.transport() } });
                    QCoreApplication::exit(0);
                    return;
                }
                const QVariantMap gnssEngine = s.gnssEngine;
                engine.send(QStringLiteral("AT+QGPSLOC=2"), AtRequest::Interactive, [gnssEngine, &engine](const AtResult &r) {
                    QVariantMap m{ { QStringLiteral("engine"), gnssEngine }, { QStringLiteral("transport"), engine.transport() } };
                    if (r.ok()) m.insert(QStringLiteral("fix"), P::qgpsloc(r.lines));
                    printJson(m);
                    QCoreApplication::exit(r.ok() ? 0 : 1);
                }, 8000, QStringLiteral("cli"));
            });
        });
        QTimer::singleShot(60000, &app, [] { fail(QStringLiteral("timeout")); QCoreApplication::exit(1); });
        return app.exec();
    }

    return fail(QStringLiteral("unknown command: %1").arg(command));
}
