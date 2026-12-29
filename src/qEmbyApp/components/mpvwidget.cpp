#include "mpvwidget.h"
#include "mpvplaysurfaces.h"
#include "../utils/playerpreferenceutils.h"
#include <config/config_keys.h>
#include <config/configstore.h>
#include "mpvhttpstreamrelay.h"
#include "../utils/hlsplaylistutils.h"
#include "../utils/httprangeutils.h"
#include "nativedanmakuoverlay.h"
#include "../utils/logredactionutils.h"
#include "../utils/mpvrendertimingutils.h"
#include "../utils/layoututils.h"
#include <QOpenGLContext>
#include <QScreen>
#include <QVBoxLayout>
#include <QMetaObject>
#include <QCoreApplication>
#include <QSurfaceFormat>
#include <QFileInfo>
#include <QUrl>
#include <QUrlQuery>
#include <QVariantMap>
#include <QOpenGLFramebufferObject>
#include <QOpenGLTextureBlitter>
#include <QOpenGLShaderProgram>
#include <QOpenGLVertexArrayObject>
#include <QPainter>
#include <QtMath>
#include <algorithm>
#include <utility>
#include "api/proxymanager.h"
#include "api/useragentmanager.h"

void MpvWidget::setupOpenGLSurface()
{
    m_glSurface = new MpvOpenGLSurface(this);
    m_surface = m_glSurface;
    connect(m_glSurface, &QOpenGLWidget::aboutToCompose, this, [this]() {
        if (m_nativeCompositeActive) {
            if (m_glPaintFinished.isValid()) {
                m_maxPaintToComposeMs = std::max(m_maxPaintToComposeMs, m_glPaintFinished.nsecsElapsed() / 1e6);
                m_glPaintFinished.invalidate();
            }
            m_compositionClock.start();
            if (m_glResizeClock.isValid())
                m_resizeComposeBeginMs = m_glResizeClock.nsecsElapsed() / 1e6;
        }
    }, Qt::DirectConnection);
    connect(m_glSurface, &QOpenGLWidget::frameSwapped, this, [this]() {
        if (m_glResizePreviewForSwap) {
            m_glResizePreviewForSwap = false;
            if (m_glResizeClock.isValid()) {
                qDebug() << "[Danmaku][Composite] Resize preview swapped | id:" << m_glResizeId
                         << "| resizeToPreviewSwapMs:" << m_glResizeClock.nsecsElapsed() / 1e6;
            }
            update(); 
        } else if (m_glResizeClock.isValid() && !m_glResizePaintedSize.isEmpty()) {
            qDebug() << "[Danmaku][Composite] Resize presented | id:" << m_glResizeId
                     << "| pixels:" << m_glResizePaintedSize
                     << "| resizeToPaintMs:" << m_resizePaintBeginMs
                     << "| resizeToVideoDoneMs:" << m_resizeVideoDoneMs
                     << "| resizeToPaintDoneMs:" << m_resizePaintDoneMs
                     << "| resizeToComposeMs:" << m_resizeComposeBeginMs << "| resizeToSwapMs:"
                     << m_glResizeClock.nsecsElapsed() / 1e6;
            m_glResizeClock.invalidate();
        }
        if (m_nativeCompositeActive && m_compositionClock.isValid()) {
            m_maxCompositionMs = std::max(m_maxCompositionMs,
                m_compositionClock.nsecsElapsed() / 1000000.0);
            m_compositionClock.invalidate();
            if (m_glSwapClock.isValid()) {
                const bool late = m_glSwapClock.nsecsElapsed() / 1e6 > 1.5 * displayPeriodMs();
                if (late) {
                    if (m_renderedSinceSwap) ++m_lateVideoSwaps;
                    else ++m_lateCachedSwaps;
                }
                
                if (m_renderedSinceSwap && !m_stageVideo) {
                    const bool steady = m_videoPresented && !m_seeking && !m_glResizeClock.isValid() &&
                        !effectTransitionActive();
                    m_lateVideoStreak = late && steady ? m_lateVideoStreak + 1 : 0;
                    if (m_lateVideoStreak >= 3) m_stageVideo = true;
                }
            }
            m_glSwapClock.start();
            m_renderedSinceSwap = false;
        }
        handleSurfacePresented();
        Q_EMIT surfaceFrameSwapped();
        const bool wasWaiting = m_videoAwaitingSwap;
        m_videoAwaitingSwap = false;
        if (wasWaiting && m_nativeCompositeActive && m_videoFramePending &&
            !m_videoDueTimer.isActive()) {
            update();
        }
    }, Qt::DirectConnection);
}

#if defined(QEMBY_MPV_D3D11_RENDER)
void MpvWidget::setupD3D11Surface()
{
    m_d3dSurface = new MpvD3D11Surface(this);
    m_surface = m_d3dSurface;
    m_uiRefreshTimer.setTimerType(Qt::PreciseTimer);
    m_uiRefreshTimer.setInterval(uiRefreshIntervalMs());
    connect(&m_uiRefreshTimer, &QTimer::timeout, this, [this]() {
        ++m_perfWatchdogChecks;
        const int interval = uiRefreshIntervalMs();
        const int staleMs = std::max(50, 4 * interval);
        const qint64 age = m_paceVsyncClock.isValid() ? m_paceVsyncClock.elapsed() : staleMs;
        
        
        const int nextCheck = age < staleMs ? staleMs - static_cast<int>(age) : interval;
        if (m_uiRefreshTimer.interval() != nextCheck) m_uiRefreshTimer.setInterval(nextCheck);
        if (age >= staleMs) {
            ++m_perfTicks;
            ++m_perfPaceFallback;
            update();
        }
    });
    connect(m_d3dSurface, &QRhiWidget::renderFailed, this, [this] {
        if (m_d3dSurfaceFailureReported) return;
        m_d3dSurfaceFailureReported = true;
        qWarning() << "[MpvWidget] Qt failed to render the D3D11 surface";
        emit errorOccurred(tr("Direct3D 11 rendering initialization failed."));
    });
    connect(m_d3dSurface, &QRhiWidget::frameSubmitted, this, [this]() {
        const bool finishResize = std::exchange(m_d3dResizePreviewForSubmit, false);
        if (m_d3dResizeClock.isValid()) {
            qDebug() << "[MpvWidget][D3D11] Resize submitted | preview:" << finishResize
                     << "| renderStartToSubmitMs:" << m_d3dResizeClock.nsecsElapsed() / 1e6;
            if (!finishResize) m_d3dResizeClock.invalidate();
        }
        m_d3dSurfaceFailureReported = false;
        handleSurfacePresented();
        Q_EMIT surfaceFrameSwapped();
        
        m_paceVsyncClock.start();
        if (uiPacingNeeded()) {
            ++m_perfTicks;
            ++m_perfPaceVsync;
            update();
        } else if (finishResize) {
            update();
        }
    }, Qt::DirectConnection);
}
#endif

bool MpvWidget::isD3D11Renderer() const
{
#if defined(QEMBY_MPV_D3D11_RENDER)
    return m_d3dSurface != nullptr;
#else
    return false;
#endif
}

void MpvWidget::update()
{
    if (m_surface) m_surface->update();
}

qreal MpvWidget::continuousRefreshHz() const {
    return isD3D11Renderer() || m_nativeCompositeActive ? 1000.0 / displayPeriodMs() : 0.0;
}

bool MpvWidget::effectTransitionActive() const {
    return m_redrawState != RedrawState::Idle || (m_effectTransition && m_effectTransition->isRunning());
}

qreal MpvWidget::displayPeriodMs() const {
    const auto *display = screen();
    const qreal hz = display ? display->refreshRate() : 60.0;
    return 1000.0 / (hz >= 24.0 && hz <= 1000.0 ? hz : 60.0);
}

void MpvWidget::observeVideoRenderCost(qreal ms) {
    if (ms >= 50.0 && ms > 3.0 * displayPeriodMs()) m_slowVideoRenderObserved = true;
}

bool MpvWidget::preferCachedResizeFrame() const {
    return m_videoPresented && !m_seeking && m_redrawState == RedrawState::Idle &&
           m_slowVideoRenderObserved;
}

void MpvWidget::requestPresentedVideoRedraw()
{
    m_redrawState = RedrawState::Requested;
    m_stageVideo = false;
    m_lateVideoStreak = 0;
    m_redrawClock.start();
    m_videoCacheDirty = true;
#if defined(QEMBY_MPV_D3D11_RENDER)
    
    if (m_playbackPaused) m_videoTextureDirty = true;
#endif
    update();
}

