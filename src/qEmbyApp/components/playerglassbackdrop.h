#ifndef PLAYERGLASSBACKDROP_H
#define PLAYERGLASSBACKDROP_H

#include <QHash>
#include <QPixmap>
#include <QPointer>
#include <QTimer>

class MpvWidget;
class NativeDanmakuOverlay;
class QWidget;


class PlayerGlassBackdrop final : public QObject
{
public:
    PlayerGlassBackdrop(QWidget *player, MpvWidget *video, NativeDanmakuOverlay *geometry);
    void attach(QWidget *surface, int radius);
    void resumePendingRefresh();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    bool hasVisibleSurface() const;
    void setSample(const QPixmap &sample);
    void paint(QWidget *surface);

    QPointer<MpvWidget> m_video;
    QPointer<NativeDanmakuOverlay> m_geometry;
    QHash<QWidget *, int> m_surfaces;
    QTimer m_refresh;
    bool m_refreshPending = false;
    QPixmap m_backdrop;
};

#endif
