#include "nordic/NordicParsers.h"

#include "at/AtParse.h"
#include "ec25/Ec25Tables.h"

#include <QDateTime>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>

namespace NordicParsers {
namespace {
void integer(QVariantMap &m, const QString &key, const QString &value, int base = 10)
{
    bool ok = false;
    const qlonglong v = value.toLongLong(&ok, base);
    if (ok) m.insert(key, v);
}

void level(QVariantMap &m, const QString &key, const QString &value, int max, double offset, double scale = 1)
{
    bool ok = false;
    const int v = value.toInt(&ok);
    if (ok && v >= 0 && v <= max) m.insert(key, offset + v * scale);
}

// RSRP and RSRQ indexes to the lower bound of their 3GPP range, extended ranges
// included (RSRP -17..97, RSRQ -30..46), as Nordic's modem_info macros convert them.
void rsrp(QVariantMap &m, const QString &key, const QString &value)
{
    bool ok = false;
    const int v = value.toInt(&ok);
    if (ok && v >= -17 && v <= 97) m.insert(key, v <= 0 ? v - 140 : v - 141);
}

void rsrq(QVariantMap &m, const QString &key, const QString &value)
{
    bool ok = false;
    const int v = value.toInt(&ok);
    if (ok && v >= -30 && v <= 46) m.insert(key, v < 0 ? v * .5 - 19.5 : v * .5 - 20);
}

void location(QVariantMap &m, const QString &ci, const QString &plmn, const QString &tac,
              const QString &earfcn, const QString &pci)
{
    integer(m, QStringLiteral("ci"), ci, 16);
    if (m.contains(QStringLiteral("ci"))) {
        m.insert(QStringLiteral("ciHex"), ci.toUpper());
        const qulonglong id = m.value(QStringLiteral("ci")).toULongLong();
        m.insert(QStringLiteral("enbId"), id >> 8);
        m.insert(QStringLiteral("sector"), id & 255);
    }
    integer(m, QStringLiteral("tac"), tac, 16);
    if (m.contains(QStringLiteral("tac"))) m.insert(QStringLiteral("tacHex"), tac.toUpper());
    if (QRegularExpression(QStringLiteral("^\\d{5,6}$")).match(plmn).hasMatch()) {
        m.insert(QStringLiteral("plmn"), plmn);
        integer(m, QStringLiteral("mcc"), plmn.left(3));
        integer(m, QStringLiteral("mnc"), plmn.mid(3));
    }
    integer(m, QStringLiteral("earfcn"), earfcn);
    integer(m, QStringLiteral("pci"), pci);
    if (m.contains(QStringLiteral("earfcn"))) {
        const int channel = m.value(QStringLiteral("earfcn")).toInt();
        if (const auto *b = Ec25Tables::lteBandForEarfcn(channel)) {
            m.insert(QStringLiteral("band"), b->band);
            m.insert(QStringLiteral("duplex"), b->tdd ? QStringLiteral("TDD") : QStringLiteral("FDD"));
            m.insert(QStringLiteral("dlMHz"), Ec25Tables::lteDlFrequencyMHz(channel));
            m.insert(QStringLiteral("ulMHz"), Ec25Tables::lteUlFrequencyMHz(channel));
        }
    }
}
}

QVariantMap simStatus(const QStringList &lines)
{
    const auto f = AtParse::firstFields(lines, QStringLiteral("%XSIM"));
    if (f.isEmpty() || f.size() > 2) return {};
    bool stateOk = false, causeOk = true;
    const int state = f[0].toInt(&stateOk);
    const int cause = f.size() == 2 ? f[1].toInt(&causeOk) : 0;
    if (!stateOk || !causeOk || state < 0 || state > 1 || cause < 0 || cause > 12) return {};
    static const QStringList causes = {
        QString(), QStringLiteral("SIM PIN"), QStringLiteral("SIM PIN2"),
        QStringLiteral("SIM PUK"), QStringLiteral("SIM PUK2"),
        QStringLiteral("SIM PUK blocked"), QStringLiteral("SIM PUK2 blocked"),
        QStringLiteral("Personalization blocked"), QStringLiteral("IMEI lock blocked"),
        QStringLiteral("SIM card failure"), QStringLiteral("SIM card changed"),
        QStringLiteral("SIM profile changed"), QStringLiteral("GNSS enabled; SIM not initialized")
    };
    return { { QStringLiteral("initialized"), state == 1 }, { QStringLiteral("cause"), cause },
        { QStringLiteral("text"), cause ? causes[cause] : state ? QStringLiteral("Initialized") : QStringLiteral("Not initialized") } };
}

QVariantMap monitor(const QStringList &lines)
{
    const auto f = AtParse::firstFields(lines, QStringLiteral("%XMONITOR"));
    QVariantMap m;
    if (f.isEmpty()) return m;
    integer(m, QStringLiteral("stat"), f[0]);
    if (!m.contains(QStringLiteral("stat"))) return {};
    const int stat = m.value(QStringLiteral("stat")).toInt();
    m.insert(QStringLiteral("registered"), stat == 1 || stat == 5);
    m.insert(QStringLiteral("roaming"), stat == 5);
    m.insert(QStringLiteral("statText"), Ec25Tables::regStatusText(stat));
    QVariantMap serving, signal;
    if ((stat == 1 || stat == 5) && f.size() >= 12) {
        // Without a network name, +COPS keeps the operator (its numeric PLMN at least).
        if (const QString name = f[1].isEmpty() ? f[2] : f[1]; !name.isEmpty()) m.insert(QStringLiteral("operator"), name);
        location(serving, f[7], f[3], f[4], f[9], f[8]);
        const QString rat = f[5] == QLatin1String("9") ? QStringLiteral("NB-IoT")
                            : f[5] == QLatin1String("7") ? QStringLiteral("LTE-M") : Ec25Tables::actText(f[5].toInt());
        serving.insert(QStringLiteral("rat"), rat);
        integer(serving, QStringLiteral("band"), f[6]);
        level(serving, QStringLiteral("rsrp"), f[10], 97, -141);
        level(serving, QStringLiteral("sinr"), f[11], 49, -25);
        signal.insert(QStringLiteral("sysmode"), rat);
        for (const char *key : { "rsrp", "sinr" })
            if (serving.contains(QLatin1String(key))) signal.insert(QLatin1String(key), serving.value(QLatin1String(key)));
        if (f.size() >= 15) {
            m.insert(QStringLiteral("edrx"), f[12]);
            m.insert(QStringLiteral("activeTimeSeconds"), timerSeconds(f[13], false));
            m.insert(QStringLiteral("tauSeconds"), timerSeconds(f[14], true));
        }
    }
    m.insert(QStringLiteral("serving"), serving);
    m.insert(QStringLiteral("signal"), signal);
    return m;
}

QVariantMap cesq(const QStringList &lines)
{
    const auto f = AtParse::firstFields(lines, QStringLiteral("+CESQ"));
    QVariantMap m;
    if (f.size() != 6) return m;
    level(m, QStringLiteral("rsrq"), f[4], 34, -20, .5);
    level(m, QStringLiteral("rsrp"), f[5], 97, -141);
    return m;
}

QVariantMap coneval(const QStringList &lines)
{
    const auto f = AtParse::firstFields(lines, QStringLiteral("%CONEVAL"));
    // <result> 0 is a successful evaluation; the others (no cell, busy…) carry no values.
    if (f.size() < 12 || f[0] != QLatin1String("0")) return {};
    QVariantMap m;
    if (f[1] == QLatin1String("0") || f[1] == QLatin1String("1"))
        m.insert(QStringLiteral("state"), f[1] == QLatin1String("1") ? QStringLiteral("Connected") : QStringLiteral("Idle"));
    integer(m, QStringLiteral("energyEstimate"), f[2]);
    rsrp(m, QStringLiteral("rsrp"), f[3]);
    rsrq(m, QStringLiteral("rsrq"), f[4]);
    level(m, QStringLiteral("sinr"), f[5], 49, -25);
    location(m, f[6], f[7], {}, f[9], f[8]);
    integer(m, QStringLiteral("band"), f[10]);
    integer(m, QStringLiteral("ceLevel"), f.value(12));
    integer(m, QStringLiteral("pathLoss"), f.value(16));
    return m;
}

QVariantMap cells(const QStringList &lines)
{
    const auto f = AtParse::firstFields(lines, QStringLiteral("%NCELLMEAS"));
    QVariantMap m;
    if (f.isEmpty()) return m;
    integer(m, QStringLiteral("status"), f[0]);
    if (!m.contains(QStringLiteral("status"))) return {};
    QVariantList neighbours;
    if (m.value(QStringLiteral("status")).toInt() == 0 && f.size() >= 10) {
        QVariantMap serving;
        location(serving, f[1], f[2], f[3], f[5], f[6]);
        if (f[4] != QLatin1String("65535")) integer(serving, QStringLiteral("timingAdvance"), f[4]); // 65535: not valid
        rsrp(serving, QStringLiteral("rsrp"), f[7]);
        rsrq(serving, QStringLiteral("rsrq"), f[8]);
        m.insert(QStringLiteral("serving"), serving);
        // Search types 0..2: groups of five fields, optionally followed by TA timestamp.
        for (int i = 10; i + 4 < f.size(); i += 5) {
            QVariantMap n;
            location(n, {}, {}, {}, f[i], f[i + 1]);
            if (!n.contains(QStringLiteral("earfcn")) || !n.contains(QStringLiteral("pci"))) continue;
            n.insert(QStringLiteral("rat"), QStringLiteral("LTE"));
            n.insert(QStringLiteral("kind"), f[i] == f[5] ? QStringLiteral("intra") : QStringLiteral("inter"));
            rsrp(n, QStringLiteral("rsrp"), f[i + 2]);
            rsrq(n, QStringLiteral("rsrq"), f[i + 3]);
            integer(n, QStringLiteral("timeDiff"), f[i + 4]);
            neighbours << n;
        }
    }
    m.insert(QStringLiteral("neighbours"), neighbours);
    return m;
}

QVariantMap systemMode(const QStringList &lines)
{
    const auto f = AtParse::firstFields(lines, QStringLiteral("%XSYSTEMMODE"));
    if (f.size() != 4) return {};
    for (int i = 0; i < 4; ++i) {
        bool ok;
        const int v = f[i].toInt(&ok);
        if (!ok || v < 0 || v > (i == 3 ? 4 : 1)) return {};
    }
    QString mode = QStringLiteral("auto");
    if (f[0] == QLatin1String("1") && f[1] == QLatin1String("0")) mode = QStringLiteral("lte-m");
    else if (f[0] == QLatin1String("0") && f[1] == QLatin1String("1")) mode = QStringLiteral("nb-iot");
    else if (f[0] == QLatin1String("0") && f[1] == QLatin1String("0")) mode = QStringLiteral("gnss-only");
    else if (f[3] != QLatin1String("0")) mode = QStringLiteral("prefer-%1").arg(f[3]);
    return { { QStringLiteral("ratMode"), mode }, { QStringLiteral("lteM"), f[0] == QLatin1String("1") },
             { QStringLiteral("nbIot"), f[1] == QLatin1String("1") }, { QStringLiteral("gnssEnabled"), f[2] == QLatin1String("1") },
             { QStringLiteral("preference"), f[3].toInt() } };
}

QVariantList bandsFromMask(const QString &mask)
{
    QVariantList bands;
    if (mask.isEmpty() || !QRegularExpression(QStringLiteral("^[01]{1,88}$")).match(mask).hasMatch()) return bands;
    for (int bit = 0; bit < mask.size(); ++bit)
        if (mask.at(mask.size() - 1 - bit) == u'1') bands << bit + 1;
    return bands;
}

QString bandMask(const QVariantList &bands)
{
    QString mask(88, u'0');
    for (const QVariant &b : bands) {
        bool ok;
        const int n = b.toString().toInt(&ok);
        if (!ok || n < 1 || n > 88) return {};
        mask[88 - n] = u'1';
    }
    const int first = mask.indexOf(u'1');
    return first >= 0 ? mask.mid(first) : QString();
}

QVariantMap bandLock(const QStringList &lines, const QVariantList &supported)
{
    const auto f = AtParse::firstFields(lines, QStringLiteral("%XBANDLOCK"));
    // <permanent>,<runtime>[,<protected>], or with mfw 2.0.x <permanent>,<runtime>
    // followed by the LTE-M and NB-IoT permanent and runtime masks.
    if (f.size() != 2 && f.size() != 3 && f.size() != 6) return {};
    for (const auto &mask : f)
        if (!mask.isEmpty() && !QRegularExpression(QStringLiteral("^[01]{1,88}$")).match(mask).hasMatch()) return {};
    auto allows = [](const QString &mask, const QVariant &band) { return mask.isEmpty() || bandsFromMask(mask).contains(band); };
    QVariantList bands;
    for (const auto &b : supported) {
        bool allowed = true;
        for (int i = 0; i < (f.size() == 6 ? 2 : int(f.size())); ++i) allowed = allowed && allows(f[i], b);
        // A band locked out of one RAT can still serve the other.
        if (f.size() == 6) allowed = allowed && ((allows(f[2], b) && allows(f[3], b)) || (allows(f[4], b) && allows(f[5], b)));
        if (allowed) bands << b;
    }
    QVariantMap m{ { QStringLiteral("permanentMask"), f[0] }, { QStringLiteral("runtimeMask"), f[1] },
                   { QStringLiteral("lteBands"), bands }, { QStringLiteral("lteMask"), bandMask(bands) } };
    if (f.size() == 3) m.insert(QStringLiteral("protectedMask"), f[2]);
    if (f.size() == 6) m.insert(QStringLiteral("ratMasks"), QVariantMap{ { QStringLiteral("lteM"), QStringList{ f[2], f[3] } },
                                                                         { QStringLiteral("nbIot"), QStringList{ f[4], f[5] } } });
    return m;
}

QVariantMap gpsStatus(const QStringList &lines)
{
    for (const QString &line : lines) {
        const auto prefix = AtParse::prefixOf(line);
        if (prefix != QLatin1String("#XGPS") && prefix != QLatin1String("#XGNSS")) continue;
        const auto f = AtParse::fields(line);
        if (f.size() != 2) continue; // PVT notifications share the prefix.
        bool ok1, ok2;
        const int service = f[0].toInt(&ok1), status = f[1].toInt(&ok2);
        if (!ok1 || !ok2 || service < 0 || service > 1 || status < 0 || status > 4) continue;
        return { { QStringLiteral("known"), true }, { QStringLiteral("on"), service == 1 && status != 0 },
                 { QStringLiteral("sessionActive"), status != 0 },
                 { QStringLiteral("service"), service }, { QStringLiteral("status"), status } };
    }
    return {};
}

QVariantMap gpsFix(const QString &line)
{
    const auto prefix = AtParse::prefixOf(line);
    if (prefix != QLatin1String("#XGPS") && prefix != QLatin1String("#XGNSSPOS") && prefix != QLatin1String("#XGNSS")) return {};
    const auto f = AtParse::fields(line);
    if (f.size() != 7) return {};
    QVariantMap m;
    const QStringList keys{ QStringLiteral("lat"), QStringLiteral("lon"), QStringLiteral("alt"),
                            QStringLiteral("accuracyM"), QStringLiteral("speedKmh"), QStringLiteral("course") };
    for (int i = 0; i < 6; ++i) {
        bool ok;
        const double v = f[i].toDouble(&ok);
        if (!ok || !std::isfinite(v)) return {};
        m.insert(keys[i], i == 4 ? v * 3.6 : v);
    }
    if (std::abs(m.value(QStringLiteral("lat")).toDouble()) > 90 || std::abs(m.value(QStringLiteral("lon")).toDouble()) > 180
        || m.value(QStringLiteral("accuracyM")).toDouble() < 0 || m.value(QStringLiteral("speedKmh")).toDouble() < 0) return {};
    const QDateTime time = QDateTime::fromString(f[6], QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    if (!time.isValid()) return {};
    m.insert(QStringLiteral("utc"), f[6] + QStringLiteral(" UTC"));
    m.insert(QStringLiteral("hasFix"), true);
    m.insert(QStringLiteral("fixText"), QStringLiteral("3D"));
    m.insert(QStringLiteral("altitudeReference"), QStringLiteral("WGS-84 ellipsoid"));
    return m;
}

int timerSeconds(const QString &bits, bool extendedTau)
{
    if (!QRegularExpression(QStringLiteral("^[01]{8}$")).match(bits).hasMatch()) return -1;
    const int unit = bits.left(3).toInt(nullptr, 2), value = bits.mid(3).toInt(nullptr, 2);
    static const int tauUnits[] = { 600, 3600, 36000, 2, 30, 60, 1152000, -1 };
    static const int activeUnits[] = { 2, 60, 360, -1, -1, -1, -1, -1 };
    const int scale = extendedTau ? tauUnits[unit] : activeUnits[unit];
    return scale < 0 ? -1 : scale * value;
}

QVariantMap psm(const QStringList &lines)
{
    const auto f = AtParse::firstFields(lines, QStringLiteral("+CPSMS"));
    if (f.isEmpty()) return {};
    QVariantMap m;
    integer(m, QStringLiteral("mode"), f[0]);
    m.insert(QStringLiteral("tauBits"), f.value(3));
    m.insert(QStringLiteral("activeBits"), f.value(4));
    m.insert(QStringLiteral("tauSeconds"), timerSeconds(f.value(3), true));
    m.insert(QStringLiteral("activeTimeSeconds"), timerSeconds(f.value(4), false));
    return m;
}

QVariantMap connectivityStats(const QStringList &lines)
{
    const auto f = AtParse::firstFields(lines, QStringLiteral("%XCONNSTAT"));
    if (f.size() != 6) return {};
    const QStringList keys{ "smsSent", "smsReceived", "sent", "received", "packetMax", "packetAverage" };
    QVariantMap m;
    for (int i = 0; i < f.size(); ++i) {
        bool ok;
        const qlonglong v = f[i].toLongLong(&ok);
        if (!ok || v < 0 || v > 0xffffffffLL) return {};
        // Nordic reports data totals in kB, packet sizes in bytes.
        m.insert(keys[i], (i == 2 || i == 3) ? v * 1000 : v);
    }
    return m;
}

QString edrxDynamicText(const QStringList &lines)
{
    bool found = false;
    const QStringList f = AtParse::firstFields(lines, QStringLiteral("+CEDRXRDP"), &found);
    if (!found) return {};
    const QString act = f.value(0).trimmed();
    if (act.isEmpty() || act == QLatin1String("0") || f.size() < 3) return QStringLiteral("not in use");
    const QString rat = act == QLatin1String("4") ? QStringLiteral("LTE-M")
                      : act == QLatin1String("5") ? QStringLiteral("NB-IoT") : QStringLiteral("AcT %1").arg(act);
    QStringList parts = { rat };
    if (!f.value(1).isEmpty()) parts << QStringLiteral("requested %1").arg(f.value(1));
    if (!f.value(2).isEmpty()) parts << QStringLiteral("network %1").arg(f.value(2));
    if (!f.value(3).isEmpty()) parts << QStringLiteral("paging window %1").arg(f.value(3));
    return parts.size() == 1 ? QStringLiteral("not in use") : parts.join(QStringLiteral(" · "));
}
}
