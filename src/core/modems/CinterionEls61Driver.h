#pragma once

#include "modems/ModemDriver.h"

// Cinterion ELS61-E R2 (Zoom 4625, USB 1e2d:005b). The primary USB AT port
// remains available to ModemManager; qmodem uses the independent secondary AT
// port and leaves both ECM data interfaces to NetworkManager.
class CinterionEls61Driver : public ModemDriver
{
public:
    using ModemDriver::ModemDriver;

    QString name() const override { return QStringLiteral("cinterion-els61"); }
    QStringList initCommands() const override;
    QList<DriverStep> steps(const QString &group) const override;
    QVariantMap capabilities(const ModemState &state) const override;
    QStringList actionCommands(const QString &action, const QVariantMap &args, const ModemState &state) const override;
    void applyUrc(const QString &line, ModemState &state) const override;
    QString euiccMethod() const override { return QStringLiteral("ccho"); }
    bool storeDataKeepsResponse() const override { return true; }
};
