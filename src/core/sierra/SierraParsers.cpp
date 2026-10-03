#include "sierra/SierraParsers.h"

#include "at/AtParse.h"
#include "ec25/Ec25Tables.h"

#include <QRegularExpression>

namespace T = Ec25Tables;

namespace SierraParsers {
namespace {

// Splits "Key: value<TAB>Key2: value2" into ordered pairs.
QList<QPair<QString, QString>> keyValues(const QString &line)
{
    QList<QPair<QString, QString>> out;
    const QStringList segments = line.split(QRegularExpression(QStringLiteral("\\t+")), Qt::SkipEmptyParts);
    for (const QString &seg : segments) {
        const int colon = seg.indexOf(u':');
        if (colon <= 0) continue;
        out.append({ seg.left(colon).trimmed(), seg.mid(colon + 1).trimmed() });
    }
    return out;
}

QString valueAfter(const QStringList &lines, const QString &key)
{
    for (const QString &l : lines) {
        const QString t = l.trimmed();
        if (t.startsWith(key, Qt::CaseInsensitive)) return t.mid(key.size()).trimmed();
    }
    return {};
}

QVariant number(const QString &s)
{
    bool ok = false;
    const QString t = s.trimmed();
    const double d = t.toDouble(&ok);
    if (!ok) return {};
    if (!t.contains(u'.')) return int(d);
    return d;
}

void putIf(QVariantMap &m, const QString &key, const QVariant &v)
{
    if (v.isValid()) m.insert(key, v);
}

int bandwidthIndexToMHzIndex(const QString &s)
{
    bool ok = false;
    const int v = s.toInt(&ok);
    return ok ? v : -1;
}

void addCellIdentity(QVariantMap &serving, const QString &ciHex)
{
    bool ok = false;
    const quint32 ci = ciHex.toUInt(&ok, 16);
    if (!ok) return;
    serving.insert(QStringLiteral("ci"), int(ci));
    serving.insert(QStringLiteral("ciHex"), QString::number(ci, 16).toUpper());
    serving.insert(QStringLiteral("enbId"), int(ci >> 8));
    serving.insert(QStringLiteral("sector"), int(ci & 0xff));
}

void addEarfcn(QVariantMap &m, int earfcn)
{
    m.insert(QStringLiteral("earfcn"), earfcn);
    if (const auto *b = T::lteBandForEarfcn(earfcn)) {
        m.insert(QStringLiteral("dlMHz"), T::lteDlFrequencyMHz(earfcn));
        m.insert(QStringLiteral("ulMHz"), T::lteUlFrequencyMHz(earfcn));
        if (!m.contains(QStringLiteral("band"))) m.insert(QStringLiteral("band"), b->band);
        m.insert(QStringLiteral("duplex"), b->tdd ? QStringLiteral("TDD") : QStringLiteral("FDD"));
    }
}

// Zips whitespace-separated data tokens against header column names,
// aligning from the right when a header has more words than columns.
QVariantMap zipRow(const QStringList &header, const QStringList &row)
{
    QVariantMap m;
    const int offset = int(header.size()) - int(row.size());
    for (int i = 0; i < row.size(); ++i) {
        const int h = i + qMax(0, offset);
        if (h < header.size()) m.insert(header.at(h), row.at(i));
    }
    return m;
}

const QList<QPair<quint64, const char *>> &gwBits()
{
    static const QList<QPair<quint64, const char *>> bits = {
        { 0x80ULL, "GSM 1800" },
        { 0x100ULL, "GSM 900E" },
        { 0x200ULL, "GSM 900P" },
        { 0x80000ULL, "GSM 850" },
        { 0x200000ULL, "GSM 1900" },
        { 0x400000ULL, "WCDMA 2100 (B1)" },
        { 0x800000ULL, "WCDMA 1900 (B2)" },
        { 0x4000000ULL, "WCDMA 850 (B5)" },
        { 0x2000000000000ULL, "WCDMA 900 (B8)" },
        { 0x4000000000000ULL, "WCDMA 1700 (B9)" },
    };
    return bits;
}

QVariantList intList(const QList<int> &l)
{
    QVariantList out;
    for (int v : l) out << v;
    return out;
}

} // namespace

QStringList gwBandsFromMask(quint64 mask)
{
    QStringList out;
    for (const auto &b : gwBits())
        if (mask & b.first) out << QString::fromLatin1(b.second);
    return out;
}

QVariantMap gstatus(const QStringList &lines)
{
    QVariantMap serving, signal, out;
    for (const QString &raw : lines) {
        const auto pairs = keyValues(raw);
        if (pairs.isEmpty()) continue;
        const QString lineKey = pairs.first().first;
        for (const auto &kv : pairs) {
            const QString &k = kv.first;
            const QString &v = kv.second;
            if (k == QLatin1String("Temperature")) putIf(out, QStringLiteral("temperature"), number(v));
            else if (k == QLatin1String("Mode")) out.insert(QStringLiteral("mode"), v);
            else if (k == QLatin1String("System mode")) {
                serving.insert(QStringLiteral("rat"), v);
                signal.insert(QStringLiteral("sysmode"), v);
            }
            else if (k == QLatin1String("PS state")) out.insert(QStringLiteral("psState"), v);
            else if (k == QLatin1String("LTE band")) {
                static const QRegularExpression b(QStringLiteral("B(\\d+)"));
                const auto m = b.match(v);
                if (m.hasMatch()) serving.insert(QStringLiteral("band"), m.captured(1).toInt());
            }
            else if (k == QLatin1String("LTE bw")) {
                const double mhz = v.section(u' ', 0, 0).toDouble();
                if (mhz > 0) serving.insert(QStringLiteral("dlBwMHz"), mhz);
            }
            else if (k == QLatin1String("LTE Rx chan")) {
                bool ok = false;
                const int e = v.toInt(&ok);
                if (ok) addEarfcn(serving, e);
            }
            else if (k == QLatin1String("LTE Tx chan")) putIf(serving, QStringLiteral("ulEarfcn"), number(v));
            else if (k == QLatin1String("LTE CA state")) out.insert(QStringLiteral("caState"), v);
            else if (k == QLatin1String("EMM state")) out.insert(QStringLiteral("emmState"), v);
            else if (k == QLatin1String("RRC state")) out.insert(QStringLiteral("rrcState"), v);
            else if (k == QLatin1String("PCC RxM RSSI")) putIf(signal, QStringLiteral("rssi"), number(v));
            else if (k == QLatin1String("PCC RxD RSSI")) putIf(signal, QStringLiteral("rssiRxD"), number(v));
            else if (k == QLatin1String("RSRP (dBm)")) {
                // Two per status: main antenna (after RxM RSSI) then diversity.
                if (lineKey == QLatin1String("PCC RxD RSSI")) putIf(signal, QStringLiteral("rsrpRxD"), number(v));
                else putIf(signal, QStringLiteral("rsrp"), number(v));
            }
            else if (k == QLatin1String("RSRQ (dB)")) putIf(signal, QStringLiteral("rsrq"), number(v));
            else if (k == QLatin1String("SINR (dB)")) putIf(signal, QStringLiteral("sinr"), number(v));
            else if (k == QLatin1String("Tx Power")) putIf(serving, QStringLiteral("txPower"), number(v));
            else if (k == QLatin1String("TAC")) {
                const QString hex = v.section(u' ', 0, 0);
                bool ok = false;
                const int tac = hex.toInt(&ok, 16);
                if (ok) {
                    serving.insert(QStringLiteral("tac"), tac);
                    serving.insert(QStringLiteral("tacHex"), hex.toUpper());
                }
            }
            else if (k == QLatin1String("Cell ID")) addCellIdentity(serving, v.section(u' ', 0, 0));
            // WCDMA status lines
            else if (k == QLatin1String("WCDMA band")) serving.insert(QStringLiteral("wcdmaBand"), v);
            else if (k == QLatin1String("WCDMA channel")) putIf(serving, QStringLiteral("uarfcn"), number(v));
            else if (k == QLatin1String("RSSI (dBm)")) putIf(signal, QStringLiteral("rssi"), number(v));
            else if (k == QLatin1String("RSCP (dBm)")) putIf(signal, QStringLiteral("rscp"), number(v));
            else if (k == QLatin1String("ECIO (dB)")) putIf(signal, QStringLiteral("ecio"), number(v));
        }
    }
    for (const char *k : { "rsrp", "rsrq", "rssi", "sinr" }) {
        const QString key = QString::fromLatin1(k);
        if (signal.contains(key)) serving.insert(key, signal.value(key));
    }
    if (out.contains(QStringLiteral("rrcState"))) serving.insert(QStringLiteral("state"), out.value(QStringLiteral("rrcState")));
    out.insert(QStringLiteral("serving"), serving);
    out.insert(QStringLiteral("signal"), signal);
    return out;
}

QVariantMap lteinfo(const QStringList &lines)
{
    QVariantMap serving;
    QVariantList neighbours;
    QString section;
    QStringList header;
    int servingEarfcn = -1;
    QVariant servingPci;
    static const QRegularExpression sectionRe(QStringLiteral("^(Serving|IntraFreq|InterFreq|GSM|WCDMA|CDMA 1x|CDMA HRPD):\\s*(.*)$"));
    for (const QString &raw : lines) {
        const QString line = raw.trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1String("!LTEINFO"))) continue;
        const auto m = sectionRe.match(line);
        if (m.hasMatch()) {
            section = m.captured(1);
            header = m.captured(2).split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
            continue;
        }
        const QStringList row = line.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
        const QVariantMap r = zipRow(header, row);
        if (section == QLatin1String("Serving")) {
            const int earfcn = r.value(QStringLiteral("EARFCN")).toInt();
            servingEarfcn = earfcn;
            serving.insert(QStringLiteral("rat"), QStringLiteral("LTE"));
            putIf(serving, QStringLiteral("band"), number(r.value(QStringLiteral("Bd")).toString()));
            addEarfcn(serving, earfcn);
            putIf(serving, QStringLiteral("mcc"), number(r.value(QStringLiteral("MCC")).toString()));
            putIf(serving, QStringLiteral("mnc"), number(r.value(QStringLiteral("MNC")).toString()));
            const QVariant tac = number(r.value(QStringLiteral("TAC")).toString());
            if (tac.isValid()) {
                serving.insert(QStringLiteral("tac"), tac);
                serving.insert(QStringLiteral("tacHex"), QString::number(tac.toInt(), 16).toUpper());
            }
            addCellIdentity(serving, r.value(QStringLiteral("CID")).toString());
            const int dl = bandwidthIndexToMHzIndex(r.value(QStringLiteral("D")).toString());
            const int ul = bandwidthIndexToMHzIndex(r.value(QStringLiteral("U")).toString());
            if (dl >= 0) serving.insert(QStringLiteral("dlBwMHz"), T::lteBandwidthMHz(dl));
            if (ul >= 0) serving.insert(QStringLiteral("ulBwMHz"), T::lteBandwidthMHz(ul));
            servingPci = number(r.value(QStringLiteral("PCI")).toString());
            putIf(serving, QStringLiteral("pci"), servingPci);
            putIf(serving, QStringLiteral("rsrq"), number(r.value(QStringLiteral("RSRQ")).toString()));
            putIf(serving, QStringLiteral("rsrp"), number(r.value(QStringLiteral("RSRP")).toString()));
            putIf(serving, QStringLiteral("rssi"), number(r.value(QStringLiteral("RSSI")).toString()));
            putIf(serving, QStringLiteral("srxlev"), number(r.value(QStringLiteral("RXLV")).toString()));
        } else if (section == QLatin1String("IntraFreq") || section == QLatin1String("InterFreq")) {
            QVariantMap n;
            n.insert(QStringLiteral("rat"), QStringLiteral("LTE"));
            const bool intra = section == QLatin1String("IntraFreq");
            n.insert(QStringLiteral("kind"), intra ? QStringLiteral("intra") : QStringLiteral("inter"));
            const int earfcn = intra ? servingEarfcn : r.value(QStringLiteral("EARFCN")).toInt();
            if (earfcn > 0) {
                n.insert(QStringLiteral("earfcn"), earfcn);
                if (const auto *b = T::lteBandForEarfcn(earfcn)) {
                    n.insert(QStringLiteral("band"), b->band);
                    n.insert(QStringLiteral("dlMHz"), T::lteDlFrequencyMHz(earfcn));
                }
            }
            putIf(n, QStringLiteral("pci"), number(r.value(QStringLiteral("PCI")).toString()));
            // The intra-frequency list repeats the serving cell itself.
            if (intra && servingPci.isValid() && n.value(QStringLiteral("pci")) == servingPci) continue;
            putIf(n, QStringLiteral("rsrq"), number(r.value(QStringLiteral("RSRQ")).toString()));
            putIf(n, QStringLiteral("rsrp"), number(r.value(QStringLiteral("RSRP")).toString()));
            putIf(n, QStringLiteral("rssi"), number(r.value(QStringLiteral("RSSI")).toString()));
            putIf(n, QStringLiteral("srxlev"), number(r.value(QStringLiteral("RXLV")).toString()));
            putIf(n, QStringLiteral("priority"), number(r.value(QStringLiteral("Priority")).toString()));
            if (n.contains(QStringLiteral("pci"))) neighbours << n;
        } else if (section == QLatin1String("WCDMA")) {
            QVariantMap n;
            n.insert(QStringLiteral("rat"), QStringLiteral("WCDMA"));
            n.insert(QStringLiteral("kind"), QStringLiteral("wcdma"));
            const QVariant uarfcn = number(r.value(QStringLiteral("UARFCN")).toString());
            if (uarfcn.isValid()) {
                n.insert(QStringLiteral("uarfcn"), uarfcn);
                n.insert(QStringLiteral("dlMHz"), T::utraDlFrequencyMHz(uarfcn.toInt()));
            }
            putIf(n, QStringLiteral("psc"), number(r.value(QStringLiteral("PSC")).toString()));
            putIf(n, QStringLiteral("rscp"), number(r.value(QStringLiteral("RSCP")).toString()));
            putIf(n, QStringLiteral("ecno"), number(r.value(QStringLiteral("ECN0")).toString()));
            putIf(n, QStringLiteral("srxlev"), number(r.value(QStringLiteral("RXLV")).toString()));
            putIf(n, QStringLiteral("priority"), number(r.value(QStringLiteral("Prio")).toString()));
            if (n.contains(QStringLiteral("psc"))) neighbours << n;
        }
    }
    return { { QStringLiteral("serving"), serving }, { QStringLiteral("neighbours"), neighbours } };
}