MpvWidget::MpvWidget(QWidget *parent)
    : QWidget(parent), m_mpv_gl(nullptr)
{
#if defined(QEMBY_MPV_D3D11_RENDER)
    if (PlayerPreferenceUtils::usesD3D11Renderer()) setupD3D11Surface();
#endif
    if (!m_surface) setupOpenGLSurface();
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_surface);
    m_surface->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_surface->setFocusPolicy(Qt::NoFocus);
    qInfo() << "[MpvWidget] Selected renderer" << (isD3D11Renderer() ? "D3D11" : "OpenGL");

    m_videoDueTimer.setSingleShot(true);
    m_videoDueTimer.setTimerType(Qt::PreciseTimer);
    connect(&m_videoDueTimer, &QTimer::timeout, this, [this]() {
        if (m_mpv_gl && m_nativeCompositeActive) {
            maybeUpdate();
        }
    });
    m_controller = new MpvController(this);
    const auto resetFileState = [this]() {
        resetVideoPresentation(true);
        m_seekClock.invalidate();
        m_pendingSeekClock.invalidate();
        m_commandSeekClock.invalidate();
        m_seekProbeScope = 0;
        m_restartMs = -1;
        m_cachePaused = false;
        m_pendingSeekMode.clear();
        m_activeSeekMode.clear();
        m_cachePlaybackClock.invalidate();
        m_lastUnderrun.invalidate();
        
        m_activeCacheWait = m_mappedCacheRecovery ? MappedCacheWaitSeconds : InitialCacheWaitSeconds;
    };
    connect(m_controller, &MpvController::playbackStarting, this, [this, resetFileState]() {
        resetFileState();
        if (usingMappedFile() && m_nativeOpeningId <= 0)
            m_nativeOpeningId = m_controller->currentEntryId();
        if (matchesOpeningEntry()) m_expectInitialStartSeek = m_startPositionInLoadCommand;
    });
    connect(m_controller, &MpvController::playbackStopped, this, [this, resetFileState]() {
        m_expectInitialStartSeek = false;
        resetFileState();
    });
    connect(m_controller, &MpvController::endOfFile, this,
            [this](const QString &reason, qint64 failedOpeningId) {
        
        if (failedOpeningId > 0 && m_nativeOpeningId > 0 && failedOpeningId != m_nativeOpeningId)
            return;
        if (failedOpeningId > 0 && failedOpeningId == m_nativeOpeningId && !m_currentUrl.isEmpty()) {
            m_nativeOpeningId = 0;
            if (!m_mappedFile.isEmpty()) {
                m_mappedFile.clear();
                qWarning() << "[MpvWidget] Mapped file open failed";
                emit mappedOpenFailed(m_currentUrl, m_requestedStartSeconds);
                return;
            }
            qWarning() << "[MpvWidget] Native open failed, retrying through relay";
            loadMediaNow(m_currentUrl, m_currentServerId, SourceKind::VideoOnDemand, false, true);
            return;
        }
        emit endOfFile(reason);
    });
    connect(m_controller, &MpvController::fileLoaded, this, [this]() {
        if (!matchesOpeningEntry()) return;
        m_mediaLoaded = true;
        if (m_openingClock.isValid())
            qInfo() << "[MpvWidget] File loaded | loadToFileMs:" << m_openingClock.elapsed()
                    << "| relay:" << m_usingStreamRelay << "| mapped:" << !m_mappedFile.isEmpty();
#if defined(QEMBY_MPV_D3D11_RENDER)
        if (m_d3dSurface) updateUiRefreshTimer();
#endif
        refreshVideoOutputState();
    });
    connect(m_controller, &MpvController::playbackRestarted, this, [this]() {
        m_seeking = false;
        if (m_seekClock.isValid() && m_restartMs < 0) {
            m_restartMs = m_seekClock.elapsed();
            qDebug() << "[MpvWidget] Seek restarted | seekToRestartMs:" << m_restartMs
                     << "| mode:" << (m_activeSeekMode.isEmpty() ? QStringLiteral("default") : m_activeSeekMode)
                     << "| relay:" << m_usingStreamRelay << "| mapped:" << !m_mappedFile.isEmpty();

            m_seekProbeScope = m_controller->reserveRequestId();
            m_controller->requestProperty(QStringLiteral("paused-for-cache"), m_seekProbeScope);
        }
        if (m_adaptiveCacheRecovery && m_mediaLoaded && !m_cachePaused && !m_cachePlaybackClock.isValid())
            m_cachePlaybackClock.start();
    });
    connect(m_controller, &MpvController::scopedPropertyRead, this,
            [this](quint64 scope, const QString &key, const QVariant &value) {
        if (!scope || scope != m_seekProbeScope || key != QLatin1String("paused-for-cache")) return;
        m_seekProbeScope = 0;
        if (value.isValid() && !value.toBool() && !m_cachePaused) recordSeekPlayable();
    });
    connect(m_controller, &MpvController::playbackSeeked, this, [this]() {
        m_seeking = true;
        if (m_seekProbeScope) m_controller->discardPropertyRequests(m_seekProbeScope);
        m_seekProbeScope = 0;
        m_restartMs = -1;
        m_commandSeekClock = std::exchange(m_pendingSeekClock, QElapsedTimer());
        m_seekClock.start();
        if (!m_pendingSeekMode.isEmpty()) {
            m_activeSeekMode = std::exchange(m_pendingSeekMode, QString());
            m_expectInitialStartSeek = false;
        } else if (std::exchange(m_expectInitialStartSeek, false)) {
            m_activeSeekMode = QStringLiteral("start");
        } else {
            m_activeSeekMode = QStringLiteral("default");
        }
        m_stagedTargetUs = 0;
        m_glResizePreviewPending = m_glResizePreviewForSwap = false;
        m_cachePlaybackClock.invalidate();
        m_lastUnderrun.invalidate();
        if (m_adaptiveCacheRecovery && m_mediaLoaded)
            setCacheWait(m_mappedCacheRecovery ? MappedCacheWaitSeconds : InitialCacheWaitSeconds);
    });
    connect(ConfigStore::instance(), &ConfigStore::valueChanged, this,
            [this](const QString &key, const QVariant &newValue) {
        if (key != QLatin1String(ConfigKeys::PlayerFastSeek) || !m_controller)
            return;
        if (!m_controller->supportsOption(QStringLiteral("hr-seek")) ||
            m_controller->isOptionLockedByMpvConf(QStringLiteral("hr-seek")))
            return;
        const bool fastSeek = newValue.toBool();
        const QString value = fastSeek ? QStringLiteral("no") : QStringLiteral("absolute");
        const int error = m_controller->setProperty(QStringLiteral("hr-seek"), value);
        qInfo() << "[MpvWidget] Seek mode updated | fastSeek:" << fastSeek
                << "| hr-seek:" << value << "| result:" << error;
    });
    connect(m_controller, &MpvController::cachePauseChanged, this, &MpvWidget::handleCachePause);
    connect(m_controller, &MpvController::videoOutputChanged,
            this, &MpvWidget::refreshVideoOutputState);
    connect(m_controller, &MpvController::propertyRead, this,
            [this](const QString &property, const QVariant &value) {
#if defined(QEMBY_MPV_D3D11_RENDER)
        if (property == QLatin1String("hwdec-current")) {
            m_activeHwdec = value.toString();
            return;
        }
#endif
        if (property != QLatin1String("video-out-params")) {
            return;
        }
        const QVariantMap output = value.toMap();
        m_videoOutputAvailable = output.value(QStringLiteral("w")).toInt() > 0 &&
                                 output.value(QStringLiteral("h")).toInt() > 0;
        qDebug() << "[MpvWidget] Async video output state | available:" << m_videoOutputAvailable
                 << "| mediaLoaded:" << m_mediaLoaded;
        if (!m_videoOutputAvailable) {
            resetVideoPresentation(false);
            if (m_mediaLoaded) emit videoOutputSizeChanged({});
        } else if (m_mediaLoaded) {
            QSize displaySize(output.value(QStringLiteral("dw")).toInt(), output.value(QStringLiteral("dh")).toInt());
            if (displaySize.isEmpty())
                displaySize = QSize(output.value(QStringLiteral("w")).toInt(), output.value(QStringLiteral("h")).toInt());
            emit videoOutputSizeChanged(displaySize);
        }
        update(); 
    });
    m_streamRelay = new MpvHttpStreamRelay;
    connect(m_streamRelay, &MpvHttpStreamRelay::previewThrottledChanged,
            this, &MpvWidget::previewThrottledChanged);
    m_streamRelay->moveToThread(&m_relayThread);
    connect(m_controller, &MpvController::playbackSeeked, m_streamRelay,
            [relay = m_streamRelay]() { relay->setSeeking(true); });
    const auto releasePreview = [relay = m_streamRelay]() { relay->setSeeking(false); };
    connect(m_controller, &MpvController::playbackRestarted, m_streamRelay, releasePreview);
    connect(m_controller, &MpvController::playbackStopped, m_streamRelay, releasePreview);
    connect(&m_relayThread, &QThread::finished, m_streamRelay, &QObject::deleteLater);
    m_relayThread.setObjectName(QStringLiteral("MpvHttpStreamRelay"));
    m_relayThread.start();
    connect(UserAgentManager::instance(),
            &UserAgentManager::userAgentChanged, this, [this]() {
                if (m_currentUrl.isEmpty()) {
                    return;
                }
                const UserAgentConfig config =
                    m_currentServerId.isEmpty()
                        ? UserAgentManager::instance()->resolveForUrl(
                              QUrl(m_currentUrl))
                        : UserAgentManager::instance()->resolveForServerId(
                              m_currentServerId);
                applyUserAgentConfig(config);
                refreshRelayUserAgent();
                publishPreviewSource();
                qInfo() << "[MpvWidget] User-Agent configuration refreshed"
                        << "| serverId:"
                        << (m_currentServerId.isEmpty()
                                ? QStringLiteral("<none>")
                                : m_currentServerId)
                        << "| customEnabled:" << config.isEffective();
            });
    connect(m_streamRelay, &MpvHttpStreamRelay::upstreamSpeedChanged, this,
            &MpvWidget::networkSpeedChanged);

    
    connect(m_controller, &MpvController::positionChanged, this, &MpvWidget::positionChanged);
    connect(m_controller, &MpvController::durationChanged, this, &MpvWidget::durationChanged);
    connect(m_controller, &MpvController::playbackStateChanged, this, [this](bool paused) {
        m_playbackPaused = paused;
        if (paused) {
            if (m_mappedCacheRecovery) m_cachePlaybackClock.invalidate();
        } else if (m_mappedCacheRecovery && m_mediaLoaded && !m_cachePaused && !m_seeking) {
            m_cachePlaybackClock.start();
        }
        emit playbackStateChanged(paused);
    });
#if defined(QEMBY_MPV_D3D11_RENDER)
    if (m_d3dSurface) {
        connect(m_controller, &MpvController::positionChanged, this,
                [this](double seconds) { m_lastVideoPositionSec = seconds; });
    }
    connect(m_controller, &MpvController::playbackStateChanged, this, [this]() {
        if (m_d3dSurface) updateUiRefreshTimer();
    });
#endif
    connect(m_controller, &MpvController::errorOccurred, this, &MpvWidget::errorOccurred);

    
    

    if (m_controller->init()) {
        m_defaultUserAgent =
            m_controller->getProperty(QStringLiteral("user-agent")).toString();
        qDebug() << "[MpvWidget] captured default User-Agent"
                 << "| hasValue:" << !m_defaultUserAgent.isEmpty();
    }
}

