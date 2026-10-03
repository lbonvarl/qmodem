#pragma once

#include "modems/ModemDriver.h"

// Sierra Wireless WP76xx (WP7607 validated, firmware SWI9X07Y_02.37.06.05).
// Proprietary commands need AT!ENTERCND (password from the profile setting
// "cndPassword", default A710); band configuration uses the module's own
// presets (AT!BAND); RAT selection AT!SELRAT; GNSS AT!GPS*; eUICC via AT+CSIM.
class SierraWp76Driver : public ModemDriver
{
public:
    using ModemDriver::ModemDriver;

    QString name() const override { return QStringLiteral("sierra-wp76"); }
    QStringList initCommands() const override;
    QList<DriverStep> steps(const QString &group) const override;
    QVariantMap capabilities(const ModemState &state) const override;
    QStringList actionCommands(const QString &action, const QVariantMap &args, const ModemState &state) const override;
    QString euiccMethod() const override { return QStringLiteral("csim"); }

    static QString gpsTrackCommand();
};
