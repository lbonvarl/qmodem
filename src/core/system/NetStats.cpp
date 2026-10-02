#include "system/NetStats.h"

#include <QDateTime>
#include <QFile>

namespace {

qint64 readCounter(const QString &path, bool *ok)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        *ok = false;
        return 0;
    }
    return f.readAll().trimmed().toLongLong(ok);
}

} // namespace

NetStats::NetStats(QObject *parent)
    : QObject(parent)
    , m_rxSeries(new Series(QStringLiteral("Download"), QStringLiteral("B/s"), 1800, this))
    , m_txSeries(new Series(QStringLiteral("Upload"), QStringLiteral("B/s"), 1800, this))
{
    m_timer.setInterval(2000);
    connect(&m_timer, &QTimer::timeout, this, &NetStats::sample);
    m_timer.start();
}

void NetStats::setInterfaceName(const QString &name)
{
    if (m_iface == name) return;
    m_iface = name;
    m_lastSampleMs = 0;
    m_rxSeries->clear();
    m_txSeries->clear();
    sample();
}

void NetStats::sample()
{
    if (m_iface.isEmpty()) {
        if (m_present) {
            m_present = false;
            emit changed();
        }
        return;
    }
    const QString base = QStringLiteral("/sys/class/net/%1/").arg(m_iface);
    bool okRx = false, okTx = false;
    const qint64 rx = readCounter(base + QStringLiteral("statistics/rx_bytes"), &okRx);
    const qint64 tx = readCounter(base + QStringLiteral("statistics/tx_bytes"), &okTx);
    m_present = okRx && okTx;
    QFile flags(base + QStringLiteral("flags"));
    bool up = false;
    if (flags.open(QIODevice::ReadOnly)) up = flags.readAll().trimmed().toInt(nullptr, 16) & 0x1; // IFF_UP
    m_up = up;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (m_present && m_lastSampleMs > 0 && now > m_lastSampleMs) {
        const double dt = (now - m_lastSampleMs) / 1000.0;
        m_rxRate = qMax(0.0, (rx - m_rx) / dt);
        m_txRate = qMax(0.0, (tx - m_tx) / dt);
        m_rxSeries->append(now, m_rxRate);
        m_txSeries->append(now, m_txRate);
    }
    if (m_present) {
        m_rx = rx;
        m_tx = tx;
        m_lastSampleMs = now;
    }
    emit changed();
}
