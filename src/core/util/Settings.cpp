#include "util/Settings.h"

#include "modems/ModemProfile.h"
#include "util/Paths.h"

#include <QFileInfo>

Settings::Settings(QObject *parent)
    : QObject(parent)
    , m_s(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("qmodem"), QStringLiteral("qmodem"))
{
    // The file can hold PINs saved as quick commands: readable by the user only. Qt keeps the
    // mode of an existing file when it rewrites it.
    const QFileInfo ini(m_s.fileName());
    if (ini.dir().dirName() == QLatin1String("qmodem")) Paths::restrictDir(ini.absolutePath());
    if (!ini.exists()) {
        QFile created(ini.filePath());
        if (created.open(QIODevice::WriteOnly)) created.close();
    }
    Paths::restrictFile(ini.filePath());

    // v1.0 kept one list, always for the EC25.
    const QString legacy = QStringLiteral("terminal/quickCommands");
    if (m_s.contains(legacy)) {
        if (!m_s.contains(QStringLiteral("quickCommands/quectel-ec25")))
            m_s.setValue(QStringLiteral("quickCommands/quectel-ec25"), m_s.value(legacy));
        m_s.remove(legacy);
    }
}

QString Settings::defaultTileUrl()
{
    return QStringLiteral("https://tile.openstreetmap.org/{z}/{x}/{y}.png");
}

QStringList Settings::defaultQuickCommands()
{
    return { QStringLiteral("ATI"), QStringLiteral("AT+CSQ"), QStringLiteral("AT+QCSQ"), QStringLiteral("AT+COPS?"),
             QStringLiteral("AT+CEREG?"), QStringLiteral("AT+QNWINFO"), QStringLiteral("AT+QENG=\"servingcell\""),
             QStringLiteral("AT+CPIN?"), QStringLiteral("AT+QCCID"), QStringLiteral("AT+CGDCONT?"), QStringLiteral("AT+CGPADDR"),
             QStringLiteral("AT+QGPS?"), QStringLiteral("AT+QGPSLOC=2"), QStringLiteral("AT+QTEMP"), QStringLiteral("AT+CCLK?") };
}

QVariant Settings::get(const char *key, const QVariant &def) const
{
    return m_s.value(QLatin1String(key), def);
}

void Settings::set(const char *key, const QVariant &v)
{
    if (m_s.value(QLatin1String(key)) == v) return;
    m_s.setValue(QLatin1String(key), v);
    emit changed();
}

