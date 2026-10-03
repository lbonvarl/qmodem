#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <QVariantMap>

// Declarative description of a supported modem: how to recognise it (USB ids,
// ATI model), which USB interface carries which port, which driver implements
// its command set, and per-modem defaults the user can override.
//
// Bundled profiles live in data/modems/*.json (resource :/qmodem/modems).
// A file ~/.config/qmodem/modems/<id>.json overrides the bundled profile with
// the same id key by key ("settings" is merged), or adds a new modem that
// reuses an existing driver.
struct ModemProfile
{
    struct UsbId
    {
        QString vid;
        QString pid;
    };

    QString id;            // "quectel-ec25"
    QString driver;        // "quectel-ec25" | "sierra-wp76" | "generic"
    QString vendor;        // "Quectel"
    QString name;          // "EC25"
    QList<UsbId> usb;
    QString modelPattern;  // regex matched against the ATI manufacturer/model text
    QVariantMap ports;     // role -> USB interface number ("at": 2, "nmea": 1, …)
    QStringList library;   // command library vendors: "3gpp", "quectel", "sierra", "qualcomm"
    QStringList quickCommands; // default quick commands for this modem
    QVariantMap settings;  // driver settings (e.g. "cndPassword" for Sierra)
    QString source;        // "bundled", "user" or "bundled+user"

    bool isValid() const { return !id.isEmpty() && !driver.isEmpty(); }
    bool matchesUsb(const QString &vid, const QString &pid) const;
    bool matchesModel(const QString &atiText) const;
    int interfaceFor(const QString &role) const; // -1 when the role is absent
    QVariantMap toMap() const;

    static ModemProfile fromJson(const QVariantMap &json);
};

namespace ModemProfiles {

// Bundled profiles merged with the user's; loaded once, reloadable.
const QList<ModemProfile> &all();
void reload();
// For tests: load from explicit directories (bundled first, user second).
QList<ModemProfile> load(const QStringList &directories);

ModemProfile byId(const QString &id);
ModemProfile findByUsb(const QString &vid, const QString &pid);
ModemProfile findByModel(const QString &atiText);
// The fallback for modems no profile recognises.
ModemProfile generic();

// Picks the profile for a connected modem. Order: a forced profile id (user
// setting or --profile), the USB id (the ATI model text breaks ties between
// profiles sharing an id), the ATI model alone (port overrides, simulator),
// then the generic 3GPP fallback. `reason` gets "forced", "usb", "model" or
// "fallback".
ModemProfile resolve(const QString &vid, const QString &pid, const QString &atiText,
                     const QString &forcedId = {}, QString *reason = nullptr);

QString userDirectory();

} // namespace ModemProfiles
