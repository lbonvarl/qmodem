#include "system/NetworkManagerClient.h"

#include "system/Process.h"

#include <QRegularExpression>

#include <QTimer>

#include <memory>

namespace {

const QString kNmcli = QStringLiteral("nmcli");

QString yesNo(bool v)
{
    return v ? QStringLiteral("yes") : QStringLiteral("no");
}

#ifndef Q_OS_WIN
int stateCode(const QString &text)
{
    // "100 (connected)"
    return text.section(u' ', 0, 0).toInt();
}

QString stateName(const QString &text)
{
    static const QRegularExpression re(QStringLiteral("\\(([^)]*)\\)"));
    const auto m = re.match(text);
    return m.hasMatch() ? m.captured(1) : text;
}
#endif

} // namespace

NetworkManagerClient::NetworkManagerClient(QObject *parent)
    : QObject(parent)
{
}

QStringList NetworkManagerClient::splitTerse(const QString &line)
{
    QStringList out;
    QString cur;
    for (int i = 0; i < line.size(); ++i) {
        const QChar c = line.at(i);
        if (c == u'\\' && i + 1 < line.size()) {
            cur += line.at(++i);
            continue;
        }
        if (c == u':') {
            out << cur;
            cur.clear();
            continue;
        }
        cur += c;
    }
    out << cur;
    return out;
}

QVariantMap NetworkManagerClient::parseKeyValues(const QByteArray &out)
{
    // "-t -f a,b show X" prints "key:value" per line; repeated keys such as
    // IP4.ADDRESS[1], IP4.ADDRESS[2] are collected into lists.
    QVariantMap m;
    const QStringList lines = QString::fromUtf8(out).split(u'\n', Qt::SkipEmptyParts);
    for (const QString &l : lines) {
        const int colon = l.indexOf(u':');
        if (colon <= 0) continue;
        QString key = l.left(colon);
        const QString value = l.mid(colon + 1).replace(QStringLiteral("\\:"), QStringLiteral(":"));
        const int bracket = key.indexOf(u'[');
        if (bracket > 0) {
            key = key.left(bracket);
            QStringList list = m.value(key).toStringList();
            if (!value.isEmpty()) list << value;
            m.insert(key, list);
        } else {
            m.insert(key, value);
        }
    }
    return m;
}

QStringList NetworkManagerClient::profileArgs(const QVariantMap &p, bool creating)
{
    QStringList args;
    auto has = [&p](const char *k) { return p.contains(QString::fromLatin1(k)); };
    auto str = [&p](const char *k) { return p.value(QString::fromLatin1(k)).toString(); };

    if (has("name") && !creating) args << QStringLiteral("connection.id") << str("name");
    if (has("apn")) args << QStringLiteral("gsm.apn") << str("apn");
    if (has("username")) args << QStringLiteral("gsm.username") << str("username");
    if (has("password") && !str("password").isEmpty()) args << QStringLiteral("gsm.password") << str("password");
    if (has("homeOnly")) args << QStringLiteral("gsm.home-only") << yesNo(p.value(QStringLiteral("homeOnly")).toBool());
    if (has("autoconnect"))
        args << QStringLiteral("connection.autoconnect") << yesNo(p.value(QStringLiteral("autoconnect")).toBool());
    if (has("ipType")) {
        const QString t = str("ipType");
        args << QStringLiteral("ipv4.method") << (t == QLatin1String("ipv6") ? QStringLiteral("disabled") : QStringLiteral("auto"));
        args << QStringLiteral("ipv6.method") << (t == QLatin1String("ipv4") ? QStringLiteral("disabled") : QStringLiteral("auto"));
    }
    if (has("routeMetric")) {
        const QString metric = QString::number(p.value(QStringLiteral("routeMetric")).toInt());
        args << QStringLiteral("ipv4.route-metric") << metric << QStringLiteral("ipv6.route-metric") << metric;
    }
    return args;
}

