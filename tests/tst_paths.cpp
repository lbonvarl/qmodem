#include "util/Paths.h"

#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest>

class TstPaths : public QObject
{
    Q_OBJECT

private slots:
    void stateLocation()
    {
        const bool wasSet = qEnvironmentVariableIsSet("XDG_STATE_HOME");
        const QByteArray previous = qgetenv("XDG_STATE_HOME");
        const auto restore = qScopeGuard([&] {
            if (wasSet) qputenv("XDG_STATE_HOME", previous);
            else qunsetenv("XDG_STATE_HOME");
            QStandardPaths::setTestModeEnabled(false);
        });

        // An absolute XDG_STATE_HOME isolates state on every platform.
        QTemporaryDir home;
        QVERIFY(home.isValid());
        qputenv("XDG_STATE_HOME", home.path().toLocal8Bit());
        QCOMPARE(Paths::genericStateLocation(), QDir::cleanPath(home.path()));

        // Relative XDG paths are invalid; unset means the platform location.
        for (const char *value : { "relative/state", "" }) {
            qputenv("XDG_STATE_HOME", value);
#ifdef Q_OS_MACOS
            QCOMPARE(Paths::genericStateLocation(),
                     QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/State"));
#else
            QCOMPARE(Paths::genericStateLocation(), QDir::homePath() + QStringLiteral("/.local/state"));
#endif
        }

        // Qt's test mode never writes into the real (or the XDG) location.
        qputenv("XDG_STATE_HOME", home.path().toLocal8Bit());
        QStandardPaths::setTestModeEnabled(true);
        QVERIFY(Paths::genericStateLocation().contains(QLatin1String(".qttest")));
        QVERIFY(QDir::isAbsolutePath(Paths::genericStateLocation()));
    }
};

QTEST_GUILESS_MAIN(TstPaths)
#include "tst_paths.moc"
