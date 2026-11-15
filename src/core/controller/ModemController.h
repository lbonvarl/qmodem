#pragma once

#include "at/AtEngine.h"
#include "device/Discovery.h"
#include "modems/ModemDriver.h"
#include "uicc/EuiccLink.h"

#include <QObject>
#include <QSet>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include <functional>
#include <memory>

#include "util/Series.h"
class Settings;

// Owns the AT session with the modem: discovery, profile resolution, init,
// polling groups (commands from the modem's driver), the normalized state per
// area, history series, event log and all modem-side actions. It also lends
// logical channels to the eSIM bridge (EuiccLink).
class ModemController : public QObject, public EuiccLink
{
    Q_OBJECT
    Q_PROPERTY(QString state READ state NOTIFY sessionChanged)
    Q_PROPERTY(QString stateDetail READ stateDetail NOTIFY sessionChanged)
    Q_PROPERTY(bool ready READ ready NOTIFY sessionChanged)
    Q_PROPERTY(QVariantMap ports READ ports NOTIFY sessionChanged)
    Q_PROPERTY(QString atPort READ atPort NOTIFY sessionChanged)
    Q_PROPERTY(QString holdReason READ holdReason NOTIFY sessionChanged)
    // "auto" (discovery), "manual" (a chosen or --at port) or "disconnected".
    Q_PROPERTY(QString portMode READ portMode NOTIFY sessionChanged)
    Q_PROPERTY(bool readOnly READ readOnly NOTIFY readOnlyChanged)
    Q_PROPERTY(AtEngine *engine READ engine CONSTANT)
    Q_PROPERTY(QVariantMap profile READ profile NOTIFY profileChanged)
    Q_PROPERTY(QVariantMap capabilities READ capabilities NOTIFY capabilitiesChanged)

    Q_PROPERTY(QVariantMap identity READ identity NOTIFY identityChanged)
    Q_PROPERTY(QVariantMap sim READ sim NOTIFY simChanged)
    Q_PROPERTY(QVariantMap network READ network NOTIFY networkChanged)
    Q_PROPERTY(QVariantMap serving READ serving NOTIFY servingChanged)
    Q_PROPERTY(QVariantList neighbours READ neighbours NOTIFY neighboursChanged)
    Q_PROPERTY(QVariantMap signal READ signal NOTIFY signalChanged)
    Q_PROPERTY(QVariantMap radioConfig READ radioConfig NOTIFY radioConfigChanged)
    Q_PROPERTY(QVariantMap packet READ packet NOTIFY packetChanged)
    Q_PROPERTY(QVariantMap health READ health NOTIFY healthChanged)
    Q_PROPERTY(QVariantMap gnssEngine READ gnssEngine NOTIFY gnssEngineChanged)
    Q_PROPERTY(QVariantMap transport READ transport NOTIFY transportChanged)
    Q_PROPERTY(QVariantMap uicc READ uicc NOTIFY uiccChanged)
    Q_PROPERTY(QVariantList operators READ operators NOTIFY operatorsChanged)
    Q_PROPERTY(bool scanning READ scanning NOTIFY operatorsChanged)
    Q_PROPERTY(QVariantMap diagnostics READ diagnostics NOTIFY diagnosticsChanged)
    Q_PROPERTY(QVariantList events READ events NOTIFY eventsChanged)
    Q_PROPERTY(QStringList busyActions READ busyActions NOTIFY busyActionsChanged)
    Q_PROPERTY(QList<int> openChannels READ openChannels NOTIFY uiccChanged)

    Q_PROPERTY(Series *rsrpSeries READ rsrpSeries CONSTANT)
    Q_PROPERTY(Series *rsrqSeries READ rsrqSeries CONSTANT)
    Q_PROPERTY(Series *sinrSeries READ sinrSeries CONSTANT)
    Q_PROPERTY(Series *rssiSeries READ rssiSeries CONSTANT)
    Q_PROPERTY(Series *tempSeries READ tempSeries CONSTANT)

public:
    explicit ModemController(Settings *settings, QObject *parent = nullptr);
    ~ModemController() override;

