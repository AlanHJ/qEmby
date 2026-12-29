#include "loadingspinner.h"

#include <QPainter>

LoadingSpinner::LoadingSpinner(QWidget *parent)
    : QWidget(parent)
{
    setFixedSize(20, 20);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    m_rotation.setStartValue(0);
    m_rotation.setEndValue(-360 * 16);
    m_rotation.setDuration(1440);
    m_rotation.setLoopCount(-1);
    connect(&m_rotation, &QVariantAnimation::valueChanged, this, [this] { update(); });
}

void LoadingSpinner::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    m_rotation.start();
}

void LoadingSpinner::hideEvent(QHideEvent *event)
{
    m_rotation.stop();
    QWidget::hideEvent(event);
}

void LoadingSpinner::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    constexpr qreal penWidth = 2.0;
    constexpr qreal margin = penWidth / 2;
    const QRectF ring(margin, margin, width() - penWidth, height() - penWidth);
    const QColor sweep = palette().color(foregroundRole());
    QColor track = sweep;
    track.setAlphaF(0.24);
    painter.setPen(QPen(track, penWidth));
    painter.drawEllipse(ring);
    painter.setPen(QPen(sweep, penWidth, Qt::SolidLine, Qt::RoundCap));
    painter.drawArc(ring, m_rotation.currentValue().toInt(), 90 * 16);
}
