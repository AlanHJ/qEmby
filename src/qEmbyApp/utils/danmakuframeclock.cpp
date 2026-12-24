#include "danmakuframeclock.h"

#include <algorithm>
#include <cmath>

void DanmakuFrameClock::reset()
{
    m_elapsed.invalidate();
    m_intervalMs = 0.0;
    m_phaseErrorMs = 0.0;
    m_awaitingSwap = false;
}

qreal DanmakuFrameClock::prepare(qreal refreshIntervalMs)
{
    
    
    const qreal interval = std::isfinite(refreshIntervalMs) && refreshIntervalMs > 0.0
        ? std::clamp(refreshIntervalMs, 1.0, 1000.0) : 1000.0 / 60.0;
    if (!m_elapsed.isValid()) m_elapsed.start();
    const qreal now = m_elapsed.nsecsElapsed() / 1000000.0;
    const qreal stallLimit = std::max(250.0, interval * 8.0);
    if (std::abs(interval - m_intervalMs) > interval * 0.0001 ||
        now - m_lastPaintMs > stallLimit) {
        m_lastPaintMs = now;
        m_leadMs = m_measuredLeadMs = interval * 0.5;
        m_phaseErrorMs = 0.0;
        m_awaitingSwap = false;
    }
    m_intervalMs = interval;
    return now;
}

qreal DanmakuFrameClock::nextFrameOffsetMs(qreal refreshIntervalMs)
{
    const qreal now = prepare(refreshIntervalMs);
    
    
    const qreal limit = (now - m_lastPaintMs) * 0.05;
    m_leadMs += std::clamp(m_measuredLeadMs - m_leadMs, -limit, limit);
    m_lastPaintMs = now;
    m_awaitingSwap = true;
    return m_leadMs;
}

void DanmakuFrameClock::frameSwapped(qreal refreshIntervalMs)
{
    const qreal now = prepare(refreshIntervalMs);
    if (!m_awaitingSwap) return;
    m_awaitingSwap = false;
    const qreal delay = now - m_lastPaintMs;
    m_phaseErrorMs = delay - m_leadMs;
    
    
    m_measuredLeadMs += (std::min(delay, m_intervalMs) - m_measuredLeadMs) / 8.0;
}
