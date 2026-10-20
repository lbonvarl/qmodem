#include "ec25/Ec25Parsers.h"

#include "at/AtParse.h"
#include "ec25/Ec25Tables.h"

#include <QDateTime>
#include <QRegularExpression>
#include <QTimeZone>

using AtParse::allFields;
using AtParse::firstFields;

namespace Ec25Parsers {
namespace {

bool isPlaceholder(const QString &s)
{
    return s.isEmpty() || s == QLatin1String("-");
}

QVariant intOrNull(const QString &s, int base = 10)
{
    if (isPlaceholder(s)) return {};
    bool ok = false;
    const int v = s.trimmed().toInt(&ok, base);
    return ok ? QVariant(v) : QVariant();
}

QVariant numOrNull(const QString &s, double scale = 1.0)
{
    if (isPlaceholder(s)) return {};
    bool ok = false;
    const double v = s.trimmed().toDouble(&ok);
    return ok ? QVariant(v * scale) : QVariant();
}

// A dBm level that can only be negative; some firmware drops the sign.
QVariant negativeDbm(const QString &s)
{
    const QVariant v = intOrNull(s);
    return v.isValid() && v.toInt() > 0 ? QVariant(-v.toInt()) : v;
}

void putIf(QVariantMap &m, const QString &key, const QVariant &v)
{
    if (v.isValid()) m.insert(key, v);
}

QString stripPrefixValue(const QStringList &lines, const QString &label)
{
    for (const QString &l : lines) {
        if (l.startsWith(label, Qt::CaseInsensitive)) return l.mid(label.size()).trimmed();
    }
    return {};
}

} // namespace

// ---------------------------------------------------------------- identity

QVariantMap ati(const QStringList &lines)
{
    QVariantMap m;
    QStringList plain;
    for (const QString &l : lines) {
        if (l.startsWith(QLatin1String("Revision:"), Qt::CaseInsensitive))
            m.insert(QStringLiteral("revision"), l.mid(9).trimmed());
        else if (!l.startsWith(u'+'))
            plain << l.trimmed();
    }
    if (!plain.isEmpty()) m.insert(QStringLiteral("manufacturer"), plain.value(0));
    if (plain.size() > 1) m.insert(QStringLiteral("model"), plain.value(1));
    return m;
}

QString qgmr(const QStringList &lines)
{
    return firstPlainLine(lines);
}

QString csub(const QStringList &lines)
{
    const QString v = stripPrefixValue(lines, QStringLiteral("SubEdition:"));
    return v.isEmpty() ? firstPlainLine(lines) : v;
}

QString firstPlainLine(const QStringList &lines)
{
    for (const QString &l : lines) {
        const QString t = l.trimmed();
        if (t.isEmpty()) continue;
        if (!AtParse::prefixOf(t).isEmpty()) return AtParse::fields(t).value(0);
        return t;
    }
    return {};
}

QString qccid(const QStringList &lines)
{
    QString v = firstFields(lines, QStringLiteral("+QCCID")).value(0);
    if (v.isEmpty()) v = firstFields(lines, QStringLiteral("+CCID")).value(0);
    if (v.isEmpty()) v = firstPlainLine(lines);
    while (v.endsWith(u'F') || v.endsWith(u'f')) v.chop(1);
    return v;
}

// ---------------------------------------------------------------- SIM

QString cpin(const QStringList &lines)
{
    return firstFields(lines, QStringLiteral("+CPIN")).value(0).trimmed();
}

QVariantMap qpinc(const QStringList &lines)
{
    QVariantMap m;
    for (const QStringList &f : allFields(lines, QStringLiteral("+QPINC"))) {
        if (f.size() < 3) continue;
        const QString fac = f.at(0).toUpper();
        if (fac == QLatin1String("SC")) {
            putIf(m, QStringLiteral("pin1"), intOrNull(f.at(1)));
            putIf(m, QStringLiteral("puk1"), intOrNull(f.at(2)));
        } else if (fac == QLatin1String("P2")) {
            putIf(m, QStringLiteral("pin2"), intOrNull(f.at(1)));
            putIf(m, QStringLiteral("puk2"), intOrNull(f.at(2)));
        }
    }
    return m;
}

QVariant clckLocked(const QStringList &lines)
{
    bool found = false;
    const QStringList f = firstFields(lines, QStringLiteral("+CLCK"), &found);
    if (!found || f.isEmpty()) return {};
    return f.at(0).trimmed() == QLatin1String("1");
}

QString cnum(const QStringList &lines)
{
    const QStringList f = firstFields(lines, QStringLiteral("+CNUM"));
    return f.value(1);
}

QString csca(const QStringList &lines)
{
    return firstFields(lines, QStringLiteral("+CSCA")).value(0);
}

QVariantMap qinistat(const QStringList &lines)
{
    QVariantMap m;
    bool ok = false;
    const int v = firstFields(lines, QStringLiteral("+QINISTAT")).value(0).toInt(&ok);
    if (!ok) return m;
    m.insert(QStringLiteral("value"), v);
    m.insert(QStringLiteral("text"), Ec25Tables::simInitText(v));
    return m;
}

QVariantMap crsm(const QStringList &lines)
{
    QVariantMap m;
    bool found = false;
    const QStringList f = firstFields(lines, QStringLiteral("+CRSM"), &found);
    if (!found || f.size() < 2) return m;
    m.insert(QStringLiteral("sw1"), f.at(0).toInt());
    m.insert(QStringLiteral("sw2"), f.at(1).toInt());
    m.insert(QStringLiteral("data"), f.value(2));
    return m;
}

QString crsmSpn(const QStringList &lines)
{
    const QVariantMap m = crsm(lines);
    if (m.value(QStringLiteral("sw1")).toInt() != 144) return {};
    const QString data = m.value(QStringLiteral("data")).toString();
    if (data.size() < 4) return {};
    return decodeGsmAlphaHex(data.mid(2)); // first byte: display condition
}

// ---------------------------------------------------------------- network

QVariantMap creg(const QString &line, bool query)
{
    QVariantMap m;
    QList<bool> quoted;
    QStringList f = AtParse::fields(line, &quoted);
    if (f.isEmpty()) return m;

    // Query responses start with <n>; URCs start with <stat>. A query with
    // location info has its LAC quoted at index 2, a URC at index 1.
    bool hasN = query;
    if (!query && f.size() >= 2 && !quoted.value(1)) hasN = true;
    int i = 0;
    if (hasN) putIf(m, QStringLiteral("n"), intOrNull(f.value(i++)));
    const QVariant stat = intOrNull(f.value(i++));
    if (stat.isValid()) {
        m.insert(QStringLiteral("stat"), stat);
        m.insert(QStringLiteral("statText"), Ec25Tables::regStatusText(stat.toInt()));
        const int s = stat.toInt();
        m.insert(QStringLiteral("registered"), s == 1 || s == 5);
        m.insert(QStringLiteral("roaming"), s == 5 || s == 7);
    }
    // Location fields: the first quoted value is the LAC/TAC and the last
    // quoted one before the AcT the cell id (Sierra inserts an extra quoted
    // RAC/area field between them); the first unquoted field after them is the
    // AcT. Causes and quoted PSM timers follow it (n=4/5).
    QStringList quotedValues;
    QVariant act;
    for (int k = i; k < f.size(); ++k) {
        if (quoted.value(k)) {
            quotedValues << f.at(k);
        } else if (!quotedValues.isEmpty()) {
            act = intOrNull(f.at(k));
            break;
        }
    }
    if (!quotedValues.isEmpty()) {
        const QString lac = quotedValues.first();
        putIf(m, QStringLiteral("lac"), intOrNull(lac, 16));
        if (!lac.isEmpty()) m.insert(QStringLiteral("lacHex"), lac.toUpper());
    }
    if (quotedValues.size() >= 2) {
        const QString ci = quotedValues.last();
        putIf(m, QStringLiteral("ci"), intOrNull(ci, 16));
        if (!ci.isEmpty()) m.insert(QStringLiteral("ciHex"), ci.toUpper());
    }
    if (act.isValid()) {
        m.insert(QStringLiteral("act"), act);
        m.insert(QStringLiteral("actText"), Ec25Tables::actText(act.toInt()));
    }
    return m;
}

QVariantMap cops(const QStringList &lines)
{
    QVariantMap m;
    bool found = false;
    const QStringList f = firstFields(lines, QStringLiteral("+COPS"), &found);
    if (!found || f.isEmpty()) return m;
    const int mode = f.value(0).toInt();
    m.insert(QStringLiteral("mode"), mode);
    m.insert(QStringLiteral("modeText"), Ec25Tables::copsModeText(mode));
    putIf(m, QStringLiteral("format"), intOrNull(f.value(1)));
    if (f.size() > 2) m.insert(QStringLiteral("oper"), f.value(2));
    const QVariant act = intOrNull(f.value(3));
    if (act.isValid()) {
        m.insert(QStringLiteral("act"), act);
        m.insert(QStringLiteral("actText"), Ec25Tables::actText(act.toInt()));
    }
    return m;
}

QVariantList copsScan(const QStringList &lines)
{
    QVariantList out;
    QString body;
    for (const QString &l : lines)
        if (AtParse::prefixOf(l) == QLatin1String("+COPS")) body = l.mid(6).trimmed();
    static const QRegularExpression group(QStringLiteral("\\(([^()]*)\\)"));
    auto it = group.globalMatch(body);
    while (it.hasNext()) {
        const QString inner = it.next().captured(1);
        const QStringList f = AtParse::fields(QStringLiteral("+X: ") + inner);
        if (f.size() < 4) continue;          // the trailing (0-4),(0-2) ranges
        bool ok = false;
        const int stat = f.value(0).toInt(&ok);
        if (!ok) continue;
        static const char *statText[] = { "Unknown", "Available", "Current", "Forbidden" };
        QVariantMap op;
        op.insert(QStringLiteral("stat"), stat);
        op.insert(QStringLiteral("statText"), QString::fromLatin1(stat >= 0 && stat < 4 ? statText[stat] : "?"));
        op.insert(QStringLiteral("longName"), f.value(1));
        op.insert(QStringLiteral("shortName"), f.value(2));
        op.insert(QStringLiteral("numeric"), f.value(3));
        const QVariant act = intOrNull(f.value(4));
        if (act.isValid()) {
            op.insert(QStringLiteral("act"), act);
            op.insert(QStringLiteral("actText"), Ec25Tables::actText(act.toInt()));
        }
        out << op;
    }
    return out;
}

QVariantMap csq(const QStringList &lines)
{
    QVariantMap m;
    bool found = false;
    const QStringList f = firstFields(lines, QStringLiteral("+CSQ"), &found);
    if (!found || f.isEmpty()) return m;
    const int v = f.value(0).toInt();
    m.insert(QStringLiteral("csq"), v);
    if (v >= 0 && v <= 31) m.insert(QStringLiteral("rssiDbm"), -113 + 2 * v);
    putIf(m, QStringLiteral("ber"), intOrNull(f.value(1)));
    return m;
}

QVariantMap qcsq(const QStringList &lines)
{
    QVariantMap m;
    bool found = false;
    const QStringList f = firstFields(lines, QStringLiteral("+QCSQ"), &found);
    if (!found || f.isEmpty()) return m;
    const QString mode = f.value(0).toUpper();
    m.insert(QStringLiteral("sysmode"), mode);
    if (mode == QLatin1String("LTE")) {
        putIf(m, QStringLiteral("rssi"), negativeDbm(f.value(1))); // the EG91 drops the sign here too
        putIf(m, QStringLiteral("rsrp"), intOrNull(f.value(2)));
        // EC25 reports SINR as 0..250 in 1/5 dB steps from -20 dB.
        const QVariant raw = intOrNull(f.value(3));
        if (raw.isValid()) {
            m.insert(QStringLiteral("sinrRaw"), raw);
            m.insert(QStringLiteral("sinr"), qRound((raw.toInt() / 5.0 - 20.0) * 10.0) / 10.0);
        }
        putIf(m, QStringLiteral("rsrq"), intOrNull(f.value(4)));
    } else if (mode == QLatin1String("WCDMA")) {
        // <rssi>,<rscp>,<ecio>. The EG91 (EG91EFBR06A06M4G) reports the RSSI of every
        // technology without its sign ("WCDMA",92,-91,-6 with RSCP -91 dBm).
        putIf(m, QStringLiteral("rssi"), negativeDbm(f.value(1)));
        putIf(m, QStringLiteral("rscp"), intOrNull(f.value(2)));
        putIf(m, QStringLiteral("ecio"), numOrNull(f.value(3)));
    } else if (mode == QLatin1String("GSM")) {
        putIf(m, QStringLiteral("rssi"), negativeDbm(f.value(1)));
    }
    return m;
}

QVariantMap qnwinfo(const QStringList &lines)
{
    QVariantMap m;
    bool found = false;
    const QStringList f = firstFields(lines, QStringLiteral("+QNWINFO"), &found);
    if (!found || f.isEmpty()) return m;
    m.insert(QStringLiteral("act"), f.value(0));
    m.insert(QStringLiteral("plmn"), f.value(1));
    m.insert(QStringLiteral("band"), f.value(2));
    putIf(m, QStringLiteral("channel"), intOrNull(f.value(3)));
    static const QRegularExpression bandNum(QStringLiteral("BAND\\s*(\\d+)"));
    const auto match = bandNum.match(f.value(2));
    if (match.hasMatch()) m.insert(QStringLiteral("bandNumber"), match.captured(1).toInt());
    return m;
}

QVariantMap qspn(const QStringList &lines)
{
    QVariantMap m;
    bool found = false;
    const QStringList f = firstFields(lines, QStringLiteral("+QSPN"), &found);
    if (!found || f.isEmpty()) return m;
    m.insert(QStringLiteral("fullName"), f.value(0));
    m.insert(QStringLiteral("shortName"), f.value(1));
    m.insert(QStringLiteral("spn"), f.value(2));
    putIf(m, QStringLiteral("alphabet"), intOrNull(f.value(3)));
    m.insert(QStringLiteral("rplmn"), f.value(4));
    return m;
}

QVariantMap qengServing(const QStringList &lines)
{
    QVariantMap m;
    QStringList f;
    for (const QString &l : lines) {
        if (AtParse::prefixOf(l) != QLatin1String("+QENG")) continue;
        const QStringList cand = AtParse::fields(l);
        if (cand.value(0) == QLatin1String("servingcell")) { f = cand; break; }
    }
    if (f.isEmpty()) return m;
    m.insert(QStringLiteral("state"), f.value(1));
    if (f.size() < 3) return m;
    const QString rat = f.value(2).toUpper();
    m.insert(QStringLiteral("rat"), rat);

    if (rat == QLatin1String("LTE")) {
        m.insert(QStringLiteral("duplex"), f.value(3));
        putIf(m, QStringLiteral("mcc"), intOrNull(f.value(4)));
        putIf(m, QStringLiteral("mnc"), intOrNull(f.value(5)));
        const QString ciHex = f.value(6).toUpper();
        const QVariant ci = intOrNull(ciHex, 16);
        if (ci.isValid()) {
            m.insert(QStringLiteral("ci"), ci);
            m.insert(QStringLiteral("ciHex"), ciHex);
            m.insert(QStringLiteral("enbId"), ci.toInt() >> 8);
            m.insert(QStringLiteral("sector"), ci.toInt() & 0xff);
        }
        putIf(m, QStringLiteral("pci"), intOrNull(f.value(7)));
        const QVariant earfcn = intOrNull(f.value(8));
        if (earfcn.isValid()) {
            m.insert(QStringLiteral("earfcn"), earfcn);
            const double dl = Ec25Tables::lteDlFrequencyMHz(earfcn.toInt());
            if (dl > 0) {
                m.insert(QStringLiteral("dlMHz"), dl);
                m.insert(QStringLiteral("ulMHz"), Ec25Tables::lteUlFrequencyMHz(earfcn.toInt()));
            }
        }
        putIf(m, QStringLiteral("band"), intOrNull(f.value(9)));
        const QVariant ulBw = intOrNull(f.value(10));
        const QVariant dlBw = intOrNull(f.value(11));
        if (ulBw.isValid()) m.insert(QStringLiteral("ulBwMHz"), Ec25Tables::lteBandwidthMHz(ulBw.toInt()));
        if (dlBw.isValid()) m.insert(QStringLiteral("dlBwMHz"), Ec25Tables::lteBandwidthMHz(dlBw.toInt()));
        const QString tacHex = f.value(12).toUpper();
        const QVariant tac = intOrNull(tacHex, 16);
        if (tac.isValid()) {
            m.insert(QStringLiteral("tac"), tac);
            m.insert(QStringLiteral("tacHex"), tacHex);
        }
        putIf(m, QStringLiteral("rsrp"), intOrNull(f.value(13)));
        putIf(m, QStringLiteral("rsrq"), intOrNull(f.value(14)));
        putIf(m, QStringLiteral("rssi"), intOrNull(f.value(15)));
        // QENG SINR on EC25 R08 firmware tracks QCSQ/QMI in dB (cross-checked
        // on hardware), unlike QCSQ's 1/5 dB raw scale.
        putIf(m, QStringLiteral("sinr"), intOrNull(f.value(16)));
        putIf(m, QStringLiteral("srxlev"), intOrNull(f.value(17)));
    } else if (rat == QLatin1String("WCDMA")) {
        putIf(m, QStringLiteral("mcc"), intOrNull(f.value(3)));
        putIf(m, QStringLiteral("mnc"), intOrNull(f.value(4)));
        const QString lac = f.value(5).toUpper();
        putIf(m, QStringLiteral("lac"), intOrNull(lac, 16));
        if (!lac.isEmpty()) m.insert(QStringLiteral("lacHex"), lac);
        const QString ci = f.value(6).toUpper();
        putIf(m, QStringLiteral("ci"), intOrNull(ci, 16));
        if (!ci.isEmpty()) m.insert(QStringLiteral("ciHex"), ci);
        const QVariant uarfcn = intOrNull(f.value(7));
        if (uarfcn.isValid()) {
            m.insert(QStringLiteral("uarfcn"), uarfcn);
            m.insert(QStringLiteral("dlMHz"), Ec25Tables::utraDlFrequencyMHz(uarfcn.toInt()));
        }
        putIf(m, QStringLiteral("psc"), intOrNull(f.value(8)));
        putIf(m, QStringLiteral("rac"), intOrNull(f.value(9)));
        putIf(m, QStringLiteral("rscp"), intOrNull(f.value(10)));
        putIf(m, QStringLiteral("ecio"), intOrNull(f.value(11)));
    } else if (rat == QLatin1String("GSM")) {
        putIf(m, QStringLiteral("mcc"), intOrNull(f.value(3)));
        putIf(m, QStringLiteral("mnc"), intOrNull(f.value(4)));
        const QString lac = f.value(5).toUpper();
        putIf(m, QStringLiteral("lac"), intOrNull(lac, 16));
        if (!lac.isEmpty()) m.insert(QStringLiteral("lacHex"), lac);
        const QString ci = f.value(6).toUpper();
        putIf(m, QStringLiteral("ci"), intOrNull(ci, 16));
        if (!ci.isEmpty()) m.insert(QStringLiteral("ciHex"), ci);
        putIf(m, QStringLiteral("bsic"), intOrNull(f.value(7)));
        putIf(m, QStringLiteral("arfcn"), intOrNull(f.value(8)));
        putIf(m, QStringLiteral("gsmBand"), intOrNull(f.value(9)));
        putIf(m, QStringLiteral("rxlev"), intOrNull(f.value(10)));
        putIf(m, QStringLiteral("txp"), intOrNull(f.value(11)));
    }
    return m;
}

QVariantList qengNeighbours(const QStringList &lines)
{
    QVariantList out;
    for (const QString &l : lines) {
        if (AtParse::prefixOf(l) != QLatin1String("+QENG")) continue;
        const QStringList f = AtParse::fields(l);
        const QString kind = f.value(0);
        if (!kind.startsWith(QLatin1String("neighbourcell"))) continue;
        const QString rat = f.value(1).toUpper();
        QVariantMap n;
        n.insert(QStringLiteral("rat"), rat);
        if (rat == QLatin1String("LTE")) {
            const bool intra = kind.endsWith(QLatin1String("intra"));
            n.insert(QStringLiteral("kind"), intra ? QStringLiteral("intra") : QStringLiteral("inter"));
            const QVariant earfcn = intOrNull(f.value(2));
            if (earfcn.isValid()) {
                n.insert(QStringLiteral("earfcn"), earfcn);
                if (const auto *b = Ec25Tables::lteBandForEarfcn(earfcn.toInt())) {
                    n.insert(QStringLiteral("band"), b->band);
                    n.insert(QStringLiteral("dlMHz"), Ec25Tables::lteDlFrequencyMHz(earfcn.toInt()));
                }
            }
            putIf(n, QStringLiteral("pci"), intOrNull(f.value(3)));
            putIf(n, QStringLiteral("rsrq"), intOrNull(f.value(4)));
            putIf(n, QStringLiteral("rsrp"), intOrNull(f.value(5)));
            putIf(n, QStringLiteral("rssi"), intOrNull(f.value(6)));
            putIf(n, QStringLiteral("sinr"), intOrNull(f.value(7)));
            putIf(n, QStringLiteral("srxlev"), intOrNull(f.value(8)));
            putIf(n, QStringLiteral("priority"), intOrNull(f.value(9)));
        } else if (rat == QLatin1String("WCDMA")) {
            n.insert(QStringLiteral("kind"), QStringLiteral("wcdma"));
            const QVariant uarfcn = intOrNull(f.value(2));
            if (uarfcn.isValid()) {
                n.insert(QStringLiteral("uarfcn"), uarfcn);
                n.insert(QStringLiteral("dlMHz"), Ec25Tables::utraDlFrequencyMHz(uarfcn.toInt()));
            }
            // RSCP/EcNo are reported in tenths (-860 = -86.0 dBm). The line has two
            // layouts. Camped on LTE: <uarfcn>,<priority>,<threshHigh>,<threshLow>,
            // <psc>,<rscp>,<ecno>,<srxlev>. Camped on WCDMA (EG91): <uarfcn>,<rssi>,
            // <psc>,<rscp>,<ecno>,<set>,<srxlev>,..., where <rssi> is the carrier's
            // level in tenths of dBm, far below any priority (0..7).
            const QVariant second = intOrNull(f.value(3));
            if (second.isValid() && second.toInt() <= -200) {
                putIf(n, QStringLiteral("rssi"), numOrNull(f.value(3), 0.1));
                putIf(n, QStringLiteral("psc"), intOrNull(f.value(4)));
                putIf(n, QStringLiteral("rscp"), numOrNull(f.value(5), 0.1));
                putIf(n, QStringLiteral("ecno"), numOrNull(f.value(6), 0.1));
                putIf(n, QStringLiteral("set"), intOrNull(f.value(7)));
                const QVariant srxlev = intOrNull(f.value(8));
                if (srxlev.isValid() && srxlev.toInt() > -32768) n.insert(QStringLiteral("srxlev"), srxlev);
            } else {
                putIf(n, QStringLiteral("priority"), intOrNull(f.value(3)));
                putIf(n, QStringLiteral("psc"), intOrNull(f.value(6)));
                putIf(n, QStringLiteral("rscp"), numOrNull(f.value(7), 0.1));
                putIf(n, QStringLiteral("ecno"), numOrNull(f.value(8), 0.1));
                putIf(n, QStringLiteral("srxlev"), intOrNull(f.value(9)));
            }
        } else if (rat == QLatin1String("GSM")) {
            n.insert(QStringLiteral("kind"), QStringLiteral("gsm"));
            putIf(n, QStringLiteral("mcc"), intOrNull(f.value(2)));
            putIf(n, QStringLiteral("mnc"), intOrNull(f.value(3)));
            putIf(n, QStringLiteral("lac"), intOrNull(f.value(4), 16));
            putIf(n, QStringLiteral("ci"), intOrNull(f.value(5), 16));
            putIf(n, QStringLiteral("bsic"), intOrNull(f.value(6)));
            putIf(n, QStringLiteral("arfcn"), intOrNull(f.value(7)));
            putIf(n, QStringLiteral("rxlev"), intOrNull(f.value(8)));
        } else {
            continue;
        }
        out << n;
    }
    return out;
}

QVariantMap qnwlock(const QStringList &lines)
{
    QVariantMap m;
    for (const QStringList &f : allFields(lines, QStringLiteral("+QNWLOCK"))) {
        if (f.value(0) != QLatin1String("common/4g")) continue;
        const int count = f.value(1).toInt();
        m.insert(QStringLiteral("locked"), count > 0);
        QVariantList cells;
        for (int i = 0; i < count; ++i) {
            QVariantMap c;
            putIf(c, QStringLiteral("earfcn"), intOrNull(f.value(2 + i * 2)));
            putIf(c, QStringLiteral("pci"), intOrNull(f.value(3 + i * 2)));
            if (!c.isEmpty()) cells << c;
        }
        m.insert(QStringLiteral("cells"), cells);
    }
    return m;
}

// ---------------------------------------------------------------- configuration

QVariantMap qcfgBand(const QStringList &lines)
{
    QVariantMap m;
    for (const QStringList &f : allFields(lines, QStringLiteral("+QCFG"))) {
        if (f.value(0) != QLatin1String("band")) continue;
        bool ok1 = false, ok2 = false, ok3 = false;
        const quint32 gw = f.value(1).toUInt(&ok1, 16);
        const quint64 lte = f.value(2).toULongLong(&ok2, 16);
        const quint32 tds = f.value(3).toUInt(&ok3, 16);
        if (ok1) {
            m.insert(QStringLiteral("gwMask"), QStringLiteral("0x%1").arg(gw, 0, 16));
            m.insert(QStringLiteral("gwBands"), Ec25Tables::gwBandsFromMask(gw));
            m.insert(QStringLiteral("gwMaskValue"), gw);
        }
        if (ok2) {
            m.insert(QStringLiteral("lteMask"), QStringLiteral("0x%1").arg(lte, 0, 16));
            QVariantList bands;
            for (int b : Ec25Tables::lteBandsFromMask(lte)) bands << b;
            m.insert(QStringLiteral("lteBands"), bands);
        }
        if (ok3) m.insert(QStringLiteral("tdsMask"), QStringLiteral("0x%1").arg(tds, 0, 16));
    }
    return m;
}

QStringList qcfg(const QStringList &lines, const QString &key)
{
    for (const QStringList &f : allFields(lines, QStringLiteral("+QCFG"))) {
        if (f.value(0).compare(key, Qt::CaseInsensitive) == 0) return f.mid(1);
    }
    return {};
}

QVariantMap qurccfg(const QStringList &lines)
{
    QVariantMap m;
    for (const QStringList &f : allFields(lines, QStringLiteral("+QURCCFG"))) {
        if (f.value(0) == QLatin1String("urcport")) m.insert(QStringLiteral("urcport"), f.value(1));
    }
    return m;
}

// ---------------------------------------------------------------- packet data

QVariantList cgdcont(const QStringList &lines)
{
    QVariantList out;
    for (const QStringList &f : allFields(lines, QStringLiteral("+CGDCONT"))) {
        QVariantMap c;
        c.insert(QStringLiteral("cid"), f.value(0).toInt());
        c.insert(QStringLiteral("type"), f.value(1));
        c.insert(QStringLiteral("apn"), f.value(2));
        // Requested static address; "0.0.0.0" (or the dotted IPv6 zero) = none.
        static const QRegularExpression zeros(QStringLiteral("^[0.:]*$"));
        c.insert(QStringLiteral("address"), zeros.match(f.value(3)).hasMatch() ? QString() : f.value(3));
        out << c;
    }
    return out;
}

QVariantList cgact(const QStringList &lines)
{
    QVariantList out;
    for (const QStringList &f : allFields(lines, QStringLiteral("+CGACT"))) {
        QVariantMap c;
        c.insert(QStringLiteral("cid"), f.value(0).toInt());
        c.insert(QStringLiteral("active"), f.value(1).trimmed() == QLatin1String("1"));
        out << c;
    }
    return out;
}

QVariantList cgpaddr(const QStringList &lines)
{
    QVariantList out;
    for (const QStringList &f : allFields(lines, QStringLiteral("+CGPADDR"))) {
        QVariantMap c;
        c.insert(QStringLiteral("cid"), f.value(0).toInt());
        QStringList addrs;
        static const QRegularExpression zeros(QStringLiteral("^[0.:]+$"));
        for (int i = 1; i < f.size(); ++i)
            if (!f.at(i).isEmpty() && !zeros.match(f.at(i)).hasMatch()) addrs << f.at(i);
        c.insert(QStringLiteral("addresses"), addrs);
        out << c;
    }
    return out;
}

QVariantList cgcontrdp(const QStringList &lines)
{
    QVariantList out;
    for (const QStringList &f : allFields(lines, QStringLiteral("+CGCONTRDP"))) {
        QVariantMap c;
        c.insert(QStringLiteral("cid"), f.value(0).toInt());
        putIf(c, QStringLiteral("bearer"), intOrNull(f.value(1)));
        c.insert(QStringLiteral("apn"), f.value(2));
        QString addr = f.value(3);
        // IPv4 "a.b.c.d.m.m.m.m" carries address and subnet mask together.
        const QStringList octets = addr.split(u'.');
        if (octets.size() == 8) {
            addr = octets.mid(0, 4).join(u'.');
            c.insert(QStringLiteral("mask"), octets.mid(4, 4).join(u'.'));
        }
        c.insert(QStringLiteral("address"), addr);
        c.insert(QStringLiteral("gateway"), f.value(4));
        c.insert(QStringLiteral("dns1"), f.value(5));
        c.insert(QStringLiteral("dns2"), f.value(6));
        out << c;
    }
    return out;
}

QVariantMap qicsgp(const QStringList &lines)
{
    QVariantMap m;
    bool found = false;
    const QStringList f = firstFields(lines, QStringLiteral("+QICSGP"), &found);
    if (!found || f.isEmpty()) return m;
    static const char *types[] = { "?", "IPv4", "IPv6", "IPv4v6" };
    const int type = f.value(0).toInt();
    m.insert(QStringLiteral("type"), type);
    m.insert(QStringLiteral("typeText"), QString::fromLatin1(type >= 1 && type <= 3 ? types[type] : types[0]));
    m.insert(QStringLiteral("apn"), f.value(1));
    m.insert(QStringLiteral("user"), f.value(2));
    m.insert(QStringLiteral("hasPassword"), !f.value(3).isEmpty());
    static const char *auth[] = { "None", "PAP", "CHAP", "PAP or CHAP" };
    const int a = f.value(4).toInt();
    m.insert(QStringLiteral("auth"), a);
    m.insert(QStringLiteral("authText"), QString::fromLatin1(a >= 0 && a <= 3 ? auth[a] : "?"));
    return m;
}

QVariantMap qgdcnt(const QStringList &lines)
{
    QVariantMap m;
    bool found = false;
    const QStringList f = firstFields(lines, QStringLiteral("+QGDCNT"), &found);
    if (!found || f.size() < 2) return m;
    m.insert(QStringLiteral("sent"), f.value(0).toLongLong());
    m.insert(QStringLiteral("received"), f.value(1).toLongLong());
    return m;
}

QVariantList qcrmcall(const QStringList &lines)
{
    QVariantList out;
    for (const QStringList &f : allFields(lines, QStringLiteral("$QCRMCALL"))) {
        QVariantMap c;
        c.insert(QStringLiteral("instance"), f.value(0).toInt());
        c.insert(QStringLiteral("ipType"), f.value(1));
        out << c;
    }
    return out;
}

// ---------------------------------------------------------------- health

QVariantList qtemp(const QStringList &lines)
{
    QVariantList out;
    const QList<QStringList> all = allFields(lines, QStringLiteral("+QTEMP"));
    if (all.size() == 1 && all.first().size() >= 2 && !all.first().at(0).isEmpty()
        && all.first().at(0).at(0).isDigit()) {
        static const char *names[] = { "PMIC", "XO", "PA" };
        const QStringList &f = all.first();
        for (int i = 0; i < f.size(); ++i) {
            QVariantMap t;
            t.insert(QStringLiteral("name"), QString::fromLatin1(i < 3 ? names[i] : "Sensor"));
            t.insert(QStringLiteral("celsius"), f.at(i).toInt());
            out << t;
        }
        return out;
    }
    for (const QStringList &f : all) { // newer firmware: one "name","value" per line
        if (f.size() < 2) continue;
        QVariantMap t;
        t.insert(QStringLiteral("name"), f.at(0));
        t.insert(QStringLiteral("celsius"), f.at(1).toInt());
        out << t;
    }
    return out;
}

QVariantMap cbc(const QStringList &lines)
{
    QVariantMap m;
    bool found = false;
    const QStringList f = firstFields(lines, QStringLiteral("+CBC"), &found);
    if (!found || f.size() < 3) return m;
    m.insert(QStringLiteral("status"), f.value(0).toInt());
    m.insert(QStringLiteral("percent"), f.value(1).toInt());
    m.insert(QStringLiteral("millivolts"), f.value(2).toInt());
    return m;
}

QVariantMap qadc(const QStringList &lines)
{
    QVariantMap m;
    bool found = false;
    const QStringList f = firstFields(lines, QStringLiteral("+QADC"), &found);
    if (!found || f.size() < 2) return m;
    m.insert(QStringLiteral("status"), f.value(0).toInt());
    m.insert(QStringLiteral("millivolts"), f.value(1).toInt());
    return m;
}

QVariantMap cclk(const QStringList &lines)
{
    QVariantMap m;
    const QString text = firstFields(lines, QStringLiteral("+CCLK")).value(0);
    if (text.isEmpty()) return m;
    m.insert(QStringLiteral("text"), text);
    // yy/MM/dd,hh:mm:ss±zz with the zone in quarter hours.
    static const QRegularExpression re(
        QStringLiteral("^(\\d{2})/(\\d{2})/(\\d{2}),(\\d{2}):(\\d{2}):(\\d{2})([+-]\\d{1,2})?"));
    const auto match = re.match(text);
    if (!match.hasMatch()) return m;
    const QDate date(2000 + match.captured(1).toInt(), match.captured(2).toInt(), match.captured(3).toInt());
    const QTime time(match.captured(4).toInt(), match.captured(5).toInt(), match.captured(6).toInt());
    const int quarters = match.captured(7).isEmpty() ? 0 : match.captured(7).toInt();
    const int offsetMinutes = quarters * 15;
    m.insert(QStringLiteral("offsetMinutes"), offsetMinutes);
    const QDateTime local(date, time, QTimeZone::fromSecondsAheadOfUtc(offsetMinutes * 60));
    m.insert(QStringLiteral("iso"), local.toString(Qt::ISODate));
    m.insert(QStringLiteral("epochMs"), local.toMSecsSinceEpoch());
    return m;
}

QVariantMap qlts(const QStringList &lines)
{
    QVariantMap m;
    const QStringList f = firstFields(lines, QStringLiteral("+QLTS"));
    const QString text = f.value(0);
    if (text.isEmpty()) return m;
    m.insert(QStringLiteral("text"), text);
    static const QRegularExpression re(
        QStringLiteral("^(\\d{4})/(\\d{2})/(\\d{2}),(\\d{2}):(\\d{2}):(\\d{2})([+-]\\d{1,2})?,?(\\d)?"));
    const auto match = re.match(text + (f.size() > 1 ? u',' + f.value(1) : QString()));
    if (!match.hasMatch()) return m;
    const QDate date(match.captured(1).toInt(), match.captured(2).toInt(), match.captured(3).toInt());
    const QTime time(match.captured(4).toInt(), match.captured(5).toInt(), match.captured(6).toInt());
    const int quarters = match.captured(7).isEmpty() ? 0 : match.captured(7).toInt();
    m.insert(QStringLiteral("offsetMinutes"), quarters * 15);
    m.insert(QStringLiteral("dst"), match.captured(8).toInt());
    m.insert(QStringLiteral("iso"), QDateTime(date, time, QTimeZone::UTC).toString(Qt::ISODate));
    return m;
}

int cfun(const QStringList &lines)
{
    bool ok = false;
    const int v = firstFields(lines, QStringLiteral("+CFUN")).value(0).toInt(&ok);
    return ok ? v : -1;
}

// ---------------------------------------------------------------- GNSS

QVariant qgps(const QStringList &lines)
{
    bool found = false;
    const QStringList f = firstFields(lines, QStringLiteral("+QGPS"), &found);
    if (!found || f.isEmpty()) return {};
    return f.value(0).trimmed() == QLatin1String("1");
}

QVariantMap qgpsloc(const QStringList &lines)
{
    QVariantMap m;
    bool found = false;
    const QStringList f = firstFields(lines, QStringLiteral("+QGPSLOC"), &found);
    if (!found || f.size() < 11) return m;
    m.insert(QStringLiteral("utc"), f.value(0));
    putIf(m, QStringLiteral("lat"), numOrNull(f.value(1)));
    putIf(m, QStringLiteral("lon"), numOrNull(f.value(2)));
    putIf(m, QStringLiteral("hdop"), numOrNull(f.value(3)));
    putIf(m, QStringLiteral("alt"), numOrNull(f.value(4)));
    putIf(m, QStringLiteral("fix"), intOrNull(f.value(5)));
    putIf(m, QStringLiteral("cog"), numOrNull(f.value(6)));
    putIf(m, QStringLiteral("speedKmh"), numOrNull(f.value(7)));
    putIf(m, QStringLiteral("speedKnots"), numOrNull(f.value(8)));
    m.insert(QStringLiteral("date"), f.value(9));
    putIf(m, QStringLiteral("sats"), intOrNull(f.value(10)));
    return m;
}

QStringList qgpscfg(const QStringList &lines, const QString &key)
{
    for (const QStringList &f : allFields(lines, QStringLiteral("+QGPSCFG"))) {
        if (f.value(0).compare(key, Qt::CaseInsensitive) == 0) return f.mid(1);
    }
    return {};
}

// ---------------------------------------------------------------- URC-completed

bool qpingComplete(const QStringList &urcLines)
{
    for (const QString &l : urcLines) {
        const QStringList f = AtParse::fields(l);
        // Summary: +QPING: <res>,<sent>,<rcvd>,<lost>,<min>,<max>,<avg>
        if (f.size() == 7 && !f.at(1).contains(u'.') && !f.at(1).contains(u':')) return true;
        // Error without summary: +QPING: <err>
        if (f.size() == 1 && f.at(0).toInt() != 0) return true;
    }
    return false;
}

QVariantMap qping(const QStringList &urcLines)
{
    QVariantMap m;
    QVariantList replies;
    for (const QString &l : urcLines) {
        const QStringList f = AtParse::fields(l);
        if (f.size() == 7 && !f.at(1).contains(u'.') && !f.at(1).contains(u':')) {
            m.insert(QStringLiteral("result"), f.at(0).toInt());
            m.insert(QStringLiteral("sent"), f.at(1).toInt());
            m.insert(QStringLiteral("received"), f.at(2).toInt());
            m.insert(QStringLiteral("lost"), f.at(3).toInt());
            m.insert(QStringLiteral("min"), f.at(4).toInt());
            m.insert(QStringLiteral("max"), f.at(5).toInt());
            m.insert(QStringLiteral("avg"), f.at(6).toInt());
        } else if (f.size() >= 5) {
            QVariantMap r;
            r.insert(QStringLiteral("result"), f.at(0).toInt());
            r.insert(QStringLiteral("ip"), f.at(1));
            r.insert(QStringLiteral("bytes"), f.at(2).toInt());
            r.insert(QStringLiteral("timeMs"), f.at(3).toInt());
            r.insert(QStringLiteral("ttl"), f.at(4).toInt());
            replies << r;
        } else if (f.size() == 1) {
            m.insert(QStringLiteral("result"), f.at(0).toInt());
        }
    }
    m.insert(QStringLiteral("replies"), replies);
    return m;
}

bool dnsgipComplete(const QStringList &urcLines)
{
    int expected = -1;
    int got = 0;
    for (const QString &l : urcLines) {
        const QStringList f = AtParse::fields(l);
        if (f.value(0) != QLatin1String("dnsgip")) continue;
        bool ok = false;
        const int err = f.value(1).toInt(&ok);
        if (ok && expected < 0) {
            if (err != 0) return true;
            expected = f.value(2).toInt();
        } else {
            ++got;
        }
    }
    return expected >= 0 && got >= expected;
}

QVariantMap dnsgip(const QStringList &urcLines)
{
    QVariantMap m;
    QStringList addrs;
    bool header = false;
    for (const QString &l : urcLines) {
        const QStringList f = AtParse::fields(l);
        if (f.value(0) != QLatin1String("dnsgip")) continue;
        bool ok = false;
        const int err = f.value(1).toInt(&ok);
        if (ok && !header) {
            header = true;
            m.insert(QStringLiteral("error"), err);
            if (f.size() > 3) m.insert(QStringLiteral("ttl"), f.value(3).toInt());
        } else {
            addrs << f.value(1);
        }
    }
    m.insert(QStringLiteral("addresses"), addrs);
    return m;
}

bool qntpComplete(const QStringList &urcLines)
{
    return !urcLines.isEmpty();
}

QVariantMap qntp(const QStringList &urcLines)
{
    QVariantMap m;
    if (urcLines.isEmpty()) return m;
    const QStringList f = AtParse::fields(urcLines.first());
    m.insert(QStringLiteral("error"), f.value(0).toInt());
    m.insert(QStringLiteral("time"), f.value(1));
    return m;
}

// ---------------------------------------------------------------- hex helpers

QByteArray fromHex(const QString &hex)
{
    return QByteArray::fromHex(hex.toLatin1());
}

QString decodeGsmAlphaHex(const QString &hex)
{
    const QByteArray bytes = fromHex(hex);
    if (bytes.isEmpty()) return {};
    // UCS2 coding (0x80 prefix) per TS 31.102 annex A.
    if (quint8(bytes.at(0)) == 0x80) {
        QString out;
        for (int i = 1; i + 1 < bytes.size(); i += 2) {
            const char16_t c = char16_t((quint8(bytes.at(i)) << 8) | quint8(bytes.at(i + 1)));
            if (c == 0xFFFF) break;
            out += QChar(c);
        }
        return out;
    }
    QString out;
    for (char b : bytes) {
        const quint8 c = quint8(b);
        if (c == 0xFF) break;
        // GSM default alphabet matches ASCII for letters and digits; map the
        // common exceptions and keep everything printable.
        if (c == 0x00) out += u'@';
        else if (c == 0x02) out += u'$';
        else if (c == 0x11) out += u'_';
        else if (c >= 0x20 && c < 0x7f) out += QChar(c);
        else out += u'?';
    }
    return out.trimmed();
}

} // namespace Ec25Parsers
