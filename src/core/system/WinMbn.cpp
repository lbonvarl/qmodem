#include "system/WinMbn.h"

#ifdef Q_OS_WIN

#include "device/Discovery.h"

#include <QHostAddress>
#include <QRegularExpression>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

#include <vector>

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <mbnapi.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace {

// COM on this thread, once. The GUI thread already has it (Qt initialises OLE);
// qmodemctl's thread does not.
bool ensureCom()
{
    thread_local bool ready = false;
    if (!ready) {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        ready = SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE;
    }
    return ready;
}

QString take(BSTR text)
{
    const QString s = text ? QString::fromWCharArray(text, int(SysStringLen(text))) : QString();
    SysFreeString(text);
    return s;
}

QString hrText(HRESULT hr)
{
    return QStringLiteral("%1 (0x%2)").arg(qt_error_string(int(hr)).trimmed()).arg(quint32(hr), 8, 16, QLatin1Char('0'));
}

const wchar_t *wide(const QString &s)
{
    return reinterpret_cast<const wchar_t *>(s.utf16());
}

// The objects of a SAFEARRAY of interface pointers, as T.
template<typename T>
std::vector<ComPtr<T>> objects(SAFEARRAY *array)
{
    std::vector<ComPtr<T>> out;
    if (!array) return out;
    LONG lower = 0, upper = -1;
    SafeArrayGetLBound(array, 1, &lower);
    SafeArrayGetUBound(array, 1, &upper);
    for (LONG i = lower; i <= upper; ++i) {
        IUnknown *unknown = nullptr;
        if (FAILED(SafeArrayGetElement(array, &i, &unknown)) || !unknown) continue;
        ComPtr<T> object;
        if (SUCCEEDED(unknown->QueryInterface(IID_PPV_ARGS(&object)))) out.push_back(object);
        unknown->Release();
    }
    SafeArrayDestroy(array);
    return out;
}

ComPtr<IMbnInterfaceManager> interfaceManager(QString *error)
{
    ComPtr<IMbnInterfaceManager> manager;
    if (!ensureCom()) {
        if (error) *error = QStringLiteral("COM could not be initialised");
        return manager;
    }
    const HRESULT hr = CoCreateInstance(CLSID_MbnInterfaceManager, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&manager));
    if (FAILED(hr)) {
        if (error) *error = QStringLiteral("the mobile broadband service does not answer: %1").arg(hrText(hr));
        manager.Reset();
    }
    return manager;
}

ComPtr<IMbnInterface> interfaceById(const QString &id, QString *error)
{
    ComPtr<IMbnInterface> mbn;
    const ComPtr<IMbnInterfaceManager> manager = interfaceManager(error);
    if (!manager) return mbn;
    const HRESULT hr = manager->GetInterface(wide(id), &mbn);
    if (FAILED(hr) && error) *error = QStringLiteral("no mobile broadband interface %1: %2").arg(id, hrText(hr));
    return mbn;
}

ComPtr<IMbnConnectionProfileManager> profileManager(QString *error)
{
    ComPtr<IMbnConnectionProfileManager> manager;
    if (!ensureCom()) return manager;
    const HRESULT hr = CoCreateInstance(CLSID_MbnConnectionProfileManager, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&manager));
    if (FAILED(hr)) {
        if (error) *error = hrText(hr);
        manager.Reset();
    }
    return manager;
}

ComPtr<IMbnConnectionProfile> profileByName(const QString &interfaceId, const QString &name, QString *error)
{
    ComPtr<IMbnConnectionProfile> profile;
    const ComPtr<IMbnInterface> mbn = interfaceById(interfaceId, error);
    const ComPtr<IMbnConnectionProfileManager> manager = mbn ? profileManager(error) : nullptr;
    if (!manager) return profile;
    const HRESULT hr = manager->GetConnectionProfile(mbn.Get(), wide(name), &profile);
    if (FAILED(hr) && error) *error = QStringLiteral("no profile %1: %2").arg(name, hrText(hr));
    return profile;
}

bool check(HRESULT hr, QString *error)
{
    if (SUCCEEDED(hr)) return true;
    if (error) *error = hrText(hr);
    return false;
}

