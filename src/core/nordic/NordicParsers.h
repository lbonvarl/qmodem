#pragma once

#include <QStringList>
#include <QVariantMap>

// nRF91x1 Cellular AT Commands; Serial LTE Modem (SLM) adds #XGPS.
namespace NordicParsers {
QVariantMap monitor(const QStringList &lines);
QVariantMap cesq(const QStringList &lines);
// %CONEVAL: RRC state, energy estimate, RSRP/RSRQ/SNR, cell, PCI/EARFCN, band,
// CE level and path loss; empty unless the evaluation succeeded.
QVariantMap coneval(const QStringList &lines);
QVariantMap cells(const QStringList &lines);
QVariantMap systemMode(const QStringList &lines);
QVariantMap simStatus(const QStringList &lines);
QVariantMap bandLock(const QStringList &lines, const QVariantList &supported);
QString bandMask(const QVariantList &bands); // binary, B1 is the rightmost bit, up to B88
QVariantList bandsFromMask(const QString &mask);
QVariantMap gpsStatus(const QStringList &lines);
QVariantMap gpsFix(const QString &line);
QVariantMap psm(const QStringList &lines);
QVariantMap connectivityStats(const QStringList &lines);
int timerSeconds(const QString &bits, bool extendedTau);
// +CEDRXRDP: <AcT>,<requested>,<network>,<PTW> as one line for the Radio page:
// "LTE-M · requested 0010 · network 0010 · paging window 0000", or "not in use".
QString edrxDynamicText(const QStringList &lines);
}