void NetworkManagerClient::setBusy(int delta)
{
    const bool before = busy();
    m_busy = qMax(0, m_busy + delta);
    if (before != busy()) emit busyChanged();
}

QStringList NetworkManagerClient::createArgs(const QVariantMap &profile)
{
    QStringList args = { QStringLiteral("connection"), QStringLiteral("add"), QStringLiteral("type"), QStringLiteral("gsm"),
                         QStringLiteral("ifname"), QStringLiteral("*"),
                         QStringLiteral("con-name"), profile.value(QStringLiteral("name"), QStringLiteral("qmodem")).toString() };
    QVariantMap p = profile;
    if (!p.contains(QStringLiteral("apn"))) p.insert(QStringLiteral("apn"), QStringLiteral("internet"));
    args << profileArgs(p, true);
    return args;
}

#ifdef Q_OS_WIN

void NetworkManagerClient::refresh()
{
    if (m_refreshing) return;
    m_refreshing = true;
    const WinMbn::Status s = WinMbn::queryForUsbDevice(m_usbDevice);
    m_refreshing = false;
    m_available = s.service;
    m_wwanEnabled = s.hasInterface && s.radioOn;
    m_interfaceId = s.interfaceId;
    const auto [code, text] = WinMbn::deviceState(s);
    m_deviceStateCode = code;
    m_deviceState = text;
    const WinMbn::Adapter adapter = s.hasInterface ? WinMbn::adapter(s.interfaceId) : WinMbn::Adapter{};
    m_device = !s.hasInterface ? QString() : !adapter.name.isEmpty() ? adapter.name : s.model;
    const bool up = connected();
    m_activeConnection = up ? s.activeProfile : QString();
    m_ipInterface = up ? adapter.name : QString();
    m_ip4 = up ? adapter.ip4 : QStringList();
    m_ip6 = up ? adapter.ip6 : QStringList();
    m_gateway = up ? adapter.gateway : QString();
    m_dns = up ? adapter.dns : QStringList();
    m_profiles.clear();
    for (const QVariant &v : s.profiles) {
        const QVariantMap p = v.toMap();
        // Profiles for other SIMs (another eUICC profile) cannot connect: Windows hides them too.
        const QString iccid = p.value(QStringLiteral("iccid")).toString();
        if (!iccid.isEmpty() && !s.iccid.isEmpty() && iccid != s.iccid) continue;
        const QString name = p.value(QStringLiteral("name")).toString();
        const bool active = up && name == s.activeProfile;
        // Not the XML or credentials: they hold the SIM's identifiers and the password.
        m_profiles << QVariantMap{ { QStringLiteral("name"), name },
                                   { QStringLiteral("uuid"), name },
                                   // Shown in place of the name; the name stays the key.
                                   { QStringLiteral("label"), WinMbn::profileLabel(name) },
                                   { QStringLiteral("renamable"), !WinMbn::provisionedProfile(name) },
                                   { QStringLiteral("apn"), p.value(QStringLiteral("apn")) },
                                   { QStringLiteral("username"), p.value(QStringLiteral("username")) },
                                   { QStringLiteral("autoconnect"), p.value(QStringLiteral("autoconnect")) },
                                   { QStringLiteral("homeOnly"), p.value(QStringLiteral("homeOnly")) },
                                   { QStringLiteral("ipType"), p.value(QStringLiteral("ipType")) },
                                   { QStringLiteral("routeMetric"), -1 },
                                   { QStringLiteral("interfaceName"), QString() },
                                   { QStringLiteral("active"), active },
                                   { QStringLiteral("device"), active ? m_device : QString() } };
    }
    emit changed();
    // Queued, as on Linux where the answers come from nmcli later.
    QMetaObject::invokeMethod(this, &NetworkManagerClient::refreshed, Qt::QueuedConnection);
}