bool Settings::readOnly() const { return get("safety/readOnly", true).toBool(); }
void Settings::setReadOnly(bool v) { set("safety/readOnly", v); }
bool Settings::redact() const { return get("privacy/redact", false).toBool(); }
void Settings::setRedact(bool v) { set("privacy/redact", v); }
bool Settings::confirmWrites() const { return get("safety/confirmWrites", true).toBool(); }
void Settings::setConfirmWrites(bool v) { set("safety/confirmWrites", v); }
bool Settings::exclusivePort() const { return get("ports/exclusive", true).toBool(); }
void Settings::setExclusivePort(bool v) { set("ports/exclusive", v); }
bool Settings::cmuxEnabled() const { return get("ports/cmux", true).toBool(); }
void Settings::setCmuxEnabled(bool v) { set("ports/cmux", v); }
int Settings::pollFastMs() const { return qBound(1000, get("poll/fastMs", 3000).toInt(), 60000); }
void Settings::setPollFastMs(int v) { set("poll/fastMs", qBound(1000, v, 60000)); }
int Settings::pollMediumMs() const { return qBound(2000, get("poll/mediumMs", 10000).toInt(), 300000); }
void Settings::setPollMediumMs(int v) { set("poll/mediumMs", qBound(2000, v, 300000)); }
int Settings::pollSlowMs() const { return qBound(5000, get("poll/slowMs", 30000).toInt(), 600000); }
void Settings::setPollSlowMs(int v) { set("poll/slowMs", qBound(5000, v, 600000)); }
QString Settings::theme() const { return get("appearance/theme", QString()).toString(); }
void Settings::setTheme(const QString &v) { set("appearance/theme", v); }
QString Settings::tileUrl() const
{
    const QString v = get("map/tileUrl", QString()).toString();
    return v.isEmpty() ? defaultTileUrl() : v;
}
void Settings::setTileUrl(const QString &v) { set("map/tileUrl", v == defaultTileUrl() ? QString() : v); }
bool Settings::mapTint() const { return get("map/tint", true).toBool(); }
void Settings::setMapTint(bool v) { set("map/tint", v); }
int Settings::mapZoom() const { return qBound(2, get("map/zoom", 15).toInt(), 19); }
void Settings::setMapZoom(int v) { set("map/zoom", qBound(2, v, 19)); }
bool Settings::showBackgroundTraffic() const { return get("terminal/background", false).toBool(); }
void Settings::setShowBackgroundTraffic(bool v) { set("terminal/background", v); }
bool Settings::showUrcs() const { return get("terminal/urcs", true).toBool(); }
void Settings::setShowUrcs(bool v) { set("terminal/urcs", v); }
bool Settings::terminalTimestamps() const { return get("terminal/timestamps", true).toBool(); }
void Settings::setTerminalTimestamps(bool v) { set("terminal/timestamps", v); }
bool Settings::notifications() const { return get("notifications/enabled", true).toBool(); }
void Settings::setNotifications(bool v) { set("notifications/enabled", v); }
QString Settings::pageName() const
{
    const QString name = get("ui/pageName", QString()).toString();
    if (!name.isEmpty()) return name;
    // Up to 1.5 the page was stored as its index in this order.
    static const QStringList v1 = { QStringLiteral("overview"), QStringLiteral("radio"), QStringLiteral("sim"),
                                    QStringLiteral("data"), QStringLiteral("gnss"), QStringLiteral("terminal"),
                                    QStringLiteral("commands"), QStringLiteral("device"), QStringLiteral("setup"),
                                    QStringLiteral("settings") };
    return v1.value(get("ui/page", 0).toInt(), v1.first());
}
void Settings::setPageName(const QString &v) { set("ui/pageName", v); }
QString Settings::preferredProfile() const { return get("data/profile", QString()).toString(); }
void Settings::setPreferredProfile(const QString &v) { set("data/profile", v); }

QString Settings::modemProfile() const { return get("modem/profile", QString()).toString(); }
void Settings::setModemProfile(const QString &v) { set("modem/profile", v); }

QString Settings::activeModem() const
{
    return get("modem/active", QStringLiteral("quectel-ec25")).toString();
}

void Settings::setActiveModem(const QString &id)
{
    if (!id.isEmpty()) set("modem/active", id);
}

QString Settings::quickCommandsKey() const
{
    return QStringLiteral("quickCommands/") + activeModem();
}

QStringList Settings::quickCommands() const
{
    const QString key = quickCommandsKey();
    if (m_s.contains(key)) return m_s.value(key).toStringList();
    const QStringList defaults = ModemProfiles::byId(activeModem()).quickCommands;
    return defaults.isEmpty() ? defaultQuickCommands() : defaults;
}

void Settings::setQuickCommands(const QStringList &v)
{
    if (quickCommands() == v) return;
    m_s.setValue(quickCommandsKey(), v);
    emit changed();
}

bool Settings::addQuickCommand(const QString &command)
{
    const QString c = command.trimmed();
    QStringList list = quickCommands();
    if (c.isEmpty() || list.contains(c)) return false;
    list << c;
    setQuickCommands(list);
    return true;
}

void Settings::removeQuickCommand(const QString &command)
{
    QStringList list = quickCommands();
    if (list.removeAll(command) > 0) setQuickCommands(list);
}

void Settings::resetQuickCommands()
{
    m_s.remove(quickCommandsKey());
    emit changed();
}
