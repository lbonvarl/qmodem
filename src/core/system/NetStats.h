#pragma once

#include "util/Series.h"

#include <QObject>
#include <QTimer>

// Host-side traffic counters for the wwan interface (sysfs statistics).
class NetStats : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString interfaceName READ interfaceName NOTIFY changed)
    Q_PROPERTY(bool present READ present NOTIFY changed)
    Q_PROPERTY(bool up READ up NOTIFY changed)
    Q_PROPERTY(qint64 rxBytes READ rxBytes NOTIFY changed)
    Q_PROPERTY(qint64 txBytes READ txBytes NOTIFY changed)
    Q_PROPERTY(double rxRate READ rxRate NOTIFY changed)
    Q_PROPERTY(double txRate READ txRate NOTIFY changed)
    Q_PROPERTY(Series *rxSeries READ rxSeries CONSTANT)
    Q_PROPERTY(Series *txSeries READ txSeries CONSTANT)

public:
    explicit NetStats(QObject *parent = nullptr);

    void setInterfaceName(const QString &name);
    QString interfaceName() const { return m_iface; }
    bool present() const { return m_present; }
    bool up() const { return m_up; }
    qint64 rxBytes() const { return m_rx; }
    qint64 txBytes() const { return m_tx; }
    double rxRate() const { return m_rxRate; } // bytes/s
    double txRate() const { return m_txRate; }
    Series *rxSeries() const { return m_rxSeries; }
    Series *txSeries() const { return m_txSeries; }

signals:
    void changed();

private:
    void sample();

    QString m_iface;
    QTimer m_timer;
    bool m_present = false;
    bool m_up = false;
    qint64 m_rx = 0, m_tx = 0;
    qint64 m_lastSampleMs = 0;
    double m_rxRate = 0, m_txRate = 0;
    Series *m_rxSeries;
    Series *m_txSeries;
};
