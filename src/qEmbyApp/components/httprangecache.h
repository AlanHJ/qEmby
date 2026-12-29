#ifndef HTTPRANGECACHE_H
#define HTTPRANGECACHE_H

#include <QCache>
#include <QElapsedTimer>
#include <QHash>
#include <QNetworkRequest>
#include <QObject>
#include <QPointer>
#include <memory>

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;


class HttpRangeCache : public QObject
{
    Q_OBJECT
public:
    struct Block {
        QByteArray data;
        QByteArray contentType;
        QByteArray validator;
        QByteArray versionHint;
        QByteArray cacheControl;
        qint64 first = 0;
        qint64 last = -1;
        qint64 total = -1;
        qint64 expiresAt = 0;
        bool complete = false;
    };
    explicit HttpRangeCache(QNetworkAccessManager *network, QObject *parent = nullptr);
    ~HttpRangeCache() override;
    void acquire(const QString &key, QNetworkRequest request, qint64 first, QObject *consumer,
                 bool preview, bool allowUnvalidatedStaticRange);
    void prefetch(QString key, QNetworkRequest request, qint64 first, qint64 end);
    std::shared_ptr<const Block> block(const QString &key);
    void release(QObject *consumer);
    void recordResponseTime(qint64 firstByteMs);
    void recordPlaybackOffset(qint64 offset);
    bool alternatingReads() const { return m_alternating; }
    bool prefersContinuousRead() const { return m_highLatency && !m_alternating; }
    void prioritizeSeek();
    void setSeeking(bool seeking);
    bool seeking() const { return m_seeking; }
    void clear();

signals:
    void blockChanged(const QString &key);
    void blockFailed(const QString &key, bool fallback, const QString &reason);
    void upstreamBytes(qint64 count);
    void previewThrottledChanged(bool throttled);

private:
    struct Job {
        QNetworkRequest request;
        QPointer<QNetworkReply> reply;
        std::shared_ptr<Block> block;
        std::shared_ptr<Block> staleBlock;
        QHash<QObject *, bool> consumers; 
        quint64 sequence = 0;
        qint64 queuedAtMs = 0;
        qint64 startedAtMs = 0;
        qint64 prefetchEnd = -1;
        bool preview = true;
        bool allowUnvalidatedStaticRange = false;
        bool prefetch = false;
        bool discardOnRelease = false;

        bool hasPlaybackDemand() const { return !preview && !consumers.isEmpty(); }
        bool previewOnly() const { return preview && !prefetch; }
    };
    void schedule();
    void updatePreviewPolicy();
    void dispatch();
    void receive(const QString &key, bool finished);
    void publishCompleted(const QString &key, const std::shared_ptr<Job> &job);
    void fail(const QString &key, bool fallback, const QString &reason);
    void removeJob(const QString &key);
    void cancelDetachedFill(const QString &key);
    QString oldestDetachedFill(int *count = nullptr) const;

    QNetworkAccessManager *m_network;
    QCache<QString, std::shared_ptr<Block>> m_blocks{128}; 
    QHash<QString, std::shared_ptr<Job>> m_jobs;
    QElapsedTimer m_clock;
    QTimer *m_previewDelay;
    int m_slowSamples = 0;
    int m_fastSamples = 0;
    bool m_highLatency = false;
    qint64 m_lastOffset = -1;
    qint64 m_otherOffset = -1;
    bool m_alternating = false;
    bool m_seeking = false;
    bool m_previewThrottled = false;
    bool m_pendingSeekDemand = false;
    quint64 m_sequence = 0;
    quint64 m_hits = 0;
    quint64 m_joined = 0;
    quint64 m_fetches = 0;
    quint64 m_prefetches = 0;
    quint64 m_prefetchJoins = 0;
    quint64 m_previewPromotions = 0;
    quint64 m_demandReclaims = 0;
    quint64 m_completed = 0;
    quint64 m_aborted = 0;
    bool m_scheduled = false;
};

#endif
