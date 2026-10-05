#pragma once

#include <QVariantList>
#include <QVariantMap>

namespace CinterionParsers {

// Pure parsers for ELS61-E R2 responses (shapes recorded in tools/sim/els61.at).
// Output uses the normalized state keys shared with the other drivers.
QVariantMap radioBand(const QStringList &lines, const QString &rat);
QVariantMap ratMode(const QStringList &lines);
QVariantMap servingCell(const QStringList &lines);
// LTE neighbours on servingEarfcn are "intra", others "inter".
QVariantList neighbourCells(const QStringList &lines, int servingEarfcn = -1);
QVariantList internetConnections(const QStringList &lines);
QVariantMap ping(const QStringList &lines);
QVariantMap hostByName(const QStringList &lines);
QVariant pinCounter(const QStringList &lines); // AT^SPIC: attempts left
QVariantMap supplyVoltage(const QStringList &lines);
QVariantMap temperatureState(const QStringList &lines);

} // namespace CinterionParsers
