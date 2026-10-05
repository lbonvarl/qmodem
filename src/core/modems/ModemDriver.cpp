#include "modems/ModemDriver.h"

#include "at/AtParse.h"
#include "ec25/Ec25Parsers.h"
#include "ec25/Ec25Tables.h"
#include "modems/GenericDriver.h"
#include "modems/CinterionEls61Driver.h"
#include "modems/QuectelEc25Driver.h"
#include "modems/SierraWp76Driver.h"
#include "modems/NordicNrf91Driver.h"

#include <QMap>

namespace P = Ec25Parsers;
namespace T = Ec25Tables;

ModemDriver::ModemDriver(const ModemProfile &profile)
    : m_profile(profile)
{
}

ModemDriver::~ModemDriver() = default;

QString ModemDriver::setting(const QString &key, const QString &fallback) const
{
    const QVariant v = m_profile.settings.value(key);
    return v.isValid() ? v.toString() : fallback;
}

QStringList ModemDriver::actionCommands(const QString &action, const QVariantMap &args, const ModemState &) const
{
    // Plain 3GPP actions every modem supports.
    if (action == QLatin1String("cfun")) return { QStringLiteral("AT+CFUN=%1").arg(args.value(QStringLiteral("value")).toInt()) };
    if (action == QLatin1String("reboot")) return { QStringLiteral("AT+CFUN=1,1") };
    return {};
}

std::unique_ptr<ModemDriver> createModemDriver(const ModemProfile &profile)
{
    if (profile.driver == QLatin1String("quectel-ec25")) return std::make_unique<QuectelEc25Driver>(profile);
    if (profile.driver == QLatin1String("sierra-wp76")) return std::make_unique<SierraWp76Driver>(profile);
    if (profile.driver == QLatin1String("nordic-nrf91")) return std::make_unique<NordicNrf91Driver>(profile);
    if (profile.driver == QLatin1String("cinterion-els61")) return std::make_unique<CinterionEls61Driver>(profile);
    return std::make_unique<GenericDriver>(profile);
}

