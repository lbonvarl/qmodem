#pragma once
#include "modems/ModemDriver.h"

class NordicNrf91Driver : public ModemDriver
{
public:
    using ModemDriver::ModemDriver;
    QString name() const override { return QStringLiteral("nordic-nrf91"); }
    QList<DriverStep> steps(const QString &group) const override;
    QVariantMap capabilities(const ModemState &state) const override;
    QStringList actionCommands(const QString &action, const QVariantMap &args, const ModemState &state) const override;
    QString actionRecoveryCommand(const QString &action, const ModemState &state) const override;
    QString euiccMethod() const override { return QStringLiteral("ccho"); }
    void applyUrc(const QString &line, ModemState &state) const override;
};