namespace {

// "00, All bands,   0002000000400180 00000000080800C5 0000…" (AT!BAND?) or
// "00, All bands    0002000000400180 …" (AT!BAND=?, no comma after the name),
// with mask column names taken from the header ("GW Band Mask", …).
QVariantMap parseBandRow(const QString &line, const QStringList &maskColumns)
{
    QVariantMap m;
    const int comma = line.indexOf(u',');
    if (comma <= 0) return m;
    static const QRegularExpression separators(QStringLiteral("[\\s,]+"));
    static const QRegularExpression mask(QStringLiteral("^[0-9A-Fa-f]{16}$"));
    QStringList tokens = line.mid(comma + 1).split(separators, Qt::SkipEmptyParts);
    QStringList masks;
    while (!tokens.isEmpty() && mask.match(tokens.last()).hasMatch()) masks.prepend(tokens.takeLast());
    m.insert(QStringLiteral("value"), line.left(comma).trimmed());
    m.insert(QStringLiteral("label"), tokens.join(u' '));
    for (int i = 0; i < masks.size() && i < maskColumns.size(); ++i) m.insert(maskColumns.at(i), masks.at(i));
    bool ok = false;
    const quint64 l1 = m.value(QStringLiteral("lte1")).toString().toULongLong(&ok, 16);
    if (ok) {
        m.insert(QStringLiteral("lteMask"), QStringLiteral("0x%1").arg(l1, 0, 16));
        m.insert(QStringLiteral("lteBands"), intList(T::lteBandsFromMask(l1)));
    }
    const quint64 gw = m.value(QStringLiteral("gw")).toString().toULongLong(&ok, 16);
    if (ok) {
        m.insert(QStringLiteral("gwMask"), QStringLiteral("0x%1").arg(gw, 0, 16));
        m.insert(QStringLiteral("gwBands"), gwBandsFromMask(gw));
    }
    return m;
}

QStringList maskColumnsFromHeader(const QString &header)
{
    // Order of the mask columns differs between AT!BAND? and AT!BAND=?.
    QStringList cols;
    static const QRegularExpression re(QStringLiteral("(GW Band Mask|L Band Mask 1|L Band Mask 2|TDS Band Mask)"));
    auto it = re.globalMatch(header);
    while (it.hasNext()) {
        const QString name = it.next().captured(1);
        if (name.startsWith(QLatin1String("GW"))) cols << QStringLiteral("gw");
        else if (name.endsWith(QLatin1String("1"))) cols << QStringLiteral("lte1");
        else if (name.endsWith(QLatin1String("2"))) cols << QStringLiteral("lte2");
        else cols << QStringLiteral("tds");
    }
    return cols;
}

} // namespace