QString readyText(int ready)
{
    switch (ready) {
    case MBN_READY_STATE_OFF: return QStringLiteral("off");
    case MBN_READY_STATE_SIM_NOT_INSERTED: return QStringLiteral("no SIM");
    case MBN_READY_STATE_BAD_SIM: return QStringLiteral("bad SIM");
    case MBN_READY_STATE_FAILURE: return QStringLiteral("failure");
    case MBN_READY_STATE_NOT_ACTIVATED: return QStringLiteral("not activated");
    case MBN_READY_STATE_DEVICE_LOCKED: return QStringLiteral("SIM locked (PIN)");
    case MBN_READY_STATE_DEVICE_BLOCKED: return QStringLiteral("SIM blocked (PUK)");
    case MBN_READY_STATE_NO_ESIM_PROFILE: return QStringLiteral("no eSIM profile");
    default: return QStringLiteral("not ready");
    }
}

} // namespace

namespace WinMbn {

static Status queryMatching(const QStringList &adapterIds, bool restrictToAdapters)
{
    Status s;
    const ComPtr<IMbnInterfaceManager> manager = interfaceManager(&s.error);
    if (!manager) return s;
    s.service = true;
    SAFEARRAY *array = nullptr;
    if (FAILED(manager->GetInterfaces(&array))) return s; // none: the service says "not found"
    const std::vector<ComPtr<IMbnInterface>> interfaces = objects<IMbnInterface>(array);
    ComPtr<IMbnInterface> mbn;
    BSTR text = nullptr;
    for (const auto &candidate : interfaces) {
        if (FAILED(candidate->get_InterfaceID(&text))) continue;
        const QString id = take(text);
        text = nullptr;
        if (id.isEmpty() || (restrictToAdapters && !adapterIds.contains(id, Qt::CaseInsensitive))) continue;
        mbn = candidate;
        s.interfaceId = id;
        break;
    }
    if (!mbn) return s;
    s.hasInterface = true;

    MBN_INTERFACE_CAPS caps{};
    if (SUCCEEDED(mbn->GetInterfaceCapability(&caps))) {
        s.manufacturer = take(caps.manufacturer);
        s.model = take(caps.model);
        s.firmware = take(caps.firmwareInfo);
        SysFreeString(caps.customDataClass);
        SysFreeString(caps.customBandClass);
        SysFreeString(caps.deviceID);
    }
    MBN_READY_STATE ready{};
    if (SUCCEEDED(mbn->GetReadyState(&ready))) s.readyState = int(ready);

    ComPtr<IMbnRadio> radio;
    if (SUCCEEDED(mbn.As(&radio))) {
        MBN_RADIO software = MBN_RADIO_OFF, hardware = MBN_RADIO_OFF;
        radio->get_SoftwareRadioState(&software);
        radio->get_HardwareRadioState(&hardware);
        s.radioOn = software == MBN_RADIO_ON && hardware == MBN_RADIO_ON;
    }
    ComPtr<IMbnRegistration> registration;
    if (SUCCEEDED(mbn.As(&registration))) {
        MBN_REGISTER_STATE state{};
        if (SUCCEEDED(registration->GetRegisterState(&state))) s.registerState = int(state);
        if (SUCCEEDED(registration->GetProviderName(&text))) s.provider = take(text);
    }
    ComPtr<IMbnSignal> signal;
    ULONG strength = MBN_RSSI_UNKNOWN;
    if (SUCCEEDED(mbn.As(&signal)) && SUCCEEDED(signal->GetSignalStrength(&strength)) && strength <= 31)
        s.signal = int(strength);
    ComPtr<IMbnConnection> connection;
    if (SUCCEEDED(mbn->GetConnection(&connection))) {
        MBN_ACTIVATION_STATE state{};
        if (SUCCEEDED(connection->GetConnectionState(&state, &text))) {
            s.activation = int(state);
            s.activeProfile = take(text);
        }
    }
    ComPtr<IMbnSubscriberInformation> subscriber;
    if (SUCCEEDED(mbn->GetSubscriberInformation(&subscriber))) {
        if (SUCCEEDED(subscriber->get_SubscriberID(&text))) s.subscriberId = take(text);
        if (SUCCEEDED(subscriber->get_SimIccID(&text))) s.iccid = take(text);
    }
    if (const ComPtr<IMbnConnectionProfileManager> profiles = profileManager(nullptr)) {
        array = nullptr;
        if (SUCCEEDED(profiles->GetConnectionProfiles(mbn.Get(), &array))) {
            for (const ComPtr<IMbnConnectionProfile> &profile : objects<IMbnConnectionProfile>(array)) {
                if (FAILED(profile->GetProfileXmlData(&text))) continue;
                const QString xml = take(text);
                QVariantMap p = parseProfile(xml);
                p.insert(QStringLiteral("xml"), xml);
                s.profiles << p;
            }
        }
    }
    return s;
}

Status query(const QString &interfaceId)
{
    return queryMatching({interfaceId}, !interfaceId.isEmpty());
}

Status queryForUsbDevice(const QString &usbDevice)
{
    if (usbDevice.isEmpty()) return query();
    return queryMatching(Discovery::windowsNetworkAdapters(usbDevice), true);
}

bool connectProfile(const QString &interfaceId, const QString &profile, QString *error)
{
    const ComPtr<IMbnInterface> mbn = interfaceById(interfaceId, error);
    ComPtr<IMbnConnection> connection;
    if (!mbn || !check(mbn->GetConnection(&connection), error)) return false;
    ULONG request = 0;
    return check(connection->Connect(MBN_CONNECTION_MODE_PROFILE, wide(profile), &request), error);
}

bool disconnect(const QString &interfaceId, QString *error)
{
    const ComPtr<IMbnInterface> mbn = interfaceById(interfaceId, error);
    ComPtr<IMbnConnection> connection;
    if (!mbn || !check(mbn->GetConnection(&connection), error)) return false;
    ULONG request = 0;
    return check(connection->Disconnect(&request), error);
}

bool setRadio(const QString &interfaceId, bool on, QString *error)
{
    const ComPtr<IMbnInterface> mbn = interfaceById(interfaceId, error);
    ComPtr<IMbnRadio> radio;
    if (!mbn || !check(mbn.As(&radio), error)) return false;
    ULONG request = 0;
    return check(radio->SetSoftwareRadioState(on ? MBN_RADIO_ON : MBN_RADIO_OFF, &request), error);
}

bool createProfile(const QString &xml, QString *error)
{
    const ComPtr<IMbnConnectionProfileManager> manager = profileManager(error);
    return manager && check(manager->CreateConnectionProfile(wide(xml)), error);
}

bool updateProfile(const QString &interfaceId, const QString &name, const QString &xml, QString *error)
{
    const ComPtr<IMbnConnectionProfile> profile = profileByName(interfaceId, name, error);
    return profile && check(profile->UpdateProfile(wide(xml)), error);
}

bool deleteProfile(const QString &interfaceId, const QString &name, QString *error)
{
    const ComPtr<IMbnConnectionProfile> profile = profileByName(interfaceId, name, error);
    return profile && check(profile->Delete(), error);
}

Adapter adapter(const QString &interfaceId)
{
    Adapter out;
    ULONG size = 32768;
    std::vector<char> buffer;
    ULONG rc = ERROR_BUFFER_OVERFLOW;
    const ULONG flags = GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST;
    for (int attempt = 0; attempt < 4 && rc == ERROR_BUFFER_OVERFLOW; ++attempt) {
        buffer.resize(size);
        rc = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES *>(buffer.data()), &size);
    }
    if (rc != NO_ERROR) return out;
    for (auto *a = reinterpret_cast<IP_ADAPTER_ADDRESSES *>(buffer.data()); a; a = a->Next) {
        if (QString::fromLatin1(a->AdapterName).compare(interfaceId, Qt::CaseInsensitive) != 0) continue;
        out.name = QString::fromWCharArray(a->FriendlyName);
        for (auto *u = a->FirstUnicastAddress; u; u = u->Next) {
            const QHostAddress address(u->Address.lpSockaddr);
            if (address.isLinkLocal()) continue;
            const QString text = QStringLiteral("%1/%2").arg(address.toString()).arg(u->OnLinkPrefixLength);
            (address.protocol() == QAbstractSocket::IPv4Protocol ? out.ip4 : out.ip6) << text;
        }
        for (auto *g = a->FirstGatewayAddress; g && out.gateway.isEmpty(); g = g->Next) {
            const QHostAddress address(g->Address.lpSockaddr);
            if (address.protocol() == QAbstractSocket::IPv4Protocol) out.gateway = address.toString();
        }
        for (auto *d = a->FirstDnsServerAddress; d; d = d->Next) out.dns << QHostAddress(d->Address.lpSockaddr).toString();
        break;
    }
    return out;
}

