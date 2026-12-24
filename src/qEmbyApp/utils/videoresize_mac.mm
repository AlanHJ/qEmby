#include "videoresize.h"

#include <QWindow>
#import <AppKit/AppKit.h>

namespace WindowUtils {

void VideoResize::setContentAspect(QWindow *window, QSize aspect)
{
    if (!window->handle()) return;
    auto *view = reinterpret_cast<NSView *>(window->winId());
    NSWindow *host = [view window];
    if (!host) return;

    if (!aspect.isEmpty()) {
        if (m_window != window) {
            const NSSize previous = host.contentAspectRatio;
            const NSSize increments = host.contentResizeIncrements;
            m_previousAspect = QSizeF(previous.width, previous.height);
            m_previousIncrements = QSizeF(increments.width, increments.height).expandedTo(QSizeF(1, 1));
        }
        host.contentAspectRatio = NSMakeSize(aspect.width(), aspect.height());
    } else if (!m_previousAspect.isEmpty()) {
        host.contentAspectRatio = NSMakeSize(m_previousAspect.width(), m_previousAspect.height());
    } else {
        // Setting resize increments releases AppKit's aspect constraint.
        host.contentResizeIncrements = NSMakeSize(m_previousIncrements.width(), m_previousIncrements.height());
    }
}

} // namespace WindowUtils
