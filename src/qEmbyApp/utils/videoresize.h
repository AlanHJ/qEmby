#pragma once

#include <QObject>
#include <QPointer>
#include <QRect>

class QWidget;
class QWindow;

namespace WindowUtils {


class VideoResize final : public QObject {
public:
    explicit VideoResize(QWidget *view) : m_view(view) {}
    static bool isSupported();
    void setEnabled(bool enabled);
    void setVideoSize(QSize size);
    void syncWindow();

#ifdef Q_OS_WIN
    static bool isSizingMessage(void *message);
    bool handleSizing(void *message, qintptr *result) const;
#endif

private:
    QWidget *m_view;
    QSize m_video;
    bool m_enabled = false;
    QPointer<QWindow> m_window;

#ifdef Q_OS_MACOS
    void setContentAspect(QWindow *window, QSize aspect);
    QSize m_appliedVideo;
    QSizeF m_previousAspect;
    QSizeF m_previousIncrements;
#elif !defined(Q_OS_WIN)
    bool eventFilter(QObject *watched, QEvent *event) override;
    Qt::Edges m_edges;
    QRect m_initialRect;
    QPoint m_pressPos;
#endif
};

} 