QVariantMap parseProfile(const QString &xml)
{
    QVariantMap p;
    QXmlStreamReader r(xml);
    QStringList path;
    while (!r.atEnd()) {
        r.readNext();
        if (r.isStartElement()) {
            path << r.name().toString();
            continue;
        }
        if (r.isEndElement()) {
            if (!path.isEmpty()) path.removeLast();
            continue;
        }
        if (!r.isCharacters() || r.isWhitespace() || path.isEmpty()) continue;
        const QString value = r.text().toString().trimmed();
        const QString name = path.last();
        const bool inContext = path.contains(QLatin1String("Context"));
        if (name == QLatin1String("Name") && path.size() == 2) p.insert(QStringLiteral("name"), value);
        else if (name == QLatin1String("IsDefault")) p.insert(QStringLiteral("isDefault"), value == QLatin1String("true"));
        else if (name == QLatin1String("SubscriberID")) p.insert(QStringLiteral("subscriberId"), value);
        else if (name == QLatin1String("SimIccID")) p.insert(QStringLiteral("iccid"), value);
        else if (name == QLatin1String("ConnectionMode")) p.insert(QStringLiteral("connectionMode"), value);
        else if (inContext && name == QLatin1String("AccessString")) p.insert(QStringLiteral("apn"), value);
        else if (inContext && name == QLatin1String("UserName")) p.insert(QStringLiteral("username"), value);
        else if (inContext && name == QLatin1String("Password")) p.insert(QStringLiteral("password"), value); // kept on update
        else if (inContext && name == QLatin1String("AuthProtocol")) p.insert(QStringLiteral("auth"), value);
        else if (inContext && name == QLatin1String("IPType")) p.insert(QStringLiteral("ipTypeRaw"), value);
    }
    // auto: connect whenever possible; auto-home: not when roaming; manual.
    const QString mode = p.take(QStringLiteral("connectionMode")).toString();
    p.insert(QStringLiteral("autoconnect"), mode.startsWith(QLatin1String("auto")));
    p.insert(QStringLiteral("homeOnly"), mode == QLatin1String("auto-home"));
    const QString ip = p.take(QStringLiteral("ipTypeRaw")).toString().toLower();
    p.insert(QStringLiteral("ipType"), ip == QLatin1String("ipv4") ? QStringLiteral("ipv4")
                                     : ip == QLatin1String("ipv6") ? QStringLiteral("ipv6") : QStringLiteral("ipv4v6"));
    if (!p.contains(QStringLiteral("apn"))) p.insert(QStringLiteral("apn"), QString());
    if (!p.contains(QStringLiteral("username"))) p.insert(QStringLiteral("username"), QString());
    return p;
}