    // Explicit ports skip discovery (simulator, other hardware layouts).
    void setPortOverrides(const QString &atPort, const QString &nmeaPort);
    // A non-empty reason closes the AT port and keeps it closed (for example
    // while ModemManager still uses it).
    void setHold(const QString &reason);
    // Port picker. connectPort uses `atPort` (and the NMEA port of its device, or
    // `nmeaPort`); disconnectPort closes the AT port, releases the NMEA port and keeps
    // both closed until connectPort or autoConnect; autoConnect returns to discovery.
    // None of them write to the modem, so read-only mode allows them.
    Q_INVOKABLE void connectPort(const QString &atPort, const QString &nmeaPort = {});
    Q_INVOKABLE void disconnectPort();
    Q_INVOKABLE void autoConnect();
    // After disconnectPort: connect again the way it was (chosen port or discovery).
    Q_INVOKABLE void resume();
    // Tests: discover in this sysfs tree instead of the machine's USB devices.
    void setDiscoveryRoot(const QString &sysfsRoot) { m_discoveryRoot = sysfsRoot; }
    // Use this modem profile instead of recognising the modem (--profile).
    void setProfileOverride(const QString &id) { m_profileOverride = id; }

    Q_INVOKABLE void start();
    Q_INVOKABLE void reconnect();
    Q_INVOKABLE void refresh(const QString &area = QStringLiteral("all"));
    void shutdown(); // close channels we opened, stop timers

    QString state() const { return m_state; }
    QString stateDetail() const { return m_stateDetail; }
    bool ready() const { return m_state == QLatin1String("ready"); }
    QVariantMap ports() const { return m_ports.toMap(); }
    QString atPort() const { return m_engine->portPath(); }
    // Empty while disconnected: GNSS lets go of the port too.
    QString nmeaPort() const { return m_userHold ? QString() : m_overrideNmea.isEmpty() ? m_ports.nmea : m_overrideNmea; }
    QString holdReason() const { return m_hold; }
    QString portMode() const;
    bool readOnly() const;
    AtEngine *engine() const { return m_engine; }
    QVariantMap profile() const { return m_profileMap; }
    QString profileId() const { return m_driver ? m_driver->profile().id : QString(); }
    QVariantMap capabilities() const { return m_caps; }
    const ModemDriver *driver() const { return m_driver.get(); }

    QVariantMap identity() const { return m_s.identity; }
    QVariantMap sim() const { return m_s.sim; }
    QVariantMap network() const { return m_s.network; }
    QVariantMap serving() const { return m_s.serving; }
    QVariantList neighbours() const { return m_s.neighbours; }
    QVariantMap signal() const { return m_s.signal; }
    QVariantMap radioConfig() const { return m_s.radioConfig; }
    QVariantMap packet() const { return m_s.packet; }
    QVariantMap health() const { return m_s.health; }
    QVariantMap gnssEngine() const { return m_s.gnssEngine; }
    QVariantMap transport() const { return m_engine->transport(); }
    QVariantMap uicc() const { return m_s.uicc; }
    QVariantList operators() const { return m_operators; }
    bool scanning() const { return m_scanning; }
    QVariantMap diagnostics() const { return m_diagnostics; }
    QVariantList events() const { return m_events; }
    QStringList busyActions() const { return QStringList(m_busy.begin(), m_busy.end()); }
    QList<int> openChannels() const { return QList<int>(m_openChannels.begin(), m_openChannels.end()); }

    Series *rsrpSeries() const { return m_rsrp; }
    Series *rsrqSeries() const { return m_rsrq; }
    Series *sinrSeries() const { return m_sinr; }
    Series *rssiSeries() const { return m_rssi; }
    Series *tempSeries() const { return m_temp; }

