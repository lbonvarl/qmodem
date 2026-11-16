#include "LineChart.h"

#include "util/Series.h"

#include <QDateTime>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>

namespace {

double niceStep(double range, int targetLines)
{
    const double raw = range / qMax(1, targetLines);
    const double mag = qPow(10.0, qFloor(qLn(raw) / qLn(10.0)));
    for (double m : { 1.0, 2.0, 2.5, 5.0, 10.0 })
        if (raw <= m * mag) return m * mag;
    return 10 * mag;
}

QString windowLabel(int seconds)
{
    if (seconds >= 3600 && seconds % 3600 == 0) return QStringLiteral("-%1h").arg(seconds / 3600);
    if (seconds >= 60) return QStringLiteral("-%1m").arg(seconds / 60);
    return QStringLiteral("-%1s").arg(seconds);
}

} // namespace

LineChart::LineChart(QQuickItem *parent)
    : QQuickPaintedItem(parent)
{
    setAntialiasing(true);
    // Repaint periodically so the window keeps sliding when data is sparse.
    m_tick.setInterval(2000);
    connect(&m_tick, &QTimer::timeout, this, [this] { update(); });
    m_tick.start();
}

QVariantList LineChart::series() const
{
    QVariantList out;
    for (const auto &s : m_series)
        if (s) out << QVariant::fromValue(static_cast<QObject *>(s.data()));
    return out;
}

void LineChart::setSeries(const QVariantList &list)
{
    for (const auto &s : std::as_const(m_series))
        if (s) disconnect(s, nullptr, this, nullptr);
    m_series.clear();
    for (const QVariant &v : list) {
        auto *s = qobject_cast<Series *>(v.value<QObject *>());
        if (!s) continue;
        m_series << s;
        connect(s, &Series::updated, this, [this] { if (!m_paused) update(); });
    }
    emit seriesChanged();
    update();
}

void LineChart::setPaused(bool p)
{
    if (m_paused == p) return;
    m_paused = p;
    m_frozenNow = p ? QDateTime::currentMSecsSinceEpoch() : 0;
    emit styleChanged();
    update();
}

void LineChart::paint(QPainter *p)
{
    const QRectF bounds = boundingRect();
    if (bounds.width() < 40 || bounds.height() < 30) return;
    p->setRenderHint(QPainter::Antialiasing, true);

    QFont font(m_family.isEmpty() ? QStringLiteral("monospace") : m_family);
    font.setPixelSize(m_fontPx);
    p->setFont(font);
    const QFontMetricsF fm(font);

    const qint64 now = m_paused && m_frozenNow > 0 ? m_frozenNow : QDateTime::currentMSecsSinceEpoch();
    const qint64 start = now - qint64(m_window) * 1000;

    double lo = m_minY, hi = m_maxY;
    if (m_autoRange) {
        bool any = false;
        double mn = 0, mx = 0;
        for (const auto &s : std::as_const(m_series)) {
            double a, b;
            if (s && s->range(start, &a, &b)) {
                mn = any ? qMin(mn, a) : a;
                mx = any ? qMax(mx, b) : b;
                any = true;
            }
        }
        if (any) {
            const double pad = qMax(1.0, (mx - mn) * 0.15);
            lo = mn - pad;
            hi = mx + pad;
        }
    }
    if (hi - lo < 1e-6) hi = lo + 1;

    const double labelW = fm.horizontalAdvance(QStringLiteral("-000")) + 6;
    const QRectF plot(bounds.left() + labelW, bounds.top() + 4, bounds.width() - labelW - 4,
                      bounds.height() - fm.height() - 8);

    auto yFor = [&](double v) { return plot.bottom() - (qBound(lo, v, hi) - lo) / (hi - lo) * plot.height(); };
    auto xFor = [&](double t) { return plot.left() + (t - start) / double(now - start) * plot.width(); };

    // Quality bands.
    for (const QVariant &b : std::as_const(m_bands)) {
        const QVariantMap m = b.toMap();
        const double from = m.value(QStringLiteral("from")).toDouble();
        const double to = m.value(QStringLiteral("to")).toDouble();
        QColor c = m.value(QStringLiteral("color")).value<QColor>();
        if (!c.isValid()) continue;
        const QRectF band(plot.left(), yFor(qMax(from, to)), plot.width(), qAbs(yFor(from) - yFor(to)));
        p->fillRect(band.intersected(plot), c);
    }

    // Grid and Y labels.
    const double step = niceStep(hi - lo, qMax(2, int(plot.height() / 28)));
    p->setPen(QPen(m_grid, 1));
    for (double v = qCeil(lo / step) * step; v <= hi + 1e-9; v += step) {
        const double y = qRound(yFor(v)) + 0.5;
        p->setPen(QPen(m_grid, 1));
        p->drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
        p->setPen(m_text);
        const QString label = QString::number(v, 'f', step < 1 ? 1 : 0);
        p->drawText(QRectF(bounds.left(), y - fm.height() / 2, labelW - 6, fm.height()), Qt::AlignRight | Qt::AlignVCenter, label);
    }
    // X labels: window start and "now".
    p->setPen(m_text);
    const double xLabelY = plot.bottom() + 3;
    p->drawText(QRectF(plot.left(), xLabelY, plot.width() / 2, fm.height()), Qt::AlignLeft, windowLabel(m_window));
    p->drawText(QRectF(plot.left() + plot.width() / 2, xLabelY, plot.width() / 2, fm.height()), Qt::AlignRight,
                m_paused ? QStringLiteral("paused") : QStringLiteral("now"));
    if (!m_unit.isEmpty())
        p->drawText(QRectF(plot.left(), xLabelY, plot.width(), fm.height()), Qt::AlignHCenter, m_unit);

    // Series.
    p->save();
    p->setClipRect(plot.adjusted(-1, -1, 1, 1));
    for (int i = 0; i < m_series.size(); ++i) {
        const Series *s = m_series.at(i);
        if (!s) continue;
        QColor color = m_colors.value(i).value<QColor>();
        if (!color.isValid()) color = m_text;
        QPainterPath path;
        bool started = false;
        double lastX = 0;
        const auto &pts = s->points();
        // Find the first visible point (keep one before it so the line enters
        // from the left edge).
        int first = 0;
        for (int k = int(pts.size()) - 1; k >= 0; --k) {
            if (pts.at(k).x() < start) { first = k; break; }
        }
        for (int k = first; k < pts.size(); ++k) {
            const QPointF &pt = pts.at(k);
            if (pt.x() > now) break;
            const QPointF xy(xFor(pt.x()), yFor(pt.y()));
            if (!started) {
                path.moveTo(xy);
                started = true;
            } else {
                path.lineTo(xy);
            }
            lastX = xy.x();
        }
        if (!started) continue;
        if (m_fill) {
            QPainterPath area = path;
            area.lineTo(lastX, plot.bottom());
            area.lineTo(path.elementAt(0).x, plot.bottom());
            area.closeSubpath();
            QColor fillColor = color;
            fillColor.setAlphaF(0.12f);
            p->fillPath(area, fillColor);
        }
        p->setPen(QPen(color, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p->drawPath(path);
        if (!pts.isEmpty() && pts.last().x() >= start) {
            p->setBrush(color);
            p->setPen(Qt::NoPen);
            p->drawEllipse(QPointF(xFor(pts.last().x()), yFor(pts.last().y())), 2.5, 2.5);
            p->setBrush(Qt::NoBrush);
        }
    }
    p->restore();
}