MpvWidget::~MpvWidget() {
    
    
    
    if (m_glSurface && m_glSurface->context()) {
        disconnect(m_glSurface->context(), &QOpenGLContext::aboutToBeDestroyed,
                   this, &MpvWidget::cleanupGL);
    }

    
    
    
    shutdown();
    m_surface->disconnect(this);
    delete m_surface;
    m_surface = nullptr;
    m_glSurface = nullptr;
#if defined(QEMBY_MPV_D3D11_RENDER)
    m_d3dSurface = nullptr;
#endif
    m_relayThread.quit();
    m_relayThread.wait();
    m_streamRelay = nullptr;
    if (m_controller) {
        m_controller->deleteLater();
        m_controller = nullptr;
    }
}


void MpvWidget::shutdown() {
    if (!m_controller) return;
    m_previewUrl.clear();
    emit previewSourceChanged(QString(), QVariantMap());

    
    this->blockSignals(true);
    m_controller->blockSignals(true);

    
    
    m_controller->command(QVariantList{"stop"});
    stopStreamRelay();
    if (m_usingStreamRelay) {
        m_usingStreamRelay = false;
        Q_EMIT relayActiveChanged(false);
    }

#if defined(QEMBY_MPV_D3D11_RENDER)
    if (m_d3dSurface) releaseD3D11Resources();
#endif
    if (m_glSurface) cleanupGL();

    m_controller->forceCleanup();
}

void MpvWidget::cleanupGL() {
    resetVideoPresentation(false);
    m_videoDueTimer.stop();
    if (m_nativeDanmakuOverlay) {
        m_nativeDanmakuOverlay->setGraphicsAvailable(false);
    }
    if (m_mpv_gl) {
        mpv_render_context_set_update_callback(m_mpv_gl, nullptr, nullptr);

        
        
        
        if (m_glSurface->isValid()) {
            m_glSurface->makeCurrent();
            m_glEffectVao.reset();
            m_glEffectProgram.reset();
            releaseVideoCache();
            mpv_render_context_free(m_mpv_gl);
            m_glSurface->doneCurrent();
        } else {
            m_glEffectVao.reset();
            m_glEffectProgram.reset();
            releaseVideoCache();
            qWarning() << "[MpvWidget] OpenGL surface is invalid; freeing MPV render context without makeCurrent";
            mpv_render_context_free(m_mpv_gl);
        }
        m_mpv_gl = nullptr;
        qInfo() << "[MpvWidget] MPV render context released with OpenGL context";
    }
}

void *MpvWidget::getProcAddress(void *ctx, const char *name) {
    Q_UNUSED(ctx);
    QOpenGLContext *glctx = QOpenGLContext::currentContext();
    return glctx ? reinterpret_cast<void *>(glctx->getProcAddress(QByteArray(name))) : nullptr;
}

void MpvWidget::onMpvRenderUpdate(void *ctx) {
    
    auto *self = static_cast<MpvWidget *>(ctx);
    if (self->m_mpvUpdateQueued.exchange(true, std::memory_order_relaxed)) return;
    if (!QMetaObject::invokeMethod(self, "consumeMpvRenderUpdate", Qt::QueuedConnection))
        self->m_mpvUpdateQueued.store(false, std::memory_order_relaxed);
}

void MpvWidget::consumeMpvRenderUpdate() {
    
    
    m_mpvUpdateQueued.store(false, std::memory_order_relaxed);
    if (m_mpv_gl) maybeUpdate();
}

void MpvWidget::maybeUpdate() {
    
    
    if (m_nativeDanmakuOverlay && m_nativeDanmakuOverlay->isDrivingRepaints()) return;
    update();
}

void MpvWidget::setEffectTransition(PlayerEffectTransition *effect) {
    m_effectTransition = effect;
    connect(effect, &PlayerEffectTransition::frameRequested, this, &MpvWidget::update);
    connect(this, &MpvWidget::surfaceFrameSwapped, effect, &PlayerEffectTransition::advanceFromPresentation);
}

void MpvWidget::setNativeDanmakuOverlay(NativeDanmakuOverlay *overlay) {
    m_nativeDanmakuOverlay = overlay;
    update();
}

void MpvWidget::resetVideoPresentation(bool resetMedia) {
    m_stagedTargetUs = 0;
    m_glResizePreviewPending = m_glResizePreviewForSwap = false;
    m_glResizeClock.invalidate();
    m_redrawState = RedrawState::Idle;
    m_videoFrameRendered = false;
    m_videoFrameForSwap = false;
    if (resetMedia) {
        m_slowVideoRenderObserved = false;
        m_seeking = false;
        m_mediaLoaded = false;
        m_videoOutputAvailable = false;
        m_discardVideoCache = true;
        m_videoCacheDirty = true;
        m_videoFramePending = true;
        m_videoAwaitingSwap = false;
        m_videoDueTimer.stop();
#if defined(QEMBY_MPV_D3D11_RENDER)
        m_d3dResizeClock.invalidate();
        m_d3dResizePreviewForSubmit = false;
        m_videoRenderPending = false;
        m_videoRenderDeferTicks = 0;
        m_consecutiveSlowVideoRenders = 0;
        m_playbackBuffering = false;
        m_slowRenderCount = 0;
        m_lastVideoPositionSec = -1.0;
        m_activeHwdec.clear();
        m_videoTextureDirty = true;
        m_videoTextureValid = false;
#endif
    }
    if (m_videoPresented) {
        m_videoPresented = false;
        qInfo() << "[MpvWidget] Video presentation reset | mediaChanged:" << resetMedia;
        Q_EMIT videoPresentationChanged(false);
    }
#if defined(QEMBY_MPV_D3D11_RENDER)
    if (m_d3dSurface) updateUiRefreshTimer();
#endif
}

void MpvWidget::refreshVideoOutputState() {
    
    
    m_controller->requestProperty(QStringLiteral("video-out-params"));
#if defined(QEMBY_MPV_D3D11_RENDER)
    if (m_d3dSurface) m_controller->requestProperty(QStringLiteral("hwdec-current"));
#endif
}

void MpvWidget::recordVideoFrameRendered(bool framePresent) {
    if (m_redrawState == RedrawState::Requested) m_redrawState = RedrawState::Rendered;
    if (m_videoPresented) {
        return;
    }
    
    
    
    m_videoFrameRendered = m_videoFrameRendered || framePresent;
    updateVideoPresentationForSwap();
}

void MpvWidget::updateVideoPresentationForSwap() {
    if (!m_videoPresented)
        m_videoFrameForSwap = m_mediaLoaded && m_videoOutputAvailable && m_videoFrameRendered;
}

void MpvWidget::handleSurfacePresented() {
    if (m_videoFrameForSwap) {
        m_videoFrameForSwap = false;
        m_videoPresented = true;
        qInfo() << "[MpvWidget] Video presentation ready | firstFrameSwapped:" << true
                << "| loadToFrameMs:" << (m_openingClock.isValid() ? m_openingClock.elapsed() : -1)
                << "| relay:" << m_usingStreamRelay << "| mapped:" << !m_mappedFile.isEmpty();
        m_openingClock.invalidate();
        Q_EMIT videoPresentationChanged(true);
    }
    if (m_redrawState == RedrawState::Rendered) {
        m_redrawState = RedrawState::Idle;
        qDebug() << "[PlayerEffectTransition] Video redraw presented | wait (ms):" << m_redrawClock.elapsed();
        Q_EMIT videoRedrawPresented();
    }
}

void MpvWidget::onRenderContextReady() {
    if (!m_pendingUrl.isEmpty()) {
        loadMediaNow(m_pendingUrl, m_pendingServerId, m_pendingSourceKind, true);
        m_pendingUrl.clear();
        m_pendingServerId.clear();
        m_pendingSourceKind = SourceKind::Unknown;
    }

    if (m_resumeWhenRenderReady) {
        m_resumeWhenRenderReady = false;
        m_controller->setProperty("pause", false);
    }

    update();
}

void MpvWidget::initializeGL() {
    initializeOpenGLFunctions();
    resetVideoPresentation(false);
    releaseVideoCache();
    m_nativeCompositeFailed = false;
    m_compositeGlErrors = 0;
    m_compositeAuditFrames = 0;
    if (m_nativeDanmakuOverlay) {
        m_nativeDanmakuOverlay->invalidateGraphicsCache();
    }

    QOpenGLContext *ctx = QOpenGLContext::currentContext();
    if (ctx && ctx->format().majorVersion() < 2) {
        qCritical() << "Fatal Error: OpenGL version is too low.";
        emit errorOccurred(tr("当前环境缺乏必需的 OpenGL 硬件加速支持，视频渲染已禁用。"));
        return;
    }

    
    
    
    if (ctx) {
        connect(ctx, &QOpenGLContext::aboutToBeDestroyed,
                this, &MpvWidget::cleanupGL, Qt::DirectConnection);
        qInfo() << "[MpvWidget] OpenGL context"
                << "| vendor:" << reinterpret_cast<const char *>(glGetString(GL_VENDOR))
                << "| renderer:" << reinterpret_cast<const char *>(glGetString(GL_RENDERER))
                << "| version:" << reinterpret_cast<const char *>(glGetString(GL_VERSION))
                << "| swapInterval:" << ctx->format().swapInterval();
    }

    
    
    if (m_mpv_gl) {
        mpv_render_context_set_update_callback(m_mpv_gl, nullptr, nullptr);
        mpv_render_context_free(m_mpv_gl);
        m_mpv_gl = nullptr;
    }

    mpv_opengl_init_params gl_init_params{
        getProcAddress,
        nullptr
    };

    mpv_render_param params[]{
        {MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_OPENGL)},
        {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl_init_params},
        {MPV_RENDER_PARAM_INVALID, nullptr}
    };

    const int createError = mpv_render_context_create(&m_mpv_gl, m_controller->mpv(), params);
    if (createError < 0) {
        qCritical() << "[MpvWidget] MPV render context creation failed"
                    << "| error:" << mpv_error_string(createError);
        emit errorOccurred(tr("OpenGL rendering initialization failed."));
        return;
    }

    mpv_render_context_set_update_callback(m_mpv_gl, onMpvRenderUpdate, this);

    qInfo() << "[MpvWidget] MPV render context initialized"
            << "| resumePending:" << m_resumeWhenRenderReady;

    prepareGlEffectShader();
    onRenderContextReady();
}