QString profileXml(const QVariantMap &profile, const QString &subscriberId, const QString &iccid)
{
    const QString user = profile.value(QStringLiteral("username")).toString();
    const QString password = profile.value(QStringLiteral("password")).toString();
    const bool autoconnect = profile.value(QStringLiteral("autoconnect")).toBool();
    const bool homeOnly = profile.value(QStringLiteral("homeOnly")).toBool();
    QString xml;
    QXmlStreamWriter w(&xml);
    w.writeStartDocument();
    // Schema v1: the elements in its order. IPType has no v1 element: the modem's default.
    w.writeDefaultNamespace(QStringLiteral("http://www.microsoft.com/networking/WWAN/profile/v1"));
    w.writeStartElement(QStringLiteral("MBNProfile"));
    w.writeTextElement(QStringLiteral("Name"), profile.value(QStringLiteral("name"), QStringLiteral("qmodem")).toString());
    w.writeTextElement(QStringLiteral("IsDefault"), QStringLiteral("false"));
    w.writeTextElement(QStringLiteral("ProfileCreationType"), QStringLiteral("UserProvisioned"));
    w.writeTextElement(QStringLiteral("SubscriberID"), subscriberId);
    w.writeTextElement(QStringLiteral("SimIccID"), iccid);
    w.writeTextElement(QStringLiteral("ConnectionMode"),
                       !autoconnect ? QStringLiteral("manual") : homeOnly ? QStringLiteral("auto-home") : QStringLiteral("auto"));
    w.writeStartElement(QStringLiteral("Context"));
    w.writeTextElement(QStringLiteral("AccessString"), profile.value(QStringLiteral("apn"), QStringLiteral("internet")).toString());
    if (!user.isEmpty()) {
        w.writeStartElement(QStringLiteral("UserLogonCred"));
        w.writeTextElement(QStringLiteral("UserName"), user);
        w.writeTextElement(QStringLiteral("Password"), password);
        w.writeEndElement();
    }
    w.writeTextElement(QStringLiteral("Compression"), QStringLiteral("DISABLE"));
    // Credentials need a protocol; CHAP is what most operators expect.
    w.writeTextElement(QStringLiteral("AuthProtocol"), user.isEmpty() ? QStringLiteral("NONE")
                                                                      : profile.value(QStringLiteral("auth"), QStringLiteral("CHAP")).toString());
    w.writeEndElement(); // Context
    w.writeEndElement(); // MBNProfile
    w.writeEndDocument();
    return xml;
}

