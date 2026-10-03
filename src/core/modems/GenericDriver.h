#pragma once

#include "modems/ModemDriver.h"

// Fallback for modems no profile recognises: plain 3GPP TS 27.007 commands
// only (identity, SIM, registration, CSQ signal, PDP contexts, clock).
class GenericDriver : public ModemDriver
{
public:
    using ModemDriver::ModemDriver;

    QString name() const override { return QStringLiteral("generic"); }
    QList<DriverStep> steps(const QString &group) const override;
    QVariantMap capabilities(const ModemState &state) const override;
};