void NetworkManagerClient::finish(const QString &action, bool ok, const QString &error)
{
    setBusy(-1);
    m_lastError = ok ? QString() : error;
    emit actionFinished(action, ok, m_lastError);
    refresh();
}

void NetworkManagerClient::waitFor(const QString &action, std::function<int(const WinMbn::Status &)> verdict, int timeoutMs)
{
    auto *timer = new QTimer(this);
    auto elapsed = std::make_shared<int>(0);
    timer->setInterval(1000);
    connect(timer, &QTimer::timeout, this, [this, timer, elapsed, action, verdict, timeoutMs, id = m_interfaceId] {
        *elapsed += timer->interval();
        const WinMbn::Status s = WinMbn::query(id);
        const int v = s.hasInterface ? verdict(s) : -1;
        if (v == 0 && *elapsed < timeoutMs) return;
        timer->stop();
        timer->deleteLater();
        finish(action, v > 0, v < 0 ? WinMbn::deviceState(s).second : QStringLiteral("timed out"));
    });
    timer->start();
}

// Windows profiles carry the SIM they are for: create and update need it ready.
void NetworkManagerClient::createProfile(const QVariantMap &profile)
{
    setBusy(+1);
    const WinMbn::Status s = WinMbn::queryForUsbDevice(m_usbDevice);
    QString error = s.iccid.isEmpty() ? QStringLiteral("no SIM is ready for a profile") : QString();
    QVariantMap p = profile;
    if (!p.contains(QStringLiteral("apn"))) p.insert(QStringLiteral("apn"), QStringLiteral("internet"));
    const bool ok = error.isEmpty() && WinMbn::createProfile(WinMbn::profileXml(p, s.subscriberId, s.iccid), &error);
    finish(QStringLiteral("create"), ok, error);
}

void NetworkManagerClient::updateProfile(const QString &uuid, const QVariantMap &profile)
{
    if (profile.isEmpty()) return;
    setBusy(+1);
    const WinMbn::Status s = WinMbn::queryForUsbDevice(m_usbDevice);
    QVariantMap current;
    for (const QVariant &v : s.profiles)
        if (v.toMap().value(QStringLiteral("name")).toString() == uuid) current = v.toMap();
    QString error = current.isEmpty() ? QStringLiteral("no profile %1").arg(uuid) : QString();
    QVariantMap merged = current;
    for (auto it = profile.cbegin(); it != profile.cend(); ++it)
        if (it.key() != QLatin1String("password") || !it.value().toString().isEmpty()) merged.insert(it.key(), it.value());
    const QString subscriber = current.value(QStringLiteral("subscriberId"), s.subscriberId).toString();
    const QString iccid = current.value(QStringLiteral("iccid"), s.iccid).toString();
    const QString name = merged.value(QStringLiteral("name")).toString();
    bool ok = false;
    if (error.isEmpty() && name != uuid) {
        // The name is the profile's key: a rename is a new profile in place of the old.
        ok = WinMbn::createProfile(WinMbn::profileXml(merged, subscriber, iccid), &error)
            && WinMbn::deleteProfile(s.interfaceId, uuid, &error);
    } else if (error.isEmpty()) {
        ok = WinMbn::updateProfile(s.interfaceId, uuid, WinMbn::profileXml(merged, subscriber, iccid), &error);
    }
    finish(QStringLiteral("update"), ok, error);
}

void NetworkManagerClient::deleteProfile(const QString &uuid)
{
    setBusy(+1);
    QString error;
    const bool ok = WinMbn::deleteProfile(m_interfaceId, uuid, &error);
    finish(QStringLiteral("delete"), ok, error);
}

bool NetworkManagerClient::interfaceMismatch(const QString &profileInterface, const QString &device)
{
    return !profileInterface.isEmpty() && !device.isEmpty() && profileInterface != device;
}

