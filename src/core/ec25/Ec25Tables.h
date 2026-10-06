#pragma once

#include <QList>
#include <QString>
#include <QStringList>

// Static radio knowledge for the Quectel EC25 (LTE Cat 4, WCDMA, GSM).
namespace Ec25Tables {

struct LteBand
{
    int band = 0;
    double dlLowMHz = 0;
    int nOffsDl = 0;
    int nDlMax = 0;
    double ulLowMHz = 0; // 0 for TDD (UL shares the DL frequency)
    int nOffsUl = 0;
    bool tdd = false;
};

// 3GPP TS 36.101 table 5.7.3-1 (bands relevant to EC25 variants).
const QList<LteBand> &lteBands();
const LteBand *lteBandForEarfcn(int earfcn);
double lteDlFrequencyMHz(int earfcn);           // 0 if unknown
double lteUlFrequencyMHz(int earfcn);           // 0 if unknown, DL frequency for TDD
double lteBandwidthMHz(int index);               // QENG bandwidth index 0..5
double utraDlFrequencyMHz(int uarfcn);           // UARFCN / 5

// AT+QCFG="band" masks.
QList<int> lteBandsFromMask(quint64 mask);
quint64 lteMaskFromBands(const QList<int> &bands);
QStringList gwBandsFromMask(quint32 mask);
struct GwBandBit { quint32 bit; const char *label; };
const QList<GwBandBit> &gwBandBits();

// EC25-E supported LTE bands (for the band editor).
QList<int> ec25eLteBands();

QString regStatusText(int stat);   // +CREG/+CGREG/+CEREG <stat>
QString actText(int act);          // +COPS/+CREG <AcT>
QString copsModeText(int mode);
QString nwScanModeText(int mode);
QString serviceDomainText(int v);
QString roamServiceText(int v);
QString usbNetText(int v);
QString cfunText(int v);
QString simInitText(int v);        // +QINISTAT bitmask

// Quality buckets: 4 excellent, 3 good, 2 fair, 1 poor, 0 no signal.
int rsrpQuality(double dbm);
int rsrqQuality(double db);
int sinrQuality(double db);
int rssiQuality(double dbm);
int rscpQuality(double dbm);       // UMTS
int ecioQuality(double db);        // UMTS
QString qualityText(int q);
// 0..100 % from RSRP, for a compact signal indicator.
int rsrpPercent(double dbm);

} // namespace Ec25Tables
