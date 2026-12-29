#include "playerglassbackdrop.h"
#include "fieldpopup.h"
#include "mpvcontroller.h"
#include "mpvwidget.h"
#include "nativedanmakuoverlay.h"
#include "../utils/imageutils.h"

#include <QChildEvent>
#include <QPainter>

PlayerGlassBackdrop::PlayerGlassBackdrop(QWidget *player, MpvWidget *video,
                                         NativeDanmakuOverlay *geometry)
    : QObject(player), m_video(video), m_geometry(geometry)
{


    m_refresh.setSingleShot(true);
    connect(&m_refresh, &QTimer::timeout, this, [this] {
        if (!m_video || !m_video->hasPresentedVideo() || !hasVisibleSurface()) return;


        m_refreshPending = true;
        if (!m_video->effectTransitionActive())
            m_video->controller()->requestVideoSnapshot();
    });
    connect(video->controller(), &MpvController::videoSnapshotReady, this, [this](const QImage &image) {
        if (!m_video || !m_video->hasPresentedVideo() || !hasVisibleSurface() || m_refresh.isActive()) return;
        m_refreshPending = false;

        setSample(ImageUtils::blurredPixmap(QPixmap::fromImage(image), 6));
    });
    connect(video, &MpvWidget::videoPresentationChanged, this, [this](bool presented) {
        if (!presented) {
            m_refresh.stop();
            m_refreshPending = false;
            setSample({});
        } else if (hasVisibleSurface()) {
            m_refresh.start(0);
        }
    });
    connect(video, &MpvWidget::videoRedrawPresented, this, &PlayerGlassBackdrop::resumePendingRefresh);
    connect(video->controller(), &MpvController::playbackRestarted, this, [this] {
        if (hasVisibleSurface()) m_refresh.start(180);
    });
    connect(video, &MpvWidget::playbackStateChanged, this, [this](bool paused) {
        if (paused && hasVisibleSurface()) m_refresh.start(80);
    });
}

void PlayerGlassBackdrop::resumePendingRefresh()
{
    if (m_refreshPending && !m_refresh.isActive()) m_refresh.start(0);
}

void PlayerGlassBackdrop::attach(QWidget *surface, int radius)
{
    if (m_surfaces.contains(surface)) return;
    m_surfaces.insert(surface, radius);
    connect(surface, &QObject::destroyed, this, [this, surface] { m_surfaces.remove(surface); });
    surface->installEventFilter(this);
}

bool PlayerGlassBackdrop::hasVisibleSurface() const
{
    for (auto it = m_surfaces.cbegin(); it != m_surfaces.cend(); ++it) {
        if (it.key()->isVisible()) return true;
    }
    return false;
}

void PlayerGlassBackdrop::setSample(const QPixmap &sample)
{
    m_backdrop = sample;
    for (auto it = m_surfaces.cbegin(); it != m_surfaces.cend(); ++it) {
        if (it.key()->isVisible()) it.key()->update();
    }
}

bool PlayerGlassBackdrop::eventFilter(QObject *watched, QEvent *event)
{
    auto *surface = static_cast<QWidget *>(watched);
    switch (event->type()) {
    case QEvent::ChildPolished:

        if (auto *popup = qobject_cast<FieldPopup *>(static_cast<QChildEvent *>(event)->child()))
            attach(popup, 10);
        break;
    case QEvent::Show:
        if (!qobject_cast<FieldPopup *>(surface)) m_refresh.start(0);
        break;
    case QEvent::Hide:
        if (!hasVisibleSurface()) {
            m_refresh.stop();
            m_refreshPending = false;
            m_backdrop = {};
        }
        break;
    case QEvent::Move:

        surface->update();
        break;
    case QEvent::Paint:
        paint(surface);
        break;
    default:
        break;
    }

    return false;
}

void PlayerGlassBackdrop::paint(QWidget *surface)
{
    QColor tint = parent()->property("glassTint").value<QColor>();
    const QColor border = parent()->property("glassBorder").value<QColor>();
    if (!tint.isValid()) tint = surface->palette().window().color();
    QRectF videoRect;
    if (m_video && m_geometry && !m_backdrop.isNull()) {
        const QPoint origin = surface->mapFromGlobal(m_video->mapToGlobal(QPoint()));
        videoRect = m_geometry->videoRect().translated(origin);
    }


    const bool dropdown = qobject_cast<FieldPopup *>(surface);
    if (dropdown)
        tint.setAlphaF(videoRect.contains(surface->rect()) ? 0.80 : 0.97);
    else if (videoRect.isEmpty())
        tint.setAlphaF(0.85);
    QPainter painter(surface);
    ImageUtils::drawGlassPanel(painter, surface->rect(), m_surfaces.value(surface),
                               tint, border, m_backdrop, videoRect, dropdown ? 1.0 : 0.8);
}