QVariantMap bandCurrent(const QStringList &lines)
{
    QStringList cols;
    for (const QString &raw : lines) {
        const QString line = raw.trimmed();
        if (line.startsWith(QLatin1String("Index"))) { cols = maskColumnsFromHeader(line); continue; }
        if (cols.isEmpty() || !QRegularExpression(QStringLiteral("^[0-9A-Fa-f]{2},")).match(line).hasMatch()) continue;
        QVariantMap row = parseBandRow(line, cols);
        QVariantMap out;
        out.insert(QStringLiteral("presetIndex"), row.value(QStringLiteral("value")));
        out.insert(QStringLiteral("presetName"), row.value(QStringLiteral("label")));
        for (const char *k : { "gwMask", "lteMask", "lteBands", "gwBands" })
            if (row.contains(QString::fromLatin1(k))) out.insert(QString::fromLatin1(k), row.value(QString::fromLatin1(k)));
        return out;
    }
    return {};
}

QVariantMap bandList(const QStringList &lines)
{
    QStringList cols;
    QVariantList presets;
    QVariantList lteBands;
    QStringList gwBands;
    static const QRegularExpression legend(QStringLiteral("^([0-9A-Fa-f]{16})\\s+-\\s+(.+)$"));
    static const QRegularExpression lteLabel(QStringLiteral("^B(\\d+)$"));
    for (const QString &raw : lines) {
        const QString line = raw.trimmed();
        if (line.startsWith(QLatin1String("Index"))) { cols = maskColumnsFromHeader(line); continue; }
        const auto lm = legend.match(line);
        if (lm.hasMatch()) {
            // LTE legend entries read "B20"; WCDMA ones "B8  (900)"; GSM "G1800".
            const QString label = lm.captured(2).simplified();
            const auto band = lteLabel.match(label);
            if (band.hasMatch()) lteBands.prepend(band.captured(1).toInt());
            else gwBands << label;
            continue;
        }
        if (cols.isEmpty() || !QRegularExpression(QStringLiteral("^[0-9A-Fa-f]{2},")).match(line).hasMatch()) continue;
        QVariantMap row = parseBandRow(line, cols);
        row.remove(QStringLiteral("gw"));
        row.remove(QStringLiteral("lte1"));
        row.remove(QStringLiteral("lte2"));
        row.remove(QStringLiteral("tds"));
        presets << row;
    }
    std::sort(lteBands.begin(), lteBands.end(), [](const QVariant &a, const QVariant &b) { return a.toInt() < b.toInt(); });
    return { { QStringLiteral("presets"), presets }, { QStringLiteral("lteBands"), lteBands }, { QStringLiteral("gwBands"), gwBands } };
}

