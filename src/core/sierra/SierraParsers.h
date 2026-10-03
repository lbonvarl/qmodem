#pragma once

#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

// Parsers for Sierra Wireless (WP76xx, firmware SWI9X07Y) responses. Shapes
// were captured from a WP7607 (SWI9X07Y_02.37.06.05, Legato 21.05).
namespace SierraParsers {

// AT!GSTATUS? -> {serving: {...}, signal: {...}, temperature, mode, emmState,
//                 rrcState, psState, caState}
QVariantMap gstatus(const QStringList &lines);

// AT!LTEINFO? -> {serving: {...}, neighbours: [...]}
QVariantMap lteinfo(const QStringList &lines);

// AT!BAND? -> {presetIndex, presetName, gwMask, lteMask, lteMask2, lteBands, gwBands}
QVariantMap bandCurrent(const QStringList &lines);
// AT!BAND=? -> {presets: [{value, label, lteBands, gwBands}], lteBands: [...], gwBands: [...]}
QVariantMap bandList(const QStringList &lines);

// AT!SELRAT? -> {value: "00", text: "Automatic"}; AT!SELRAT=? -> [{value, label}]
QVariantMap selrat(const QStringList &lines);
QVariantList selratList(const QStringList &lines);

QVariantMap pctemp(const QStringList &lines);   // {state, celsius}
QVariantMap pcvolt(const QStringList &lines);   // {state, millivolts}
QVariantMap ccid(const QStringList &lines);     // {iccid, eid}
QVariantMap cpinr(const QStringList &lines);    // {pin1, puk1, pin2, puk2}
QVariantMap gpsstatus(const QStringList &lines);    // {sessionActive, sessionStatus, lastFix, ttff}
QVariantMap gpsautostart(const QStringList &lines); // {function, functionText, fixtype, maxtime, maxdist, fixrate}
QVariantMap gpsnmeaconfig(const QStringList &lines); // {enabled, rate}
QVariantMap gpsxtra(const QStringList &lines);      // {enabled, autodownload, validityHours}
QVariantMap priid(const QStringList &lines);    // {partNumber, revision, customer, carrierPri}
QVariantMap impref(const QStringList &lines);   // {carrier, config, firmware}
QVariantMap usbcomp(const QStringList &lines);  // {configIndex, bitmask, interfaces}

// Bit labels of the Sierra GSM/WCDMA band mask.
QStringList gwBandsFromMask(quint64 mask);
QString gpsAutostartText(int function);

} // namespace SierraParsers
