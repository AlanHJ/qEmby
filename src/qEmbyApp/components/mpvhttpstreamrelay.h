#ifndef MPVHTTPSTREAMRELAY_H
#define MPVHTTPSTREAMRELAY_H

#include <QHash>
#include <QElapsedTimer>
#include <QMap>
#include <QSet>
#include <QNetworkProxy>
#include <QObject>
#include <QUrl>
#include <QNetworkRequest>
#include <optional>
#include "httprangecache.h"
#include "../utils/httprangeutils.h"

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;
class QTcpServer;
class QTcpSocket;

class MpvHttpStreamRelay : public QObject {
    Q_OBJECT
public:
    explicit MpvHttpStreamRelay(QObject *parent = nullptr);
    ~MpvHttpStreamRelay() override;

    enum class RangePolicy { Passthrough, Validated, StaticVideo };
    QUrl prepare(const QUrl &targetUrl, const QString &serverId,
                 const QNetworkProxy &proxy, const QMap<QString, QString>& headers = {},
                 const QUrl& trustedTlsOrigin = {}, bool ignoreSslErrors = false,
                 RangePolicy rangePolicy = RangePolicy::Validated);
    void stop();
    void setUserAgentOverride(const QByteArray &value) { m_userAgentOverride = value; }
    QUrl previewUrl() const;
    void setSeeking(bool seeking) { m_cache->setSeeking(seeking); }

Q_SIGNALS:
    void upstreamSpeedChanged(qint64 bytesPerSecond);
    void previewThrottledChanged(bool throttled);

private:
    struct ConnectionState {
        QByteArray buffer;
        QNetworkReply *reply = nullptr;
        bool headersSent = false;
        bool headOnly = false;
        bool upstreamFinished = false;
        bool requestStarted = false;
        bool preview = false;
        bool cached = false;
        bool inspected = false;
        bool playlist = false;
        bool playlistRetried = false;
        QByteArray playlistData;
        int redirects = 0;
        quint64 requestId = 0;
        QNetworkRequest request;
        std::optional<QNetworkRequest> seekFallback;
        QElapsedTimer seekTimer;
        qint64 bodyRead = 0;
        qint64 bodyQueued = 0;
        qint64 sampledReceived = 0;
        qint64 sampledSent = 0;
        qint64 sampledAtMs = 0;
        QUrl sourceUrl;
        HttpRangeUtils::Range range;
        qint64 offset = 0;
        qint64 responseEnd = -1;
        qint64 prefetchOffset = -1;
        QString prefetchKey;
        qint64 total = -1;
        QByteArray validator;
        QByteArray versionHint;
        QString blockKey;
        std::shared_ptr<const HttpRangeCache::Block> block;
    };

    void onNewConnection();
    void onSocketReadyRead(QTcpSocket *socket);
    void onSocketDisconnected(QTcpSocket *socket);
    void processRequest(QTcpSocket *socket, const QByteArray &requestData);
    void sendReplyHeaders(QTcpSocket *socket);
    void pumpReplyToSocket(QTcpSocket *socket);
    void writeError(QTcpSocket *socket, int statusCode, const QByteArray &message);
    void closeConnection(QTcpSocket *socket);
    void recordRelayedBytes(qint64 bytes);
    void logSeekTransfer(QTcpSocket *socket, ConnectionState &state, bool finalSample);
    void startPassthrough(QTcpSocket *socket);
    void pumpCachedToSocket(QTcpSocket *socket);
    void disableSharedCache(const QString &reason);
    QUrl mapResource(const QUrl& remote);

    static QByteArray reasonPhrase(int statusCode);
    static bool isHopByHopHeader(QByteArray name);

    QTcpServer *m_server = nullptr;
    QNetworkAccessManager *m_network = nullptr;
    QTimer *m_speedTimer = nullptr;
    HttpRangeCache *m_cache = nullptr;
    QHash<QTcpSocket *, ConnectionState> m_connections;
    QUrl m_targetUrl;
    QString m_serverId;
    std::optional<QByteArray> m_userAgentOverride;
    QString m_streamToken;
    QHash<QByteArray, QUrl> m_resources;
    QHash<QUrl, QUrl> m_resourceUrls;
    QMap<QString, QString> m_headers;
    QSet<QUrl> m_playlistUrls;
    QUrl m_trustedTlsOrigin;
    bool m_ignoreSslErrors = false;
    quint64 m_nextRequestId = 0;
    qint64 m_bytesRelayedSinceLastTick = 0;
    bool m_sharedCacheEnabled = true;
    bool m_staticVideo = false;
    bool m_openingSeekPending = false;
    std::optional<HttpRangeUtils::TailHint> m_openingTail;
    bool m_continuousReadRejected = false;
};

#endif 