void NetworkManagerClient::unpinProfile(const QString &uuid)
{
    Q_UNUSED(uuid); // Windows profiles are not bound to an interface name
    emit actionFinished(QStringLiteral("unpin"), true, QString());
}

void NetworkManagerClient::connectProfile(const QString &uuid)
{
    setBusy(+1);
    if (m_interfaceId.isEmpty()) {
        finish(QStringLiteral("connect"), false, QStringLiteral("no mobile broadband modem"));
        return;
    }
    const WinMbn::Status status = WinMbn::query(m_interfaceId);
    if (status.hasInterface && !status.radioOn) {
        finish(QStringLiteral("connect"), false, QStringLiteral("Windows reports the mobile broadband radio is off"));
        return;
    }
    QString error;
    if (!WinMbn::connectProfile(m_interfaceId, uuid, &error)) {
        finish(QStringLiteral("connect"), false, WinMbn::connectHint(error, status));
        return;
    }
    // Activating, then activated; deactivated after it tried (or after 15 s) is a failure.
    auto tried = std::make_shared<bool>(false);
    auto polls = std::make_shared<int>(0);
    waitFor(QStringLiteral("connect"), [tried, polls](const WinMbn::Status &s) {
        ++*polls;
        if (s.activation == WinMbn::Activated) return 1;
        if (s.activation == WinMbn::Activating) *tried = true;
        return (*tried || *polls >= 15) && s.activation == WinMbn::Deactivated ? -1 : 0;
    }, 90000);
}

void NetworkManagerClient::disconnectDevice()
{
    if (m_interfaceId.isEmpty()) return;
    setBusy(+1);
    QString error;
    if (!WinMbn::disconnect(m_interfaceId, &error)) {
        finish(QStringLiteral("disconnect"), false, error);
        return;
    }
    waitFor(QStringLiteral("disconnect"), [](const WinMbn::Status &s) {
        return s.activation == WinMbn::Deactivated || s.activation == WinMbn::None ? 1 : 0;
    }, 30000);
}

void NetworkManagerClient::setWwanEnabled(bool enabled)
{
    setBusy(+1);
    QString error;
    if (m_interfaceId.isEmpty() || !WinMbn::setRadio(m_interfaceId, enabled, &error)) {
        finish(QStringLiteral("wwan"), false, m_interfaceId.isEmpty() ? QStringLiteral("no mobile broadband modem") : error);
        return;
    }
    waitFor(QStringLiteral("wwan"), [enabled](const WinMbn::Status &s) { return s.radioOn == enabled ? 1 : 0; }, 15000);
}

#else

