#ifndef MPVWIDGET_H
#define MPVWIDGET_H

#if defined(QEMBY_MPV_D3D11_RENDER)
class QRhiCommandBuffer;
class MpvD3D11Surface;
struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11Buffer;
struct ID3D11Texture2D;
struct ID3D11RenderTargetView;
struct ID3D11ShaderResourceView;
struct ID3D11VertexShader;
struct ID3D11PixelShader;
struct ID3D11BlendState;
struct ID3D11SamplerState;
struct ID3D11RasterizerState;
struct ID3D11DepthStencilState;
#endif
#include <QWidget>
#include <QOpenGLFunctions>
#include <QString>
#include <QVariantMap>
#include <QMap>
#include <QHash>
#include <QUrl>
#include <utility>
#include <QPointer>
#include <QTimer>
#include <QThread>
#include <QElapsedTimer>
#include <memory>
#include <array>
#include <atomic>
#include <mpv/render_gl.h>
#include "mpvcontroller.h"
#include "playereffecttransition.h"

class MpvHttpStreamRelay;
class NativeDanmakuOverlay;
class MpvOpenGLSurface;
class QOpenGLFramebufferObject;
class QOpenGLTextureBlitter;
class QOpenGLShaderProgram;
class QOpenGLVertexArrayObject;
struct UserAgentConfig;

class MpvWidget : public QWidget, protected QOpenGLFunctions
{
    Q_OBJECT
    friend class MpvOpenGLSurface;
#if defined(QEMBY_MPV_D3D11_RENDER)
    friend class MpvD3D11Surface;
#endif
public:
    explicit MpvWidget(QWidget *parent = nullptr);
    ~MpvWidget() override;

    
    void shutdown();

    enum class SourceKind { Unknown, VideoOnDemand, Live, Transcode };
    Q_ENUM(SourceKind)
    void loadMedia(const QString &url, const QString &serverId = QString(),
                   SourceKind kind = SourceKind::Unknown, double startSeconds = 0.0,
                   const QString &mappedFile = {});
    bool startPositionInLoadCommand() const { return m_startPositionInLoadCommand; }
    bool usingMappedFile() const { return !m_mappedFile.isEmpty(); }
    bool matchesOpeningEntry() const;
    void setHttpHeaders(QMap<QString, QString> headers) { m_httpHeaders = std::move(headers); }
    void setTlsPolicy(QUrl origin, bool ignoreErrors) { m_tlsOrigin = std::move(origin); m_ignoreTlsErrors = ignoreErrors; }
    enum class SeekAccuracy { Configured, Exact };
    void play();
    void resumeAfterContextRestore();
    void pause();
    void stop();
    void seek(double positionInSeconds, SeekAccuracy accuracy = SeekAccuracy::Configured);
    void seekRelative(double deltaSeconds);

    MpvController* controller() const { return m_controller; }
    void setNativeDanmakuOverlay(NativeDanmakuOverlay *overlay);
    void setEffectTransition(PlayerEffectTransition *effect);
    bool hasPresentedVideo() const { return m_videoPresented; }
    void requestPresentedVideoRedraw();
    bool isD3D11Renderer() const;
    qreal continuousRefreshHz() const;
    bool effectTransitionActive() const;
    void update();

signals:
    