QVariantMap selrat(const QStringList &lines)
{
    const QStringList f = AtParse::firstFields(lines, QStringLiteral("!SELRAT"));
    if (f.isEmpty()) return {};
    return { { QStringLiteral("value"), f.value(0).trimmed() }, { QStringLiteral("text"), f.value(1).trimmed() } };
}

QVariantList selratList(const QStringList &lines)
{
    QVariantList out;
    static const QRegularExpression row(QStringLiteral("^([0-9]{2}),\\s*(.+)$"));
    for (const QString &raw : lines) {
        const auto m = row.match(raw.trimmed());
        if (m.hasMatch()) out << QVariantMap{ { QStringLiteral("value"), m.captured(1) }, { QStringLiteral("label"), m.captured(2).trimmed() } };
    }
    return out;
}

QVariantMap pctemp(const QStringList &lines)
{
    QVariantMap m;
    const QString state = valueAfter(lines, QStringLiteral("Temp state:"));
    if (!state.isEmpty()) m.insert(QStringLiteral("state"), state);
    const QString t = valueAfter(lines, QStringLiteral("Temperature:"));
    bool ok = false;
    const double c = t.section(u' ', 0, 0).toDouble(&ok);
    if (ok) m.insert(QStringLiteral("celsius"), c);
    return m;
}