    // ---- actions (all respect read-only mode; QML confirms before calling)
    Q_INVOKABLE void setFunctionality(int cfun);
    Q_INVOKABLE void initializeSim();
    Q_INVOKABLE void rebootModule();
    Q_INVOKABLE void setBands(const QString &gwMask, const QString &lteMask);
    Q_INVOKABLE void setLteBands(const QVariantList &bands);
    Q_INVOKABLE void setBandPreset(const QString &index);
    Q_INVOKABLE void revertBands();
    Q_INVOKABLE void setRatMode(const QString &value); // one of capabilities.ratModes
    Q_INVOKABLE void setScanMode(int mode);            // EC25 nwscanmode (same as setRatMode)
    Q_INVOKABLE void setScanSequence(const QString &sequence);
    Q_INVOKABLE void setRoamService(int mode);
    Q_INVOKABLE void setServiceDomain(int mode);
    Q_INVOKABLE void lockCell(int earfcn, int pci);
    Q_INVOKABLE void clearCellLock();
    Q_INVOKABLE void scanOperators();
    Q_INVOKABLE void selectOperator(const QString &numeric, int act);
    Q_INVOKABLE void selectAutomaticOperator();
    Q_INVOKABLE void enterPin(const QString &pin);
    Q_INVOKABLE void setPinLock(bool enabled, const QString &pin);
    Q_INVOKABLE void changePin(const QString &oldPin, const QString &newPin);
    Q_INVOKABLE void readEuicc();
    Q_INVOKABLE void defineContext(int cid, const QString &type, const QString &apn);
    Q_INVOKABLE void resetCounters();
    // Cinterion: module-side ping/DNS run on an internet connection profile (AT^SICS).
    Q_INVOKABLE void setupInternetProfile(const QString &apn);
    Q_INVOKABLE void removeInternetProfile();
    Q_INVOKABLE void ping(const QString &host, int count);
    Q_INVOKABLE void setPowerSaving(bool enabled, const QString &tau, const QString &active);
    Q_INVOKABLE void setConnectivityStatistics(bool enabled);
    Q_INVOKABLE void setEdrx(bool enabled, int act, const QString &bits);
    Q_INVOKABLE void activateContext(int cid, bool active);
    Q_INVOKABLE void dnsLookup(const QString &host);
    Q_INVOKABLE void ntpSync(const QString &server);
    Q_INVOKABLE void setGnssEnabled(bool enabled);
    Q_INVOKABLE void setGnssConfig(const QString &key, const QString &value);
    Q_INVOKABLE void gnssColdStart();
    Q_INVOKABLE void setUrcPort(const QString &port);
    Q_INVOKABLE void clearEvents();
    Q_INVOKABLE void logEvent(const QString &kind, const QString &text);

    // EuiccLink: logical channels and single APDUs for the eSIM bridge. They
    // go through the same queue and channel tracking as the eUICC read-out.
    bool linkReady() const override { return ready(); }
    void openLogicalChannel(const QByteArray &aid,
                            std::function<void(int, const QByteArray &, const QString &)> done) override;
    void closeLogicalChannel(int channel, std::function<void()> done) override;
    void transmitApdu(int channel, const QByteArray &apdu,
                      std::function<void(const QByteArray &, const QString &, bool)> done) override;
    // Whether a failed APDU command was turned down before reaching the card.
    static bool apduRefused(const AtResult &r);

    // Raw access for the terminal.
    quint64 sendRaw(const QString &command, const QString &tag, int timeoutMs,
                    std::function<void(const AtResult &)> callback, bool sensitive = false,
                    const QString &urcPrefix = {});

signals:
    void sessionChanged();
    void profileChanged();
    void capabilitiesChanged();
    void readOnlyChanged();
    void identityChanged();
    void simChanged();
    void networkChanged();
    void servingChanged();
    void neighboursChanged();
    void signalChanged();
    void radioConfigChanged();
    void packetChanged();
    void healthChanged();
    void gnssEngineChanged();
    void transportChanged();
    void uiccChanged();
    void operatorsChanged();
    void diagnosticsChanged();
    void eventsChanged();
    void busyActionsChanged();
    void actionFinished(const QString &action, bool ok, const QString &message);
    void gnssEngineStarted();
    void nmeaSentence(const QString &line);
    void gnssFixReceived(const QVariantMap &fix);
    void eventLogged(const QString &kind, const QString &text);

private:
    using ActionDone = std::function<void(bool ok, const QList<AtResult> &results)>;

