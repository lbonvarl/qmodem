#include "AppContext.h"
#include "QmlTypes.h"
#include "Theme.h"
#include "TileNetwork.h"
#include "util/Paths.h"
#include "util/Settings.h"
#include "util/Signals.h"

#include <QCommandLineParser>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlExtensionPlugin>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

Q_IMPORT_QML_PLUGIN(Qmodem_CorePlugin)

int main(int argc, char *argv[])
{
#ifdef Q_OS_WIN
    // A console program, so a terminal and --screenshot runs get its logs. Started
    // from Explorer it got a console window of its own: let that go.
    DWORD processes[2];
    if (GetConsoleProcessList(processes, 2) == 1) FreeConsole();
#endif
    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationName(QStringLiteral("qmodem"));
    Paths::followConfigHome();
    QGuiApplication::setOrganizationName(QStringLiteral("qmodem"));
    QGuiApplication::setApplicationVersion(QStringLiteral(QMODEM_VERSION));
    QGuiApplication::setDesktopFileName(QStringLiteral("qmodem"));
    QIcon icon;
    for (int n : { 16, 22, 24, 32, 48, 64, 128, 256 })
        icon.addFile(QStringLiteral(":/qmodem/icons/hicolor/%1x%1/apps/qmodem.png").arg(n), QSize(n, n));
    QGuiApplication::setWindowIcon(icon);
    QQuickStyle::setStyle(QStringLiteral("Basic"));

    QCommandLineParser cli;
    cli.setApplicationDescription(QStringLiteral("Modem workbench for cellular modules (Quectel EC25, Sierra Wireless WP76xx, Nordic nRF9151, generic 3GPP)"));
    cli.addHelpOption();
    cli.addVersionOption();
    const QCommandLineOption atOpt(QStringLiteral("at"), QStringLiteral("AT port (skips discovery)."), QStringLiteral("device"));
    const QCommandLineOption nmeaOpt(QStringLiteral("nmea"), QStringLiteral("NMEA port."), QStringLiteral("device"));
    const QCommandLineOption replayOpt(QStringLiteral("replay"), QStringLiteral("Replay an NMEA log instead of the live GNSS port."), QStringLiteral("file"));
    const QCommandLineOption noSystemOpt(QStringLiteral("no-system"), QStringLiteral("Do not talk to ModemManager/NetworkManager, or Windows' mobile broadband service (simulator; always on on macOS)."));
    const QCommandLineOption pageOpt(QStringLiteral("page"), QStringLiteral("Page to open (overview, radio, sim, esim, data, gnss, terminal, commands, device, setup, settings)."), QStringLiteral("name"));
    const QCommandLineOption themeOpt(QStringLiteral("theme"), QStringLiteral("Use this Omarchy theme instead of the active one (not saved)."), QStringLiteral("name"));
    const QCommandLineOption shotOpt(QStringLiteral("screenshot"), QStringLiteral("Save a screenshot of the window and exit."), QStringLiteral("file"));
    const QCommandLineOption delayOpt(QStringLiteral("screenshot-delay"), QStringLiteral("Delay before the screenshot (ms)."), QStringLiteral("ms"), QStringLiteral("4000"));
    const QCommandLineOption sizeOpt(QStringLiteral("size"), QStringLiteral("Window size WxH."), QStringLiteral("size"));
    const QCommandLineOption profileOpt(QStringLiteral("profile"), QStringLiteral("Modem profile id to use instead of recognising the modem (see qmodemctl profiles)."), QStringLiteral("id"));
    cli.addOptions({ atOpt, nmeaOpt, replayOpt, noSystemOpt, pageOpt, themeOpt, shotOpt, delayOpt, sizeOpt, profileOpt });
    cli.process(app);

    Settings settings;
    Theme theme(&settings);
    if (cli.isSet(themeOpt)) theme.setForcedTheme(cli.value(themeOpt));

    AppOptions options;
    options.atPort = cli.value(atOpt);
    options.nmeaPort = cli.value(nmeaOpt);
    options.replayNmea = cli.value(replayOpt);
#if defined(Q_OS_LINUX) || defined(Q_OS_WIN)
    // Windows: its mobile broadband service stands in for both (system/WinMbn).
    options.noSystem = cli.isSet(noSystemOpt);
#else
    // ModemManager, NetworkManager, udev and polkit are Linux services.
    options.noSystem = true;
#endif
    options.profile = cli.value(profileOpt);
    AppContext ctx(options, &theme, &settings);

    QmlTypes::setInstances(&ctx, &theme);

    TileNetworkFactory tiles;
    QQmlApplicationEngine engine;
    engine.setNetworkAccessManagerFactory(&tiles);
    QVariantMap initial;
    initial.insert(QStringLiteral("startPage"), cli.value(pageOpt));
    if (cli.isSet(sizeOpt)) {
        const QStringList wh = cli.value(sizeOpt).split(u'x');
        if (wh.size() == 2) {
            initial.insert(QStringLiteral("width"), wh.at(0).toInt());
            initial.insert(QStringLiteral("height"), wh.at(1).toInt());
        }
    }
    engine.setInitialProperties(initial);
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(1); },
                     Qt::QueuedConnection);
    engine.loadFromModule("Qmodem", "Main");
    if (engine.rootObjects().isEmpty()) return 1;

    QObject::connect(&app, &QGuiApplication::aboutToQuit, &ctx, &AppContext::shutdown);
    // kill, logout and a closed terminal quit like the window does: CMUX and channels close.
    quitOnSignals(&app);
    ctx.start();

    if (cli.isSet(shotOpt)) {
        const QString file = cli.value(shotOpt);
        QTimer::singleShot(cli.value(delayOpt).toInt(), &app, [&engine, file] {
            auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
            if (!window || !window->grabWindow().save(file)) {
                qWarning("qmodem: could not save screenshot to %s", qPrintable(file));
                QCoreApplication::exit(1);
                return;
            }
            QCoreApplication::quit();
        });
    }
    return app.exec();
}
