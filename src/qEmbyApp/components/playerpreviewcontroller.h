#ifndef PLAYERPREVIEWCONTROLLER_H
#define PLAYERPREVIEWCONTROLLER_H

#include "../utils/mpvpreviewutils.h"
#include <QCache>
#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QTimer>

class QThread;

class PlayerPreviewController : public QObject
{
    Q_OBJECT
public:
    explicit PlayerPreviewController(QObject *parent = nullptr);
    ~PlayerPreviewController() override;
    bool isEnabled() const { return m_enabled; }
    void setSource(const QString &url, const QVariantMap &networkOptions);
    void warmupLocalSource();
    void requestFrame(int position, double duration);
    void cancel();
    void setPlaybackBusy(bool busy);
    void setBufferSeconds(double seconds, bool fullyBuffered);
    void setRelayThrottled(bool throttled);
    void onCacheUnderrun(bool repeated);
    bool needsBufferSample() const;

signals:
    void frameChanged(const QImage &image);
    void modeChanged();
    void decodeRequested(MpvPreviewUtils::Request request);
    void sessionResetRequested();
    void pauseRequested();
    void shutdownRequested();

private:
    struct CachedFrame {
        QImage image;
        int requestedSec = -1;
        double actualSec = -1.0;
    };
    static constexpr int MaxCachedFrames = 96;
    void applyMode();
    void startRequest();
    void scheduleWarmupIfReady();
    void startWarmup();
    void dispatch(MpvPreviewUtils::RequestKind kind);
    void updateScheduling();
    bool canWarmup() const;
    bool canAnimate() const;
    int requestDebounceMs(bool cached) const;
    void interruptDecoding();
    void logSummary() const;
    void insertCachedFrame(int requestedSec, double actualSec, const QImage &image);
    int findCachedFrameIndex(int position, double duration, bool *exactMatch = nullptr) const;
    const CachedFrame *findCachedFrame(int position, double duration, bool *exactMatch = nullptr);
    bool hasCachedFrame(int position) const;
    void ensureWorker();
    void onFrameCompleted(MpvPreviewUtils::Result result);
    bool isFailureCoolingDown(int position) const;
    QTimer m_frameTimer;
    QTimer m_warmupTimer;
    QTimer m_recoveryTimer;
    QThread *m_previewThread = nullptr;
    QList<CachedFrame> m_frameCache;
    QCache<int, qint64> m_failedRequests{32};
    QElapsedTimer m_clock;
    QElapsedTimer m_requestClock;
    QString m_url;
    QVariantMap m_networkOptions;
    std::shared_ptr<std::atomic_bool> m_cancelled;
    quint64 m_generation = 0;
    quint64 m_activeGeneration = 0;
    int m_requestedPosition = -1;
    int m_activePosition = -1;
    int m_workerPositionedAt = -1;
    double m_targetSeconds = 0.0;
    double m_mediaDuration = 0.0;
    bool m_enabled = false;
    bool m_requestActive = false;
    bool m_playbackBusy = false;
    bool m_advance = false;
    MpvPreviewUtils::RequestKind m_activeKind = MpvPreviewUtils::RequestKind::Anchor;
    bool m_warmupAllowed = false;
    bool m_warmedUp = false;
    bool m_relayThrottled = false;
    bool m_healthyBuffer = false;
    bool m_lowBuffer = false;
    int m_warmupAttempts = 0;
    int m_hoverCount = 0;
    int m_cacheHits = 0;
    int m_anchorRequests = 0;
    int m_displayed = 0;
    int m_discarded = 0;
};

#endif