void MpvWidget::paintGL() {
    if (!m_mpv_gl) return;

    int w = qRound(m_glSurface->width() * m_glSurface->devicePixelRatioF());
    int h = qRound(m_glSurface->height() * m_glSurface->devicePixelRatioF());
    if (w == 0 || h == 0) return; 

    const bool effect = m_effectTransition && m_effectTransition->usesVideoSurface();
    if ((effect || (m_nativeDanmakuOverlay && m_nativeDanmakuOverlay->isActive())) &&
        !m_nativeCompositeFailed) {
        if (paintNativeComposite(w, h)) {
            return;
        }
        
        
        m_nativeCompositeFailed = true;
        if (m_nativeDanmakuOverlay) m_nativeDanmakuOverlay->setGraphicsAvailable(false);
        qWarning() << "[Danmaku][Composite] Disabled after GL resource failure; preserving video";
    }
    if (effect) m_effectTransition->useWidgetFallback();
    if (m_nativeCompositeActive) {
        releaseVideoCache();
        qInfo() << "[Danmaku][Composite] Original video path restored";
    }

    int fbo = m_glSurface->defaultFramebufferObject();
    int flip_y = 1;

    mpv_opengl_fbo mpfbo{fbo, w, h, 0};

    
    
    const bool effectRedraw = m_redrawState == RedrawState::Requested;
    mpv_render_frame_info info{};
    if (!m_videoPresented || effectRedraw) {
        mpv_render_context_get_info(m_mpv_gl, {MPV_RENDER_PARAM_NEXT_FRAME_INFO, &info});
    }
    int blockForTarget = effectRedraw && (info.flags & MPV_RENDER_FRAME_INFO_REDRAW) ? 0 : 1;
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_OPENGL_FBO, &mpfbo},
        {MPV_RENDER_PARAM_FLIP_Y, &flip_y},
        {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &blockForTarget},
        {MPV_RENDER_PARAM_INVALID, nullptr}
    };

    QElapsedTimer renderTime;
    if (effectRedraw) renderTime.start();
    const int result = mpv_render_context_render(m_mpv_gl, params);
    if (effectRedraw) {
        qDebug() << "[PlayerEffectTransition] OpenGL redraw | mpv render (ms):"
                 << renderTime.nsecsElapsed() / 1e6 << "| result:" << result;
    }
    if (result >= 0) {
        const bool framePresent = (info.flags & MPV_RENDER_FRAME_INFO_PRESENT) &&
            (!(info.flags & MPV_RENDER_FRAME_INFO_REDRAW) ||
             (m_mediaLoaded && m_videoOutputAvailable));
        recordVideoFrameRendered(framePresent);
    }
}

void MpvWidget::resizeGL(int w, int h) {
    Q_UNUSED(w);
    Q_UNUSED(h);
    m_videoCacheDirty = true;
}

void MpvWidget::beginGlResize(QSize oldSize, QSize size) {
    if (!m_nativeCompositeActive || size == oldSize) return;
    m_glResizePaintedSize = {};
    const bool fullscreen = window()->isFullScreen();
    if (m_glResizeClock.isValid()) {
        if (fullscreen == m_glResizeFullscreen) return;
        qDebug() << "[Danmaku][Composite] Resize superseded | id:" << m_glResizeId;
    } else if (fullscreen == m_framebufferFullscreen) {
        return;
    }
    m_glResizeFullscreen = fullscreen;
    
    m_glResizePreviewPending = preferCachedResizeFrame();
    m_glResizePreviewForSwap = false;
    m_resizeComposeBeginMs = -1.0;
    ++m_glResizeId;
    m_glResizeClock.start();
    qDebug() << "[Danmaku][Composite] Resize begin | id:" << m_glResizeId
             << "| from:" << oldSize << "| to:" << size << "| fullscreen:" << fullscreen;
}

void MpvWidget::prepareGlEffectShader() {
    m_glEffectVao.reset();
    m_glEffectProgram.reset();
    const auto *ctx = QOpenGLContext::currentContext();
    if (!ctx || ctx->isOpenGLES() || ctx->format().version() < std::make_pair(3, 3)) return;
    auto program = std::make_unique<QOpenGLShaderProgram>();
    auto vao = std::make_unique<QOpenGLVertexArrayObject>();
    if (!program->addCacheableShaderFromSourceCode(QOpenGLShader::Vertex, PlayerEffectShader::vertexGL) ||
        !program->addCacheableShaderFromSourceCode(QOpenGLShader::Fragment, PlayerEffectShader::fragmentGL()) ||
        !program->link() || !vao->create() || !program->bind()) {
        qWarning() << "[PlayerEffectTransition] OpenGL effect shader unavailable, using painter" << program->log();
        return;
    }
    m_glEffectLocation = program->uniformLocation("w[0]");
    program->setUniformValue("backdrop", 0);
    program->release();
    if (m_glEffectLocation < 0) return;
    m_glEffectVao = std::move(vao);
    m_glEffectProgram = std::move(program);
    qDebug() << "[PlayerEffectTransition] OpenGL effect shader ready";
}

void MpvWidget::releaseGlEffectLayers() {
    for (auto &layer : m_glLayers) {
        if (!layer.texture) continue;
        if (m_glSurface->context() && QOpenGLContext::currentContext() == m_glSurface->context())
            glDeleteTextures(1, &layer.texture);
        layer = {};
    }
}

bool MpvWidget::drawGlEffectLayers(const QRect &viewport) {
    if (!m_videoBlitter) return false;
    const auto &layers = m_effectTransition->renderLayers(m_glSurface->devicePixelRatioF(), bool(m_glEffectProgram));
    glBindFramebuffer(GL_FRAMEBUFFER, m_glSurface->defaultFramebufferObject());
    glViewport(0, 0, viewport.width(), viewport.height());
    glActiveTexture(GL_TEXTURE0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glEnable(GL_SCISSOR_TEST);
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    
    m_videoBlitter->setRedBlueSwizzle(Q_BYTE_ORDER == Q_LITTLE_ENDIAN);
    bool ready = true;
    for (std::size_t i = 0; i < layers.size(); ++i) {
        const auto &layer = layers[i];
        const QImage &image = layer.pixels;
        if (image.isNull()) continue;
        auto &gpu = m_glLayers[i];
        const QSize capacity = layer.textureSize(gpu.size);
        if (!gpu.texture) glGenTextures(1, &gpu.texture);
        glBindTexture(GL_TEXTURE_2D, gpu.texture);
        if (capacity != gpu.size || gpu.shaderTexture != layer.usesShader()) {
            const GLint filter = layer.usesShader() ? GL_LINEAR : GL_NEAREST;
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, capacity.width(), capacity.height(),
                         0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            if (!gpu.texture || glGetError() != GL_NO_ERROR) {
                ready = false;
                break;
            }
            gpu.size = capacity;
            gpu.imageKey = 0;
            gpu.shaderTexture = layer.usesShader();
        }
        if (gpu.imageKey != image.cacheKey()) {
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, image.width(), image.height(),
                            GL_RGBA, GL_UNSIGNED_BYTE, image.constBits());
            gpu.imageKey = image.cacheKey();
        }
        if (layer.usesShader()) {
            if (!m_glEffectProgram->bind()) {
                ready = false;
                break;
            }
            m_glEffectVao->bind();
            for (const auto &draw : layer.draws) {
                const QRect clip = draw.clip.intersected(viewport);
                if (clip.isEmpty()) continue;
                glScissor(clip.x(), viewport.height() - clip.y() - clip.height(), clip.width(), clip.height());
                m_glEffectProgram->setUniformValueArray(m_glEffectLocation, draw.values.data(), int(draw.values.size()));
                glDrawArrays(GL_TRIANGLES, 0, 3);
            }
            m_glEffectVao->release();
            m_glEffectProgram->release();
            continue;
        }
        
        glScissor(layer.origin.x(), viewport.height() - layer.origin.y() - image.height(),
                  image.width(), image.height());
        const auto transform = QOpenGLTextureBlitter::targetTransform(QRect(layer.origin, capacity), viewport);
        m_videoBlitter->bind();
        m_videoBlitter->blit(gpu.texture, transform, QOpenGLTextureBlitter::OriginTopLeft);
        m_videoBlitter->release();
    }
    m_videoBlitter->setRedBlueSwizzle(false);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    return ready;
}

void MpvWidget::releaseVideoCache() {
    releaseGlEffectLayers();
    m_stagingFramebuffer.reset();
    m_stagedTargetUs = 0;
    m_glSwapClock.invalidate();
    m_renderedSinceSwap = m_stageVideo = m_stagingFailed = false;
    m_lateVideoStreak = m_lateVideoSwaps = m_lateCachedSwaps = m_stagedFrames = 0;
    m_videoDueTimer.stop();
    m_videoBlitter.reset();
    m_videoFramebuffer.reset();
    m_previousVideoFramebuffer.reset();
    m_glResizeClock.invalidate();
    m_glResizePreviewPending = m_glResizePreviewForSwap = false;
    m_slowVideoRenderObserved = false;
    m_videoFramePending = true;
    m_videoCacheDirty = true;
    m_videoAwaitingSwap = false;
    m_nativeCompositeActive = false;
    m_discardVideoCache = true;
    m_compositeStatsClock.invalidate();
    m_videoFrames = m_cachedVideoFrames = m_deferredVideoFrames = 0;
    m_maxVideoRenderMs = 0.0;
    m_maxCompositeCpuMs = m_maxCompositionMs = m_maxTargetDelayMs = 0.0;
    m_vsyncVideoFrames = 0;
    m_videoTargetUnit = 0;
    m_compositionClock.invalidate();
    m_glPaintFinished.invalidate();
    m_maxPaintToComposeMs = 0.0;
}

void MpvWidget::checkCompositeGlErrors(const char *stage) {
    if (!m_checkCompositeErrorsThisFrame) {
        return;
    }
    
    
    for (int i = 0; i < 8; ++i) {
        const GLenum error = glGetError();
        if (error == GL_NO_ERROR) {
            break;
        }
        if (m_compositeGlErrors++ < 16) {
            qWarning() << "[Danmaku][Composite] OpenGL error | stage:" << stage
                       << "| code:" << Qt::hex << error;
        }
    }
}

