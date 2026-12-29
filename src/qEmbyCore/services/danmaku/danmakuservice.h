#ifndef DANMAKUSERVICE_H
#define DANMAKUSERVICE_H

#include "../../models/danmaku/danmakumodels.h"

#include <QCache>
#include <QDeadlineTimer>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <functional>
#include <qcorotask.h>

class NetworkManager;
class MediaService;
class ServerManager;
class DandanplayProvider;
class DanmuApiProvider;
class DanmakuCacheStore;

class QEMBYCORE_EXPORT DanmakuService : public QObject
{
    Q_OBJECT
public:
    explicit DanmakuService(NetworkManager *networkManager,
                            ServerManager *serverManager,
                            QObject *parent = nullptr,
                            MediaService *mediaService = nullptr);
    ~DanmakuService() override;

    static DanmakuMatchCandidate createLocalFileCandidate(
        QString filePath);
    static QString localDanmakuDirectoryPath(
        QString serverId = QString());
    static bool ensureLocalDanmakuDirectory(
        QString serverId = QString());

    DanmakuRenderOptions renderOptions(QString serverId = {}) const;
    DanmakuProviderConfig providerConfig(
        QString serverId = QString()) const;

    using SearchProgress = std::function<void(QList<DanmakuMatchCandidate>)>;
    QCoro::Task<QString> composeTrack(DanmakuMediaContext context, DanmakuMatchCandidate candidate,
                                     QList<DanmakuComment> comments);
    QCoro::Task<void> prefetchEpisode(DanmakuMediaContext context, std::function<bool()> stillPlaying);
    void rememberAutomaticMatch(DanmakuMediaContext context, DanmakuMatchCandidate candidate);
    QCoro::Task<DanmakuLoadResult> prepareDanmaku(
        DanmakuMediaContext context,
        QString manualKeyword = QString(), bool requireAss = true,
        std::function<bool()> stillCurrent = {});
    QCoro::Task<DanmakuLoadResult> prepareDanmakuForCandidate(
        DanmakuMediaContext context,
        DanmakuMatchCandidate candidate, bool requireAss = true,
        std::function<bool()> stillCurrent = {});
    QCoro::Task<QList<DanmakuMatchCandidate>> searchCandidates(
        DanmakuMediaContext context,
        QString manualKeyword = QString());
    QCoro::Task<QList<DanmakuMatchCandidate>> searchAllCandidates(
        DanmakuMediaContext context,
        QString manualKeyword = QString(), SearchProgress progress = {});
    DanmakuMatchCandidate chooseFromResults(DanmakuMediaContext context,
                                             QList<DanmakuMatchCandidate> candidates) const;
    QCoro::Task<DanmakuMatchResult> resolveMatch(
        DanmakuMediaContext context,
        QString manualKeyword = QString(), bool prefetch = false);

    void saveManualMatch(const DanmakuMediaContext &context,
                         const DanmakuMatchCandidate &candidate);
    void clearCache();

private:
    struct ProviderSearchOutcome {
        DanmakuProviderConfig config;
        QList<DanmakuMatchCandidate> candidates;
        QString errorMessage;
    };

    QCoro::Task<DanmakuMediaContext> prepareDandanContext(DanmakuMediaContext context, bool fingerprint);
    QCoro::Task<DanmakuMatchCandidate> lookupSeries(DanmakuMediaContext context,
                                                    QList<DanmakuProviderConfig> configs);
    bool autoMatchEnabled(const QString &serverId) const;
    QList<DanmakuProviderConfig> enabledProviderConfigs(
        QString serverId = QString()) const;
    DanmakuProviderConfig providerConfigForCandidate(
        QString serverId,
        const DanmakuMatchCandidate &candidate) const;
    QCoro::Task<QList<DanmakuMatchCandidate>> searchCandidatesForConfig(
        DanmakuMediaContext context,
        DanmakuProviderConfig config,
        QString manualKeyword = QString());
    QCoro::Task<QList<ProviderSearchOutcome>> searchProvidersInParallel(
        DanmakuMediaContext context,
        QList<DanmakuProviderConfig> configs,
        QString manualKeyword, bool automatic, SearchProgress progress = {});
    QCoro::Task<ProviderSearchOutcome> searchProviderSafely(
        DanmakuMediaContext context,
        DanmakuProviderConfig config,
        QString manualKeyword = QString());
    QString assCacheKey(const DanmakuMatchCandidate &candidate,
                        const DanmakuRenderOptions &options) const;

    QPointer<MediaService> m_mediaService;
    QPointer<ServerManager> m_serverManager;
    DandanplayProvider *m_dandanplayProvider;
    DanmuApiProvider *m_danmuApiProvider;
    DanmakuCacheStore *m_cacheStore;
    QHash<QPair<QString, QString>, QDeadlineTimer> m_commentCooldowns;
    struct CommentSample {
        int count;
        QDeadlineTimer expires;
    };
    QCache<QPair<QString, QString>, CommentSample> m_recentDanmuCounts{64};
};

#endif 
