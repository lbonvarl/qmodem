#include "modems/ModemProfile.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStandardPaths>

bool ModemProfile::matchesUsb(const QString &vid, const QString &pid) const
{
    for (const UsbId &u : usb)
        if (u.vid.compare(vid, Qt::CaseInsensitive) == 0 && u.pid.compare(pid, Qt::CaseInsensitive) == 0) return true;
    return false;
}

bool ModemProfile::matchesModel(const QString &atiText) const
{
    if (modelPattern.isEmpty()) return false;
    const QRegularExpression re(modelPattern, QRegularExpression::CaseInsensitiveOption | QRegularExpression::MultilineOption);
    return re.isValid() && re.match(atiText).hasMatch();
}

int ModemProfile::interfaceFor(const QString &role) const
{
    bool ok = false;
    const int n = ports.value(role).toInt(&ok);
    return ok && ports.contains(role) ? n : -1;
}

QVariantMap ModemProfile::toMap() const
{
    QVariantList usbList;
    for (const UsbId &u : usb) usbList << QStringLiteral("%1:%2").arg(u.vid, u.pid);
    return {
        { QStringLiteral("id"), id },
        { QStringLiteral("driver"), driver },
        { QStringLiteral("vendor"), vendor },
        { QStringLiteral("name"), name },
        { QStringLiteral("usb"), usbList },
        { QStringLiteral("modelPattern"), modelPattern },
        { QStringLiteral("ports"), ports },
        { QStringLiteral("library"), library },
        { QStringLiteral("settings"), settings },
        { QStringLiteral("source"), source },
    };
}

ModemProfile ModemProfile::fromJson(const QVariantMap &j)
{
    ModemProfile p;
    p.id = j.value(QStringLiteral("id")).toString();
    p.driver = j.value(QStringLiteral("driver"), p.id).toString();
    p.vendor = j.value(QStringLiteral("vendor")).toString();
    p.name = j.value(QStringLiteral("name")).toString();
    for (const QVariant &v : j.value(QStringLiteral("usb")).toList()) {
        const QVariantMap u = v.toMap();
        p.usb.append({ u.value(QStringLiteral("vid")).toString().toLower(), u.value(QStringLiteral("pid")).toString().toLower() });
    }
    p.modelPattern = j.value(QStringLiteral("modelPattern")).toString();
    p.ports = j.value(QStringLiteral("ports")).toMap();
    p.library = j.value(QStringLiteral("library")).toStringList();
    if (p.library.isEmpty()) p.library = { QStringLiteral("3gpp") };
    p.quickCommands = j.value(QStringLiteral("quickCommands")).toStringList();
    p.settings = j.value(QStringLiteral("settings")).toMap();
    return p;
}

namespace ModemProfiles {
namespace {

QList<ModemProfile> &store()
{
    static QList<ModemProfile> profiles;
    return profiles;
}

bool &loaded()
{
    static bool l = false;
    return l;
}

QVariantMap readJson(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(f.readAll()).object().toVariantMap();
}

} // namespace

QString userDirectory()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/qmodem/modems");
}

QList<ModemProfile> load(const QStringList &directories)
{
    // Raw JSON per id so a user file can override individual keys.
    QList<QString> order;
    QHash<QString, QVariantMap> json;
    QHash<QString, QString> source;
    for (int d = 0; d < directories.size(); ++d) {
        const QDir dir(directories.at(d));
        const bool user = d > 0;
        for (const QString &file : dir.entryList({ QStringLiteral("*.json") }, QDir::Files, QDir::Name)) {
            QVariantMap j = readJson(dir.filePath(file));
            const QString id = j.value(QStringLiteral("id"), QFileInfo(file).completeBaseName()).toString();
            if (id.isEmpty()) continue;
            j.insert(QStringLiteral("id"), id);
            if (json.contains(id)) {
                QVariantMap merged = json.value(id);
                for (auto it = j.cbegin(); it != j.cend(); ++it) {
                    if (it.key() == QLatin1String("settings")) {
                        QVariantMap s = merged.value(QStringLiteral("settings")).toMap();
                        const QVariantMap add = it.value().toMap();
                        for (auto s2 = add.cbegin(); s2 != add.cend(); ++s2) s.insert(s2.key(), s2.value());
                        merged.insert(QStringLiteral("settings"), s);
                    } else {
                        merged.insert(it.key(), it.value());
                    }
                }
                json.insert(id, merged);
                source.insert(id, user ? QStringLiteral("bundled+user") : QStringLiteral("bundled"));
            } else {
                order << id;
                json.insert(id, j);
                source.insert(id, user ? QStringLiteral("user") : QStringLiteral("bundled"));
            }
        }
    }
    QList<ModemProfile> out;
    for (const QString &id : std::as_const(order)) {
        ModemProfile p = ModemProfile::fromJson(json.value(id));
        p.source = source.value(id);
        if (p.isValid()) out << p;
    }
    return out;
}

void reload()
{
    store() = load({ QStringLiteral(":/qmodem/modems"), userDirectory() });
    loaded() = true;
}

const QList<ModemProfile> &all()
{
    if (!loaded()) reload();
    return store();
}

ModemProfile byId(const QString &id)
{
    for (const ModemProfile &p : all())
        if (p.id == id) return p;
    return {};
}

ModemProfile findByUsb(const QString &vid, const QString &pid)
{
    for (const ModemProfile &p : all())
        if (p.matchesUsb(vid, pid)) return p;
    return {};
}

ModemProfile findByModel(const QString &atiText)
{
    for (const ModemProfile &p : all())
        if (p.driver != QLatin1String("generic") && p.matchesModel(atiText)) return p;
    return {};
}

ModemProfile generic()
{
    ModemProfile p = byId(QStringLiteral("generic-3gpp"));
    if (p.isValid()) return p;
    p.id = QStringLiteral("generic-3gpp");
    p.driver = QStringLiteral("generic");
    p.vendor = QStringLiteral("Generic");
    p.name = QStringLiteral("3GPP modem");
    p.library = { QStringLiteral("3gpp") };
    p.source = QStringLiteral("built-in");
    return p;
}

ModemProfile resolve(const QString &vid, const QString &pid, const QString &atiText, const QString &forcedId, QString *reason)
{
    auto pick = [reason](const ModemProfile &p, const char *why) {
        if (reason) *reason = QString::fromLatin1(why);
        return p;
    };
    if (!forcedId.isEmpty()) {
        const ModemProfile forced = byId(forcedId);
        if (forced.isValid()) return pick(forced, "forced");
    }
    if (!vid.isEmpty()) {
        QList<ModemProfile> candidates;
        for (const ModemProfile &p : all())
            if (p.matchesUsb(vid, pid)) candidates << p;
        for (const ModemProfile &p : std::as_const(candidates))
            if (p.matchesModel(atiText)) return pick(p, "usb");
        if (!candidates.isEmpty()) return pick(candidates.first(), "usb");
    }
    const ModemProfile byModel = findByModel(atiText);
    if (byModel.isValid()) return pick(byModel, "model");
    return pick(generic(), "fallback");
}

} // namespace ModemProfiles
