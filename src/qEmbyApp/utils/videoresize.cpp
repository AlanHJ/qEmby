#include "videoresize.h"
#include "windowplacement.h"

#include <QDebug>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QScreen>
#include <QWidget>
#include <QWindow>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace WindowUtils {

bool VideoResize::isSupported()
{
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    return true;
#else
    
    return QGuiApplication::platformName() == QLatin1String("xcb");
#endif
}

void VideoResize::setEnabled(bool enabled)
{
    enabled = enabled && isSupported();
    if (m_enabled == enabled) return;
    m_enabled = enabled;
    qDebug() << "[Window] Keep video aspect on resize" << enabled;
    syncWindow();
}

void VideoResize::setVideoSize(QSize size)
{
    if (m_video == size) return;
    m_video = size;
    if (m_enabled) {
        qDebug() << "[Window] Resize video dimensions" << size;
        syncWindow();
    }
}


static bool aspectFits(QSize video, QSize minimum, QSize maximum)
{
    if (maximum.isEmpty() || video.isEmpty()) return false;
    const auto fit = QSizeF(video).scaled(maximum, Qt::KeepAspectRatio).toSize();
    return fit.width() >= minimum.width() && fit.height() >= minimum.height();
}

void VideoResize::syncWindow()
{
    if (!m_enabled && !m_window) return;
    auto *host = m_view->window();
    const bool active = m_enabled && !m_video.isEmpty() && m_view->isVisible() &&
                        !host->isMinimized() && !host->isMaximized() && !host->isFullScreen();
    auto *target = active ? host->windowHandle() : nullptr;
#ifdef Q_OS_MACOS
    if (target && !aspectFits(m_video, host->minimumSize(),
                              host->screen()->availableGeometry().size().boundedTo(host->maximumSize())))
        target = nullptr;
    if (m_window && m_window != target) setContentAspect(m_window, {});
    if (target && (target != m_window || m_appliedVideo != m_video))
        setContentAspect(target, m_video);
    m_appliedVideo = target ? m_video : QSize();
#elif !defined(Q_OS_WIN)
    if (target != m_window) {
        if (m_window) m_window->removeEventFilter(this);
        m_edges = {};
        if (target) target->installEventFilter(this);
    }
#endif
    m_window = target;
}

#ifndef Q_OS_MACOS

static QRect constrainedFrame(QWidget *view, QSize video, QRect proposed, Qt::Edges edges,
                              QSize frame, qreal scale)
{
    auto *host = view->window();
    const QSize chrome = (host->size() - view->size()).expandedTo(QSize(0, 0));
    const QSize extra = frame + chrome * scale;
    const QSize minimum = ((host->minimumSize() - chrome) * scale).expandedTo(QSize(1, 1));
    const QSize maximum = (host->screen()->availableGeometry().size().boundedTo(host->maximumSize())
                           - chrome) * scale;
    if (!aspectFits(video, minimum, maximum)) return {};

    const QSize desired = (proposed.size() - extra).expandedTo(QSize(1, 1));
    const bool horizontal = edges.testFlag(Qt::LeftEdge) || edges.testFlag(Qt::RightEdge);
    const bool vertical = edges.testFlag(Qt::TopEdge) || edges.testFlag(Qt::BottomEdge);
    const qreal w = video.width(), h = video.height();
    
    const qreal factor = horizontal && vertical
        ? (desired.width() * w + desired.height() * h) / (w * w + h * h)
        : horizontal ? desired.width() / w : desired.height() / h;
    const QSize size = boundedAspectSize(QSizeF(video) * factor, minimum, maximum) + extra;
    const int x = edges.testFlag(Qt::LeftEdge) ? proposed.right() + 1 - size.width() : proposed.x();
    const int y = edges.testFlag(Qt::TopEdge) ? proposed.bottom() + 1 - size.height() : proposed.y();
    return QRect(QPoint(x, y), size);
}
#endif

#ifdef Q_OS_WIN

bool VideoResize::isSizingMessage(void *message)
{
    return message && static_cast<MSG *>(message)->message == WM_SIZING;
}