    void positionChanged(double position);
    void durationChanged(double duration);
    void playbackStateChanged(bool isPaused);
    void endOfFile(const QString &reason);
    void mappedOpenFailed(const QString &originalUrl, double startSeconds);
    void videoPresentationChanged(bool presented);
    void videoOutputSizeChanged(QSize size);
    void networkSpeedChanged(qint64 bytesPerSecond);
    void relayActiveChanged(bool active);
    void previewThrottledChanged(bool throttled);
    void cacheUnderrun(bool repeated);
    void previewSourceChanged(const QString &url, const QVariantMap &networkOptions);
    void errorOccurred(const QString &errorMsg);
    void surfaceFrameSwapped();
    void videoRedrawPresented();

private slots:
    void cleanupGL();
    void consumeMpvRenderUpdate();

private:
    static void onMpvRenderUpdate(void *ctx);
    void maybeUpdate();
    static void *getProcAddress(void *ctx, const char *name);
    void setupOpenGLSurface();
    void initializeGL();
    void paintGL();
    void resizeGL(int w, int h);
    void beginGlResize(QSize oldSize, QSize size);
    qreal displayPeriodMs() const;
    void observeVideoRenderCost(qreal ms);
    bool preferCachedResizeFrame() const;
    void onRenderContextReady();
    void handleSurfacePresented();
    void loadMediaNow(const QString &url, const QString &serverId, SourceKind kind, bool wasPending,
                      bool retryWithRelay = false);
    void handleCachePause(bool paused);
    void stopStreamRelay();
    void refreshRelayUserAgent();
    void setCacheWait(double seconds);
    void recordSeekPlayable();
    void issueSeek(double seconds, const QString &flags);
    void applyUserAgentConfig(const UserAgentConfig &config);
    void publishPreviewSource();
#if defined(QEMBY_MPV_D3D11_RENDER)
    void setupD3D11Surface();
    void initialize(QRhiCommandBuffer *cb);
    void render(QRhiCommandBuffer *cb);
    void releaseResources();
    bool initMpvRenderContext();
    void freeMpvRenderContext();
    bool ensureD3D11Resources(const QSize &targetSize);
    void releaseD3D11Resources();
    
    struct QuadTexture {
        ID3D11Texture2D *tex = nullptr;
        ID3D11ShaderResourceView *srv = nullptr;
        QSize size;
        void release();
    };
    struct DanmakuSpriteTex : QuadTexture {
        qint64 lastUsedTick = 0;
    };
    struct EffectTexture : QuadTexture {
        qint64 imageKey = 0;
        bool shaderTexture = false;
    };
    void prepareD3DEffectShader(ID3D11Device *device);
    ID3D11PixelShader *m_effectPs = nullptr;
    ID3D11Buffer *m_effectParams = nullptr;
    std::array<EffectTexture, PlayerEffectTransition::LayerCount> m_effectTextures;
    bool drawEffectLayers(ID3D11DeviceContext *context, const QRect &target);
    ID3D11ShaderResourceView *ensureSpriteTexture(int spriteId);
    void releaseDanmakuSpriteTexes();
    void evictIdleSpriteTextures();
    void bindQuadLayer(ID3D11DeviceContext *context, const QRect &clip, bool blend, float opacity);
    void drawQuad(ID3D11DeviceContext *context, ID3D11ShaderResourceView *srv, const QRectF &dst);
    void updateUiRefreshTimer();
    int uiRefreshIntervalMs() const;
    
    bool uiPacingNeeded() const;
    ID3D11Device *d3dDevice() const;
    ID3D11DeviceContext *d3dContext() const;
#endif
    bool paintNativeComposite(int width, int height);
    bool ensureVideoFramebuffer(QSize targetSize);
    bool ensureStagingFramebuffer();
    void releaseVideoCache();
    void prepareGlEffectShader();
    bool drawGlEffectLayers(const QRect &viewport);
    void releaseGlEffectLayers();
    void checkCompositeGlErrors(const char *stage);
    void resetVideoPresentation(bool resetMedia);
    void refreshVideoOutputState();
    void recordVideoFrameRendered(bool framePresent);
    void updateVideoPresentationForSwap();