QVariantMap pcvolt(const QStringList &lines)
{
    QVariantMap m;
    const QString state = valueAfter(lines, QStringLiteral("Volt state:"));
    if (!state.isEmpty()) m.insert(QStringLiteral("state"), state);
    const QString v = valueAfter(lines, QStringLiteral("Power supply voltage:"));
    bool ok = false;
    const int mv = v.section(u' ', 0, 0).toInt(&ok);
    if (ok) m.insert(QStringLiteral("millivolts"), mv);
    return m;
}

QVariantMap ccid(const QStringList &lines)
{
    QVariantMap m;
    const QStringList f = AtParse::firstFields(lines, QStringLiteral("+CCID"));
    QString iccid = f.value(0).trimmed();
    while (iccid.endsWith(u'F') || iccid.endsWith(u'f')) iccid.chop(1);
    if (!iccid.isEmpty()) m.insert(QStringLiteral("iccid"), iccid);
    const QString eid = f.value(1).trimmed();
    if (eid.size() == 32) m.insert(QStringLiteral("eid"), eid);
    return m;
}

QVariantMap cpinr(const QStringList &lines)
{
    QVariantMap m;
    for (const QStringList &f : AtParse::allFields(lines, QStringLiteral("+CPINR"))) {
        const QString code = f.value(0).trimmed().toUpper();
        const int n = f.value(1).toInt();
        if (code == QLatin1String("SIM PIN")) m.insert(QStringLiteral("pin1"), n);
        else if (code == QLatin1String("SIM PUK")) m.insert(QStringLiteral("puk1"), n);
        else if (code == QLatin1String("SIM PIN2")) m.insert(QStringLiteral("pin2"), n);
        else if (code == QLatin1String("SIM PUK2")) m.insert(QStringLiteral("puk2"), n);
    }
    return m;
}

