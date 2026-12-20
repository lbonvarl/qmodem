#include "util/Paths.h"
#include "util/Settings.h"

#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest>

#ifndef Q_OS_WIN
#include <sys/stat.h>

namespace {

int modeOf(const QString &path)
{
    struct stat st {};
    return ::stat(QFile::encodeName(path).constData(), &st) == 0 ? int(st.st_mode & 0777) : -1;
}

} // namespace
#endif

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
#elif defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
            QCOMPARE(Paths::genericStateLocation(),
                     QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation));
#else
            QCOMPARE(Paths::genericStateLocation(), QDir::homePath() + QStringLiteral("/.local/state"));
#endif
        }

        // Qt's test mode never writes into the real (or the XDG) location.
        qputenv("XDG_STATE_HOME", home.path().toLocal8Bit());
        QStandardPaths::setTestModeEnabled(true);
#ifdef Q_OS_WIN
        const QLatin1String testDir("/qttest"); // appended to the Windows locations
#else
        const QLatin1String testDir(".qttest");
#endif
        QVERIFY2(Paths::genericStateLocation().contains(testDir), qPrintable(Paths::genericStateLocation()));
        QVERIFY(QDir::isAbsolutePath(Paths::genericStateLocation()));
    }

    // qmodem.ini can hold PINs saved as quick commands, the state directory terminal history
    // and exports: owner only under the default umask, and when the files exist already.
    void privateFiles()
    {
#ifdef Q_OS_WIN
        QSKIP("owner-only modes are POSIX: on Windows the user profile's ACLs protect these files (phase 5)");
#else
        const mode_t previousMask = ::umask(022);
        const auto restore = qScopeGuard([&] {
            ::umask(previousMask);
            qunsetenv("XDG_STATE_HOME");
        });
        QTemporaryDir home;
        QVERIFY(home.isValid());
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, home.filePath(QStringLiteral("config")));
        qputenv("XDG_STATE_HOME", home.filePath(QStringLiteral("state")).toLocal8Bit());
        const QString confDir = home.filePath(QStringLiteral("config/qmodem"));
        const QString ini = confDir + QStringLiteral("/qmodem.ini");
        constexpr QFileDevice::Permissions ownerFile = QFileDevice::ReadOwner | QFileDevice::WriteOwner;

        {
            Settings settings;
            settings.setPageName(QStringLiteral("radio"));
            QVERIFY(settings.addQuickCommand(QStringLiteral("AT+CPIN=\"1234\"")));
        }
        QCOMPARE(modeOf(ini), 0600);
        QCOMPARE(modeOf(confDir), 0700);

        // A file from an earlier version is tightened, and stays so through the next write.
        QVERIFY(QFile::setPermissions(ini, ownerFile | QFileDevice::ReadGroup | QFileDevice::ReadOther));
        {
            Settings settings;
            QCOMPARE(modeOf(ini), 0600);
            settings.setPageName(QStringLiteral("data"));
        }
        QCOMPARE(modeOf(ini), 0600);

        const QString state = Paths::privateStateDir();
        QCOMPARE(modeOf(state), 0700);
        QVERIFY(QFile::setPermissions(state, ownerFile | QFileDevice::ExeOwner | QFileDevice::ReadGroup | QFileDevice::ExeGroup));
        QCOMPARE(modeOf(Paths::privateStateDir()), 0700);
#endif
    }
};

QTEST_GUILESS_MAIN(TstPaths)
#include "tst_paths.moc"
