#pragma once

#include <QColor>
#include <QQuickPaintedItem>
#include <QVariantList>
#include <QVariantMap>

// Polar elevation/azimuth plot of the satellites in view. Used satellites are
// filled, tracked-but-unused are rings; colour comes from `systemColors`.
class SkyPlot : public QQuickPaintedItem
{
    Q_OBJECT
    Q_PROPERTY(QVariantList satellites READ satellites WRITE setSatellites NOTIFY changed)
    Q_PROPERTY(QVariantMap systemColors READ systemColors WRITE setSystemColors NOTIFY changed)
    Q_PROPERTY(QColor lineColor READ lineColor WRITE setLineColor NOTIFY changed)
    Q_PROPERTY(QColor textColor READ textColor WRITE setTextColor NOTIFY changed)
    Q_PROPERTY(QColor backgroundColor READ backgroundColor WRITE setBackgroundColor NOTIFY changed)
    Q_PROPERTY(QString fontFamily READ fontFamily WRITE setFontFamily NOTIFY changed)
    Q_PROPERTY(int fontPixelSize READ fontPixelSize WRITE setFontPixelSize NOTIFY changed)
    Q_PROPERTY(bool showLabels READ showLabels WRITE setShowLabels NOTIFY changed)

public:
    explicit SkyPlot(QQuickItem *parent = nullptr);
    void paint(QPainter *painter) override;

    QVariantList satellites() const { return m_sats; }
    void setSatellites(const QVariantList &s) { m_sats = s; emit changed(); update(); }
    QVariantMap systemColors() const { return m_colors; }
    void setSystemColors(const QVariantMap &c) { m_colors = c; emit changed(); update(); }
    QColor lineColor() const { return m_line; }
    void setLineColor(const QColor &c) { m_line = c; emit changed(); update(); }
    QColor textColor() const { return m_text; }
    void setTextColor(const QColor &c) { m_text = c; emit changed(); update(); }
    QColor backgroundColor() const { return m_bg; }
    void setBackgroundColor(const QColor &c) { m_bg = c; emit changed(); update(); }
    QString fontFamily() const { return m_family; }
    void setFontFamily(const QString &f) { m_family = f; emit changed(); update(); }
    int fontPixelSize() const { return m_fontPx; }
    void setFontPixelSize(int px) { m_fontPx = qMax(6, px); emit changed(); update(); }
    bool showLabels() const { return m_labels; }
    void setShowLabels(bool v) { m_labels = v; emit changed(); update(); }

signals:
    void changed();

private:
    QVariantList m_sats;
    QVariantMap m_colors;
    QColor m_line = QColor(128, 128, 128, 90);
    QColor m_text = QColor(170, 170, 170);
    QColor m_bg;
    QString m_family;
    int m_fontPx = 10;
    bool m_labels = true;
};