QVariantMap gpsstatus(const QStringList &lines)
{
    QVariantMap m;
    for (const QString &raw : lines) {
        const QString l = raw.trimmed();
        const int eq = l.indexOf(u'=');
        if (l.contains(QLatin1String("Fix Session Status")) && eq > 0) {
            const QString v = l.mid(eq + 1).trimmed();
            m.insert(QStringLiteral("sessionStatus"), v);
            m.insert(QStringLiteral("sessionActive"), v.compare(QLatin1String("ACTIVE"), Qt::CaseInsensitive) == 0);
        } else if (l.contains(QLatin1String("Last Fix Status")) && eq > 0) {
            m.insert(QStringLiteral("lastFix"), l.mid(eq + 1).trimmed());
        } else if (l.contains(QLatin1String("TTFF"), Qt::CaseInsensitive)) {
            static const QRegularExpression num(QStringLiteral("(\\d+(?:\\.\\d+)?)"));
            const auto n = num.match(l);
            if (n.hasMatch() && !l.startsWith(QLatin1String("No"))) m.insert(QStringLiteral("ttff"), n.captured(1).toDouble());
        }
    }
    return m;
}

QString gpsAutostartText(int function)
{
    switch (function) {
    case 0: return QStringLiteral("Disabled");
    case 1: return QStringLiteral("On boot");
    case 2: return QStringLiteral("When NMEA port opened");
    default: return QStringLiteral("Function %1").arg(function);
    }
}

