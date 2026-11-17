#include "Theme.h"

#include "system/Process.h"
#include "util/Settings.h"
#include "util/TomlLite.h"

#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QRegularExpression>
#include <QStandardPaths>

namespace {

QString home()
{
    return QDir::homePath();
}

QString omarchyStateDir()
{
    // Relative (or empty) XDG paths are invalid.
    const QString xdg = qEnvironmentVariable("XDG_STATE_HOME");
    const QString state = QDir::isAbsolutePath(xdg) ? xdg : home() + QStringLiteral("/.local/state");
    return state + QStringLiteral("/omarchy/current");
}

// Without fontconfig (macOS, Windows): a monospace family that exists, so QML does
// not fall back to the proportional UI font.
QString fixedPitchFamily()
{
    const QStringList installed = QFontDatabase::families();
#ifdef Q_OS_WIN
    // Cascadia Mono comes with Windows Terminal and recent Windows 11, Consolas with every Windows.
    for (const QString &family : { QStringLiteral("JetBrainsMono Nerd Font"), QStringLiteral("Cascadia Mono"), QStringLiteral("Consolas") })
#else
    for (const QString &family : { QStringLiteral("JetBrainsMono Nerd Font"), QStringLiteral("Menlo"), QStringLiteral("Monaco") })
#endif
        if (installed.contains(family)) return family;
    return QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
}

// Icons are Font Awesome 4 code points, which every Nerd Font carries. Where the
// theme font has none (macOS, plain Linux fonts), Qt 6.8+ falls back to the bundled
// Font Awesome 4.7 for them.
void registerIconFont()
{
    const int id = QFontDatabase::addApplicationFont(QStringLiteral(":/qmodem/fonts/fontawesome-webfont.ttf"));
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    for (const QString &family : QFontDatabase::applicationFontFamilies(id)) {
        QFontDatabase::addApplicationFallbackFontFamily(QChar::Script_Common, family);
    }
#else
    Q_UNUSED(id)
#endif
}

QString omarchyCurrentTheme()
{
    return omarchyStateDir() + QStringLiteral("/theme");
}

QStringList omarchyThemeRoots()
{
    return { home() + QStringLiteral("/.config/omarchy/themes"),
             qEnvironmentVariable("OMARCHY_PATH", QStringLiteral("/usr/share/omarchy")) + QStringLiteral("/themes") };
}

// Defaults match omarchy's shell.toml template.
const QHash<QString, qreal> &defaultTokens()
{
    static const QHash<QString, qreal> t = {
        { QStringLiteral("normalFill"), 0.04 },   { QStringLiteral("normalBorder"), 0.4 },
        { QStringLiteral("hoverFill"), 0.08 },    { QStringLiteral("hoverBorder"), 0.25 },
        { QStringLiteral("focusFill"), 0.08 },    { QStringLiteral("focusBorder"), 0.25 },
        { QStringLiteral("selectedFill"), 0.18 }, { QStringLiteral("pressedFill"), 0.22 },
        { QStringLiteral("selectionFill"), 0.35 },
    };
    return t;
}

} // namespace

QString Theme::overrideFile()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/qmodem/theme.toml");
}

Theme::Theme(Settings *settings, QObject *parent)
    : QObject(parent)
    , m_settings(settings)
{
#ifdef Q_OS_WIN
    m_systemMonospace = fixedPitchFamily(); // no fontconfig
#else
    const ProcessResult fc = Process::runSync(QStringLiteral("fc-match"),
                                              { QStringLiteral("-f"), QStringLiteral("%{family[0]}"), QStringLiteral("monospace") }, 2000);
    m_systemMonospace = fc.ok() ? QString::fromUtf8(fc.out).trimmed() : fixedPitchFamily();
#endif
    registerIconFont();

    m_debounce.setSingleShot(true);
    m_debounce.setInterval(200);
    connect(&m_debounce, &QTimer::timeout, this, &Theme::reload);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, &m_debounce, qOverload<>(&QTimer::start));
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, &m_debounce, qOverload<>(&QTimer::start));
    if (m_settings) {
        // Any setting fires changed (every page switch): reload only for another theme. The
        // resolved name differs from the setting for the default (Omarchy's current theme).
        connect(m_settings, &Settings::changed, this, [this] {
            if ((!m_forced.isEmpty() ? m_forced : m_settings->theme()) != m_requested) m_debounce.start();
        });
    }
    reload();
}