    void setState(const QString &state, const QString &detail = {});
    bool held() const { return m_userHold || !m_hold.isEmpty(); }
    void enterHold(); // close the port and stay closed (user or system hold)
    void provisionalProfile();
    void tryOpen();
    void onPortLost(const QString &reason);
    void initSession();
    void useProfile(const ModemProfile &profile, const QString &reason);
    void startPolling();
    void stopPolling();

    // `rerun`: when the group is already in flight, poll it again once it
    // completes (explicit refreshes after a write must see the new value).
    void pollGroup(const QString &name, bool rerun = false);
    // Emits the change signals for what `before` -> m_s changed, logs events
    // and derives the computed keys (signal quality, contexts, max temperature).
    void commit(const ModemState &before);
    void decorateSignal();
    void updateCapabilities();
    void maybeStartCmux();
    bool m_cmuxAttempted = false;
    QString m_cmuxFailedPort; // CMUX failed here this session: stay on plain AT
    int m_consecutiveTimeouts = 0;
    void markUnresponsive(const QString &detail);
    int internetProfileId() const; // first configured AT^SICS profile, -1 if none
    void onCmuxResult(bool ok, const QString &error);

    // Runs `commands` sequentially as one user action; stops on the first
    // error except for commands prefixed with '?'.
    void runAction(const QString &name, const QStringList &commands, const QStringList &refreshAreas,
                   int timeoutMs = 10000, bool sensitive = false, ActionDone done = {}, const QString &recoveryCommand = {});
    // Same, with the commands the driver gives for `action`.
    void driverAction(const QString &name, const QString &action, const QVariantMap &args,
                      const QStringList &refreshAreas, int timeoutMs = 10000, ActionDone done = {});
    bool guardWrite(const QString &action);
    bool supports(const QString &capability, const QString &action);
    void setBusy(const QString &action, bool busy);

    // Logical channels: AT+CCHO/CCHC, or MANAGE CHANNEL through AT+CSIM.
    bool usesCsim() const;
    // Opens a channel and selects `aid` (hex); the SELECT answer (data + SW)
    // is passed on when the transport returns it (not over AT+CCHO).
    void openChannel(const QString &aid, std::function<void(int channel, const QByteArray &select, const QString &error)> done);
    void closeChannel(int channel, std::function<void()> done = {}, AtRequest::Priority priority = AtRequest::Action);
    void trackChannels(const AtResult &r);
    void persistChannels();
    void sweepStaleChannels();
    void euiccTransmit(int channel, const QString &apdu, QByteArray accumulated,
                       std::function<void(bool ok, const QByteArray &data, quint16 sw)> done, int depth = 0);
    void readEuiccDetails(int channel);
    void readEuiccIot(int channel);
    void finishEuicc(int channel, const QString &error);

    Settings *m_settings;
    AtEngine *m_engine;
    QString m_state = QStringLiteral("idle");
    QString m_stateDetail;
    QString m_hold;      // system hold (ModemManager uses the port)
    bool m_userHold = false; // Disconnect in the port picker
    QString m_overrideAt;
    QString m_overrideNmea;
    QString m_profileOverride;
    QString m_discoveryRoot = QString::fromLatin1(Discovery::SysfsUsbDevices);
    ModemPorts m_ports;
    std::unique_ptr<ModemDriver> m_driver;
    QVariantMap m_profileMap;
    QVariantMap m_caps;
    QTimer m_discoveryTimer;
    QTimer m_fastTimer;
    QTimer m_mediumTimer;
    QTimer m_slowTimer;
    QSet<QString> m_groupsInFlight;
    QSet<QString> m_groupsRerun;
    QSet<QString> m_busy;
    QSet<QString> m_offlineActions; // running actions with a radio recovery command
    QSet<int> m_openChannels;

    ModemState m_s;
    QVariantMap m_diagnostics;
    QVariantList m_operators, m_events;
    QVariantMap m_bandSnapshot;
    bool m_scanning = false;

    Series *m_rsrp;
    Series *m_rsrq;
    Series *m_sinr;
    Series *m_rssi;
    Series *m_temp;
};
