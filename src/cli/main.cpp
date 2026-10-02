// qmodemctl: scriptable access to the EC25 (JSON output).
//
//   qmodemctl ports
//   qmodemctl at 'AT+QENG="servingcell"' [--timeout 5000]
//   qmodemctl status
//   qmodemctl eid
//   qmodemctl gnss
//
// The AT port is opened exclusively; if the qmodem GUI holds it the command
// fails with "busy" rather than interleaving with the GUI's session.

#include "at/AtEngine.h"
#include "controller/ModemController.h"
#include "device/Discovery.h"
#include "ec25/Ec25Parsers.h"
#include "util/Settings.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QJsonDocument>
#include <QTimer>

#include <cstdio>
#include <functional>
#include <memory>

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

struct Step
{
    QString command;
    std::function<void(const AtResult &, QVariantMap &)> handle;
};

// Runs steps sequentially on `engine`, then calls `done` with the collected map.
void runSteps(AtEngine *engine, QList<Step> steps, std::function<void(const QVariantMap &)> done)
{
    auto result = std::make_shared<QVariantMap>();
    auto queue = std::make_shared<QList<Step>>(std::move(steps));
    auto next = std::make_shared<std::function<void()>>();
    *next = [engine, result, queue, next, done]() {
        if (queue->isEmpty()) {
            done(*result);
            *next = nullptr;
            return;
        }
        const Step s = queue->takeFirst();
        engine->send(s.command, AtRequest::Interactive, [s, result, next](const AtResult &r) {
            if (r.ok()) s.handle(r, *result);
            (*next)();
        }, 8000, QStringLiteral("cli"));
    };
    (*next)();
}

QList<Step> statusSteps()
{
    return {
        { QStringLiteral("ATI"), [](const AtResult &r, QVariantMap &m) { m.insert(QStringLiteral("identity"), P::ati(r.lines)); } },
        { QStringLiteral("AT+QGMR"), [](const AtResult &r, QVariantMap &m) { m.insert(QStringLiteral("firmware"), P::qgmr(r.lines)); } },
        { QStringLiteral("AT+CPIN?"), [](const AtResult &r, QVariantMap &m) { m.insert(QStringLiteral("sim"), P::cpin(r.lines)); } },
        { QStringLiteral("AT+CFUN?"), [](const AtResult &r, QVariantMap &m) { m.insert(QStringLiteral("cfun"), P::cfun(r.lines)); } },
        { QStringLiteral("AT+CEREG?"), [](const AtResult &r, QVariantMap &m) { m.insert(QStringLiteral("registration"), P::creg(r.lines.value(0), true)); } },
        { QStringLiteral("AT+COPS?"), [](const AtResult &r, QVariantMap &m) { m.insert(QStringLiteral("operator"), P::cops(r.lines)); } },
        { QStringLiteral("AT+QNWINFO"), [](const AtResult &r, QVariantMap &m) { m.insert(QStringLiteral("network"), P::qnwinfo(r.lines)); } },
        { QStringLiteral("AT+QCSQ"), [](const AtResult &r, QVariantMap &m) { m.insert(QStringLiteral("signal"), P::qcsq(r.lines)); } },
        { QStringLiteral("AT+QENG=\"servingcell\""), [](const AtResult &r, QVariantMap &m) { m.insert(QStringLiteral("serving"), P::qengServing(r.lines)); } },
        { QStringLiteral("AT+CGPADDR"), [](const AtResult &r, QVariantMap &m) { m.insert(QStringLiteral("addresses"), P::cgpaddr(r.lines)); } },
        { QStringLiteral("AT+QTEMP"), [](const AtResult &r, QVariantMap &m) { m.insert(QStringLiteral("temperature"), P::qtemp(r.lines)); } },
        { QStringLiteral("AT+QGPS?"), [](const AtResult &r, QVariantMap &m) { m.insert(QStringLiteral("gnssEngine"), P::qgps(r.lines)); } },
    };
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("qmodem"));
    QCoreApplication::setOrganizationName(QStringLiteral("qmodem"));
    QCoreApplication::setApplicationVersion(QStringLiteral(QMODEM_VERSION));

    QCommandLineParser cli;
    cli.setApplicationDescription(QStringLiteral("qmodem command-line interface (JSON output)"));
    cli.addHelpOption();
    cli.addVersionOption();
    cli.addPositionalArgument(QStringLiteral("command"), QStringLiteral("ports | at <cmd> | status | eid | gnss"));
    const QCommandLineOption portOpt(QStringLiteral("port"), QStringLiteral("AT port (default: discovered)."), QStringLiteral("device"));
    const QCommandLineOption timeoutOpt(QStringLiteral("timeout"), QStringLiteral("AT timeout in ms."), QStringLiteral("ms"), QStringLiteral("10000"));
    cli.addOptions({ portOpt, timeoutOpt });
    cli.process(app);

    const QStringList args = cli.positionalArguments();
    if (args.isEmpty()) cli.showHelp(2);
    const QString command = args.first();

    const ModemPorts ports = Discovery::findEc25();
    if (command == QLatin1String("ports")) {
        printJson(ports.toMap());
        return ports.found ? 0 : 1;
    }

    const QString atPort = cli.isSet(portOpt) ? cli.value(portOpt) : ports.at;
    if (atPort.isEmpty()) return fail(QStringLiteral("no EC25 found (use --port)"));

    if (command == QLatin1String("eid")) {
        Settings settings;
        ModemController modem(&settings);
        modem.setPortOverrides(atPort, QString());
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

    AtEngine engine;
    QString err;
    if (!engine.open(atPort, true, &err)) return fail(QStringLiteral("%1: %2").arg(atPort, err));

    if (command == QLatin1String("at")) {
        if (args.size() < 2) return fail(QStringLiteral("usage: qmodemctl at <command>"));
        const QString at = args.mid(1).join(u' ');
        int exitCode = 1;
        engine.send(at, AtRequest::Interactive, [&](const AtResult &r) {
            for (const QString &l : r.lines) printf("%s\n", qPrintable(l));
            printf("%s\n", qPrintable(r.finalLine() + (r.errorText.isEmpty() ? QString() : QStringLiteral(" (") + r.errorText + u')')));
            exitCode = r.ok() ? 0 : 1;
            QCoreApplication::exit(exitCode);
        }, cli.value(timeoutOpt).toInt(), QStringLiteral("cli"));
        return app.exec();
    }

    if (command == QLatin1String("status")) {
        runSteps(&engine, statusSteps(), [&](const QVariantMap &m) {
            QVariantMap out = m;
            out.insert(QStringLiteral("port"), atPort);
            printJson(out);
            QCoreApplication::exit(0);
        });
        return app.exec();
    }

    if (command == QLatin1String("gnss")) {
        runSteps(&engine, {
            { QStringLiteral("AT+QGPS?"), [](const AtResult &r, QVariantMap &m) { m.insert(QStringLiteral("engine"), P::qgps(r.lines)); } },
            { QStringLiteral("AT+QGPSLOC=2"), [](const AtResult &r, QVariantMap &m) { m.insert(QStringLiteral("fix"), P::qgpsloc(r.lines)); } },
        }, [&](const QVariantMap &m) {
            printJson(m);
            QCoreApplication::exit(m.contains(QStringLiteral("fix")) ? 0 : 1);
        });
        return app.exec();
    }

    return fail(QStringLiteral("unknown command: %1").arg(command));
}