void NetworkManagerClient::refresh()
{
    if (m_refreshing) return;
    if (!Process::exists(kNmcli)) {
        m_available = false;
        emit changed();
        // Queued, like the nmcli answers: callers connect and enter their loop first.
        QMetaObject::invokeMethod(this, &NetworkManagerClient::refreshed, Qt::QueuedConnection);
        return;
    }
    m_refreshing = true;
    Process::run(this, kNmcli, { QStringLiteral("-t"), QStringLiteral("-f"), QStringLiteral("RUNNING,WWAN"), QStringLiteral("general") },
                 [this](const ProcessResult &r) {
        const QStringList f = splitTerse(QString::fromUtf8(r.out).trimmed());
        m_available = r.ok() && f.value(0) == QLatin1String("running");
        m_wwanEnabled = f.value(1) == QLatin1String("enabled");
        if (!m_available) {
            m_refreshing = false;
            emit changed();
            emit refreshed();
            return;
        }
        Process::run(this, kNmcli, { QStringLiteral("-t"), QStringLiteral("-f"), QStringLiteral("DEVICE,TYPE,STATE,CONNECTION"), QStringLiteral("device") },
                     [this](const ProcessResult &r) {
            m_device.clear();
            for (const QString &l : QString::fromUtf8(r.out).split(u'\n', Qt::SkipEmptyParts)) {
                const QStringList f = splitTerse(l);
                if (f.value(1) == QLatin1String("gsm")) { m_device = f.value(0); break; }
            }
            auto listProfiles = [this]() {
                Process::run(this, kNmcli, { QStringLiteral("-t"), QStringLiteral("-f"), QStringLiteral("NAME,UUID,TYPE,AUTOCONNECT,ACTIVE,DEVICE"), QStringLiteral("connection"), QStringLiteral("show") },
                             [this](const ProcessResult &r) {
                    QStringList uuids;
                    QVariantList base;
                    for (const QString &l : QString::fromUtf8(r.out).split(u'\n', Qt::SkipEmptyParts)) {
                        const QStringList f = splitTerse(l);
                        if (f.value(2) != QLatin1String("gsm")) continue;
                        uuids << f.value(1);
                        base << QVariantMap{ { QStringLiteral("name"), f.value(0) },
                                             { QStringLiteral("uuid"), f.value(1) },
                                             { QStringLiteral("autoconnect"), f.value(3) == QLatin1String("yes") },
                                             { QStringLiteral("active"), f.value(4) == QLatin1String("yes") },
                                             { QStringLiteral("device"), f.value(5) } };
                    }
                    m_profiles = base;
                    loadProfileDetails(uuids);
                });
            };
            if (m_device.isEmpty()) {
                m_deviceState = QStringLiteral("no modem");
                m_deviceStateCode = 0;
                m_activeConnection.clear();
                m_ipInterface.clear();
                m_ip4.clear(); m_ip6.clear(); m_dns.clear(); m_gateway.clear();
                listProfiles();
                return;
            }
            Process::run(this, kNmcli, { QStringLiteral("-t"), QStringLiteral("-f"),
                                         QStringLiteral("GENERAL.STATE,GENERAL.CONNECTION,GENERAL.IP-IFACE,IP4.ADDRESS,IP4.GATEWAY,IP4.DNS,IP6.ADDRESS,IP6.DNS"),
                                         QStringLiteral("device"), QStringLiteral("show"), m_device },
                         [this, listProfiles](const ProcessResult &r) {
                const QVariantMap kv = parseKeyValues(r.out);
                const QString state = kv.value(QStringLiteral("GENERAL.STATE")).toString();
                m_deviceStateCode = stateCode(state);
                m_deviceState = stateName(state);
                m_activeConnection = kv.value(QStringLiteral("GENERAL.CONNECTION")).toString();
                m_ipInterface = kv.value(QStringLiteral("GENERAL.IP-IFACE")).toString();
                m_ip4 = kv.value(QStringLiteral("IP4.ADDRESS")).toStringList();
                m_gateway = kv.value(QStringLiteral("IP4.GATEWAY")).toString();
                m_dns = kv.value(QStringLiteral("IP4.DNS")).toStringList() + kv.value(QStringLiteral("IP6.DNS")).toStringList();
                m_ip6 = kv.value(QStringLiteral("IP6.ADDRESS")).toStringList();
                listProfiles();
            });
        });
    });
}

