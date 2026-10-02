#include "util/Series.h"

#include <limits>

Series::Series(const QString &name, const QString &unit, int capacity, QObject *parent)
    : QObject(parent)
    , m_name(name)
    , m_unit(unit)
    , m_capacity(qMax(2, capacity))
{
    m_points.reserve(m_capacity);
}

void Series::append(qint64 timeMs, double value)
{
    if (m_points.size() >= m_capacity) m_points.remove(0, m_points.size() - m_capacity + 1);
    m_points.append(QPointF(double(timeMs), value));
    emit updated();
}

void Series::clear()
{
    m_points.clear();
    emit updated();
}

bool Series::range(qint64 sinceMs, double *min, double *max) const
{
    double lo = std::numeric_limits<double>::max();
    double hi = std::numeric_limits<double>::lowest();
    bool any = false;
    for (const QPointF &p : m_points) {
        if (p.x() < double(sinceMs)) continue;
        lo = qMin(lo, p.y());
        hi = qMax(hi, p.y());
        any = true;
    }
    if (any) {
        *min = lo;
        *max = hi;
    }
    return any;
}
