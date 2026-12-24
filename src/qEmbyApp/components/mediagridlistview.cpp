#include "mediagridlistview.h"

#include <QDebug>
#include <QPaintEvent>
#include <QPainter>

void MediaGridListView::setViewportBackground(const QColor& color)
{
    m_viewportBackground = color;
    
    viewport()->setAttribute(Qt::WA_OpaquePaintEvent, color.isValid() && color.alpha() == 255);
    viewport()->update();
}

void MediaGridListView::setLeftInset(int pixels)
{
    if (viewportMargins().left() != pixels)
        setViewportMargins(pixels, 0, 0, 0);
}

void MediaGridListView::setCoasting(bool coasting)
{
    if (coasting == m_coastClock.isValid())
        return;
    if (coasting) {
        m_paints = 0;
        m_fullPaints = 0;
        m_previousPaintMs = 0;
        m_longestPaintGapMs = 0;
        m_longestPaintMs = 0;
        m_coastClock.start();
    } else {
        qDebug() << "[MediaGridListView] Inertial scroll"
                 << "| durationMs=" << m_coastClock.elapsed()
                 << "| paints=" << m_paints << "| fullPaints=" << m_fullPaints
                 << "| longestPaintMs=" << m_longestPaintMs
                 << "| longestPaintGapMs=" << m_longestPaintGapMs
                 << "| opaqueViewport=" << viewport()->testAttribute(Qt::WA_OpaquePaintEvent);
        m_coastClock.invalidate();
    }
}

void MediaGridListView::paintEvent(QPaintEvent* event)
{
    const qint64 startMs = m_coastClock.isValid() ? m_coastClock.elapsed() : -1;
    if (m_viewportBackground.isValid()) {
        QPainter painter(viewport());
        painter.fillRect(event->rect(), m_viewportBackground);
    }
    QListView::paintEvent(event);
    if (startMs >= 0 && m_coastClock.isValid()) {
        if (m_paints > 0)
            m_longestPaintGapMs = qMax(m_longestPaintGapMs, startMs - m_previousPaintMs);
        m_previousPaintMs = startMs;
        ++m_paints;
        if (event->region().rectCount() == 1 && event->rect() == viewport()->rect())
            ++m_fullPaints;
        m_longestPaintMs = qMax(m_longestPaintMs, m_coastClock.elapsed() - startMs);
    }
}
