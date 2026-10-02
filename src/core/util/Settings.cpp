#include "util/Settings.h"

Settings::Settings(QObject *parent)
    : QObject(parent)
    , m_s(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("qmodem"), QStringLiteral("qmodem"))
{
}

QString Settings::defaultTileUrl()
{
    return QStringLiteral("https://tile.openstreetmap.org/{z}/{x}/{y}.png");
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
bool Settings::notifications() const { return get("notifications/enabled", true).toBool(); }
void Settings::setNotifications(bool v) { set("notifications/enabled", v); }
int Settings::page() const { return get("ui/page", 0).toInt(); }
void Settings::setPage(int v) { set("ui/page", v); }
QString Settings::preferredProfile() const { return get("data/profile", QString()).toString(); }
void Settings::setPreferredProfile(const QString &v) { set("data/profile", v); }