bool VideoResize::handleSizing(void *message, qintptr *result) const
{
    if (!m_window || !result || !m_view->isVisible()) return false;
    const auto *msg = static_cast<MSG *>(message);
    auto *host = m_view->window();
    if (host->windowHandle() != m_window || host->isMaximized() || host->isFullScreen() ||
        host->isMinimized() || !msg->lParam) return false;

    Qt::Edges edges;
    switch (msg->wParam) {
    case WMSZ_LEFT:        edges = Qt::LeftEdge; break;
    case WMSZ_RIGHT:       edges = Qt::RightEdge; break;
    case WMSZ_TOP:         edges = Qt::TopEdge; break;
    case WMSZ_BOTTOM:      edges = Qt::BottomEdge; break;
    case WMSZ_TOPLEFT:     edges = Qt::TopEdge | Qt::LeftEdge; break;
    case WMSZ_TOPRIGHT:    edges = Qt::TopEdge | Qt::RightEdge; break;
    case WMSZ_BOTTOMLEFT:  edges = Qt::BottomEdge | Qt::LeftEdge; break;
    case WMSZ_BOTTOMRIGHT: edges = Qt::BottomEdge | Qt::RightEdge; break;
    default: return false;
    }

    RECT outer, client;
    if (!GetWindowRect(msg->hwnd, &outer) || !GetClientRect(msg->hwnd, &client)) return false;
    const QSize frame(outer.right - outer.left - client.right, outer.bottom - outer.top - client.bottom);
    auto *rect = reinterpret_cast<RECT *>(msg->lParam);
    const QRect proposed(rect->left, rect->top, rect->right - rect->left, rect->bottom - rect->top);
    const QRect target = constrainedFrame(m_view, m_video, proposed, edges, frame, host->devicePixelRatioF());
    if (!target.isValid()) return false;
    *rect = {target.x(), target.y(), target.x() + target.width(), target.y() + target.height()};
    *result = TRUE;
    return true;
}
#elif !defined(Q_OS_MACOS)
bool VideoResize::eventFilter(QObject *watched, QEvent *event)
{
    if (!m_window || watched != m_window.data()) return false;
    if (!m_edges && event->type() != QEvent::MouseButtonPress) return false;
    auto *host = m_view->window();
    if (m_window->visibility() != QWindow::Windowed || !m_view->isVisible() ||
        host->windowHandle() != m_window || event->type() == QEvent::UngrabMouse) {
        m_edges = {};
        return false;
    }

    
    if (event->type() == QEvent::MouseButtonPress) {
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() != Qt::LeftButton) return false;
        constexpr int border = 8;
        const QPoint p = mouse->position().toPoint();
        m_edges = {};
        if (p.x() < border) m_edges |= Qt::LeftEdge;
        if (p.x() >= host->width() - border) m_edges |= Qt::RightEdge;
        if (p.y() < border) m_edges |= Qt::TopEdge;
        if (p.y() >= host->height() - border) m_edges |= Qt::BottomEdge;
        if (!m_edges) return false;
        m_initialRect = host->geometry();
        m_pressPos = mouse->globalPosition().toPoint();
        if (!constrainedFrame(m_view, m_video, m_initialRect, m_edges, QSize(0, 0), 1).isValid()) {
            m_edges = {};
            return false;
        }
        return true;
    }
    if (event->type() == QEvent::MouseButtonRelease) {
        if (static_cast<QMouseEvent *>(event)->button() != Qt::LeftButton) return false;
        m_edges = {};
        return true;
    }
    if (event->type() != QEvent::MouseMove) return false;
    auto *mouse = static_cast<QMouseEvent *>(event);
    if (!(mouse->buttons() & Qt::LeftButton)) {
        m_edges = {};
        return false;
    }
    const QPoint delta = mouse->globalPosition().toPoint() - m_pressPos;
    const QRect proposed = m_initialRect.adjusted(
        m_edges.testFlag(Qt::LeftEdge) ? delta.x() : 0, m_edges.testFlag(Qt::TopEdge) ? delta.y() : 0,
        m_edges.testFlag(Qt::RightEdge) ? delta.x() : 0, m_edges.testFlag(Qt::BottomEdge) ? delta.y() : 0);
    const QRect target = constrainedFrame(m_view, m_video, proposed, m_edges, QSize(0, 0), 1);
    if (target.isValid()) host->setGeometry(target);
    return true;
}
#endif

} 
