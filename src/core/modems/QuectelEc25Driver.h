#pragma once

#include "modems/ModemDriver.h"

// Quectel EC25 family (EC25, EG25): Quectel AT extensions (QENG, QCSQ, QCFG,
// QNWLOCK, QGPS, QPING…). Validated on EC25-E firmware EC25EFAR08A07M4G.
class QuectelEc25Driver : public ModemDriver
{
public:
    using ModemDriver::ModemDriver;

    QString name() const override { return QStringLiteral("quectel-ec25"); }
    QList<DriverStep> steps(const QString &group) const override;
    QVariantMap capabilities(const ModemState &state) const override;
    QStringList actionCommands(const QString &action, const QVariantMap &args, const ModemState &state) const override;
    QString euiccMethod() const override { return QStringLiteral("ccho"); }

private:
    QList<DriverStep> simSteps() const;
    QList<DriverStep> configSteps() const;
    QList<DriverStep> gnssSteps() const;
};
