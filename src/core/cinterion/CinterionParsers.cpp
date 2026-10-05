#include "cinterion/CinterionParsers.h"

#include "at/AtParse.h"
#include "ec25/Ec25Tables.h"

#include <QHash>
#include <QMap>
#include <QRegularExpression>

namespace T = Ec25Tables;

namespace CinterionParsers {
namespace {

QVariant number(const QString &text, int base = 10)
{
    const QString s = text.trimmed();
    if (s.isEmpty() || s == QLatin1String("-") || s == QLatin1String("--") || s == QLatin1String("----")) return {};
    bool ok = false;
    const qlonglong n = s.toLongLong(&ok, base);
    if (ok) return n;
    const double d = s.toDouble(&ok);
    return ok ? QVariant(d) : QVariant();
}

void putNumber(QVariantMap &map, const QString &key, const QString &text, int base = 10)
{
    const QVariant v = number(text, base);
    if (v.isValid()) map.insert(key, v);
}

QStringList csv(const QString &line)
{
    QStringList fields;
    for (const QString &field : line.split(u',', Qt::KeepEmptyParts)) fields << field.trimmed();
    return fields;
}

QString canonicalMask(const QString &text)
{
    QString s = text.trimmed();
    if (s.startsWith(QLatin1String("0x"), Qt::CaseInsensitive)) s.remove(0, 2);
    bool ok = false;
    const quint64 mask = s.toULongLong(&ok, 16);
    return ok ? QStringLiteral("0x%1").arg(mask, 0, 16) : QString();
}

QVariantList bits(quint64 mask)
{
    QVariantList values;
    for (int bit = 0; bit < 32; ++bit)
        if (mask & (quint64(1) << bit)) values << bit + 1;
    return values;
}

QStringList bandNames(quint64 mask, const QString &rat)
{
    static const QList<QPair<quint64, const char *>> gsm = {
        { 0x4, "GSM 900" }, { 0x10, "GSM 1800" }
    };
    static const QList<QPair<quint64, const char *>> umts = {
        { 0x1, "WCDMA B1" }, { 0x80, "WCDMA B8" }
    };
    QStringList out;
    const auto &table = rat == QLatin1String("2G") ? gsm : umts;
    for (const auto &entry : table)
        if (mask & entry.first) out << QString::fromLatin1(entry.second);
    return out;
}

void addCellIdentity(QVariantMap &serving, const QString &hex)
{
    bool ok = false;
    const quint32 ci = hex.toUInt(&ok, 16);
    if (!ok) return;
    serving.insert(QStringLiteral("ci"), ci);
    serving.insert(QStringLiteral("ciHex"), QString::number(ci, 16).toUpper());
    serving.insert(QStringLiteral("enbId"), ci >> 8);
    serving.insert(QStringLiteral("sector"), ci & 0xff);
}

QString ratLabel(const QString &act)
{
    if (act == QLatin1String("4G")) return QStringLiteral("LTE");
    if (act == QLatin1String("3G")) return QStringLiteral("WCDMA");
    if (act == QLatin1String("2G")) return QStringLiteral("GSM");
    return {};
}

// Downlink/uplink frequency (and band when missing) from the channel number,
// as the Quectel and Sierra drivers do.
void addLteFrequencies(QVariantMap &cell)
{
    if (!cell.contains(QStringLiteral("earfcn"))) return;
    const int earfcn = cell.value(QStringLiteral("earfcn")).toInt();
    const auto *b = T::lteBandForEarfcn(earfcn);
    if (!b) return;
    cell.insert(QStringLiteral("dlMHz"), T::lteDlFrequencyMHz(earfcn));
    cell.insert(QStringLiteral("ulMHz"), T::lteUlFrequencyMHz(earfcn));
    if (!cell.contains(QStringLiteral("band"))) cell.insert(QStringLiteral("band"), b->band);
}

void addUtraFrequency(QVariantMap &cell)
{
    if (cell.contains(QStringLiteral("uarfcn")))
        cell.insert(QStringLiteral("dlMHz"), T::utraDlFrequencyMHz(cell.value(QStringLiteral("uarfcn")).toInt()));
}

QString registrationState(int value)
{
    switch (value) {
    case 0: return QStringLiteral("Down");
    case 1: return QStringLiteral("Connecting");
    case 2: return QStringLiteral("Up");
    case 3: return QStringLiteral("Limited up");
    case 4: return QStringLiteral("Closing");
    default: return QStringLiteral("Unknown");
    }
}

} // namespace

QVariantMap radioBand(const QStringList &lines, const QString &rat)
{
    const QStringList fields = AtParse::firstFields(lines, QStringLiteral("^SCFG"));
    const QString expected = QStringLiteral("Radio/Band/%1").arg(rat);
    if (fields.size() < 2 || fields.at(0).compare(expected, Qt::CaseInsensitive) != 0) return {};
    const QString maskText = canonicalMask(fields.at(1));
    if (maskText.isEmpty()) return {};
    const quint64 mask = maskText.mid(2).toULongLong(nullptr, 16);
    if (rat == QLatin1String("4G"))
        return { { QStringLiteral("lteMask"), maskText }, { QStringLiteral("lteBands"), bits(mask) },
                 { QStringLiteral("runtimeMask"), true } };
    return { { rat == QLatin1String("2G") ? QStringLiteral("gsmMask") : QStringLiteral("umtsMask"), maskText },
             { rat == QLatin1String("2G") ? QStringLiteral("gsmBands") : QStringLiteral("umtsBands"), bandNames(mask, rat) } };
}

QVariantMap ratMode(const QStringList &lines)
{
    const QStringList f = AtParse::firstFields(lines, QStringLiteral("^SXRAT"));
    if (f.isEmpty()) return {};
    bool ok = false;
    const int mode = f.at(0).toInt(&ok);
    if (!ok || mode < 0 || mode > 6) return {};
    QVariantMap out{ { QStringLiteral("ratMode"), QString::number(mode) } };
    if (f.size() > 1) putNumber(out, QStringLiteral("ratPref1"), f.at(1));
    if (f.size() > 2) putNumber(out, QStringLiteral("ratPref2"), f.at(2));
    return out;
}

QVariantMap servingCell(const QStringList &lines)
{
    const QStringList f = AtParse::firstFields(lines, QStringLiteral("^SMONI"));
    if (f.isEmpty()) return {};
    const QString act = f.value(0).trimmed().toUpper();
    const QString rat = ratLabel(act);
    if (rat.isEmpty()) return {};

    QVariantMap serving{ { QStringLiteral("rat"), rat } };
    QVariantMap signal;
    if (f.size() > 1 && f.at(1).compare(QLatin1String("SEARCH"), Qt::CaseInsensitive) == 0) {
        serving.insert(QStringLiteral("state"), QStringLiteral("SEARCH"));
        return { { QStringLiteral("serving"), serving }, { QStringLiteral("signal"), signal } };
    }

    if (rat == QLatin1String("LTE")) {
        if (f.size() < 15) return { { QStringLiteral("serving"), serving }, { QStringLiteral("signal"), signal } };
        putNumber(serving, QStringLiteral("earfcn"), f.at(1));
        putNumber(serving, QStringLiteral("band"), f.at(2));
        putNumber(serving, QStringLiteral("dlBwMHz"), f.at(3));
        putNumber(serving, QStringLiteral("ulBwMHz"), f.at(4));
        serving.insert(QStringLiteral("duplex"), f.at(5));
        putNumber(serving, QStringLiteral("mcc"), f.at(6));
        putNumber(serving, QStringLiteral("mnc"), f.at(7));
        bool tacOk = false;
        const quint32 tac = f.at(8).toUInt(&tacOk, 16);
        if (tacOk) {
            serving.insert(QStringLiteral("tac"), tac);
            serving.insert(QStringLiteral("tacHex"), QString::number(tac, 16).toUpper());
        }
        addCellIdentity(serving, f.at(9));
        putNumber(serving, QStringLiteral("pci"), f.at(10));
        const QString connState = f.at(14).trimmed();
        serving.insert(QStringLiteral("state"), connState);
        if (connState.compare(QLatin1String("CONN"), Qt::CaseInsensitive) == 0)
            putNumber(serving, QStringLiteral("txPower"), f.at(11));
        else
            putNumber(serving, QStringLiteral("srxlev"), f.at(11));
        putNumber(serving, QStringLiteral("rsrp"), f.at(12));
        putNumber(serving, QStringLiteral("rsrq"), f.at(13));
        addLteFrequencies(serving);
        if (serving.contains(QStringLiteral("rsrp"))) signal.insert(QStringLiteral("rsrp"), serving.value(QStringLiteral("rsrp")));
        if (serving.contains(QStringLiteral("rsrq"))) signal.insert(QStringLiteral("rsrq"), serving.value(QStringLiteral("rsrq")));
    } else if (rat == QLatin1String("WCDMA")) {
        if (f.size() < 11) return { { QStringLiteral("serving"), serving }, { QStringLiteral("signal"), signal } };
        putNumber(serving, QStringLiteral("uarfcn"), f.at(1));
        addUtraFrequency(serving);
        putNumber(serving, QStringLiteral("psc"), f.at(2));
        putNumber(serving, QStringLiteral("ecno"), f.at(3));
        putNumber(serving, QStringLiteral("rscp"), f.at(4));
        putNumber(serving, QStringLiteral("mcc"), f.at(5));
        putNumber(serving, QStringLiteral("mnc"), f.at(6));
        bool lacOk = false;
        const quint32 lac = f.at(7).toUInt(&lacOk, 16);
        if (lacOk) {
            serving.insert(QStringLiteral("lac"), lac);
            serving.insert(QStringLiteral("lacHex"), QString::number(lac, 16).toUpper());
        }
        addCellIdentity(serving, f.at(8));
        putNumber(serving, QStringLiteral("squal"), f.at(9));
        putNumber(serving, QStringLiteral("srxlev"), f.at(10));
        if (f.size() == 12) {
            serving.insert(QStringLiteral("state"), f.at(11));
        } else if (f.size() > 12) {
            const QString state = f.at(12).trimmed().toUpper();
            serving.insert(QStringLiteral("state"), state == QLatin1String("NOCONN") || state == QLatin1String("LIMSRV")
                    ? state : QStringLiteral("CONN"));
        }
        if (serving.contains(QStringLiteral("rscp"))) signal.insert(QStringLiteral("rscp"), serving.value(QStringLiteral("rscp")));
        if (serving.contains(QStringLiteral("ecno"))) signal.insert(QStringLiteral("ecno"), serving.value(QStringLiteral("ecno")));
    } else {
        if (f.size() < 7) return { { QStringLiteral("serving"), serving }, { QStringLiteral("signal"), signal } };
        putNumber(serving, QStringLiteral("arfcn"), f.at(1));
        putNumber(serving, QStringLiteral("rssi"), f.at(2));
        putNumber(serving, QStringLiteral("mcc"), f.at(3));
        putNumber(serving, QStringLiteral("mnc"), f.at(4));
        bool lacOk = false;
        const quint32 lac = f.at(5).toUInt(&lacOk, 16);
        if (lacOk) {
            serving.insert(QStringLiteral("lac"), lac);
            serving.insert(QStringLiteral("lacHex"), QString::number(lac, 16).toUpper());
        }
        addCellIdentity(serving, f.at(6));
        const QString state = f.last().trimmed().toUpper();
        if (state == QLatin1String("NOCONN") || state == QLatin1String("LIMSRV") || state == QLatin1String("CONN"))
            serving.insert(QStringLiteral("state"), state);
        if (serving.contains(QStringLiteral("rssi"))) signal.insert(QStringLiteral("rssi"), serving.value(QStringLiteral("rssi")));
    }
    return { { QStringLiteral("serving"), serving }, { QStringLiteral("signal"), signal } };
}

QVariantList neighbourCells(const QStringList &lines, int servingEarfcn)
{
    QString rat;
    QVariantList out;
    for (const QString &raw : lines) {
        const QString line = raw.trimmed();
        if (line == QLatin1String("2G:") || line == QLatin1String("3G:") || line == QLatin1String("4G:")) {
            rat = ratLabel(line.left(2));
            continue;
        }
        if (rat.isEmpty() || line.isEmpty() || line == QLatin1String("OK")) continue;
        const QStringList f = csv(line);
        // Same kinds as the other drivers: LTE intra/inter-frequency, then per RAT.
        QVariantMap cell{ { QStringLiteral("rat"), rat }, { QStringLiteral("kind"), rat.toLower() } };
        if (rat == QLatin1String("LTE") && f.size() >= 6) {
            putNumber(cell, QStringLiteral("earfcn"), f.at(0));
            putNumber(cell, QStringLiteral("rsrq"), f.at(1));
            putNumber(cell, QStringLiteral("rsrp"), f.at(2));
            putNumber(cell, QStringLiteral("srxlev"), f.at(3));
            putNumber(cell, QStringLiteral("pci"), f.at(4));
            putNumber(cell, QStringLiteral("rssi"), f.at(5));
            addLteFrequencies(cell);
            cell.insert(QStringLiteral("kind"), servingEarfcn >= 0 && cell.value(QStringLiteral("earfcn")).toInt() == servingEarfcn
                                                    ? QStringLiteral("intra") : QStringLiteral("inter"));
        } else if (rat == QLatin1String("WCDMA") && f.size() >= 6) {
            putNumber(cell, QStringLiteral("uarfcn"), f.at(0));
            addUtraFrequency(cell);
            putNumber(cell, QStringLiteral("psc"), f.at(1));
            putNumber(cell, QStringLiteral("ecno"), f.at(2));
            putNumber(cell, QStringLiteral("rscp"), f.at(3));
            putNumber(cell, QStringLiteral("squal"), f.at(4));
            putNumber(cell, QStringLiteral("srxlev"), f.at(5));
        } else if (rat == QLatin1String("GSM") && f.size() >= 11) {
            putNumber(cell, QStringLiteral("arfcn"), f.at(0));
            putNumber(cell, QStringLiteral("rssi"), f.at(2));
            putNumber(cell, QStringLiteral("mcc"), f.at(3));
            putNumber(cell, QStringLiteral("mnc"), f.at(4));
            putNumber(cell, QStringLiteral("lac"), f.at(9), 16);
            addCellIdentity(cell, f.at(10));
        } else continue;
        out << cell;
    }
    return out;
}

QVariantList internetConnections(const QStringList &lines)
{
    QVariantList out;
    for (const QStringList &f : AtParse::allFields(lines, QStringLiteral("^SICI"))) {
        if (f.size() < 4) continue;
        bool ok = false;
        const int id = f.at(0).toInt(&ok);
        if (!ok || id < 0 || id > 5) continue;
        bool servicesOk = false;
        const int services = f.at(2).toInt(&servicesOk);
        out << QVariantMap{ { QStringLiteral("id"), id },
                            { QStringLiteral("state"), registrationState(f.at(1).toInt()) },
                            { QStringLiteral("stateValue"), f.at(1).toInt() },
                            { QStringLiteral("services"), servicesOk ? services : 0 },
                            { QStringLiteral("address"), f.at(3) } };
    }
    return out;
}

QVariantList internetProfiles(const QStringList &lines)
{
    QMap<int, QVariantMap> byId;
    for (const QStringList &f : AtParse::allFields(lines, QStringLiteral("^SICS"))) {
        bool ok = false;
        const int id = f.value(0).toInt(&ok);
        if (!ok || f.size() < 2) continue;
        byId[id].insert(f.at(1), f.value(2));
    }
    QVariantList out;
    for (auto it = byId.cbegin(); it != byId.cend(); ++it) {
        const QString type = it->value(QStringLiteral("conType")).toString();
        if (type.isEmpty() || type.compare(QLatin1String("none"), Qt::CaseInsensitive) == 0) continue;
        QVariantMap p{ { QStringLiteral("id"), it.key() }, { QStringLiteral("conType"), type },
                       { QStringLiteral("apn"), it->value(QStringLiteral("apn")).toString() } };
        out << p;
    }
    return out;
}

QVariantMap ping(const QStringList &lines)
{
    QVariantList replies;
    QVariantMap summary;
    for (const QStringList &f : AtParse::allFields(lines, QStringLiteral("^SISX"))) {
        if (f.size() < 2 || f.at(0).compare(QLatin1String("Ping"), Qt::CaseInsensitive) != 0) continue;
        bool typeOk = false;
        const int type = f.at(1).toInt(&typeOk);
        if (!typeOk) continue;
        if (type == 1 && f.size() >= 5) {
            bool ok = false;
            const int ms = f.at(4).toInt(&ok);
            if (!ok) continue;
            replies << QVariantMap{ { QStringLiteral("ip"), f.at(3) },
                                   { QStringLiteral("timeMs"), ms },
                                   { QStringLiteral("result"), ms >= 0 ? 0 : 1 } };
        } else if (type == 2 && f.size() >= 7) {
            putNumber(summary, QStringLiteral("sent"), f.at(3));
            putNumber(summary, QStringLiteral("received"), f.at(4));
            putNumber(summary, QStringLiteral("lost"), f.at(5));
            putNumber(summary, QStringLiteral("lostPercent"), f.at(6));
        } else if (type == 3 && f.size() >= 6) {
            putNumber(summary, QStringLiteral("min"), f.at(3));
            putNumber(summary, QStringLiteral("max"), f.at(4));
            putNumber(summary, QStringLiteral("avg"), f.at(5));
        }
    }
    if (!replies.isEmpty()) summary.insert(QStringLiteral("replies"), replies);
    return summary;
}

QVariantMap hostByName(const QStringList &lines)
{
    QStringList addresses;
    for (const QStringList &f : AtParse::allFields(lines, QStringLiteral("^SISX"))) {
        if (f.size() >= 2 && f.at(0).compare(QLatin1String("HostByName"), Qt::CaseInsensitive) == 0 && !f.at(1).isEmpty())
            addresses << f.at(1);
    }
    addresses.removeDuplicates();
    return { { QStringLiteral("addresses"), addresses }, { QStringLiteral("error"), addresses.isEmpty() ? -1 : 0 } };
}

QVariant pinCounter(const QStringList &lines)
{
    const QStringList f = AtParse::firstFields(lines, QStringLiteral("^SPIC"));
    bool ok = false;
    const int n = f.value(0).trimmed().toInt(&ok);
    return ok ? QVariant(n) : QVariant();
}

QVariantMap supplyVoltage(const QStringList &lines)
{
    const QStringList f = AtParse::firstFields(lines, QStringLiteral("^SBV"));
    if (f.isEmpty()) return {};
    QVariantMap out;
    putNumber(out, QStringLiteral("millivolts"), f.at(0));
    return out;
}

QVariantMap temperatureState(const QStringList &lines)
{
    QStringList f = AtParse::firstFields(lines, QStringLiteral("^SCTM"));
    if (f.isEmpty()) f = AtParse::firstFields(lines, QStringLiteral("^SCTM_B"));
    if (f.isEmpty()) return {};
    static const QHash<QString, QString> states = {
        { QStringLiteral("0"), QStringLiteral("Normal") },
        { QStringLiteral("1"), QStringLiteral("Warm") },
        { QStringLiteral("-1"), QStringLiteral("Cool") },
        { QStringLiteral("2"), QStringLiteral("Critical hot") },
        { QStringLiteral("-2"), QStringLiteral("Critical cold") },
    };
    const bool readResponse = f.size() >= 2;
    const QString cause = f.at(readResponse ? 1 : 0);
    QVariantMap out{ { QStringLiteral("tempState"), states.value(cause, QStringLiteral("Unknown (%1)").arg(cause)) } };
    if (readResponse) out.insert(QStringLiteral("urcMode"), f.at(0));
    if (f.size() > 2) putNumber(out, QStringLiteral("temperature"), f.at(2));
    return out;
}

} // namespace CinterionParsers