namespace Common3gpp {

DriverStep ati()
{
    return { QStringLiteral("ATI"), [](const AtResult &r, ModemState &s) {
                 if (!r.ok()) return;
                 // Two shapes: Quectel prints manufacturer, model and
                 // "Revision: …" on separate lines; Sierra prints
                 // "Manufacturer: …", "Model: …", "IMEI: …", "FSN: …".
                 bool keyed = false;
                 static const QList<QPair<QString, QString>> keys = {
                     { QStringLiteral("Manufacturer:"), QStringLiteral("manufacturer") },
                     { QStringLiteral("Model:"), QStringLiteral("model") },
                     { QStringLiteral("Revision:"), QStringLiteral("revision") },
                     { QStringLiteral("IMEI SV:"), QStringLiteral("imeiSv") },
                     { QStringLiteral("IMEI:"), QStringLiteral("imei") },
                     { QStringLiteral("FSN:"), QStringLiteral("fsn") },
                 };
                 for (const QString &l : r.lines) {
                     for (const auto &k : keys) {
                         if (l.startsWith(k.first, Qt::CaseInsensitive)) {
                             s.identity.insert(k.second, l.mid(k.first.size()).trimmed());
                             if (k.second != QLatin1String("revision")) keyed = true;
                             break;
                         }
                     }
                 }
                 if (!keyed) {
                     const QVariantMap m = P::ati(r.lines);
                     for (auto it = m.cbegin(); it != m.cend(); ++it) s.identity.insert(it.key(), it.value());
                 }
                 s.identity.insert(QStringLiteral("atiText"), r.lines.join(u'\n'));
             } };
}

DriverStep cgsn()
{
    return { QStringLiteral("AT+CGSN"), [](const AtResult &r, ModemState &s) {
                 if (r.ok()) s.identity.insert(QStringLiteral("imei"), P::firstPlainLine(r.lines));
             } };
}

DriverStep cpin()
{
    return { QStringLiteral("AT+CPIN?"), [](const AtResult &r, ModemState &s) {
                 QString state;
                 if (r.ok()) state = P::cpin(r.lines);
                 else if (r.status == AtResult::Status::CmeError) state = r.errorText;
                 else return;
                 s.sim.insert(QStringLiteral("state"), state);
                 s.sim.insert(QStringLiteral("ready"), state == QLatin1String("READY"));
             } };
}

DriverStep cimi()
{
    return { QStringLiteral("AT+CIMI"), [](const AtResult &r, ModemState &s) {
                 if (!r.ok()) return;
                 const QString imsi = P::firstPlainLine(r.lines);
                 s.sim.insert(QStringLiteral("imsi"), imsi);
                 if (imsi.size() >= 5) s.sim.insert(QStringLiteral("homeMcc"), imsi.left(3));
             } };
}

DriverStep cnum()
{
    return { QStringLiteral("AT+CNUM"), [](const AtResult &r, ModemState &s) {
                 if (r.ok()) s.sim.insert(QStringLiteral("msisdn"), P::cnum(r.lines));
             } };
}

DriverStep csca()
{
    return { QStringLiteral("AT+CSCA?"), [](const AtResult &r, ModemState &s) {
                 if (r.ok()) s.sim.insert(QStringLiteral("smsc"), P::csca(r.lines));
             } };
}

DriverStep clck()
{
    return { QStringLiteral("AT+CLCK=\"SC\",2"), [](const AtResult &r, ModemState &s) {
                 if (r.ok()) s.sim.insert(QStringLiteral("pinLocked"), P::clckLocked(r.lines));
             }, 5000 };
}

DriverStep cfun()
{
    return { QStringLiteral("AT+CFUN?"), [](const AtResult &r, ModemState &s) {
                 if (!r.ok()) return;
                 const int v = P::cfun(r.lines);
                 s.network.insert(QStringLiteral("cfun"), v);
                 s.network.insert(QStringLiteral("cfunText"), T::cfunText(v));
             } };
}

DriverStep creg(const QString &command, const QString &prefix, const QString &key)
{
    return { command, [prefix, key](const AtResult &r, ModemState &s) {
                 if (!r.ok()) return;
                 for (const QString &l : r.lines) {
                     if (AtParse::prefixOf(l) != prefix) continue;
                     s.network.insert(key, P::creg(l, true));
                     break;
                 }
                 const QVariantMap eps = s.network.value(QStringLiteral("eps")).toMap();
                 const QVariantMap ps = s.network.value(QStringLiteral("ps")).toMap();
                 s.network.insert(QStringLiteral("registered"),
                                  eps.value(QStringLiteral("registered")).toBool() || ps.value(QStringLiteral("registered")).toBool());
                 s.network.insert(QStringLiteral("roaming"),
                                  eps.value(QStringLiteral("roaming")).toBool() || ps.value(QStringLiteral("roaming")).toBool());
             } };
}

QList<DriverStep> registration()
{
    return { creg(QStringLiteral("AT+CEREG?"), QStringLiteral("+CEREG"), QStringLiteral("eps")),
             creg(QStringLiteral("AT+CGREG?"), QStringLiteral("+CGREG"), QStringLiteral("ps")),
             creg(QStringLiteral("AT+CREG?"), QStringLiteral("+CREG"), QStringLiteral("cs")) };
}

DriverStep cops()
{
    return { QStringLiteral("AT+COPS?"), [](const AtResult &r, ModemState &s) {
                 if (!r.ok()) return;
                 const QVariantMap c = P::cops(r.lines);
                 s.network.insert(QStringLiteral("cops"), c);
                 s.network.insert(QStringLiteral("operator"), c.value(QStringLiteral("oper")));
             }, 10000 };
}

DriverStep csqSignal()
{
    return { QStringLiteral("AT+CSQ"), [](const AtResult &r, ModemState &s) {
                 if (!r.ok()) return;
                 const QVariantMap c = P::csq(r.lines);
                 QVariantMap sig;
                 sig.insert(QStringLiteral("sysmode"), s.network.value(QStringLiteral("cops")).toMap().value(QStringLiteral("actText")));
                 if (c.contains(QStringLiteral("rssiDbm"))) sig.insert(QStringLiteral("rssi"), c.value(QStringLiteral("rssiDbm")));
                 s.signal = sig;
                 s.signalSampled = true;
             } };
}

DriverStep cclk()
{
    return { QStringLiteral("AT+CCLK?"), [](const AtResult &r, ModemState &s) {
                 if (r.ok()) s.health.insert(QStringLiteral("clock"), P::cclk(r.lines));
             } };
}

QList<DriverStep> packet()
{
    return {
        { QStringLiteral("AT+CGDCONT?"), [](const AtResult &r, ModemState &s) {
              if (r.ok()) s.packet.insert(QStringLiteral("_cgdcont"), P::cgdcont(r.lines));
          } },
        { QStringLiteral("AT+CGACT?"), [](const AtResult &r, ModemState &s) {
              if (r.ok()) s.packet.insert(QStringLiteral("_cgact"), P::cgact(r.lines));
          } },
        { QStringLiteral("AT+CGPADDR"), [](const AtResult &r, ModemState &s) {
              if (r.ok()) s.packet.insert(QStringLiteral("_cgpaddr"), P::cgpaddr(r.lines));
          } },
        { QStringLiteral("AT+CGCONTRDP"), [](const AtResult &r, ModemState &s) {
              s.packet.insert(QStringLiteral("_cgcontrdp"), r.ok() ? P::cgcontrdp(r.lines) : QVariantList());
          } },
    };
}

QVariantList mergeContexts(const QVariantMap &packet)
{
    QMap<int, QVariantMap> byCid;
    for (const QVariant &v : packet.value(QStringLiteral("_cgdcont")).toList()) {
        const QVariantMap m = v.toMap();
        byCid[m.value(QStringLiteral("cid")).toInt()].insert(m);
    }
    for (const QVariant &v : packet.value(QStringLiteral("_cgact")).toList()) {
        const QVariantMap m = v.toMap();
        byCid[m.value(QStringLiteral("cid")).toInt()].insert(QStringLiteral("active"), m.value(QStringLiteral("active")));
    }
    for (const QVariant &v : packet.value(QStringLiteral("_cgpaddr")).toList()) {
        const QVariantMap m = v.toMap();
        byCid[m.value(QStringLiteral("cid")).toInt()].insert(QStringLiteral("addresses"), m.value(QStringLiteral("addresses")));
    }
    for (const QVariant &v : packet.value(QStringLiteral("_cgcontrdp")).toList()) {
        const QVariantMap m = v.toMap();
        byCid[m.value(QStringLiteral("cid")).toInt()].insert(QStringLiteral("dynamic"), m);
    }
    QVariantList contexts;
    for (auto it = byCid.begin(); it != byCid.end(); ++it) {
        it->insert(QStringLiteral("cid"), it.key());
        contexts << *it;
    }
    return contexts;
}

} // namespace Common3gpp
