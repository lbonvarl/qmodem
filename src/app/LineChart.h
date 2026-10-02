#pragma once

#include <QColor>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QTimer>
#include <QVariantList>

class Series;

// Live multi-series line chart over a sliding time window. Each series gets
// its own colour; values outside [minY, maxY] are clamped. Quality bands
// (`bands`: [{from, to, color}]) are painted behind the lines.
class LineChart : public QQuickPaintedItem
{
    Q_OBJECT
    Q_PROPERTY(QVariantList series READ series WRITE setSeries NOTIFY seriesChanged)
    Q_PROPERTY(QVariantList colors READ colors WRITE setColors NOTIFY styleChanged)
    Q_PROPERTY(QVariantList bands READ bands WRITE setBands NOTIFY styleChanged)
    Q_PROPERTY(int windowSeconds READ windowSeconds WRITE setWindowSeconds NOTIFY styleChanged)
    Q_PROPERTY(qreal minY READ minY WRITE setMinY NOTIFY styleChanged)
    Q_PROPERTY(qreal maxY READ maxY WRITE setMaxY NOTIFY styleChanged)
    Q_PROPERTY(bool autoRange READ autoRange WRITE setAutoRange NOTIFY styleChanged)
    Q_PROPERTY(QColor gridColor READ gridColor WRITE setGridColor NOTIFY styleChanged)
    Q_PROPERTY(QColor textColor READ textColor WRITE setTextColor NOTIFY styleChanged)
    Q_PROPERTY(QString fontFamily READ fontFamily WRITE setFontFamily NOTIFY styleChanged)
    Q_PROPERTY(int fontPixelSize READ fontPixelSize WRITE setFontPixelSize NOTIFY styleChanged)
    Q_PROPERTY(QString unit READ unit WRITE setUnit NOTIFY styleChanged)
    Q_PROPERTY(bool fill READ fill WRITE setFill NOTIFY styleChanged)
    Q_PROPERTY(bool paused READ paused WRITE setPaused NOTIFY styleChanged)

public:
    explicit LineChart(QQuickItem *parent = nullptr);

    void paint(QPainter *painter) override;

    QVariantList series() const;
    void setSeries(const QVariantList &s);
    QVariantList colors() const { return m_colors; }
    void setColors(const QVariantList &c) { m_colors = c; emit styleChanged(); update(); }
    QVariantList bands() const { return m_bands; }
    void setBands(const QVariantList &b) { m_bands = b; emit styleChanged(); update(); }
    int windowSeconds() const { return m_window; }
    void setWindowSeconds(int s) { m_window = qMax(10, s); emit styleChanged(); update(); }
    qreal minY() const { return m_minY; }
    void setMinY(qreal v) { m_minY = v; emit styleChanged(); update(); }
    qreal maxY() const { return m_maxY; }
    void setMaxY(qreal v) { m_maxY = v; emit styleChanged(); update(); }
    bool autoRange() const { return m_autoRange; }
    void setAutoRange(bool v) { m_autoRange = v; emit styleChanged(); update(); }
    QColor gridColor() const { return m_grid; }
    void setGridColor(const QColor &c) { m_grid = c; emit styleChanged(); update(); }
    QColor textColor() const { return m_text; }
    void setTextColor(const QColor &c) { m_text = c; emit styleChanged(); update(); }
    QString fontFamily() const { return m_family; }
    void setFontFamily(const QString &f) { m_family = f; emit styleChanged(); update(); }
    int fontPixelSize() const { return m_fontPx; }
    void setFontPixelSize(int px) { m_fontPx = qMax(6, px); emit styleChanged(); update(); }
    QString unit() const { return m_unit; }
    void setUnit(const QString &u) { m_unit = u; emit styleChanged(); update(); }
    bool fill() const { return m_fill; }
    void setFill(bool f) { m_fill = f; emit styleChanged(); update(); }
    bool paused() const { return m_paused; }
    void setPaused(bool p);

signals:
    void seriesChanged();
    void styleChanged();

private:
    QList<QPointer<Series>> m_series;
    QVariantList m_colors;
    QVariantList m_bands;
    int m_window = 900;
    qreal m_minY = -140;
    qreal m_maxY = -40;
    bool m_autoRange = false;
    QColor m_grid = QColor(128, 128, 128, 60);
    QColor m_text = QColor(160, 160, 160);
    QString m_family;
    int m_fontPx = 10;
    QString m_unit;
    bool m_fill = false;
    bool m_paused = false;
    qint64 m_frozenNow = 0;
    QTimer m_tick;
};
