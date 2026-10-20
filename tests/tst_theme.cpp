#include "Theme.h"
#include "util/Settings.h"

#include <QTemporaryDir>
#include <QtTest>

// Settings::changed fires for every setting (each page switch writes ui/pageName); the
// theme reloads, and re-evaluates every binding, only when the theme itself changes.
class TstTheme : public QObject
{
    Q_OBJECT

private slots:
    void reloadsOnlyForAnotherTheme()
    {
        QTemporaryDir home;
        QVERIFY(home.isValid());
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, home.filePath(QStringLiteral("config")));
        // Omarchy's current theme is the default: its name differs from the (empty) setting.
        const QString current = home.filePath(QStringLiteral("state/omarchy/current"));
        QVERIFY(QDir().mkpath(current + QStringLiteral("/theme")));
        QFile colors(current + QStringLiteral("/theme/colors.toml"));
        QVERIFY(colors.open(QIODevice::WriteOnly));
        colors.write("accent = \"#2b5e8f\"\n");
        colors.close();
        QFile name(current + QStringLiteral("/theme.name"));
        QVERIFY(name.open(QIODevice::WriteOnly));
        name.write("tokyo-night\n");
        name.close();
        qputenv("XDG_STATE_HOME", home.filePath(QStringLiteral("state")).toLocal8Bit());

        Settings settings;
        Theme theme(&settings);
        QCOMPARE(theme.origin(), QStringLiteral("omarchy"));
        QCOMPARE(theme.name(), QStringLiteral("tokyo-night"));

        QSignalSpy changed(&theme, &Theme::changed);
        settings.setPageName(QStringLiteral("radio"));
        settings.setPageName(QStringLiteral("data"));
        QTest::qWait(400);
        QCOMPARE(changed.count(), 0);

        settings.setTheme(QStringLiteral("qmodem-dark"));
        QTRY_COMPARE_WITH_TIMEOUT(changed.count(), 1, 2000);
        QCOMPARE(theme.name(), QStringLiteral("qmodem-dark"));
        // Not on a bundled or overridden theme either.
        settings.setPageName(QStringLiteral("sim"));
        QTest::qWait(400);
        QCOMPARE(changed.count(), 1);
    }
};

QTEST_MAIN(TstTheme)
#include "tst_theme.moc"
