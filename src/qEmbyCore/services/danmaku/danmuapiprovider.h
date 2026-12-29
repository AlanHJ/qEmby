#ifndef DANMUAPIPROVIDER_H
#define DANMUAPIPROVIDER_H

#include "../../api/networkmanager.h"
#include "../../models/danmaku/danmakumodels.h"
#include <QCache>
#include <QDeadlineTimer>
#include <QSharedPointer>

class DanmuApiProvider
{
public:
    explicit DanmuApiProvider(NetworkManager *networkManager);

    QCoro::Task<QList<DanmakuMatchCandidate>> searchCandidates(
        DanmakuMediaContext context,
        DanmakuProviderConfig config,
        QString manualKeyword = QString()) const;

    QCoro::Task<QList<DanmakuComment>> fetchComments(
        DanmakuMatchCandidate candidate,
        DanmakuProviderConfig config) const;

    void clearSearchCache();

private:
    struct SearchEntry {
        QJsonObject response;
        QDeadlineTimer expires;
    };
    using SearchCache = QCache<QByteArray, SearchEntry>;
    QSharedPointer<SearchCache> m_searchCache = QSharedPointer<SearchCache>::create(8);
    QPointer<NetworkManager> m_networkManager;
};

#endif 
