#include "SkyPlot.h"

#include <QPainter>
#include <QtMath>

SkyPlot::SkyPlot(QQuickItem *parent)
    : QQuickPaintedItem(parent)
{
    setAntialiasing(true);
}

void SkyPlot::paint(QPainter *p)
{
    const QRectF b = boundingRect();
    const double size = qMin(b.width(), b.height());
    if (size < 60) return;
    p->setRenderHint(QPainter::Antialiasing, true);

    QFont font(m_family.isEmpty() ? QStringLiteral("monospace") : m_family);
    font.setPixelSize(m_fontPx);
    p->setFont(font);
    const QFontMetricsF fm(font);

    const double margin = fm.height() + 2;
    const double radius = size / 2 - margin;
    const QPointF c = b.center();

    if (m_bg.isValid() && m_bg.alpha() > 0) {
        p->setPen(Qt::NoPen);
        p->setBrush(m_bg);
        p->drawEllipse(c, radius, radius);
    }

    // Elevation rings at 0, 30, 60 degrees and cardinal axes.
    p->setBrush(Qt::NoBrush);
    for (int el : { 0, 30, 60 }) {
        const double r = radius * (90 - el) / 90.0;
        p->setPen(QPen(m_line, el == 0 ? 1.2 : 1.0, el == 0 ? Qt::SolidLine : Qt::DashLine));
        p->drawEllipse(c, r, r);
    }
    p->setPen(QPen(m_line, 1));
    p->drawLine(QPointF(c.x() - radius, c.y()), QPointF(c.x() + radius, c.y()));
    p->drawLine(QPointF(c.x(), c.y() - radius), QPointF(c.x(), c.y() + radius));

    p->setPen(m_text);
    const QSizeF cell(fm.height() * 1.6, fm.height());
    p->drawText(QRectF(QPointF(c.x() - cell.width() / 2, c.y() - radius - margin), cell), Qt::AlignCenter, QStringLiteral("N"));
    p->drawText(QRectF(QPointF(c.x() - cell.width() / 2, c.y() + radius + 1), cell), Qt::AlignCenter, QStringLiteral("S"));
    p->drawText(QRectF(QPointF(c.x() + radius + 1, c.y() - cell.height() / 2), cell), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("E"));
    p->drawText(QRectF(QPointF(c.x() - radius - cell.width() - 1, c.y() - cell.height() / 2), cell), Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("W"));
    QFont small = font;
    small.setPixelSize(qMax(6, m_fontPx - 2));
    p->setFont(small);
    QColor dim = m_text;
    dim.setAlphaF(0.6f);
    p->setPen(dim);
    p->drawText(QPointF(c.x() + 3, c.y() - radius * 2 / 3.0 - 2), QStringLiteral("30°"));
    p->drawText(QPointF(c.x() + 3, c.y() - radius / 3.0 - 2), QStringLiteral("60°"));

    const double dot = qMax(5.0, size / 34.0);
    QFont label = font;
    label.setPixelSize(qMax(6, m_fontPx - 1));
    p->setFont(label);
    for (const QVariant &v : std::as_const(m_sats)) {
        const QVariantMap s = v.toMap();
        const int el = s.value(QStringLiteral("elevation")).toInt();
        const int az = s.value(QStringLiteral("azimuth")).toInt();
        if (el < 0 || az < 0) continue;
        const double r = radius * (90 - qBound(0, el, 90)) / 90.0;
        const double a = qDegreesToRadians(double(az));
        const QPointF pt(c.x() + r * qSin(a), c.y() - r * qCos(a));
        QColor color = m_colors.value(s.value(QStringLiteral("system")).toString()).value<QColor>();
        if (!color.isValid()) color = m_text;
        const bool used = s.value(QStringLiteral("used")).toBool();
        const bool tracked = s.value(QStringLiteral("snr")).toInt() > 0;
        if (!tracked) color.setAlphaF(0.45f);
        if (used) {
            p->setPen(Qt::NoPen);
            p->setBrush(color);
        } else {
            p->setPen(QPen(color, 1.6));
            p->setBrush(Qt::NoBrush);
        }
        p->drawEllipse(pt, dot, dot);
        if (m_labels) {
            p->setPen(m_text);
            p->drawText(QPointF(pt.x() + dot + 2, pt.y() + fm.ascent() / 2 - 1), s.value(QStringLiteral("prn")).toString());
        }
    }
}