QColor Theme::parseColor(const QString &raw, const QColor &fallback)
{
    QString v = raw.trimmed();
    // Hyprland gradients ("rgba(33ccffee) rgba(00ff99ee) 45deg"): first stop.
    static const QRegularExpression rgbaHex(QStringLiteral("rgba?\\(([0-9a-fA-F]{6,8})\\)"));
    const auto hex = rgbaHex.match(v);
    if (hex.hasMatch()) {
        const QString h = hex.captured(1);
        QColor col(QStringLiteral("#") + h.left(6));
        if (h.size() == 8) col.setAlpha(h.mid(6, 2).toInt(nullptr, 16));
        return col;
    }
    static const QRegularExpression rgbaFn(QStringLiteral("rgba?\\(\\s*(\\d+)\\s*,\\s*(\\d+)\\s*,\\s*(\\d+)\\s*(?:,\\s*([\\d.]+))?\\s*\\)"));
    const auto fn = rgbaFn.match(v);
    if (fn.hasMatch()) {
        QColor col(fn.captured(1).toInt(), fn.captured(2).toInt(), fn.captured(3).toInt());
        if (!fn.captured(4).isEmpty()) col.setAlphaF(fn.captured(4).toDouble());
        return col;
    }
    v = v.section(u' ', 0, 0);
    const QColor col = QColor::fromString(v);
    return col.isValid() ? col : fallback;
}

QString Theme::resolveThemeDir(const QString &name, QString *colorsFile) const
{
    QString slug = name.toLower();
    slug.replace(u' ', u'-');
    for (const QString &root : omarchyThemeRoots()) {
        const QString dir = root + u'/' + slug;
        if (QFile::exists(dir + QStringLiteral("/colors.toml"))) {
            *colorsFile = dir + QStringLiteral("/colors.toml");
            return dir;
        }
    }
    const QString bundled = QStringLiteral(":/qmodem/themes/%1.toml").arg(slug);
    if (QFile::exists(bundled)) {
        *colorsFile = bundled;
        return {};
    }
    return {};
}

QStringList Theme::availableThemes() const
{
    QStringList out;
    for (const QString &root : omarchyThemeRoots()) {
        const QStringList dirs = QDir(root).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        for (const QString &d : dirs)
            if (QFile::exists(root + u'/' + d + QStringLiteral("/colors.toml")) && !out.contains(d)) out << d;
    }
    for (const QString &f : QDir(QStringLiteral(":/qmodem/themes")).entryList({ QStringLiteral("*.toml") }))
        out << f.chopped(5);
    out.sort();
    return out;
}

void Theme::reload()
{
    const QString requested = !m_forced.isEmpty() ? m_forced : (m_settings ? m_settings->theme() : QString());
    m_requested = requested;
    QString colorsFile;
    QString themeDir;
    QString origin;

    if (requested.isEmpty() && QFile::exists(omarchyCurrentTheme() + QStringLiteral("/colors.toml"))) {
        themeDir = omarchyCurrentTheme();
        colorsFile = themeDir + QStringLiteral("/colors.toml");
        origin = QStringLiteral("omarchy");
        QFile nameFile(omarchyStateDir() + QStringLiteral("/theme.name"));
        m_name = nameFile.open(QIODevice::ReadOnly) ? QString::fromUtf8(nameFile.readAll()).trimmed() : QStringLiteral("omarchy");
    } else {
        const QString wanted = requested.isEmpty() ? QStringLiteral("qmodem-dark") : requested;
        themeDir = resolveThemeDir(wanted, &colorsFile);
        if (colorsFile.isEmpty()) themeDir = resolveThemeDir(QStringLiteral("qmodem-dark"), &colorsFile);
        origin = colorsFile.startsWith(u':') ? QStringLiteral("bundled") : QStringLiteral("override");
        m_name = wanted;
    }
    m_origin = origin;

    const TomlLite::Table colors = TomlLite::parseFile(colorsFile);
    m_colors.clear();
    for (auto it = colors.cbegin(); it != colors.cend(); ++it) {
        const QColor col = parseColor(it.value().toString());
        if (col.isValid()) m_colors.insert(it.key(), col);
    }
    // qmodem-specific overrides (any colors.toml key).
    const TomlLite::Table own = TomlLite::parseFile(overrideFile());
    for (auto it = own.cbegin(); it != own.cend(); ++it) {
        const QColor col = parseColor(it.value().toString());
        if (col.isValid()) m_colors.insert(it.key(), col);
    }
    m_dark = colors.value(QStringLiteral("mode"), QStringLiteral("dark")).toString() != QLatin1String("light");

    // Surface tokens: theme shell.toml, then the machine-wide user overrides.
    TomlLite::Table shell;
    if (!themeDir.isEmpty()) shell = TomlLite::parseFile(themeDir + QStringLiteral("/shell.toml"));
    const TomlLite::Table userShell = TomlLite::parseFile(home() + QStringLiteral("/.config/omarchy/shell.toml"));
    for (auto it = userShell.cbegin(); it != userShell.cend(); ++it) shell.insert(it.key(), it.value());

    auto token = [&shell](const char *key, qreal def) {
        const QVariant v = shell.value(QString::fromLatin1(key));
        bool ok = false;
        const qreal r = v.toDouble(&ok);
        return ok ? r : def;
    };
    const auto &d = defaultTokens();
    m_tokens.clear();
    m_tokens.insert(QStringLiteral("normalFill"), token("controls.normal-fill-alpha", d.value(QStringLiteral("normalFill"))));
    m_tokens.insert(QStringLiteral("normalBorder"), token("controls.normal-border-alpha", d.value(QStringLiteral("normalBorder"))));
    m_tokens.insert(QStringLiteral("hoverFill"), token("controls.hover-cursor-fill-alpha", d.value(QStringLiteral("hoverFill"))));
    m_tokens.insert(QStringLiteral("hoverBorder"), token("controls.hover-cursor-border-alpha", d.value(QStringLiteral("hoverBorder"))));
    m_tokens.insert(QStringLiteral("focusFill"), token("controls.focus-fill-alpha", d.value(QStringLiteral("focusFill"))));
    m_tokens.insert(QStringLiteral("focusBorder"), token("controls.focus-border-alpha", d.value(QStringLiteral("focusBorder"))));
    m_tokens.insert(QStringLiteral("selectedFill"), token("controls.selected-fill-alpha", d.value(QStringLiteral("selectedFill"))));
    m_tokens.insert(QStringLiteral("pressedFill"), token("controls.pressed-fill-alpha", d.value(QStringLiteral("pressedFill"))));
    m_tokens.insert(QStringLiteral("selectionFill"), token("controls.selection-fill-alpha", d.value(QStringLiteral("selectionFill"))));
    m_borderWidth = int(token("controls.normal-border-width", 1));
    m_controlColor = parseColor(shell.value(QStringLiteral("controls.normal-color")).toString(), foreground());
    m_activeBorder = parseColor(shell.value(QStringLiteral("hyprland.active-border")).toString(), accent());
    m_scale = token("spacing.scale", 1.0);
    m_fontBase = qMax(8, int(token("font.base-size", 12)));
    const QString family = shell.value(QStringLiteral("font.family")).toString();
    m_fontFamily = family.isEmpty() ? m_systemMonospace : family;

    rearmWatcher();
    emit changed();
}