namespace {
const QRegularExpression &modemProvisioned()
{
    static const QRegularExpression re(QStringLiteral("^!!##MBIMModemProvisionedContext(\\w*?)Profile##"));
    return re;
}
const QRegularExpression &guidName()
{
    static const QRegularExpression re(QStringLiteral("^\\{?[0-9A-Fa-f]{8}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{12}\\}?$"));
    return re;
}
} // namespace

QString profileLabel(const QString &name)
{
    const auto m = modemProvisioned().match(name);
    if (m.hasMatch()) return QStringLiteral("Modem · %1").arg(m.captured(1).isEmpty() ? QStringLiteral("default") : m.captured(1));
    if (guidName().match(name).hasMatch()) return QStringLiteral("Windows · provisioned");
    return name;
}

bool provisionedProfile(const QString &name)
{
    return modemProvisioned().match(name).hasMatch() || guidName().match(name).hasMatch();
}

QPair<int, QString> deviceState(const Status &s)
{
    if (!s.service || !s.hasInterface) return { 0, QStringLiteral("no modem") };
    if (!s.radioOn) return { 20, QStringLiteral("radio off") };
    if (s.readyState != MBN_READY_STATE_INITIALIZED) return { 20, readyText(s.readyState) };
    switch (s.activation) {
    case Activated: return { 100, QStringLiteral("connected") };
    case Activating: return { 40, QStringLiteral("connecting") };
    case Deactivating: return { 110, QStringLiteral("disconnecting") };
    default: break;
    }
    if (s.registerState == MBN_REGISTER_STATE_DENIED) return { 20, QStringLiteral("registration denied") };
    if (s.registerState == MBN_REGISTER_STATE_SEARCHING) return { 30, QStringLiteral("searching") };
    const bool registered = s.registerState == MBN_REGISTER_STATE_HOME || s.registerState == MBN_REGISTER_STATE_ROAMING
        || s.registerState == MBN_REGISTER_STATE_PARTNER;
    return { 30, registered ? QStringLiteral("disconnected") : QStringLiteral("not registered") };
}

QString registrationText(int registerState)
{
    switch (registerState) {
    case MBN_REGISTER_STATE_DEREGISTERED: return QStringLiteral("deregistered");
    case MBN_REGISTER_STATE_SEARCHING: return QStringLiteral("searching");
    case MBN_REGISTER_STATE_HOME: return QStringLiteral("registered (home)");
    case MBN_REGISTER_STATE_ROAMING: return QStringLiteral("registered (roaming)");
    case MBN_REGISTER_STATE_PARTNER: return QStringLiteral("registered (partner)");
    case MBN_REGISTER_STATE_DENIED: return QStringLiteral("registration denied");
    default: return QStringLiteral("unknown");
    }
}

int signalPercent(int signal)
{
    return signal < 0 ? -1 : qBound(0, signal * 100 / 31, 100);
}

QString connectHint(const QString &error, const Status &s)
{
    const bool invalidState = error.contains(QLatin1String("0x8007139f"), Qt::CaseInsensitive);
    const bool roaming = s.registerState == MBN_REGISTER_STATE_ROAMING || s.registerState == MBN_REGISTER_STATE_PARTNER;
    if (!invalidState || !roaming) return error;
    return QStringLiteral("Windows refused to connect while the modem is roaming. Its roaming control is probably "
                          "\"Home carrier only\" (netsh mbn show dataroamcontrol): allow roaming in Settings > Network & "
                          "internet > Cellular > Roaming options, if the SIM's roaming costs allow it. (%1)").arg(error);
}

} // namespace WinMbn

#endif // Q_OS_WIN
