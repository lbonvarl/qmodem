#pragma once

#include <QtGlobal>

#ifdef Q_OS_WIN

#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

// Windows' mobile broadband service (WwanSvc) through its COM API (mbnapi.h):
// what ModemManager and NetworkManager are to qmodem on Linux. A modem whose
// driver presents a mobile broadband interface (the EC25 with Quectel's driver,
// an MBIM modem) has its data connection, profiles and radio here, while qmodem
// keeps the AT port. NetworkManagerClient and ModemManagerClient use it on
// Windows. Calls are synchronous; connecting, disconnecting and switching the
// radio return at once and finish in the service (poll query()).
namespace WinMbn {

// MBN_ACTIVATION_STATE, MBN_READY_STATE and MBN_REGISTER_STATE values.
enum Activation { None = 0, Activated = 1, Activating = 2, Deactivated = 3, Deactivating = 4 };

struct Status
{
    bool service = false;      // the API answers: WwanSvc runs
    bool hasInterface = false; // a matching mobile broadband interface
    QString interfaceId;       // "{GUID}", the network adapter's
    QString manufacturer, model, firmware;
    int readyState = -1;
    bool radioOn = false;      // software and hardware radio
    int registerState = -1;
    QString provider;
    int signal = -1;           // 0..31, or -1 when unknown
    int activation = -1;
    QString activeProfile;
    QString subscriberId, iccid;
    QVariantList profiles;     // parseProfile() maps, plus "xml"
    QString error;
};

Status query(const QString &interfaceId = {});
Status queryForUsbDevice(const QString &usbDevice);
bool connectProfile(const QString &interfaceId, const QString &profile, QString *error);
bool disconnect(const QString &interfaceId, QString *error);
bool setRadio(const QString &interfaceId, bool on, QString *error);
bool createProfile(const QString &xml, QString *error);
bool updateProfile(const QString &interfaceId, const QString &name, const QString &xml, QString *error);
bool deleteProfile(const QString &interfaceId, const QString &name, QString *error);

// The network adapter behind an interface (GetAdaptersAddresses).
struct Adapter
{
    QString name; // "Mobile"
    QStringList ip4, ip6, dns;
    QString gateway;
};
Adapter adapter(const QString &interfaceId);

// Pure mappings, tested without a modem.
// <MBNProfile> XML (any schema version) -> name, apn, username, autoconnect,
// homeOnly, ipType, isDefault, subscriberId, iccid.
QVariantMap parseProfile(const QString &xml);
// NetworkManagerClient's profile map (name, apn, username, password, autoconnect,
// homeOnly, ipType) -> a user profile for this SIM. The service checks it.
QString profileXml(const QVariantMap &profile, const QString &subscriberId, const QString &iccid);
// What the Data page shows for a profile name. The modem provisions
// "!!##MBIMModemProvisionedContext<Type>Profile##<ICCID>" (-> "Modem · Internet")
// and Windows names its own from the operator database with a GUID
// (-> "Windows · provisioned"). Neither can be renamed: Windows would provision
// it again. Other names are the user's, shown as they are.
QString profileLabel(const QString &name);
bool provisionedProfile(const QString &name);
// NetworkManager-like state: {code, text}; 100 is connected.
QPair<int, QString> deviceState(const Status &s);
QString registrationText(int registerState);
int signalPercent(int signal);
// A refused connect says only "not in the correct state" (0x8007139F). The usual
// cause is Windows' roaming control ("Home carrier only", its default) while the
// modem roams, as an IoT SIM always does: say so, and how to allow it.
QString connectHint(const QString &error, const Status &s);

} // namespace WinMbn

#endif // Q_OS_WIN
