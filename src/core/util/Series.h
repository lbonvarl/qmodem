#pragma once

#include <QObject>
#include <QPointF>
#include <QVector>

// Bounded time series (ms since epoch, value) for live charts.
class Series : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString name READ name CONSTANT)
    Q_PROPERTY(QString unit READ unit CONSTANT)
    Q_PROPERTY(int count READ count NOTIFY updated)
    Q_PROPERTY(double last READ last NOTIFY updated)
    Q_PROPERTY(bool hasData READ hasData NOTIFY updated)

public:
    Series(const QString &name, const QString &unit, int capacity, QObject *parent = nullptr);

    QString name() const { return m_name; }
    QString unit() const { return m_unit; }
    int count() const { return int(m_points.size()); }
    double last() const { return m_points.isEmpty() ? 0 : m_points.last().y(); }
    bool hasData() const { return !m_points.isEmpty(); }
    const QVector<QPointF> &points() const { return m_points; }

    void append(qint64 timeMs, double value);
    Q_INVOKABLE void clear();
    // min/max over points newer than `sinceMs`.
    bool range(qint64 sinceMs, double *min, double *max) const;

signals:
    void updated();

private:
    QString m_name;
    QString m_unit;
    int m_capacity;
    QVector<QPointF> m_points;
};
