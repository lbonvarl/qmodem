#pragma once

#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

// Pure parsers for EC25 responses. Each takes the intermediate response lines
// of one command (as collected by AtEngine) and returns a QVariantMap/List
// with stable, documented keys. Unknown or missing fields are omitted rather
// than guessed; numeric values are numbers, not strings.
namespace Ec25Parsers {

// Identity
QVariantMap ati(const QStringList &lines);            // manufacturer, model, revision
QString qgmr(const QStringList &lines);               // full firmware version
QString csub(const QStringList &lines);               // "V01"
QString firstPlainLine(const QStringList &lines);     // CGSN, CIMI
QString qccid(const QStringList &lines);

// SIM
QString cpin(const QStringList &lines);               // "READY", "SIM PIN", ...
QVariantMap qpinc(const QStringList &lines);          // pin1, puk1, pin2, puk2
QVariant clckLocked(const QStringList &lines);        // bool or invalid
QString cnum(const QStringList &lines);
QString csca(const QStringList &lines);
QVariantMap qinistat(const QStringList &lines);       // value, text
QString crsmSpn(const QStringList &lines);            // decoded EF_SPN name
QVariantMap crsm(const QStringList &lines);           // sw1, sw2, data

// Registration / operator / signal
// `query`: line answers AT+C(E/G)REG? (starts with <n>); false for URCs.
QVariantMap creg(const QString &line, bool query = true); // n, stat, statText, lac, ci, act
QVariantMap cops(const QStringList &lines);           // mode, format, oper, act, actText
QVariantList copsScan(const QStringList &lines);      // AT+COPS=? result list
QVariantMap csq(const QStringList &lines);            // csq, rssiDbm, ber
QVariantMap qcsq(const QStringList &lines);           // sysmode, rssi, rsrp, sinr, rsrq / rscp, ecio
QVariantMap qnwinfo(const QStringList &lines);        // act, plmn, band, channel
QVariantMap qspn(const QStringList &lines);           // fullName, shortName, spn, alphabet, rplmn
QVariantMap qengServing(const QStringList &lines);    // see Ec25Parsers.cpp for keys
QVariantList qengNeighbours(const QStringList &lines);
QVariantMap qnwlock(const QStringList &lines);        // locked, earfcn, pci (common/4g)

// Configuration
QVariantMap qcfgBand(const QStringList &lines);       // gwMask, lteMask, tdsMask, lteBands, gwBands
QStringList qcfg(const QStringList &lines, const QString &key); // raw values after the key
QVariantMap qurccfg(const QStringList &lines);

// Packet data
QVariantList cgdcont(const QStringList &lines);       // cid, type, apn, addr
QVariantList cgact(const QStringList &lines);         // cid, active
QVariantList cgpaddr(const QStringList &lines);       // cid, addresses
QVariantList cgcontrdp(const QStringList &lines);     // cid, bearer, apn, address, mask, gateway, dns1, dns2
QVariantMap qicsgp(const QStringList &lines);         // type, apn, user, hasPassword, auth
QVariantMap qgdcnt(const QStringList &lines);         // sent, received (bytes)
QVariantList qcrmcall(const QStringList &lines);      // instance, ipType

// Health / clock
QVariantList qtemp(const QStringList &lines);         // [{name, celsius}]
QVariantMap cbc(const QStringList &lines);            // status, percent, millivolts
QVariantMap qadc(const QStringList &lines);
QVariantMap cclk(const QStringList &lines);           // text, iso, offsetMinutes
QVariantMap qlts(const QStringList &lines);
int cfun(const QStringList &lines);

// GNSS
QVariant qgps(const QStringList &lines);              // bool
QVariantMap qgpsloc(const QStringList &lines);        // utc, lat, lon, hdop, alt, fix, cog, speedKmh, date, sats
QStringList qgpscfg(const QStringList &lines, const QString &key);

// URC-completed commands
bool qpingComplete(const QStringList &urcLines);
QVariantMap qping(const QStringList &urcLines);       // replies[], sent, received, lost, min, max, avg, error
bool dnsgipComplete(const QStringList &urcLines);
QVariantMap dnsgip(const QStringList &urcLines);      // error, addresses[], ttl
bool qntpComplete(const QStringList &urcLines);
QVariantMap qntp(const QStringList &urcLines);        // error, time

// Hex helpers for SIM data
QByteArray fromHex(const QString &hex);
QString decodeGsmAlphaHex(const QString &hex);        // EF_SPN style, FF padded

} // namespace Ec25Parsers
