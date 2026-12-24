#include "cardhovercomet.h"
#include "../managers/thememanager.h"

#include <QConicalGradient>
#include <QLineF>
#include <QPainter>
#include <QPainterPath>
#include <QWidget>
#include <QtMath>

CardHoverComet::CardHoverComet()
{
    m_clock.start();
    m_nextFrame.setSingleShot(true);
    m_nextFrame.setTimerType(Qt::PreciseTimer);
    m_nextFrame.setInterval(16);
    QObject::connect(&m_nextFrame, &QTimer::timeout, &m_nextFrame, [this] {
        if (m_surface)
            m_surface->update(m_borderRegion);
    });
}

void CardHoverComet::paint(QPainter& painter, QWidget& surface, const QRect& bounds, qreal cornerRadius,
                          const QColor& lightColor)
{
    constexpr qreal inset = 1.5;
    constexpr int orbitMs = 6500;
    const QRectF track = QRectF(bounds).adjusted(inset, inset, -inset, -inset);
    if (track.isEmpty() || !bounds.intersects(surface.rect()))
        return;

    QPainterPath outline;
    outline.addRoundedRect(track, cornerRadius - inset, cornerRadius - inset);
    const qreal length = outline.length();
    const qreal distance = length * (m_clock.elapsed() % orbitMs) / orbitMs;
    const QPointF head = outline.pointAtPercent(outline.percentAtLength(distance));
    const qreal tailLength = qMin(length * 0.285, qreal(148));
    const qreal tailDistance = distance >= tailLength ? distance - tailLength : length + distance - tailLength;
    const QPointF tail = outline.pointAtPercent(outline.percentAtLength(tailDistance));

    
    
    const QLineF headRay(track.center(), head);
    const qreal span = headRay.angleTo(QLineF(track.center(), tail)) / 360.0;
    const bool useLightColor = lightColor.isValid() && !ThemeManager::instance()->isDarkMode();
    const QColor headColor = useLightColor ? lightColor.lighter(135) : QColor(Qt::white);
    QColor tint = useLightColor ? lightColor : surface.palette().highlight().color().lighter(130);
    tint.setAlpha(135);
    QColor faded = tint;
    faded.setAlpha(0);
    
    const QColor trailBody((headColor.red() + tint.red()) / 2,
                           (headColor.green() + tint.green()) / 2,
                           (headColor.blue() + tint.blue()) / 2, 225);
    QConicalGradient trail(track.center(), headRay.angle());
    trail.setColorAt(0, headColor);
    trail.setColorAt(span * 0.05, headColor);
    trail.setColorAt(span * 0.74, trailBody);
    trail.setColorAt(span * 0.90, tint);
    trail.setColorAt(span, faded);
    trail.setColorAt(1, faded);

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    QPainterPath clip;
    clip.addRoundedRect(QRectF(bounds), cornerRadius, cornerRadius);
    painter.setClipPath(clip, Qt::IntersectClip);
    painter.strokePath(outline, QPen(QBrush(trail), 2.0));
    painter.restore();

    
    
    const int margin = qCeil(cornerRadius + inset);
    m_surface = &surface;
    const QRect interior = bounds.adjusted(margin, margin, -margin, -margin);
    m_borderRegion = QRegion(bounds).subtracted(QRegion(interior));
    if (!m_nextFrame.isActive())
        m_nextFrame.start();
}