void NetworkManagerClient::loadProfileDetails(const QStringList &uuids)
{
    if (uuids.isEmpty()) {
        m_refreshing = false;
        emit changed();
        emit refreshed();
        return;
    }
    auto remaining = std::make_shared<int>(int(uuids.size()));
    for (const QString &uuid : uuids) {
        Process::run(this, kNmcli, { QStringLiteral("-t"), QStringLiteral("-f"),
                                     QStringLiteral("connection.interface-name,gsm.apn,gsm.username,gsm.home-only,ipv4.method,ipv4.route-metric,ipv6.method"),
                                     QStringLiteral("connection"), QStringLiteral("show"), QStringLiteral("uuid"), uuid },
                     [this, uuid, remaining](const ProcessResult &r) {
            const QVariantMap kv = parseKeyValues(r.out);
            for (QVariant &v : m_profiles) {
                QVariantMap p = v.toMap();
                if (p.value(QStringLiteral("uuid")).toString() != uuid) continue;
                p.insert(QStringLiteral("interfaceName"), kv.value(QStringLiteral("connection.interface-name")));
                p.insert(QStringLiteral("apn"), kv.value(QStringLiteral("gsm.apn")));
                p.insert(QStringLiteral("username"), kv.value(QStringLiteral("gsm.username")));
                p.insert(QStringLiteral("homeOnly"), kv.value(QStringLiteral("gsm.home-only")).toString() == QLatin1String("yes"));
                const bool v4 = kv.value(QStringLiteral("ipv4.method")).toString() != QLatin1String("disabled");
                const QString m6 = kv.value(QStringLiteral("ipv6.method")).toString();
                const bool v6 = m6 != QLatin1String("disabled") && m6 != QLatin1String("ignore");
                p.insert(QStringLiteral("ipType"), v4 && v6 ? QStringLiteral("ipv4v6") : (v6 ? QStringLiteral("ipv6") : QStringLiteral("ipv4")));
                bool ok = false;
                const int metric = kv.value(QStringLiteral("ipv4.route-metric")).toString().toInt(&ok);
                p.insert(QStringLiteral("routeMetric"), ok ? metric : -1);
                v = p;
            }
            if (--*remaining == 0) {
                m_refreshing = false;
                emit changed();
                emit refreshed();
            }
        });
    }
}

void NetworkManagerClient::runAction(const QString &action, const QStringList &args, int timeoutMs)
{
    setBusy(+1);
    Process::run(this, kNmcli, args, [this, action](const ProcessResult &r) {
        setBusy(-1);
        m_lastError = r.ok() ? QString() : r.errorText();
        emit actionFinished(action, r.ok(), m_lastError);
        refresh();
    }, timeoutMs);
}

void NetworkManagerClient::createProfile(const QVariantMap &profile)
{
    runAction(QStringLiteral("create"), createArgs(profile));
}

bool NetworkManagerClient::interfaceMismatch(const QString &profileInterface, const QString &device)
{
    return !profileInterface.isEmpty() && !device.isEmpty() && profileInterface != device;
}

void NetworkManagerClient::unpinProfile(const QString &uuid)
{
    runAction(QStringLiteral("unpin"), { QStringLiteral("connection"), QStringLiteral("modify"), QStringLiteral("uuid"), uuid,
                                         QStringLiteral("connection.interface-name"), QString() });
}

void NetworkManagerClient::updateProfile(const QString &uuid, const QVariantMap &profile)
{
    QStringList args = { QStringLiteral("connection"), QStringLiteral("modify"), QStringLiteral("uuid"), uuid };
    const QStringList changes = profileArgs(profile, false);
    if (changes.isEmpty()) return;
    runAction(QStringLiteral("update"), args + changes);
}

void NetworkManagerClient::deleteProfile(const QString &uuid)
{
    runAction(QStringLiteral("delete"), { QStringLiteral("connection"), QStringLiteral("delete"), QStringLiteral("uuid"), uuid });
}

void NetworkManagerClient::connectProfile(const QString &uuid)
{
    runAction(QStringLiteral("connect"),
              { QStringLiteral("--wait"), QStringLiteral("90"), QStringLiteral("connection"), QStringLiteral("up"), QStringLiteral("uuid"), uuid },
              100000);
}

void NetworkManagerClient::disconnectDevice()
{
    if (m_device.isEmpty()) return;
    runAction(QStringLiteral("disconnect"), { QStringLiteral("device"), QStringLiteral("disconnect"), m_device });
}

void NetworkManagerClient::setWwanEnabled(bool enabled)
{
    runAction(QStringLiteral("wwan"), { QStringLiteral("radio"), QStringLiteral("wwan"), enabled ? QStringLiteral("on") : QStringLiteral("off") });
}

#endif // Q_OS_WIN