bool MpvWidget::ensureStagingFramebuffer() {
    if (m_stagingFramebuffer) return true;
    const QSize size = m_videoFramebuffer->size();
    if (m_stagingFailed || qint64(size.width()) * size.height() > 8 * 1024 * 1024) return false;
    auto target = std::make_unique<QOpenGLFramebufferObject>(size, m_videoFramebuffer->format());
    if (!target->isValid()) {
        m_stagingFailed = true;
        qWarning() << "[Danmaku][Composite] No spare video target, keeping single-buffer rendering";
        return false;
    }
    m_stagingFramebuffer = std::move(target);
    return true;
}

bool MpvWidget::ensureVideoFramebuffer(QSize targetSize) {
    if (m_videoFramebuffer && m_videoFramebuffer->size() == targetSize)
        return m_videoFramebuffer->isValid();

    QElapsedTimer allocation;
    allocation.start();
    const bool fullscreen = window()->isFullScreen();
    const bool reuse = m_previousVideoFramebuffer && m_previousVideoFramebuffer->size() == targetSize;
    std::unique_ptr<QOpenGLFramebufferObject> target;
    if (reuse) target = std::move(m_previousVideoFramebuffer);

    
    if (m_videoFramebuffer && m_framebufferFullscreen != fullscreen) {
        const QSize oldSize = m_videoFramebuffer->size();
        if (qint64(oldSize.width()) * oldSize.height() <= 8 * 1024 * 1024)
            m_previousVideoFramebuffer = std::move(m_videoFramebuffer);
    }
    m_videoFramebuffer.reset();
    if (!target) {
        QOpenGLFramebufferObjectFormat format;
        format.setAttachment(QOpenGLFramebufferObject::NoAttachment);
        format.setInternalTextureFormat(m_glSurface->context()->isOpenGLES() ? GL_RGBA : GL_RGBA8);
        target = std::make_unique<QOpenGLFramebufferObject>(targetSize, format);
        if (!target->isValid() && m_previousVideoFramebuffer) {
            target.reset();
            m_previousVideoFramebuffer.reset();
            target = std::make_unique<QOpenGLFramebufferObject>(targetSize, format);
        }
    }
    m_videoFramebuffer = std::move(target);
    m_framebufferFullscreen = fullscreen;
    if (m_glResizeClock.isValid()) {
        qDebug() << "[Danmaku][Composite] Resize video target | id:" << m_glResizeId
                 << "| pixels:" << targetSize << "| reused:" << reuse
                 << "| setupMs:" << allocation.nsecsElapsed() / 1e6;
    }
    return m_videoFramebuffer->isValid();
}