    MpvController *m_controller = nullptr;
    QWidget *m_surface = nullptr;
    MpvOpenGLSurface *m_glSurface = nullptr;
#if defined(QEMBY_MPV_D3D11_RENDER)
    MpvD3D11Surface *m_d3dSurface = nullptr;
#endif
    QThread m_relayThread;
    MpvHttpStreamRelay *m_streamRelay = nullptr;
    QMap<QString, QString> m_httpHeaders;
    QUrl m_tlsOrigin;
    bool m_ignoreTlsErrors = false;
    bool m_usingStreamRelay = false;
    QString m_mappedFile;
    qint64 m_nativeOpeningId = 0;
    double m_requestedStartSeconds = 0.0;
    bool m_startPositionInLoadCommand = false;
    QElapsedTimer m_openingClock;
    bool m_resumeWhenRenderReady = false;
    mpv_render_context *m_mpv_gl;
    std::atomic_bool m_mpvUpdateQueued{false};
    QPointer<NativeDanmakuOverlay> m_nativeDanmakuOverlay;
    QPointer<PlayerEffectTransition> m_effectTransition;
    struct GlLayer {
        GLuint texture = 0;
        QSize size;
        qint64 imageKey = 0;
        bool shaderTexture = false;
    };
    std::unique_ptr<QOpenGLShaderProgram> m_glEffectProgram;
    std::unique_ptr<QOpenGLVertexArrayObject> m_glEffectVao;
    int m_glEffectLocation = -1;
    std::array<GlLayer, PlayerEffectTransition::LayerCount> m_glLayers;
    std::unique_ptr<QOpenGLFramebufferObject> m_videoFramebuffer;
    std::unique_ptr<QOpenGLFramebufferObject> m_previousVideoFramebuffer;
    std::unique_ptr<QOpenGLFramebufferObject> m_stagingFramebuffer;
    qint64 m_stagedTargetUs = 0;
    QElapsedTimer m_glSwapClock;
    bool m_renderedSinceSwap = false;
    bool m_stageVideo = false;
    bool m_stagingFailed = false;
    int m_lateVideoStreak = 0;
    int m_lateVideoSwaps = 0;
    int m_lateCachedSwaps = 0;
    int m_stagedFrames = 0;
    bool m_framebufferFullscreen = false;
    bool m_glResizeFullscreen = false;
    QElapsedTimer m_glResizeClock;
    quint64 m_glResizeId = 0;
    QSize m_glResizePaintedSize;
    bool m_slowVideoRenderObserved = false;
    bool m_seeking = false;
    bool m_glResizePreviewPending = false;
    bool m_glResizePreviewForSwap = false;
    qreal m_resizePaintBeginMs = 0.0;
    qreal m_resizeVideoDoneMs = 0.0;
    qreal m_resizePaintDoneMs = 0.0;
    qreal m_resizeComposeBeginMs = 0.0;
    std::unique_ptr<QOpenGLTextureBlitter> m_videoBlitter;
    QTimer m_videoDueTimer;
    QElapsedTimer m_compositeStatsClock;
    QElapsedTimer m_compositionClock;
    QElapsedTimer m_glPaintFinished;
    int m_videoFrames = 0;
    int m_cachedVideoFrames = 0;
    int m_deferredVideoFrames = 0;
    int m_compositeGlErrors = 0;
    qreal m_maxVideoRenderMs = 0.0;
    qreal m_maxCompositeCpuMs = 0.0;
    qreal m_maxCompositionMs = 0.0;
    qreal m_maxPaintToComposeMs = 0.0;
    qreal m_maxTargetDelayMs = 0.0;
    int m_vsyncVideoFrames = 0;
    int m_videoTargetUnit = 0;
    quint64 m_compositeAuditFrames = 0;
    bool m_checkCompositeErrorsThisFrame = true;
    bool m_videoAwaitingSwap = false;
    bool m_videoFramePending = true;
    bool m_videoCacheDirty = true;
    bool m_discardVideoCache = true;
    bool m_nativeCompositeActive = false;
    bool m_nativeCompositeFailed = false;
    bool m_mediaLoaded = false;
    static constexpr int InitialCacheWaitSeconds = 1;
    static constexpr double MappedCacheWaitSeconds = 0.5;
    static constexpr int UnderrunWaitSeconds = 3;
    bool m_adaptiveCacheRecovery = false;
    bool m_mappedCacheRecovery = false;
    bool m_cachePaused = false;
    bool m_playbackPaused = true;
    double m_activeCacheWait = InitialCacheWaitSeconds;
    int m_lastUnderrunTarget = UnderrunWaitSeconds;
    QElapsedTimer m_seekClock;
    QElapsedTimer m_pendingSeekClock;
    QElapsedTimer m_commandSeekClock;
    quint64 m_seekProbeScope = 0;
    qint64 m_restartMs = -1;
    QElapsedTimer m_cachePlaybackClock;
    QElapsedTimer m_lastUnderrun;
    bool m_videoOutputAvailable = false;
    bool m_videoFrameRendered = false;
    bool m_videoFrameForSwap = false;
    enum class RedrawState { Idle, Requested, Rendered };
    RedrawState m_redrawState = RedrawState::Idle;
    QElapsedTimer m_redrawClock;
    bool m_videoPresented = false;

#if defined(QEMBY_MPV_D3D11_RENDER)
    
