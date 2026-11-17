#pragma once

#include <QColor>
#include <QFileSystemWatcher>
#include <QObject>
#include <QTimer>
#include <QVariantMap>

class Settings;

// Palette and surface tokens for the QML UI, mirroring omarchy-shell's
// Commons/Color.qml + Style.qml: colors from the active theme's colors.toml,
// control/font tokens from its shell.toml (+ ~/.config/omarchy/shell.toml).
// Reloads live when `omarchy theme set` swaps the theme directory.
class Theme : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString name READ name NOTIFY changed)
    Q_PROPERTY(QString origin READ origin NOTIFY changed)
    Q_PROPERTY(bool dark READ dark NOTIFY changed)

    Q_PROPERTY(QColor accent READ accent NOTIFY changed)
    Q_PROPERTY(QColor selection READ selection NOTIFY changed)
    Q_PROPERTY(QColor muted READ muted NOTIFY changed)
    Q_PROPERTY(QColor background READ background NOTIFY changed)
    Q_PROPERTY(QColor darkBackground READ darkBackground NOTIFY changed)
    Q_PROPERTY(QColor darkerBackground READ darkerBackground NOTIFY changed)
    Q_PROPERTY(QColor lighterBackground READ lighterBackground NOTIFY changed)
    Q_PROPERTY(QColor foreground READ foreground NOTIFY changed)
    Q_PROPERTY(QColor darkForeground READ darkForeground NOTIFY changed)
    Q_PROPERTY(QColor lightForeground READ lightForeground NOTIFY changed)
    Q_PROPERTY(QColor brightForeground READ brightForeground NOTIFY changed)
    Q_PROPERTY(QColor red READ red NOTIFY changed)
    Q_PROPERTY(QColor yellow READ yellow NOTIFY changed)
    Q_PROPERTY(QColor orange READ orange NOTIFY changed)
    Q_PROPERTY(QColor green READ green NOTIFY changed)
    Q_PROPERTY(QColor cyan READ cyan NOTIFY changed)
    Q_PROPERTY(QColor blue READ blue NOTIFY changed)
    Q_PROPERTY(QColor magenta READ magenta NOTIFY changed)

    Q_PROPERTY(QColor controlColor READ controlColor NOTIFY changed)
    Q_PROPERTY(qreal normalFillAlpha READ normalFillAlpha NOTIFY changed)
    Q_PROPERTY(qreal normalBorderAlpha READ normalBorderAlpha NOTIFY changed)
    Q_PROPERTY(int borderWidth READ borderWidth NOTIFY changed)
    Q_PROPERTY(qreal hoverFillAlpha READ hoverFillAlpha NOTIFY changed)
    Q_PROPERTY(qreal hoverBorderAlpha READ hoverBorderAlpha NOTIFY changed)
    Q_PROPERTY(qreal focusFillAlpha READ focusFillAlpha NOTIFY changed)
    Q_PROPERTY(qreal focusBorderAlpha READ focusBorderAlpha NOTIFY changed)
    Q_PROPERTY(qreal selectedFillAlpha READ selectedFillAlpha NOTIFY changed)
    Q_PROPERTY(qreal pressedFillAlpha READ pressedFillAlpha NOTIFY changed)
    Q_PROPERTY(qreal selectionFillAlpha READ selectionFillAlpha NOTIFY changed)
    Q_PROPERTY(QColor activeBorder READ activeBorder NOTIFY changed)

    Q_PROPERTY(QString fontFamily READ fontFamily NOTIFY changed)
    Q_PROPERTY(int fontBase READ fontBase NOTIFY changed)
    Q_PROPERTY(int caption READ caption NOTIFY changed)
    Q_PROPERTY(int bodySmall READ bodySmall NOTIFY changed)
    Q_PROPERTY(int body READ body NOTIFY changed)
    Q_PROPERTY(int subtitle READ subtitle NOTIFY changed)
    Q_PROPERTY(int title READ title NOTIFY changed)
    Q_PROPERTY(int heading READ heading NOTIFY changed)
    Q_PROPERTY(int display READ display NOTIFY changed)
    Q_PROPERTY(int iconSize READ iconSize NOTIFY changed)
    Q_PROPERTY(qreal scale READ scale NOTIFY changed)
    Q_PROPERTY(int controlHeight READ controlHeight NOTIFY changed)

    Q_PROPERTY(QStringList availableThemes READ availableThemes NOTIFY themesChanged)

