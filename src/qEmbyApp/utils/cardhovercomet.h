#pragma once

#include <QColor>
#include <QElapsedTimer>
#include <QPointer>
#include <QRegion>
#include <QTimer>

class QPainter;
class QWidget;

class CardHoverComet
{
public:
    CardHoverComet();
    void paint(QPainter& painter, QWidget& surface, const QRect& bounds, qreal cornerRadius,
               const QColor& lightColor);

private:
    QElapsedTimer m_clock;
    QTimer m_nextFrame;
    QPointer<QWidget> m_surface;
    QRegion m_borderRegion;
};
