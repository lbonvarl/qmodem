#pragma once

#include "at/AtEngine.h"
#include "modems/ModemProfile.h"

#include <QList>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

#include <functional>
#include <memory>

// Normalized, modem-independent state. Drivers parse their own responses into
// these maps using the keys documented in docs/DEVELOPER.md ("State model");
// the controller and the QML pages only ever read these keys.
struct ModemState
{
    QVariantMap identity;     // manufacturer, model, revision, firmware, imei, …
    QVariantMap sim;          // state, ready, iccid, imsi, eid, pin1…, spn, …
    QVariantMap network;      // eps/ps/cs, registered, roaming, cops, operator, nwinfo, cfun, …
    QVariantMap serving;      // rat, earfcn, pci, band, ci, tac, rsrp, rsrq, sinr, rssi, …
    QVariantMap signal;       // sysmode, rsrp, rsrq, sinr, rssi (qualities added by the controller)
    QVariantList neighbours;  // [{rat, kind, earfcn|uarfcn, pci|psc, rsrp|rscp, …}]
    QVariantMap radioConfig;  // ratMode, band{…}, bandPresets, ratModes, lock, …
    QVariantMap packet;       // _cgdcont/_cgact/_cgpaddr/_cgcontrdp raw lists, counters, …
    QVariantMap health;       // temps[], millivolts, clock, networkTime
    QVariantMap gnssEngine;   // on, known, driver-specific configuration
    QVariantMap uicc;         // euicc, eid, profiles, info2, …

    // Set by steps that produced a fresh measurement, so charts get a point
    // even when the value did not change.
    bool signalSampled = false;
    bool tempSampled = false;
};

struct DriverStep
{
    QString command;
    std::function<void(const AtResult &, ModemState &)> apply;
    int timeoutMs = 3000;
    QString urcPrefix = {};
    std::function<bool(const QStringList &)> urcDone = {};
    std::function<bool(const ModemState &)> shouldRun = {};
};

// Implements one modem family's command set on top of the normalized state.
class ModemDriver
{
public:
    explicit ModemDriver(const ModemProfile &profile);
    virtual ~ModemDriver();

    const ModemProfile &profile() const { return m_profile; }
    virtual QString name() const = 0;

    // Sent once after ATE0/AT+CMEE=2 (for example Sierra's AT!ENTERCND).
    virtual QStringList initCommands() const { return {}; }

    // Poll groups: "identity", "sim", "config", "fast", "medium", "packet", "slow", "gnss".
    virtual QList<DriverStep> steps(const QString &group) const = 0;

    // What the UI may offer for this modem; may depend on discovered state
    // (e.g. RAT modes listed by the module itself).
    virtual QVariantMap capabilities(const ModemState &state) const = 0;

    // Commands implementing a named action, or an empty list when the modem
    // does not support it. A leading '?' marks a command whose failure is
    // tolerated (any ERROR / +CME ERROR, not a timeout). Actions and their
    // args: cfun{value}, reboot, ratMode{value}, bandMasks{gwMask, lteMask},
    // bandPreset{value}, scanSequence{value}, roaming{value},
    // serviceDomain{value}, cellLock{earfcn, pci}, cellUnlock, resetCounters,
    // gnssOn, gnssOff, gnssColdStart (stop first, then clear assistance data,
    // then start), gnssConfig{key, value}, urcPort{value}.
    virtual QStringList actionCommands(const QString &action, const QVariantMap &args, const ModemState &state) const;
    // Restore the previous functional mode after a failed offline configuration.
    virtual QString actionRecoveryCommand(const QString &action, const ModemState &state) const { return {}; }
    virtual void applyUrc(const QString &line, ModemState &state) const {}

    // How eUICC APDUs are carried: "ccho" (AT+CCHO/AT+CGLA) or "csim" (AT+CSIM
    // with MANAGE CHANNEL).
    virtual QString euiccMethod() const { return QStringLiteral("csim"); }
    // The modem answers the last STORE DATA block with a bare 9000 and keeps
    // the response for GET RESPONSE instead of reporting 61xx (Cinterion).
    virtual bool storeDataKeepsResponse() const { return false; }

    QString setting(const QString &key, const QString &fallback = {}) const;

private:
    ModemProfile m_profile;
};

std::unique_ptr<ModemDriver> createModemDriver(const ModemProfile &profile);

// Steps every 3GPP modem understands; drivers compose them with their own.
namespace Common3gpp {

DriverStep ati();
DriverStep cgsn();
DriverStep cpin();
DriverStep cimi();
DriverStep cnum();
DriverStep csca();
DriverStep clck();
DriverStep cfun();
DriverStep creg(const QString &command, const QString &prefix, const QString &key);
QList<DriverStep> registration();
DriverStep cops();
DriverStep csqSignal(); // fallback signal from AT+CSQ
DriverStep cclk();
QList<DriverStep> packet();

// Shared derivations used by the controller.
QVariantList mergeContexts(const QVariantMap &packet);

} // namespace Common3gpp