QVariantMap gpsautostart(const QStringList &lines)
{
    QVariantMap m;
    for (const QString &raw : lines) {
        const QString l = raw.trimmed();
        const int colon = l.indexOf(u':');
        if (colon <= 0) continue;
        const QString k = l.left(colon).trimmed();
        const int v = l.mid(colon + 1).trimmed().section(u' ', 0, 0).toInt();
        if (k == QLatin1String("function")) {
            m.insert(QStringLiteral("function"), v);
            m.insert(QStringLiteral("functionText"), gpsAutostartText(v));
        } else if (k == QLatin1String("fixtype") || k == QLatin1String("maxtime") || k == QLatin1String("maxdist") || k == QLatin1String("fixrate")) {
            m.insert(k, v);
        }
    }
    return m;
}

QVariantMap gpsnmeaconfig(const QStringList &lines)
{
    QVariantMap m;
    const QString enabled = valueAfter(lines, QStringLiteral("Enabled:"));
    if (!enabled.isEmpty()) m.insert(QStringLiteral("enabled"), enabled == QLatin1String("1"));
    const QString rate = valueAfter(lines, QStringLiteral("Output Rate:"));
    if (!rate.isEmpty()) m.insert(QStringLiteral("rate"), rate.toInt());
    return m;
}

QVariantMap gpsxtra(const QStringList &lines)
{
    QVariantMap m;
    const QString e = valueAfter(lines, QStringLiteral("XTRA Data Enabled:"));
    if (!e.isEmpty()) m.insert(QStringLiteral("enabled"), e.toInt());
    const QString a = valueAfter(lines, QStringLiteral("XTRA Data Autodownload Enabled:"));
    if (!a.isEmpty()) m.insert(QStringLiteral("autodownload"), a == QLatin1String("1"));
    const QString v = valueAfter(lines, QStringLiteral("XTRA Data Validity Time:"));
    if (!v.isEmpty()) m.insert(QStringLiteral("validityHours"), v.toInt());
    return m;
}

QVariantMap priid(const QStringList &lines)
{
    QVariantMap m;
    const QString pn = valueAfter(lines, QStringLiteral("PRI Part Number:"));
    if (!pn.isEmpty()) m.insert(QStringLiteral("partNumber"), pn);
    const QString rev = valueAfter(lines, QStringLiteral("Revision:"));
    if (!rev.isEmpty()) m.insert(QStringLiteral("revision"), rev);
    const QString cust = valueAfter(lines, QStringLiteral("Customer:"));
    if (!cust.isEmpty()) m.insert(QStringLiteral("customer"), cust);
    const QString carrier = valueAfter(lines, QStringLiteral("Carrier PRI:"));
    if (!carrier.isEmpty()) m.insert(QStringLiteral("carrierPri"), carrier);
    return m;
}

QVariantMap impref(const QStringList &lines)
{
    QVariantMap m;
    const QString c = valueAfter(lines, QStringLiteral("current carrier name:"));
    if (!c.isEmpty()) m.insert(QStringLiteral("carrier"), c);
    const QString cfg = valueAfter(lines, QStringLiteral("current config name:"));
    if (!cfg.isEmpty()) m.insert(QStringLiteral("config"), cfg);
    const QString fw = valueAfter(lines, QStringLiteral("current fw version:"));
    if (!fw.isEmpty()) m.insert(QStringLiteral("firmware"), fw);
    return m;
}

QVariantMap usbcomp(const QStringList &lines)
{
    QVariantMap m;
    const QString idx = valueAfter(lines, QStringLiteral("Config Index:"));
    if (!idx.isEmpty()) m.insert(QStringLiteral("configIndex"), idx.toInt());
    const QString bits = valueAfter(lines, QStringLiteral("Interface bitmask:"));
    static const QRegularExpression re(QStringLiteral("^([0-9A-Fa-f]+)\\s*\\(([^)]*)\\)"));
    const auto match = re.match(bits);
    if (match.hasMatch()) {
        m.insert(QStringLiteral("bitmask"), match.captured(1));
        m.insert(QStringLiteral("interfaces"), match.captured(2));
    }
    return m;
}

} // namespace SierraParsers
