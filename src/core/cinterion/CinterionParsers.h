#pragma once

#include <QVariantList>
#include <QVariantMap>

namespace CinterionParsers {

// Pure parsers for the documented ELS61-E R2 responses. Identifiers in test
// fixtures are synthetic; these helpers intentionally accept missing fields.
QVariantMap radioBand(const QStringList &lines, const QString &rat);
QVariantMap ratMode(const QStringList &lines);
QVariantMap servingCell(const QStringList &lines);
QVariantList neighbourCells(const QStringList &lines);
QVariantList internetConnections(const QStringList &lines);
QVariantMap ping(const QStringList &lines);
QVariantMap hostByName(const QStringList &lines);
QVariantMap supplyVoltage(const QStringList &lines);
QVariantMap temperatureState(const QStringList &lines);

} // namespace CinterionParsers
