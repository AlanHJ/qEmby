#ifndef PLAYBACKMANAGER_H
#define PLAYBACKMANAGER_H

#include <QObject>
#include <QPointer>
#include <QElapsedTimer>
#include <QPromise>
#include <QSharedPointer>
#include <models/media/mediaitem.h>
#include <models/media/playbackinfo.h>
#include <QVariant>
#include <QSet>
#include <qcorotask.h>
#include "externalplayeripc.h"

class QEmbyCore;
class QProcess;
class PlayerWindow;
class QTimer;
class MpvHttpStreamRelay;




class PlaybackManager : public QObject
{
    Q_OBJECT
public:
    static PlaybackManager* instance();

    
    void init(QEmbyCore* core);
    
    void shutdown(QEmbyCore* core);
    quint64 beginVideoIntent();
    void cancelVideoIntent(quint64 generation);
    bool isCurrentVideoIntent(quint64 generation) const { return generation == m_playIntent; }
    quint64 videoIntent() const { return m_playIntent; }
    void prefetchCard(const MediaItem& item);
    QCoro::Task<bool> awaitInFlightPrefetch(QString itemId);
    bool applyCachedSource(MediaItem& item, bool allowMappedUnprobed = false) const;
    bool prefersMappedInternalDirectPlay() const;
    bool prefersExternalQuickPlay() const;
    void rememberPlayedSource(const MediaItem& item);
    bool prepareEmbeddedCard(quint64 intent, const MediaItem& item, QElapsedTimer elapsed);
    void abandonEmbeddedCard(quint64 intent);
    void finishEmbeddedCard(quint64 intent, const QString& id = {}, const QString& title = {},
                            const QString& url = {}, long long ticks = 0, const QVariant& data = {});
    void registerVideoOwner(QObject* owner);
    bool hasUnconfirmedExternalPlayback() const { return m_externalUnconfirmed; }
    void acknowledgeExternalStop();

    
    void startPlayback(const QString& mediaId, const QString& title,
                       const QString& streamUrl, long long startPositionTicks,
                       const QVariant& extraData = QVariant());

    
    void startExternalPlayback(const QString& playerPath,
                               const QString& mediaId, const QString& title,
                               const QString& streamUrl, long long startPositionTicks,
                               const QVariant& extraData = QVariant());

    
    void startInternalPlayback(const QString& mediaId, const QString& title,
                               const QString& streamUrl, long long startPositionTicks,
                               const QVariant& extraData = QVariant());

    
    void stopExternalPlayer();

signals:
    void prepareEmbeddedPlayer(quint64 intent, const QString& id, const QString& title, QElapsedTimer elapsed);
    void embeddedCardResolved(quint64 intent, const QString& id, const QString& title,
                              const QString& url, long long ticks, const QVariant& data);
    void externalCompletionUnconfirmed(bool unconfirmed);
    
    void requestEmbeddedPlay(const QString& mediaId, const QString& title,
                             const QString& streamUrl, long long startPositionTicks,
                             const QVariant& extraData);

    
    void playbackFinished();

private:
    explicit PlaybackManager(QObject *parent = nullptr);
    ~PlaybackManager() = default;

    void launchExternalPlayer(const QString& mediaId, const QString& title,
                              const QString& streamUrl, long long startPositionTicks,
                              const QVariant& extraData,
                              const QString& playerPathOverride = QString());

    void launchIndependentWindow(const QString& mediaId, const QString& title,
                                  const QString& streamUrl, long long startPositionTicks,
                                  const QVariant& extraData);

    void closeIndependentWindow();
    QCoro::Task<void> fetchCardSource(QString id, quint64 generation);
    void clearCardSource();
    void cacheCardSource(const MediaItem& item, bool played);
    bool hasCachedCardSource(const QString& id) const;
    static constexpr int CardCacheLifetimeMs = 30000;
    struct CardKey {
        QString itemId, serverId, userId;
        bool operator==(const CardKey &) const = default;
    };
    CardKey cardKey(const QString &itemId) const;
    CardKey m_cachedKey;
    QString m_cachedPath;
    MediaSourceInfo m_cachedSource;
    QElapsedTimer m_cardAge;
    quint64 m_cardGeneration = 0;
    struct PendingPrefetch {
        CardKey key;
        QPromise<bool> promise;
        bool finished = false;
        void complete(bool cached = false) {
            if (finished) return;
            finished = true;
            promise.addResult(cached);
            promise.finish();
        }
    };
    QSharedPointer<PendingPrefetch> m_pendingPrefetch;
    quint64 m_preparingCard = 0;

    
    
    static PlayerType identifyPlayerType(const QString& playerPath);

    
    static QStringList buildPlayerArgs(PlayerType type,
                                        long long startPositionTicks,
                                        int audioStreamIndex,
                                        int subtitleStreamIndex,
                                        bool subtitleDisabled,
                                        const MediaSourceInfo* sourceInfo);

    
    static QString ticksToTimeString(long long ticks);

    
    static double ticksToSeconds(long long ticks);

    
    static int computeRelativeStreamIndex(const MediaSourceInfo& source,
                                           const QString& streamType,
                                           int globalIndex);

    
    static QString generateIpcEndpoint(PlayerType type);

    
    void cleanupExternalPlayerState();

    
    QEmbyCore* m_core = nullptr;
    quint64 m_playIntent = 0;
    QSet<QObject*> m_videoOwners;
    bool m_videoPending = false;
    bool m_externalUnconfirmed = false;
    QPointer<QProcess> m_extProcess;             
    QPointer<PlayerWindow> m_independentWindow;  

    
    ExternalPlayerIPC* m_ipc = nullptr;          
    QTimer* m_progressTimer = nullptr;           
    QString m_currentMediaId;                    
    QString m_currentMediaSourceId;              
    QString m_currentPlaySessionId;              
    QString m_externalLiveStreamId;
    MpvHttpStreamRelay* m_externalRelay = nullptr;
};

#endif 
