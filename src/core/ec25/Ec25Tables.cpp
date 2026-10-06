#include "ec25/Ec25Tables.h"

#include <QtMath>

namespace Ec25Tables {

const QList<LteBand> &lteBands()
{
    static const QList<LteBand> bands = {
        { 1, 2110.0, 0, 599, 1920.0, 18000, false },
        { 2, 1930.0, 600, 1199, 1850.0, 18600, false },
        { 3, 1805.0, 1200, 1949, 1710.0, 19200, false },
        { 4, 2110.0, 1950, 2399, 1710.0, 19950, false },
        { 5, 869.0, 2400, 2649, 824.0, 20400, false },
        { 7, 2620.0, 2750, 3449, 2500.0, 20750, false },
        { 8, 925.0, 3450, 3799, 880.0, 21450, false },
        { 12, 729.0, 5010, 5179, 699.0, 23010, false },
        { 13, 746.0, 5180, 5279, 777.0, 23180, false },
        { 17, 734.0, 5730, 5849, 704.0, 23730, false },
        { 18, 860.0, 5850, 5999, 815.0, 23850, false },
        { 19, 875.0, 6000, 6149, 830.0, 24000, false },
        { 20, 791.0, 6150, 6449, 832.0, 24150, false },
        { 25, 1930.0, 8040, 8689, 1850.0, 26040, false },
        { 26, 859.0, 8690, 9039, 814.0, 26690, false },
        { 28, 758.0, 9210, 9659, 703.0, 27210, false },
        { 38, 2570.0, 37750, 38249, 0, 0, true },
        { 39, 1880.0, 38250, 38649, 0, 0, true },
        { 40, 2300.0, 38650, 39649, 0, 0, true },
        { 41, 2496.0, 39650, 41589, 0, 0, true },
        { 65, 2110.0, 65536, 66435, 1920.0, 131072, false },
        { 66, 2110.0, 66436, 67335, 1710.0, 131972, false },
        { 71, 617.0, 68586, 68935, 663.0, 133122, false },
        { 85, 728.0, 70366, 70545, 698.0, 134002, false },
    };
    return bands;
}

const LteBand *lteBandForEarfcn(int earfcn)
{
    for (const LteBand &b : lteBands())
        if (earfcn >= b.nOffsDl && earfcn <= b.nDlMax) return &b;
    return nullptr;
}

double lteDlFrequencyMHz(int earfcn)
{
    const LteBand *b = lteBandForEarfcn(earfcn);
    if (!b) return 0;
    return b->dlLowMHz + 0.1 * (earfcn - b->nOffsDl);
}

double lteUlFrequencyMHz(int earfcn)
{
    const LteBand *b = lteBandForEarfcn(earfcn);
    if (!b) return 0;
    if (b->tdd) return lteDlFrequencyMHz(earfcn);
    const int nUl = earfcn - b->nOffsDl + b->nOffsUl;
    return b->ulLowMHz + 0.1 * (nUl - b->nOffsUl);
}

double lteBandwidthMHz(int index)
{
    static const double bw[] = { 1.4, 3, 5, 10, 15, 20 };
    return (index >= 0 && index < 6) ? bw[index] : 0;
}

double utraDlFrequencyMHz(int uarfcn)
{
    return uarfcn > 0 ? uarfcn / 5.0 : 0;
}

QList<int> lteBandsFromMask(quint64 mask)
{
    QList<int> out;
    for (int bit = 0; bit < 64; ++bit)
        if (mask & (quint64(1) << bit)) out << bit + 1;
    return out;
}

quint64 lteMaskFromBands(const QList<int> &bands)
{
    quint64 mask = 0;
    for (int b : bands)
        if (b >= 1 && b <= 64) mask |= quint64(1) << (b - 1);
    return mask;
}

const QList<GwBandBit> &gwBandBits()
{
    static const QList<GwBandBit> bits = {
        { 0x1, "GSM 900" },     { 0x2, "GSM 1800" },     { 0x4, "GSM 850" },
        { 0x8, "GSM 1900" },    { 0x10, "WCDMA 2100" },  { 0x20, "WCDMA 1900" },
        { 0x40, "WCDMA 850" },  { 0x80, "WCDMA 900" },   { 0x100, "WCDMA 800" },
        { 0x200, "WCDMA 1700" },
    };
    return bits;
}

QStringList gwBandsFromMask(quint32 mask)
{
    QStringList out;
    for (const GwBandBit &b : gwBandBits())
        if (mask & b.bit) out << QString::fromLatin1(b.label);
    return out;
}

QList<int> ec25eLteBands()
{
    return { 1, 3, 5, 7, 8, 20, 38, 40, 41 };
}

QString regStatusText(int stat)
{
    switch (stat) {
    case 0: return QStringLiteral("Not registered");
    case 1: return QStringLiteral("Registered (home)");
    case 2: return QStringLiteral("Searching");
    case 3: return QStringLiteral("Registration denied");
    case 4: return QStringLiteral("Unknown");
    case 5: return QStringLiteral("Registered (roaming)");
    case 6: return QStringLiteral("Registered SMS only (home)");
    case 7: return QStringLiteral("Registered SMS only (roaming)");
    case 8: return QStringLiteral("Emergency only");
    default: return QStringLiteral("—");
    }
}

QString actText(int act)
{
    switch (act) {
    case 0: return QStringLiteral("GSM");
    case 1: return QStringLiteral("GSM Compact");
    case 2: return QStringLiteral("UTRAN");
    case 3: return QStringLiteral("GSM/EGPRS");
    case 4: return QStringLiteral("UTRAN/HSDPA");
    case 5: return QStringLiteral("UTRAN/HSUPA");
    case 6: return QStringLiteral("UTRAN/HSPA");
    case 7: return QStringLiteral("LTE");
    case 8: return QStringLiteral("EC-GSM-IoT");
    case 9: return QStringLiteral("NB-IoT");
    case 100: return QStringLiteral("CDMA");
    default: return QStringLiteral("—");
    }
}

QString copsModeText(int mode)
{
    switch (mode) {
    case 0: return QStringLiteral("Automatic");
    case 1: return QStringLiteral("Manual");
    case 2: return QStringLiteral("Deregistered");
    case 3: return QStringLiteral("Format only");
    case 4: return QStringLiteral("Manual/automatic");
    default: return QStringLiteral("—");
    }
}

QString nwScanModeText(int mode)
{
    switch (mode) {
    case 0: return QStringLiteral("Automatic");
    case 1: return QStringLiteral("GSM only");
    case 2: return QStringLiteral("WCDMA only");
    case 3: return QStringLiteral("LTE only");
    default: return QStringLiteral("—");
    }
}

QString serviceDomainText(int v)
{
    switch (v) {
    case 0: return QStringLiteral("CS only");
    case 1: return QStringLiteral("PS only");
    case 2: return QStringLiteral("CS and PS");
    default: return QStringLiteral("—");
    }
}

QString roamServiceText(int v)
{
    switch (v) {
    case 1: return QStringLiteral("Disabled");
    case 2: return QStringLiteral("Enabled");
    case 255: return QStringLiteral("Automatic");
    default: return QStringLiteral("—");
    }
}

QString usbNetText(int v)
{
    switch (v) {
    case 0: return QStringLiteral("QMI / RmNet");
    case 1: return QStringLiteral("ECM");
    case 2: return QStringLiteral("MBIM");
    case 3: return QStringLiteral("RNDIS");
    default: return QStringLiteral("—");
    }
}

QString cfunText(int v)
{
    switch (v) {
    case 0: return QStringLiteral("Minimum (radio off)");
    case 1: return QStringLiteral("Full");
    case 4: return QStringLiteral("Flight mode");
    default: return QStringLiteral("Level %1").arg(v);
    }
}

QString simInitText(int v)
{
    QStringList parts;
    if (v & 1) parts << QStringLiteral("CPIN ready");
    if (v & 2) parts << QStringLiteral("SMS ready");
    if (v & 4) parts << QStringLiteral("Phonebook ready");
    return parts.isEmpty() ? QStringLiteral("Initialising") : parts.join(QStringLiteral(", "));
}

int rsrpQuality(double dbm)
{
    if (dbm >= 0 || dbm < -140) return 0;
    if (dbm >= -80) return 4;
    if (dbm >= -90) return 3;
    if (dbm >= -100) return 2;
    return 1;
}

int rsrqQuality(double db)
{
    if (db >= 0 || db < -30) return 0;
    if (db >= -10) return 4;
    if (db >= -15) return 3;
    if (db >= -20) return 2;
    return 1;
}

int sinrQuality(double db)
{
    if (db >= 20) return 4;
    if (db >= 13) return 3;
    if (db >= 0) return 2;
    return 1;
}

int rssiQuality(double dbm)
{
    if (dbm >= 0 || dbm < -120) return 0;
    if (dbm >= -65) return 4;
    if (dbm >= -75) return 3;
    if (dbm >= -85) return 2;
    return 1;
}

int rscpQuality(double dbm)
{
    if (dbm >= 0 || dbm < -121) return 0;
    if (dbm >= -75) return 4;
    if (dbm >= -85) return 3;
    if (dbm >= -95) return 2;
    return 1;
}

int ecioQuality(double db)
{
    if (db > 0 || db < -30) return 0;
    if (db >= -6) return 4;
    if (db >= -10) return 3;
    if (db >= -14) return 2;
    return 1;
}

QString qualityText(int q)
{
    switch (q) {
    case 4: return QStringLiteral("Excellent");
    case 3: return QStringLiteral("Good");
    case 2: return QStringLiteral("Fair");
    case 1: return QStringLiteral("Poor");
    default: return QStringLiteral("No signal");
    }
}

int rsrpPercent(double dbm)
{
    if (dbm >= 0 || dbm < -140) return 0;
    const double pct = (dbm + 125.0) / (125.0 - 75.0) * 100.0;
    return qBound(0, int(qRound(pct)), 100);
}

} // namespace Ec25Tables
