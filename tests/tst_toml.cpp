#include "util/TomlLite.h"

#include <QtTest>

class TstToml : public QObject
{
    Q_OBJECT

private slots:
    void omarchyColors()
    {
        const TomlLite::Table t = TomlLite::parse(QStringLiteral(
            "mode = \"dark\"\n"
            "\n"
            "accent = \"#2b5e8f\"   # trailing comment\n"
            "background = '#0b1b2b'\n"));
        QCOMPARE(t.value("mode").toString(), QStringLiteral("dark"));
        QCOMPARE(t.value("accent").toString(), QStringLiteral("#2b5e8f"));
        QCOMPARE(t.value("background").toString(), QStringLiteral("#0b1b2b"));
    }

    void shellSections()
    {
        const TomlLite::Table t = TomlLite::parse(QStringLiteral(
            "[controls]\n"
            "normal-fill-alpha   = 0.04\n"
            "normal-border-width = 1\n"
            "# normal-border-alpha = 0.9\n"
            "[font]\n"
            "base-size = 12\n"
            "[hyprland]\n"
            "active-border = \"rgba(33ccffee) rgba(00ff99ee) 45deg\"\n"
            "[[array.of.tables]]\n"
            "ignored = true\n"
            "flags = [1, 2, \"three, four\"]\n"
            "escaped = \"a \\\"quoted\\\" \\u00e9\"\n"));
        QCOMPARE(t.value("controls.normal-fill-alpha").toDouble(), 0.04);
        QCOMPARE(t.value("controls.normal-border-width").toInt(), 1);
        QVERIFY(!t.contains("controls.normal-border-alpha"));
        QCOMPARE(t.value("font.base-size").toInt(), 12);
        QCOMPARE(t.value("hyprland.active-border").toString(), QStringLiteral("rgba(33ccffee) rgba(00ff99ee) 45deg"));
        const QVariantList flags = t.value("hyprland.flags").toList();
        QCOMPARE(flags.size(), 3);
        QCOMPARE(flags.at(2).toString(), QStringLiteral("three, four"));
        QCOMPARE(t.value("hyprland.escaped").toString(), QString::fromUtf8("a \"quoted\" é"));
    }

    void hashInsideString()
    {
        const TomlLite::Table t = TomlLite::parse(QStringLiteral("color = \"#abcdef\" # comment"));
        QCOMPARE(t.value("color").toString(), QStringLiteral("#abcdef"));
    }
};

QTEST_GUILESS_MAIN(TstToml)
#include "tst_toml.moc"