void Theme::rearmWatcher()
{
    if (!m_watcher.files().isEmpty()) m_watcher.removePaths(m_watcher.files());
    if (!m_watcher.directories().isEmpty()) m_watcher.removePaths(m_watcher.directories());
    QStringList paths;
    for (const QString &p : { omarchyStateDir(), omarchyCurrentTheme(),
                              omarchyCurrentTheme() + QStringLiteral("/colors.toml"),
                              omarchyCurrentTheme() + QStringLiteral("/shell.toml"),
                              omarchyStateDir() + QStringLiteral("/theme.name"),
                              home() + QStringLiteral("/.config/omarchy/shell.toml") }) {
        if (QFile::exists(p)) paths << p;
    }
    if (!paths.isEmpty()) m_watcher.addPaths(paths);
}

QColor Theme::c(const char *key) const
{
    static const QHash<QString, QColor> fallback = {
        { QStringLiteral("accent"), QColor(0x7a, 0xa2, 0xf7) },
        { QStringLiteral("background"), QColor(0x1a, 0x1b, 0x26) },
        { QStringLiteral("foreground"), QColor(0xc0, 0xca, 0xf5) },
    };
    const QString k = QString::fromLatin1(key);
    const auto it = m_colors.constFind(k);
    if (it != m_colors.constEnd()) return *it;
    // Derive missing keys from the basics so partial themes still render.
    if (k == QLatin1String("dark_background") || k == QLatin1String("darker_background"))
        return mix(c("background"), QColor(Qt::black), k.startsWith(QLatin1String("darker")) ? 0.35 : 0.2);
    if (k == QLatin1String("lighter_background")) return mix(c("background"), c("foreground"), 0.1);
    if (k == QLatin1String("dark_foreground") || k == QLatin1String("muted")) return mix(c("foreground"), c("background"), 0.45);
    if (k == QLatin1String("light_foreground") || k == QLatin1String("bright_foreground")) return c("foreground");
    if (k == QLatin1String("selection")) return mix(c("background"), c("accent"), 0.3);
    return fallback.value(k, QColor(0x88, 0x88, 0x88));
}

QColor Theme::alpha(const QColor &color, qreal a) const
{
    QColor col = color;
    col.setAlphaF(qBound(0.0, a, 1.0));
    return col;
}

QColor Theme::mix(const QColor &a, const QColor &b, qreal t) const
{
    t = qBound(0.0, t, 1.0);
    return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t, a.greenF() + (b.greenF() - a.greenF()) * t,
                            a.blueF() + (b.blueF() - a.blueF()) * t, a.alphaF() + (b.alphaF() - a.alphaF()) * t);
}

QColor Theme::quality(int q) const
{
    switch (q) {
    case 4: return green();
    case 3: return mix(green(), yellow(), 0.45);
    case 2: return yellow();
    case 1: return red();
    default: return darkForeground();
    }
}

QColor Theme::constellation(const QString &system) const
{
    if (system == QLatin1String("GPS")) return blue();
    if (system == QLatin1String("GLONASS")) return red();
    if (system == QLatin1String("Galileo")) return green();
    if (system == QLatin1String("BeiDou")) return yellow();
    if (system == QLatin1String("QZSS")) return magenta();
    if (system == QLatin1String("SBAS")) return orange();
    return cyan();
}