public:
    explicit Theme(Settings *settings, QObject *parent = nullptr);

    QString name() const { return m_name; }
    QString origin() const { return m_origin; }
    bool dark() const { return m_dark; }
    QColor accent() const { return c("accent"); }
    QColor selection() const { return c("selection"); }
    QColor muted() const { return c("muted"); }
    QColor background() const { return c("background"); }
    QColor darkBackground() const { return c("dark_background"); }
    QColor darkerBackground() const { return c("darker_background"); }
    QColor lighterBackground() const { return c("lighter_background"); }
    QColor foreground() const { return c("foreground"); }
    QColor darkForeground() const { return c("dark_foreground"); }
    QColor lightForeground() const { return c("light_foreground"); }
    QColor brightForeground() const { return c("bright_foreground"); }
    QColor red() const { return c("red"); }
    QColor yellow() const { return c("yellow"); }
    QColor orange() const { return c("orange"); }
    QColor green() const { return c("green"); }
    QColor cyan() const { return c("cyan"); }
    QColor blue() const { return c("blue"); }
    QColor magenta() const { return c("magenta"); }

    QColor controlColor() const { return m_controlColor; }
    qreal normalFillAlpha() const { return m_tokens.value("normalFill"); }
    qreal normalBorderAlpha() const { return m_tokens.value("normalBorder"); }
    int borderWidth() const { return m_borderWidth; }
    qreal hoverFillAlpha() const { return m_tokens.value("hoverFill"); }
    qreal hoverBorderAlpha() const { return m_tokens.value("hoverBorder"); }
    qreal focusFillAlpha() const { return m_tokens.value("focusFill"); }
    qreal focusBorderAlpha() const { return m_tokens.value("focusBorder"); }
    qreal selectedFillAlpha() const { return m_tokens.value("selectedFill"); }
    qreal pressedFillAlpha() const { return m_tokens.value("pressedFill"); }
    qreal selectionFillAlpha() const { return m_tokens.value("selectionFill"); }
    QColor activeBorder() const { return m_activeBorder; }

    QString fontFamily() const { return m_fontFamily; }
    int fontBase() const { return m_fontBase; }
    int caption() const { return px(0.833); }
    int bodySmall() const { return px(0.917); }
    int body() const { return px(1.0); }
    int subtitle() const { return px(1.083); }
    int title() const { return px(1.167); }
    int heading() const { return px(1.333); }
    int display() const { return px(2.0); }
    int iconSize() const { return px(1.167); }
    qreal scale() const { return m_scale; }
    int controlHeight() const { return int(qRound(28 * m_scale * m_fontBase / 12.0)); }

    QStringList availableThemes() const;

    Q_INVOKABLE QColor alpha(const QColor &color, qreal alpha) const;
    Q_INVOKABLE QColor mix(const QColor &a, const QColor &b, qreal t) const;
    // 0..4 quality -> red/orange/yellow/green
    Q_INVOKABLE QColor quality(int q) const;
    Q_INVOKABLE QColor constellation(const QString &system) const;
    Q_INVOKABLE void reload();
    // Command-line override; not persisted.
    void setForcedTheme(const QString &name) { m_forced = name; reload(); }

    static QColor parseColor(const QString &value, const QColor &fallback = {});
    // qmodem's own colour overrides: ~/.config/qmodem/theme.toml.
    static QString overrideFile();

signals:
    void changed();
    void themesChanged();

private:
    QColor c(const char *key) const;
    int px(double factor) const { return qMax(1, int(qRound(m_fontBase * factor))); }
    QString resolveThemeDir(const QString &name, QString *colorsFile) const;
    void rearmWatcher();

    Settings *m_settings;
    QString m_forced;
    QString m_requested;   // the theme setting (or forced name) the current tokens were built for
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
    QString m_name;
    QString m_origin;
    bool m_dark = true;
    QHash<QString, QColor> m_colors;
    QHash<QString, qreal> m_tokens;
    QColor m_controlColor;
    QColor m_activeBorder;
    int m_borderWidth = 1;
    QString m_fontFamily;
    QString m_systemMonospace;
    int m_fontBase = 12;
    qreal m_scale = 1.0;
};