bool MpvWidget::paintNativeComposite(int w, int h) {
    QElapsedTimer compositeTime;
    compositeTime.start();
    if (m_glResizeClock.isValid()) m_resizePaintBeginMs = m_glResizeClock.nsecsElapsed() / 1e6;
    const bool danmaku = m_nativeDanmakuOverlay && m_nativeDanmakuOverlay->isActive();
    const qreal danmakuPosition = danmaku ? m_nativeDanmakuOverlay->beginFrame() : 0;
    
    
    m_checkCompositeErrorsThisFrame = m_compositeAuditFrames < 60 ||
                                     m_compositeAuditFrames % 120 == 0;
    ++m_compositeAuditFrames;
    if (!m_nativeCompositeActive) {
        m_nativeCompositeActive = true;
        m_videoFramePending = true;
        m_videoCacheDirty = true;
        qInfo() << "[Danmaku][Composite] Enabled | surface:" << QSize(w, h)
                << "| singleContext:" << true << "| timedVideoCache:" << true
                << "| GL:" << reinterpret_cast<const char *>(glGetString(GL_VERSION))
                << "| renderer:" << reinterpret_cast<const char *>(glGetString(GL_RENDERER));
    }

    checkCompositeGlErrors("before-qt-painter");
    QPainter painter(m_glSurface);
    
    
    painter.beginNativePainting();
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glActiveTexture(GL_TEXTURE0);
    glUseProgram(0);
    checkCompositeGlErrors("qt-native-boundary");
    if (m_discardVideoCache) {
        m_stageVideo = m_stagingFailed = false;
        m_lateVideoStreak = 0;
        m_stagingFramebuffer.reset();
        m_videoFramebuffer.reset();
        m_previousVideoFramebuffer.reset();
        m_videoCacheDirty = true;
        m_videoAwaitingSwap = false;
        m_discardVideoCache = false;
    }

    m_videoFramePending = (mpv_render_context_update(m_mpv_gl) & MPV_RENDER_UPDATE_FRAME) ||
                          m_videoFramePending;
    
    
    if (m_stagingFramebuffer && (!m_stageVideo || m_stagingFramebuffer->size() != QSize(w, h))) {
        m_stagingFramebuffer.reset();
        m_stagedTargetUs = 0;
    }
    if (m_videoCacheDirty || m_seeking) m_stagedTargetUs = 0;
    if (m_stagedTargetUs > 0) {
        const qint64 remaining = m_stagedTargetUs - mpv_get_time_us(m_controller->mpv());
        if (remaining <= 0) {
            m_videoFramebuffer.swap(m_stagingFramebuffer);
            m_stagedTargetUs = 0;
            m_videoAwaitingSwap = true;
            m_videoDueTimer.stop();
        } else if (!m_videoDueTimer.isActive() && !(danmaku && m_nativeDanmakuOverlay->isDrivingRepaints())) {
            m_videoDueTimer.start(int((remaining + 999) / 1000));
        }
    }
    
    
    const bool waitingForPreviewSwap = m_glResizePreviewForSwap && m_glResizeClock.elapsed() < 100;
    const bool preview = (m_glResizePreviewPending || waitingForPreviewSwap) &&
                         m_videoPresented && m_redrawState == RedrawState::Idle && m_videoFramebuffer &&
                         m_videoFramebuffer->size() != QSize(w, h);
    m_glResizePreviewPending = false;
    m_glResizePreviewForSwap = preview;
    qint64 stageForUs = 0;
    bool renderVideo = !preview && !m_videoAwaitingSwap && !m_stagedTargetUs &&
        (m_videoFramePending || m_videoCacheDirty || !m_videoFramebuffer);
    bool presentVideoFrame = false;
    bool framePresent = false;
    if (renderVideo) {
        mpv_render_frame_info info{};
        const int infoResult = mpv_render_context_get_info(m_mpv_gl,
            {MPV_RENDER_PARAM_NEXT_FRAME_INFO, &info});
        const bool hasFrame = infoResult >= 0 && (info.flags & MPV_RENDER_FRAME_INFO_PRESENT);
        const bool redraw = hasFrame && (info.flags & MPV_RENDER_FRAME_INFO_REDRAW);
        
        framePresent = hasFrame && (!redraw || (m_mediaLoaded && m_videoOutputAvailable));
        const bool vsyncFrame = hasFrame && (info.flags & MPV_RENDER_FRAME_INFO_BLOCK_VSYNC);
        presentVideoFrame = hasFrame && !redraw;
        if (vsyncFrame) {
            
            
            ++m_vsyncVideoFrames;
            m_videoDueTimer.stop();
        } else if (hasFrame && !redraw && info.target_time > 0) {
            const qint64 nowUs = mpv_get_time_us(m_controller->mpv());
            const auto target = MpvRenderTimingUtils::normalizeTargetTime(info.target_time, nowUs);
            const int unit = target.sourceIsNanoseconds ? 1000 : 1;
            if (unit != m_videoTargetUnit) {
                m_videoTargetUnit = unit;
                qDebug() << "[Danmaku][Composite] Target clock | sourceUnit:"
                         << (target.sourceIsNanoseconds ? "ns" : "us")
                         << "| normalizedDelayMs:" << (target.microseconds - nowUs) / 1000.0;
            }
            const qint64 remainingUs = target.microseconds - nowUs;
            m_maxTargetDelayMs = std::max(m_maxTargetDelayMs, remainingUs / 1000.0);
            if (remainingUs > 0 && m_stageVideo && !m_videoCacheDirty && m_videoPresented &&
                !m_seeking && m_redrawState == RedrawState::Idle && m_videoFramebuffer &&
                m_videoFramebuffer->size() == QSize(w, h) && danmaku && m_nativeDanmakuOverlay->isDrivingRepaints() &&
                remainingUs <= 1000.0 * displayPeriodMs() && ensureStagingFramebuffer()) {
                stageForUs = target.microseconds;
            } else if (remainingUs > 0) {
                
                
                
                renderVideo = false;
                ++m_deferredVideoFrames;
                if (!m_videoDueTimer.isActive() && !(danmaku && m_nativeDanmakuOverlay->isDrivingRepaints())) {
                    m_videoDueTimer.start(static_cast<int>(std::clamp<int64_t>(
                        (remainingUs + 999) / 1000, 1, 1000)));
                }
            }
        }
    }

    bool resourcesReady = true;
    if (renderVideo) {
        resourcesReady = ensureVideoFramebuffer(QSize(w, h));
        if (resourcesReady) {
            auto *target = stageForUs ? m_stagingFramebuffer.get() : m_videoFramebuffer.get();
            target->bind();
            glViewport(0, 0, w, h);
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            glBindTexture(GL_TEXTURE_2D, 0);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            glPixelStorei(GL_PACK_ALIGNMENT, 4);
            checkCompositeGlErrors("video-cache-setup");
            mpv_opengl_fbo fbo{static_cast<int>(target->handle()), w, h, 0};
            int flipY = 1;
            int blockForTarget = 0;
            mpv_render_param params[] = {
                {MPV_RENDER_PARAM_OPENGL_FBO, &fbo},
                {MPV_RENDER_PARAM_FLIP_Y, &flipY},
                {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &blockForTarget},
                {MPV_RENDER_PARAM_INVALID, nullptr}
            };
            QElapsedTimer renderTime;
            renderTime.start();
            const int result = mpv_render_context_render(m_mpv_gl, params);
            const qreal renderMs = renderTime.nsecsElapsed() / 1e6;
            if (m_redrawState == RedrawState::Requested) {
                qDebug() << "[PlayerEffectTransition] OpenGL composite redraw | mpv render (ms):"
                         << renderMs << "| result:" << result;
            }
            m_maxVideoRenderMs = std::max(m_maxVideoRenderMs, renderMs);
            if (result >= 0) observeVideoRenderCost(renderMs);
            checkCompositeGlErrors("mpv-video-render");
            if (result < 0) {
                qWarning() << "[Danmaku][Composite] Video render failed | error:" << result;
                resourcesReady = false;
            } else if (stageForUs) {
                m_stagedTargetUs = stageForUs;
                ++m_stagedFrames;
                glFlush();
            } else {
                recordVideoFrameRendered(framePresent);
            }
            m_renderedSinceSwap = true;
            m_videoFramePending = false;
            m_videoAwaitingSwap = presentVideoFrame && !stageForUs;
            m_videoCacheDirty = false;
            m_videoDueTimer.stop();
            
            if (stageForUs) m_videoDueTimer.start(qCeil(displayPeriodMs()));
            ++m_videoFrames;
        }
    } else {
        ++m_cachedVideoFrames;
    }
    if (m_glResizeClock.isValid()) m_resizeVideoDoneMs = m_glResizeClock.nsecsElapsed() / 1e6;

    
    glBindFramebuffer(GL_FRAMEBUFFER, m_glSurface->defaultFramebufferObject());
    glViewport(0, 0, w, h);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    const QRect viewport(0, 0, w, h);
    QRectF destination(viewport);
    if (m_videoFramebuffer && m_videoFramebuffer->size() != viewport.size()) {
        destination = LayoutUtils::fitCentered(m_videoFramebuffer->size(), viewport);
    }
    
    
    if (!m_videoFramebuffer || !resourcesReady || destination != QRectF(viewport)) {
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    if (resourcesReady && m_videoFramebuffer) {
        if (!m_videoBlitter) {
            m_videoBlitter = std::make_unique<QOpenGLTextureBlitter>();
            resourcesReady = m_videoBlitter->create();
        }
        if (resourcesReady) {
            m_videoBlitter->bind();
            const QMatrix4x4 transform = QOpenGLTextureBlitter::targetTransform(destination, viewport);
            m_videoBlitter->blit(m_videoFramebuffer->texture(), transform,
                                QOpenGLTextureBlitter::OriginBottomLeft);
            m_videoBlitter->release();
            
            
            updateVideoPresentationForSwap();
        }
    }
    checkCompositeGlErrors("video-cache-blit");
    painter.endNativePainting();
    if (resourcesReady && danmaku) {
        m_nativeDanmakuOverlay->paint(painter, danmakuPosition);
    }
    if (!resourcesReady) {
        
        m_videoFrameForSwap = false;
        if (m_redrawState == RedrawState::Rendered) m_redrawState = RedrawState::Requested;
    }
    painter.end();
    if (resourcesReady && m_effectTransition && m_effectTransition->usesVideoSurface()) {
        if (!drawGlEffectLayers(viewport)) m_effectTransition->useWidgetFallback();
    } else {
        releaseGlEffectLayers();
    }
    m_glPaintFinished.start();
    if (resourcesReady && m_glResizeClock.isValid() && m_videoFramebuffer &&
        m_videoFramebuffer->size() == QSize(w, h)) {
        m_glResizePaintedSize = QSize(w, h);
        m_resizePaintDoneMs = m_glResizeClock.nsecsElapsed() / 1e6;
    }
    checkCompositeGlErrors("danmaku-paint");
    
    
    glUseProgram(0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);

    m_maxCompositeCpuMs = std::max(m_maxCompositeCpuMs, compositeTime.nsecsElapsed() / 1000000.0);

    if (!m_compositeStatsClock.isValid()) {
        m_compositeStatsClock.start();
    } else if (m_compositeStatsClock.elapsed() >= 2000) {
        qDebug() << "[Danmaku][Composite] Cadence | elapsedMs:" << m_compositeStatsClock.elapsed()
                 << "| videoRenders:" << m_videoFrames << "| cachedFrames:" << m_cachedVideoFrames
                 << "| deferredFrames:" << m_deferredVideoFrames
                 << "| maxVideoRenderMs:" << m_maxVideoRenderMs
                 << "| maxCompositeCpuMs:" << m_maxCompositeCpuMs
                 << "| maxCompositionMs:" << m_maxCompositionMs
                 << "| maxPaintToComposeMs:" << m_maxPaintToComposeMs
                 << "| maxTargetDelayMs:" << m_maxTargetDelayMs
                 << "| lateVideoSwaps:" << m_lateVideoSwaps << "| lateCachedSwaps:" << m_lateCachedSwaps
                 << "| stagedFrames:" << m_stagedFrames
                 << "| vsyncVideoFrames:" << m_vsyncVideoFrames;
        m_compositeStatsClock.restart();
        m_lateVideoSwaps = m_lateCachedSwaps = m_stagedFrames = 0;
        m_videoFrames = m_cachedVideoFrames = m_deferredVideoFrames = 0;
        m_maxVideoRenderMs = 0.0;
        m_maxCompositeCpuMs = m_maxCompositionMs = m_maxTargetDelayMs = 0.0;
        m_maxPaintToComposeMs = 0.0;
        m_vsyncVideoFrames = 0;
    }
    return resourcesReady;
}



void MpvWidget::loadMediaNow(const QString &url, const QString &serverId, SourceKind kind, bool wasPending,
                             bool retryWithRelay) {
    m_startPositionInLoadCommand = false;
    m_discardVideoCache = true;
    m_videoFramePending = true;
    m_videoCacheDirty = true;
    m_currentUrl = url;
    m_currentServerId = serverId;
    
    
    


    const bool mapped = !m_mappedFile.isEmpty();
    const QUrl loadQUrl = mapped ? QUrl::fromLocalFile(m_mappedFile) : QUrl(url);
    const QNetworkProxy proxy =
        serverId.isEmpty()
            ? ProxyManager::instance()->resolveForUrl(loadQUrl)
            : ProxyManager::instance()->resolveForServerId(serverId);
    const QString scheme = loadQUrl.scheme().toLower();
    const bool isHttpStream =
        scheme == QStringLiteral("http") || scheme == QStringLiteral("https");
    const bool isPlaylist = isHttpStream && HttpRangeUtils::isPlaylist(loadQUrl);
    const QString path = loadQUrl.path();
    const bool isStaticVideo = !serverId.isEmpty() && HlsPlaylistUtils::sameOrigin(loadQUrl, m_tlsOrigin) &&
        path.contains(QLatin1String("/Videos/"), Qt::CaseInsensitive) &&
        path.endsWith(QLatin1String("/stream"), Qt::CaseInsensitive) &&
        QUrlQuery(loadQUrl).queryItemValue(QStringLiteral("static")) == QLatin1String("true");
    const bool useCustomMpvConfig =
        ConfigStore::instance()->get<bool>(ConfigKeys::PlayerUseMpvConf, false);
    const QString suffix = QFileInfo(path).suffix().toLower();
    const bool isMovFamily = suffix == QLatin1String("mp4") || suffix == QLatin1String("m4v") ||
                             suffix == QLatin1String("mov");
    const bool otherVodFile = kind == SourceKind::VideoOnDemand &&
        (suffix == QLatin1String("mkv") || suffix == QLatin1String("webm") || suffix == QLatin1String("avi"));
    const bool isDirectVideoFile = isHttpStream && !serverId.isEmpty() && isMovFamily && loadQUrl.userInfo().isEmpty();
    
    
    const bool rangeEligible = isHttpStream && !isPlaylist && !useCustomMpvConfig &&
                               kind != SourceKind::Live && kind != SourceKind::Transcode;
    const bool bufferedFile = rangeEligible && (isStaticVideo || isMovFamily || otherVodFile);
    const bool staticRangeCandidate = bufferedFile && (isStaticVideo || isDirectVideoFile);
    
    
    
    const QVariant tlsVerify = isHttpStream ? m_controller->getProperty(QStringLiteral("tls-verify")) : QVariant();
    
    
    const bool nativeTlsPolicy = tlsVerify.isValid() && !tlsVerify.toBool() &&
        !(staticRangeCandidate && scheme == QLatin1String("http"));
    const bool needsNativeNetwork = isHttpStream && (m_controller->getProperty(QStringLiteral("cookies")).toBool() ||
        nativeTlsPolicy ||
        !m_controller->getProperty(QStringLiteral("tls-ca-file")).toString().isEmpty() ||
        !m_controller->getProperty(QStringLiteral("tls-cert-file")).toString().isEmpty() ||
        !m_controller->getProperty(QStringLiteral("tls-key-file")).toString().isEmpty());
    const bool useStaticRangeCache = staticRangeCandidate && !needsNativeNetwork;
    
    
    const bool scopedTlsException = m_ignoreTlsErrors && scheme == QLatin1String("https") &&
                                    suffix != QLatin1String("mpd") &&
                                    HlsPlaylistUtils::sameOrigin(loadQUrl, m_tlsOrigin);
    
    
    
    
    const bool nativeTrial = isStaticVideo && qEnvironmentVariableIntValue("QEMBY_TRY_NATIVE_VOD") == 1;
    const bool proxyEnvironment = !qEnvironmentVariableIsEmpty("http_proxy") ||
        !qEnvironmentVariableIsEmpty("https_proxy") || !qEnvironmentVariableIsEmpty("HTTP_PROXY") ||
        !qEnvironmentVariableIsEmpty("HTTPS_PROXY") || !qEnvironmentVariableIsEmpty("ALL_PROXY") ||
        !qEnvironmentVariableIsEmpty("all_proxy");
    const bool localHost = isStaticVideo && ProxyManager::isLoopbackOrLocal(loadQUrl.host());
    const bool nativeVod = nativeTrial && !retryWithRelay && useStaticRangeCache &&
        kind == SourceKind::VideoOnDemand && scheme == QLatin1String("https") &&
        tlsVerify.toBool() && !m_ignoreTlsErrors && loadQUrl.userInfo().isEmpty() &&
        m_httpHeaders.isEmpty() && proxy.type() == QNetworkProxy::NoProxy && !localHost && !proxyEnvironment;
    const bool shouldRelay = isHttpStream && !nativeVod &&
        (!m_httpHeaders.isEmpty() || proxy.type() != QNetworkProxy::NoProxy ||
         retryWithRelay || (!needsNativeNetwork && (rangeEligible || scopedTlsException)));
    if (isStaticVideo)
        qInfo() << "[MpvWidget] Static VOD transport | native:" << nativeVod
                << "| retry:" << retryWithRelay << "| nativeTrial:" << nativeTrial
                << "| localHost:" << localHost << "| proxyEnvironment:" << proxyEnvironment
                << "| proxyConfigured:" << (proxy.type() != QNetworkProxy::NoProxy)
                << "| customHeaders:" << !m_httpHeaders.isEmpty()
                << "| tlsVerify:" << tlsVerify.toBool() << "| tlsException:" << scopedTlsException;

    QString playbackUrl = mapped ? loadQUrl.toString(QUrl::FullyEncoded) : url;
    QUrl relayPreviewUrl;
    bool usingRelay = false;
    if (shouldRelay && m_streamRelay) {
        auto rangePolicy = MpvHttpStreamRelay::RangePolicy::Passthrough;
        if (useStaticRangeCache) rangePolicy = MpvHttpStreamRelay::RangePolicy::StaticVideo;
        else if (rangeEligible) rangePolicy = MpvHttpStreamRelay::RangePolicy::Validated;
        refreshRelayUserAgent();
        QUrl localUrl;
        QMetaObject::invokeMethod(m_streamRelay, [&] {
            localUrl = m_streamRelay->prepare(loadQUrl, serverId, proxy, m_httpHeaders,
                                              m_tlsOrigin, m_ignoreTlsErrors, rangePolicy);
            if (localUrl.isValid()) relayPreviewUrl = m_streamRelay->previewUrl();
        }, Qt::BlockingQueuedConnection);
        if (localUrl.isValid()) {
            playbackUrl = localUrl.toString(QUrl::FullyEncoded);
            usingRelay = true;
        }
    } else if (m_streamRelay) {
        stopStreamRelay();
    }
    if (retryWithRelay && !usingRelay) {
        qWarning() << "[MpvWidget] Native retry could not prepare relay";
        emit endOfFile(QStringLiteral("error"));
        return;
    }
    if (m_usingStreamRelay != usingRelay) {
        m_usingStreamRelay = usingRelay;
        Q_EMIT relayActiveChanged(usingRelay);
    }

    const QString mpvProxyValue =
        (usingRelay || mapped) ? QString() : ProxyManager::toMpvHttpProxy(proxy);
    const UserAgentConfig userAgent =
        serverId.isEmpty()
            ? UserAgentManager::instance()->resolveForUrl(loadQUrl)
            : UserAgentManager::instance()->resolveForServerId(serverId);
    const bool forceSeekable = kind != SourceKind::Live && kind != SourceKind::Transcode && !isPlaylist &&
        !usingRelay && !mpvProxyValue.isEmpty() && scheme == QStringLiteral("http");

    m_controller->setProperty(QStringLiteral("http-proxy"), mpvProxyValue);
    applyUserAgentConfig(userAgent);
    m_controller->setProperty(QStringLiteral("force-seekable"), forceSeekable);

    QVariantMap loadOptions;
    
    
    const bool resumeOnOpen = m_requestedStartSeconds > 0.0 && kind == SourceKind::VideoOnDemand &&
        (bufferedFile || (mapped && !useCustomMpvConfig)) && m_controller->supportsOption(QStringLiteral("start"));
    if (resumeOnOpen)
        loadOptions.insert(QStringLiteral("start"), QString::number(m_requestedStartSeconds, 'f', 7));
    
    if (nativeVod || (mapped && m_controller->supportsOption(QStringLiteral("ytdl"))))
        loadOptions.insert(QStringLiteral("ytdl"), QStringLiteral("no"));
    const auto applyBoundedReadahead = [&](const QString &seconds,
                                           const QString &maxBytes,
                                           const QString &maxBackBytes) {
        if (m_controller->supportsOption(QStringLiteral("cache-secs")))
            loadOptions.insert(QStringLiteral("cache-secs"), seconds);
        if (m_controller->supportsOption(QStringLiteral("demuxer-readahead-secs")))
            loadOptions.insert(QStringLiteral("demuxer-readahead-secs"), seconds);
        if (m_controller->supportsOption(QStringLiteral("demuxer-max-bytes")))
            loadOptions.insert(QStringLiteral("demuxer-max-bytes"), maxBytes);
        if (m_controller->supportsOption(QStringLiteral("demuxer-max-back-bytes")))
            loadOptions.insert(QStringLiteral("demuxer-max-back-bytes"), maxBackBytes);
    };
    const bool localBufferedVod = bufferedFile && kind == SourceKind::VideoOnDemand &&
        proxy.type() == QNetworkProxy::NoProxy && ProxyManager::isLoopbackOrLocal(loadQUrl.host());
    bool boundedReadahead = false;
    if (mapped && !useCustomMpvConfig) {

        for (const auto &option : {QStringLiteral("sub-auto"), QStringLiteral("audio-file-auto")}) {
            if (m_controller->supportsOption(option))
                loadOptions.insert(option, QStringLiteral("no"));
        }



        if (m_controller->supportsOption(QStringLiteral("cache-pause-initial")))
            loadOptions.insert(QStringLiteral("cache-pause-initial"), QStringLiteral("yes"));
        if (m_controller->supportsOption(QStringLiteral("cache-pause-wait")))
            loadOptions.insert(QStringLiteral("cache-pause-wait"), QString::number(MappedCacheWaitSeconds));


        applyBoundedReadahead(QStringLiteral("15"), QStringLiteral("48MiB"), QStringLiteral("16MiB"));
        boundedReadahead = true;
    }
    if (bufferedFile) {
        
        
        loadOptions.insert(QStringLiteral("cache"), QStringLiteral("yes"));
        loadOptions.insert(QStringLiteral("stream-buffer-size"), QStringLiteral("1MiB"));


        const int wait = kind == SourceKind::VideoOnDemand ? InitialCacheWaitSeconds : UnderrunWaitSeconds;
        loadOptions.insert(QStringLiteral("cache-pause-wait"), QString::number(wait));
        loadOptions.insert(QStringLiteral("cache-pause-initial"), QStringLiteral("yes"));



        if (localBufferedVod) {
            applyBoundedReadahead(QStringLiteral("20"), QStringLiteral("48MiB"), QStringLiteral("32MiB"));
            boundedReadahead = true;
        }
        if (!usingRelay) {
            loadOptions.insert(QStringLiteral("stream-lavf-o"),
                               QStringLiteral("multiple_requests=1,short_seek_size=262144,"
                                              "reconnect=1,reconnect_on_network_error=1,reconnect_delay_max=3"));
        }
    }
    if (ConfigStore::instance()->get<bool>(ConfigKeys::PlayerHideSubtitles, false)) {
        
        m_controller->setProperty(QStringLiteral("sid"), QStringLiteral("no"));
        m_controller->setProperty(QStringLiteral("secondary-sid"), QStringLiteral("no"));
        loadOptions.insert(QStringLiteral("sid"), QStringLiteral("no"));
        loadOptions.insert(QStringLiteral("secondary-sid"), QStringLiteral("no"));
        qDebug() << "[Subtitle][Player] Loading media with subtitles hidden";
    }
    if (!mpvProxyValue.isEmpty()) {
        loadOptions.insert(QStringLiteral("http-proxy"), mpvProxyValue);
    }
    if (forceSeekable) {
        loadOptions.insert(QStringLiteral("force-seekable"), QStringLiteral("yes"));
    }

    if (!usingRelay && !mpvProxyValue.isEmpty() && scheme == QStringLiteral("https")) {
        qWarning() << "[MpvWidget] MPV http-proxy is not applied to HTTPS streams by libmpv"
                   << "| url:" << LogRedactionUtils::url(loadQUrl.adjusted(QUrl::RemoveQuery | QUrl::RemoveFragment))
                   << "| serverId:" << (serverId.isEmpty()
                                           ? QStringLiteral("<none>")
                                           : serverId);
    }

    qInfo() << (wasPending
                    ? QStringLiteral("[MpvWidget] http-proxy applied (pending)")
                    : QStringLiteral("[MpvWidget] http-proxy applied"))
            << "| url:" << (mapped ? QStringLiteral("<mapped-file>") :
                             LogRedactionUtils::url(loadQUrl.adjusted(QUrl::RemoveQuery | QUrl::RemoveFragment)))
            << "| serverId:" << (serverId.isEmpty()
                                     ? QStringLiteral("<none>")
                                     : serverId)
            << "| mpvProxyValue:" << LogRedactionUtils::proxy(mpvProxyValue)
            << "| relay:" << usingRelay
            << "| relayRequested:" << shouldRelay
            << "| nativeNetworkRequired:" << needsNativeNetwork
            << "| playlist:" << isPlaylist
            << "| sourceKind:" << kind
            << "| bufferedFile:" << bufferedFile
            << "| boundedReadahead:" << boundedReadahead
            << "| directVideoFile:" << isDirectVideoFile
            << "| playbackSource:" << (usingRelay ? QStringLiteral("<local-relay>") : QStringLiteral("<direct>"))
            << "| forceSeekable:" << forceSeekable;

    m_previewUrl = usingRelay ? relayPreviewUrl.toString(QUrl::FullyEncoded) : playbackUrl;
    publishPreviewSource();

    if (mapped || !loadOptions.isEmpty()) {
        
        
        const QVariantMap loadCommand{{QStringLiteral("name"), QStringLiteral("loadfile")},
                                      {QStringLiteral("url"), playbackUrl},
                                      {QStringLiteral("options"), loadOptions}};
        QVariant result;
        const int err = m_controller->command(loadCommand, (nativeVod || mapped) ? &result : nullptr);
        if (err >= 0) {
            m_startPositionInLoadCommand = resumeOnOpen;
            m_expectInitialStartSeek = resumeOnOpen;
            if (m_requestedStartSeconds > 0.0) {
                qInfo() << "[MpvWidget] Resume requested | seconds:" << m_requestedStartSeconds
                        << "| inLoadCommand:" << resumeOnOpen
                        << "| fastSeek:" << ConfigStore::instance()->get<bool>(ConfigKeys::PlayerFastSeek, true);
            }
            if (nativeVod || mapped) {
                m_nativeOpeningId = result.toMap().value(QStringLiteral("playlist_entry_id")).toLongLong();
                if (m_nativeOpeningId <= 0)
                    m_nativeOpeningId = m_controller->getProperty(QStringLiteral("playlist/0/id")).toLongLong();
                if (m_nativeOpeningId <= 0)
                    qWarning() << "[MpvWidget] Opening entry ID unavailable in loadfile reply";
            }
            m_mappedCacheRecovery = mapped && !useCustomMpvConfig &&
                loadOptions.contains(QStringLiteral("cache-pause-wait"));
            m_adaptiveCacheRecovery = m_mappedCacheRecovery ||
                (bufferedFile && kind == SourceKind::VideoOnDemand);
            if (m_mappedCacheRecovery) m_activeCacheWait = MappedCacheWaitSeconds;
            else if (bufferedFile)
                m_activeCacheWait = kind == SourceKind::VideoOnDemand ? InitialCacheWaitSeconds : UnderrunWaitSeconds;
            return;
        }
        if (mapped) {
            m_mappedFile.clear();
            qWarning() << "[MpvWidget] Mapped file load rejected | error:" << err;
            emit mappedOpenFailed(url, m_requestedStartSeconds);
            return;
        }
        if (nativeVod) {
            qWarning() << "[MpvWidget] Native load rejected, retrying through relay";
            loadMediaNow(url, serverId, kind, wasPending, true);
            return;
        }
        qWarning() << "[MpvWidget] Per-file options rejected, retrying plain loadfile"
                   << "| error:" << mpv_error_string(err);
    }
    m_controller->command(QVariantList{QStringLiteral("loadfile"), playbackUrl}, nullptr);
}

bool MpvWidget::matchesOpeningEntry() const {
    return m_nativeOpeningId <= 0 || m_controller->currentEntryId() <= 0 ||
           m_nativeOpeningId == m_controller->currentEntryId();
}

void MpvWidget::recordSeekPlayable() {
    if (!m_seekClock.isValid() || m_seeking || m_restartMs < 0 || m_cachePaused) return;
    const auto elapsed = m_seekClock.elapsed();
    qInfo() << "[MpvWidget] Seek playable | seekToPlayableMs:" << elapsed
            << "| commandToPlayableMs:" << (m_commandSeekClock.isValid() ? m_commandSeekClock.elapsed() : -1)
            << "| afterRestartMs:" << elapsed - m_restartMs << "| mode:" << m_activeSeekMode
            << "| relay:" << m_usingStreamRelay << "| mapped:" << !m_mappedFile.isEmpty();
    m_seekClock.invalidate();
    m_activeSeekMode.clear();
}

void MpvWidget::setCacheWait(double seconds) {
    if (seconds == m_activeCacheWait) return;
    if (m_controller->setProperty(QStringLiteral("file-local-options/cache-pause-wait"),
                                  static_cast<double>(seconds)) >= 0) {
        m_activeCacheWait = seconds;
        qInfo() << "[MpvWidget] Cache recovery target | seconds:" << seconds;
    }
}

void MpvWidget::handleCachePause(bool paused) {
    m_cachePaused = paused;
    if (!paused) recordSeekPlayable();
#if defined(QEMBY_MPV_D3D11_RENDER)
    if (m_d3dSurface) {
        m_playbackBuffering = paused;
        updateUiRefreshTimer();
        update();
    }
#endif
    if (!m_adaptiveCacheRecovery || !m_mediaLoaded) return;
    if (!paused) {
        if (!m_seeking) m_cachePlaybackClock.start();
        setCacheWait(m_mappedCacheRecovery ? MappedCacheWaitSeconds : InitialCacheWaitSeconds);
        return;
    }
    
    
    if (m_seeking || (m_mappedCacheRecovery && m_playbackPaused) || !m_cachePlaybackClock.isValid() ||
        m_cachePlaybackClock.elapsed() < (m_mappedCacheRecovery ? 500 : 1000)) return;
    constexpr int RepeatWindowMs = 30000;
    constexpr int MaxRecoverySeconds = 12;
    const bool repeated = m_lastUnderrun.isValid() && m_lastUnderrun.elapsed() <= RepeatWindowMs;
    m_lastUnderrun.start();
    emit cacheUnderrun(repeated);
    if (m_mappedCacheRecovery) {
        setCacheWait(repeated ? 1.5 : 1.0);
        return;
    }
    m_lastUnderrunTarget = repeated ? std::min(2 * m_lastUnderrunTarget, MaxRecoverySeconds)
                                    : UnderrunWaitSeconds;
    setCacheWait(m_lastUnderrunTarget);
}

void MpvWidget::publishPreviewSource() {
    if (!m_controller || m_previewUrl.isEmpty()) return;
    if (!m_mappedFile.isEmpty()) {
        emit previewSourceChanged(m_previewUrl, QVariantMap());
        return;
    }
    QVariantMap previewOptions;
    for (const QString &name : {QStringLiteral("user-agent"), QStringLiteral("referrer"),
                               QStringLiteral("http-header-fields"), QStringLiteral("http-proxy"),
                               QStringLiteral("tls-verify"), QStringLiteral("tls-ca-file"),
                               QStringLiteral("tls-cert-file"), QStringLiteral("tls-key-file"),
                               QStringLiteral("cookies"), QStringLiteral("cookies-file"),
                               QStringLiteral("force-seekable")}) {
        const QVariant value = m_controller->getProperty(name);
        if (value.isValid()) previewOptions.insert(name, value);
    }
    emit previewSourceChanged(m_previewUrl, previewOptions);
}

void MpvWidget::applyUserAgentConfig(const UserAgentConfig &config) {
    if (config.isEffective() && !config.value.contains(QLatin1Char('\r')) &&
        !config.value.contains(QLatin1Char('\n'))) {
        m_controller->setProperty(QStringLiteral("user-agent"),
                                  config.value.trimmed());
        m_customUserAgentApplied = true;
        return;
    }
    
    
    if (m_customUserAgentApplied) {
        m_controller->setProperty(QStringLiteral("user-agent"),
                                  m_defaultUserAgent);
        m_customUserAgentApplied = false;
    }
}

void MpvWidget::loadMedia(const QString &url, const QString &serverId, SourceKind kind, double startSeconds,
                          const QString &mappedFile) {
    m_mappedFile = kind == SourceKind::VideoOnDemand ? mappedFile : QString();
    
    m_requestedStartSeconds = qIsFinite(startSeconds) && startSeconds > 0.0 ? startSeconds : 0.0;
    m_startPositionInLoadCommand = false;
    m_expectInitialStartSeek = false;
    m_nativeOpeningId = 0;
    m_openingClock.start();
    m_adaptiveCacheRecovery = false;
    m_mappedCacheRecovery = false;
    m_previewUrl.clear();
    emit previewSourceChanged(QString(), QVariantMap());
    resetVideoPresentation(true);
    
    if (!m_mpv_gl) {
        m_pendingUrl = url;
        m_pendingServerId = serverId;
        m_pendingSourceKind = kind;
        return;
    }
    loadMediaNow(url, serverId, kind, false);
}

void MpvWidget::play() {
    m_controller->setProperty("pause", false);
}

void MpvWidget::resumeAfterContextRestore() {
    if (!m_mpv_gl || (m_glSurface && !m_glSurface->isValid())) {
        m_resumeWhenRenderReady = true;
        qInfo() << "[MpvWidget] Resume deferred until the render context is ready";
        update();
        return;
    }

    m_resumeWhenRenderReady = false;
    m_controller->setProperty("pause", false);
    update();
}

void MpvWidget::pause() {
    m_controller->setProperty("pause", true);
}

void MpvWidget::refreshRelayUserAgent() {
    
    QNetworkRequest request;
    UserAgentManager::instance()->applyToRequest(request, m_currentServerId);
    auto *relay = m_streamRelay;
    QMetaObject::invokeMethod(relay, [relay, value = request.rawHeader("User-Agent")] {
        relay->setUserAgentOverride(value);
    }, Qt::QueuedConnection);
}

void MpvWidget::stopStreamRelay() {
    if (m_streamRelay)
        QMetaObject::invokeMethod(m_streamRelay, &MpvHttpStreamRelay::stop, Qt::BlockingQueuedConnection);
}

void MpvWidget::stop() {
    m_mappedFile.clear();
    m_requestedStartSeconds = 0.0;
    m_startPositionInLoadCommand = false;
    m_expectInitialStartSeek = false;
    m_nativeOpeningId = 0;
    m_openingClock.invalidate();
    m_adaptiveCacheRecovery = false;
    m_mappedCacheRecovery = false;
    m_pendingUrl.clear();
    m_pendingServerId.clear();
    m_pendingSourceKind = SourceKind::Unknown;
    m_resumeWhenRenderReady = false;
    m_previewUrl.clear();
    emit previewSourceChanged(QString(), QVariantMap());
    resetVideoPresentation(true);
    m_controller->command(QVariantList{"stop"});
    stopStreamRelay();
    if (m_usingStreamRelay) {
        m_usingStreamRelay = false;
        Q_EMIT relayActiveChanged(false);
    }
    m_currentUrl.clear();
    m_currentServerId.clear();
}

void MpvWidget::seek(double positionInSeconds, SeekAccuracy accuracy) {
    QString flags = QStringLiteral("absolute");
    if (accuracy == SeekAccuracy::Exact) {
        flags = QStringLiteral("absolute+exact");
    } else if (!m_controller->isOptionLockedByMpvConf(QStringLiteral("hr-seek"))) {
        const bool fastSeek =
            ConfigStore::instance()->get<bool>(ConfigKeys::PlayerFastSeek, true);
        flags = fastSeek ? QStringLiteral("absolute+keyframes")
                         : QStringLiteral("absolute+exact");
    }
    issueSeek(positionInSeconds, flags);
}

void MpvWidget::seekRelative(double deltaSeconds) {
    issueSeek(deltaSeconds, QStringLiteral("relative"));
}

void MpvWidget::issueSeek(double seconds, const QString &flags) {
    m_pendingSeekMode = flags;
    m_pendingSeekClock.start();
    const int error = m_controller->command(QVariantList{QStringLiteral("seek"), seconds, flags}, nullptr);
    if (error < 0) {
        m_pendingSeekMode.clear();
        m_pendingSeekClock.invalidate();
        qWarning() << "[MpvWidget] Seek rejected | mode:" << flags << "| error:" << error;
    }
}