    ID3D11Device *m_mpvDevice = nullptr;               
    ID3D11Texture2D *m_videoTex = nullptr;             
    ID3D11ShaderResourceView *m_videoSrv = nullptr;    
    QSize m_videoTexSize;
    bool m_videoTextureDirty = true;                   
    bool m_videoTextureValid = false;
    bool m_d3dTargetFullscreen = false;
    bool m_d3dResizePreviewForSubmit = false;
    QElapsedTimer m_d3dResizeClock;
    bool m_d3dSurfaceFailureReported = false;
    QTimer m_uiRefreshTimer;                           
    QElapsedTimer m_paceVsyncClock;                    
    bool m_playbackBuffering = false;
    
    QElapsedTimer m_perfClock;
    qint64 m_perfPaints = 0;
    qint64 m_perfTicks = 0;
    int m_perfPaceVsync = 0;
    int m_perfPaceFallback = 0;
    int m_perfWatchdogChecks = 0;
    qint64 m_perfRasterNs = 0;
    qint64 m_perfRasterMaxNs = 0;
    qint64 m_perfMpvNs = 0;
    qint64 m_perfMpvMaxNs = 0;
    qint64 m_perfFrameMaxNs = 0;
    bool m_videoRenderPending = false;                 
    int m_videoRenderDeferTicks = 0;                   
    int m_consecutiveSlowVideoRenders = 0;
    double m_lastVideoPositionSec = -1.0;
    QString m_activeHwdec;
    int m_slowRenderCount = 0;
    qint64 m_perfVideoRenders = 0;                     
    qint64 m_perfDeferTicks = 0;                       
    ID3D11Texture2D *m_d3dColorTex = nullptr;          
    ID3D11RenderTargetView *m_d3dColorRtv = nullptr;   
    QHash<int, DanmakuSpriteTex> m_danmakuSpriteTexes; 
    quint64 m_danmakuSpriteEpoch = ~quint64(0);        
    qint64 m_spriteUseTick = 0;                        
    float m_quadParamOpacity = -1.0f;                  
    ID3D11VertexShader *m_quadVs = nullptr;            
    ID3D11PixelShader *m_quadPs = nullptr;             
    ID3D11BlendState *m_blendState = nullptr;          
    ID3D11SamplerState *m_sampler = nullptr;           
    ID3D11RasterizerState *m_rasterState = nullptr;    
    ID3D11DepthStencilState *m_depthState = nullptr;   
    ID3D11Buffer *m_videoQuadParams = nullptr;
    ID3D11Buffer *m_danmakuQuadParams = nullptr;
#endif


    
    QString m_pendingUrl;
    QString m_pendingServerId;  
    SourceKind m_pendingSourceKind = SourceKind::Unknown;
    QString m_currentUrl;
    QString m_previewUrl;
    QString m_currentServerId;
    QString m_defaultUserAgent;
    bool m_customUserAgentApplied = false;
    QString m_pendingSeekMode;
    QString m_activeSeekMode;
    bool m_expectInitialStartSeek = false;
};

#endif 
