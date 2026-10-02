#pragma once

#include "at/AtEngine.h"
#include "device/Discovery.h"

#include <QObject>
#include <QSet>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

#include "util/Series.h"
class Settings;

// Owns the AT session with the EC25: discovery, init, polling groups, parsed
// state per area, history series, event log and all modem-side actions.
class ModemController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString state READ state NOTIFY sessionChanged)
    Q_PROPERTY(QString stateDetail READ stateDetail NOTIFY sessionChanged)
    Q_PROPERTY(bool ready READ ready NOTIFY sessionChanged)
    Q_PROPERTY(QVariantMap ports READ ports NOTIFY sessionChanged)
    Q_PROPERTY(QString atPort READ atPort NOTIFY sessionChanged)
    Q_PROPERTY(QString holdReason READ holdReason NOTIFY sessionChanged)
    Q_PROPERTY(bool readOnly READ readOnly NOTIFY readOnlyChanged)
    Q_PROPERTY(AtEngine *engine READ engine CONSTANT)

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

    Q_INVOKABLE void start();
    Q_INVOKABLE void reconnect();
    Q_INVOKABLE void refresh(const QString &area = QStringLiteral("all"));
    void shutdown(); // close channels we opened, stop timers

    QString state() const { return m_state; }
    QString stateDetail() const { return m_stateDetail; }
    bool ready() const { return m_state == QLatin1String("ready"); }
    QVariantMap ports() const { return m_ports.toMap(); }
    QString atPort() const { return m_engine->portPath(); }
    QString nmeaPort() const { return m_overrideNmea.isEmpty() ? m_ports.nmea : m_overrideNmea; }
    QString holdReason() const { return m_hold; }
    bool readOnly() const;
    AtEngine *engine() const { return m_engine; }

    QVariantMap identity() const { return m_identity; }
    QVariantMap sim() const { return m_sim; }
    QVariantMap network() const { return m_network; }
    QVariantMap serving() const { return m_serving; }
    QVariantList neighbours() const { return m_neighbours; }
    QVariantMap signal() const { return m_signal; }
    QVariantMap radioConfig() const { return m_radioConfig; }
    QVariantMap packet() const { return m_packet; }
    QVariantMap health() const { return m_health; }
    QVariantMap gnssEngine() const { return m_gnssEngine; }
    QVariantMap uicc() const { return m_uicc; }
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
    Q_INVOKABLE void rebootModule();
    Q_INVOKABLE void setBands(const QString &gwMask, const QString &lteMask);
    Q_INVOKABLE void setLteBands(const QVariantList &bands);
    Q_INVOKABLE void revertBands();
    Q_INVOKABLE void setScanMode(int mode);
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
    Q_INVOKABLE void ping(const QString &host, int count);
    Q_INVOKABLE void dnsLookup(const QString &host);
    Q_INVOKABLE void ntpSync(const QString &server);
    Q_INVOKABLE void setGnssEnabled(bool enabled);
    Q_INVOKABLE void setGnssConfig(const QString &key, const QString &value);
    Q_INVOKABLE void gnssColdStart();
    Q_INVOKABLE void setUrcPort(const QString &port);
    Q_INVOKABLE void clearEvents();
    Q_INVOKABLE void logEvent(const QString &kind, const QString &text);

    // Raw access for the terminal.
    quint64 sendRaw(const QString &command, const QString &tag, int timeoutMs,
                    std::function<void(const AtResult &)> callback, bool sensitive = false,
                    const QString &urcPrefix = {});

signals:
    void sessionChanged();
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
    void uiccChanged();
    void operatorsChanged();
    void diagnosticsChanged();
    void eventsChanged();
    void busyActionsChanged();
    void actionFinished(const QString &action, bool ok, const QString &message);
    void gnssEngineStarted();
    void eventLogged(const QString &kind, const QString &text);

private:
    struct Step
    {
        QString command;
        std::function<void(const AtResult &)> handler;
        int timeoutMs = 3000;
    };

    void setState(const QString &state, const QString &detail = {});
    void tryOpen();
    void onPortLost(const QString &reason);
    void initSession();
    void startPolling();
    void stopPolling();

    void pollGroup(const QString &name, const QList<Step> &steps);
    QList<Step> fastSteps();
    QList<Step> mediumSteps();
    QList<Step> slowSteps();
    QList<Step> identitySteps();
    QList<Step> simSteps();
    QList<Step> configSteps();
    QList<Step> packetSteps();
    QList<Step> gnssSteps();

    // Runs `commands` sequentially as one user action; stops on first error.
    void runAction(const QString &name, const QStringList &commands, const QStringList &refreshAreas,
                   int timeoutMs = 10000, bool sensitive = false);
    bool guardWrite(const QString &action);
    void setBusy(const QString &action, bool busy);

    void updateSignalFromServing();
    void mergeContexts();
    void trackChannels(const AtResult &r);
    void persistChannels();
    void sweepStaleChannels();
    void euiccTransmit(int channel, const QString &apdu, QByteArray accumulated,
                       std::function<void(bool ok, const QByteArray &data, quint16 sw)> done, int depth = 0);
    void finishEuicc(int channel, const QString &error);

    Settings *m_settings;
    AtEngine *m_engine;
    QString m_state = QStringLiteral("idle");
    QString m_stateDetail;
    QString m_hold;
    QString m_overrideAt;
    QString m_overrideNmea;
    ModemPorts m_ports;
    QTimer m_discoveryTimer;
    QTimer m_fastTimer;
    QTimer m_mediumTimer;
    QTimer m_slowTimer;
    QSet<QString> m_groupsInFlight;
    QSet<QString> m_busy;
    QSet<int> m_openChannels;

    QVariantMap m_identity, m_sim, m_network, m_serving, m_signal, m_radioConfig;
    QVariantMap m_packet, m_health, m_gnssEngine, m_uicc, m_diagnostics;
    QVariantList m_neighbours, m_operators, m_events;
    QVariantList m_cgdcont, m_cgact, m_cgpaddr, m_cgcontrdp;
    QVariantMap m_bandSnapshot;
    bool m_scanning = false;

    Series *m_rsrp;
    Series *m_rsrq;
    Series *m_sinr;
    Series *m_rssi;
    Series *m_temp;
};
