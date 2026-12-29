#include "mediaservice.h"
#include "../../models/media/watchpreferences.h"
#include "../../api/apiclient.h"
#include "../../api/networkrequesterror.h"
#include "../../config/config_keys.h"
#include "../../config/configstore.h"
#include "../manager/servermanager.h"
#include <QBuffer>
#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QHash>
#include <QImage>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QAbstractNetworkCache>
#include <QNetworkDiskCache>
#include <QNetworkReply>
#include <QPointer>
#include <QPromise>
#include <QSettings>
#include <QScopeGuard>
#include <QSet>
#include <QStandardPaths>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>
#include <QtConcurrent/QtConcurrent>
#include <algorithm>
#include <exception>
#include <qcorofuture.h>
#include <qcoronetwork.h>
#include <stdexcept>
#include <utility>

namespace
{
    constexpr int kDecodedImageCacheCostKb = 128 * 1024;
    constexpr int kImageTransferTimeoutMs = 30 * 1000;
    constexpr int kMaxGlobalImageNetworkRequests = 8;
    constexpr qint64 kSlowImageRequestThresholdMs = 500;
    constexpr const char* kFeaturedMetadataFields =
        "Overview,Genres,Tags,ProviderIds,OriginalTitle,DateCreated,PrimaryImageAspectRatio";
    constexpr int kImageWidthBuckets[] = {
        160, 240, 320, 480, 640, 768, 1024, 1280, 1920};

    int bucketImageWidth(int width)
    {
        if (width <= 0)
        {
            return width;
        }

        for (const int bucket : kImageWidthBuckets)
        {
            if (width <= bucket)
            {
                return bucket;
            }
        }
        return width;
    }

    template <typename T>
    QList<T> parseJsonArray(const QJsonArray &array)
    {
        QList<T> list;
        for (const auto &val : array)
        {
            list.append(T::fromJson(val.toObject()));
        }
        return list;
    }

    MediaQueryPage parseMediaQueryPage(const QJsonObject &response, int startIndex,
                                       int limit)
    {
        MediaQueryPage page;
        page.items = parseJsonArray<MediaItem>(response.value("Items").toArray());
        page.startIndex = qMax(0, startIndex);
        page.limit = limit;
        page.hasTotalRecordCount =
            response.contains(QStringLiteral("TotalRecordCount"));
        page.totalRecordCount =
            response.value(QStringLiteral("TotalRecordCount"))
                .toInt(page.startIndex + page.items.size());
        return page;
    }

    
    
    
    
    
    
    
    
    constexpr int kRecommendCacheFormatVersion = 9;
    constexpr int kDefaultRecommendFetchLimit = 1000;

    QString appendMediaCardTooltipFields(QString fieldsCsv, bool includePlayback = true)
    {
        QStringList fields =
            fieldsCsv.split(QLatin1Char(','), Qt::SkipEmptyParts);

        for (QString &field : fields)
        {
            field = field.trimmed();
        }

        
        
        
        
        
        
        
        
        
        
        
        
        
        
        
        
        
        
        const QStringList tooltipFields = {
            QStringLiteral("PremiereDate"),
            QStringLiteral("RunTimeTicks"),
            QStringLiteral("Overview"),
            QStringLiteral("Genres"),
            QStringLiteral("OfficialRating"),
            QStringLiteral("Taglines"),
            QStringLiteral("MediaSources"),
            QStringLiteral("MediaStreams"),
            QStringLiteral("Tags"),
            QStringLiteral("Studios"),
            QStringLiteral("ExternalUrls"),
        };

        for (const QString &field : tooltipFields)
        {
            if (!includePlayback && (field == "MediaSources" || field == "MediaStreams"))
                continue;
            if (!fields.contains(field, Qt::CaseInsensitive))
            {
                fields.append(field);
            }
        }

        return fields.join(QLatin1Char(','));
    }

    struct PlayedItemEntry
    {
        MediaItem item;
        QDateTime playedAt;
        int sequence = 0;
    };

    QDateTime parseServerDateTime(const QString &rawValue)
    {
        const QString trimmed = rawValue.trimmed();
        if (trimmed.isEmpty())
        {
            return {};
        }

        QDateTime parsed = QDateTime::fromString(trimmed, Qt::ISODateWithMs);
        if (!parsed.isValid())
        {
            parsed = QDateTime::fromString(trimmed, Qt::ISODate);
        }
        return parsed.isValid() ? parsed.toUTC() : QDateTime();
    }

    QDateTime mediaDateCreated(const MediaItem &item)
    {
        const QDateTime rawDate = parseServerDateTime(item.dateCreatedRaw);
        if (rawDate.isValid())
        {
            return rawDate;
        }
        return parseServerDateTime(item.dateCreated);
    }

    QDateTime mediaPlayedAt(const MediaItem &item)
    {
        return parseServerDateTime(item.userData.lastPlayedDate);
    }

    QString mediaSortTitle(const MediaItem &item)
    {
        const QString sortTitle = item.sortName.trimmed();
        return sortTitle.isEmpty() ? item.name.trimmed() : sortTitle;
    }

    int compareDateTime(const QDateTime &lhs, const QDateTime &rhs)
    {
        const qint64 lhsValue = lhs.isValid() ? lhs.toMSecsSinceEpoch() : 0;
        const qint64 rhsValue = rhs.isValid() ? rhs.toMSecsSinceEpoch() : 0;
        if (lhsValue == rhsValue)
        {
            return 0;
        }
        return lhsValue < rhsValue ? -1 : 1;
    }

    int comparePlayedEntries(const PlayedItemEntry &lhs,
                             const PlayedItemEntry &rhs,
                             const QString &sortBy)
    {
        if (sortBy.compare(QStringLiteral("DateCreated"), Qt::CaseInsensitive) == 0)
        {
            return compareDateTime(mediaDateCreated(lhs.item),
                                   mediaDateCreated(rhs.item));
        }
        if (sortBy.compare(QStringLiteral("Runtime"), Qt::CaseInsensitive) == 0)
        {
            if (lhs.item.runTimeTicks == rhs.item.runTimeTicks)
            {
                return 0;
            }
            return lhs.item.runTimeTicks < rhs.item.runTimeTicks ? -1 : 1;
        }
        if (sortBy.compare(QStringLiteral("PremiereDate"), Qt::CaseInsensitive) == 0)
        {
            const int result =
                QString::compare(lhs.item.premiereDate, rhs.item.premiereDate,
                                 Qt::CaseInsensitive);
            return result == 0 ? 0 : (result < 0 ? -1 : 1);
        }
        if (sortBy.compare(QStringLiteral("SortName"), Qt::CaseInsensitive) == 0 ||
            sortBy.compare(QStringLiteral("Title"), Qt::CaseInsensitive) == 0)
        {
            const int result =
                QString::localeAwareCompare(mediaSortTitle(lhs.item),
                                            mediaSortTitle(rhs.item));
            return result == 0 ? 0 : (result < 0 ? -1 : 1);
        }

        return compareDateTime(lhs.playedAt, rhs.playedAt);
    }

    QString mediaPageFingerprint(const QList<MediaItem> &items)
    {
        QString fingerprint;
        for (const MediaItem &item : items)
        {
            if (item.id.isEmpty())
            {
                continue;
            }
            fingerprint += item.id;
            fingerprint += QLatin1Char('|');
        }
        return fingerprint;
    }

    QString findUserViewIdByCollectionType(const QList<MediaItem> &views,
                                           QString collectionType)
    {
        collectionType = collectionType.trimmed();
        if (collectionType.isEmpty())
        {
            return {};
        }

        for (const MediaItem &view : views)
        {
            if (view.collectionType.compare(collectionType, Qt::CaseInsensitive) == 0 && !view.id.isEmpty())
            {
                return view.id;
            }
        }

        return {};
    }

    int effectivePort(const QUrl &url)
    {
        if (url.port() > 0)
        {
            return url.port();
        }

        if (url.scheme().compare(QStringLiteral("https"), Qt::CaseInsensitive) == 0)
        {
            return 443;
        }
        if (url.scheme().compare(QStringLiteral("http"), Qt::CaseInsensitive) == 0)
        {
            return 80;
        }
        return -1;
    }

    bool isSameOrigin(const QUrl &left, const QUrl &right)
    {
        return left.scheme().compare(right.scheme(), Qt::CaseInsensitive) == 0 &&
               left.host().compare(right.host(), Qt::CaseInsensitive) == 0 &&
               effectivePort(left) == effectivePort(right);
    }

    NetworkRequestOptions buildImageRequestOptions(const ServerProfile &profile,
                                                   const QUrl &requestUrl)
    {
        NetworkRequestOptions options;
        if (!profile.isValid() || !requestUrl.isValid())
        {
            return options;
        }
        options.userAgentServerId = profile.id;

        const QUrl profileUrl(profile.url);
        if (profile.ignoreSslVerification &&
            isSameOrigin(requestUrl, profileUrl))
        {
            options.ignoreSslErrors = true;
        }

        return options;
    }

    struct ResolvedImageRequest
    {
        QUrl url;

        bool isValid() const
        {
            return url.isValid() && !url.scheme().trimmed().isEmpty();
        }
    };

    QString sanitizeMimeType(QString mimeType)
    {
        const int separatorIndex = mimeType.indexOf(QLatin1Char(';'));
        if (separatorIndex >= 0)
        {
            mimeType = mimeType.left(separatorIndex);
        }

        return mimeType.trimmed().toLower();
    }

    QString detectImageMimeType(const QByteArray &data)
    {
        if (data.isEmpty())
        {
            return {};
        }

        QBuffer buffer;
        buffer.setData(data);
        if (!buffer.open(QIODevice::ReadOnly))
        {
            return {};
        }

        QImageReader reader(&buffer);
        const QString format = QString::fromLatin1(reader.format()).trimmed().toLower();
        if (format.isEmpty())
        {
            return {};
        }

        return QStringLiteral("image/%1").arg(format);
    }

    QString buildItemImagePath(QString itemId, QString imageType, int imageIndex)
    {
        itemId = itemId.trimmed();
        imageType = imageType.trimmed();

        QString path = QStringLiteral("/Items/%1/Images/%2").arg(itemId, imageType);
        if (imageIndex >= 0)
        {
            path += QStringLiteral("/%1").arg(imageIndex);
        }

        return path;
    }

    QString buildImageCacheKey(QString itemId, QString imageType, int imageIndex)
    {
        return QStringLiteral("%1|%2|%3")
            .arg(itemId.trimmed(), imageType.trimmed())
            .arg(imageIndex);
    }

    QString buildDecodedImageCacheKey(const ServerProfile &profile,
                                      const QString &itemId,
                                      const QString &imageType,
                                      const QString &imageTag, int imageIndex,
                                      int maxWidth, quint64 cacheVersion)
    {
        return profile.id + QLatin1Char('|') + profile.url +
               QLatin1Char('|') + profile.userId + QLatin1Char('|') + itemId +
               QLatin1Char('|') + imageType + QLatin1Char('|') + imageTag +
               QLatin1Char('|') + QString::number(imageIndex) +
               QLatin1Char('|') + QString::number(maxWidth) +
               QLatin1Char('|') + QString::number(cacheVersion);
    }

    int decodedImageCostKb(const QImage &image)
    {
        if (image.isNull())
        {
            return 1;
        }

        const qint64 bytes = image.sizeInBytes();
        return qMax(1, static_cast<int>(bytes / 1024));
    }

    ResolvedImageRequest resolveImageRequest(const ServerManager *serverManager,
                                             QString imageUrl)
    {
        ResolvedImageRequest result;

        imageUrl = imageUrl.trimmed();
        if (imageUrl.isEmpty())
        {
            return result;
        }

        const ServerProfile profile =
            serverManager ? serverManager->activeProfile() : ServerProfile{};
        QUrl resolvedUrl(imageUrl);

        if (resolvedUrl.isRelative() && profile.isValid())
        {
            QUrl baseUrl(profile.url);
            if (baseUrl.isValid() && baseUrl.path().isEmpty())
            {
                baseUrl.setPath(QStringLiteral("/"));
            }
            resolvedUrl = baseUrl.resolved(QUrl(imageUrl));
        }

        if (!resolvedUrl.isValid() || resolvedUrl.scheme().trimmed().isEmpty())
        {
            return result;
        }

        if (profile.isValid() && !profile.accessToken.isEmpty() &&
            isSameOrigin(resolvedUrl, QUrl(profile.url)))
        {
            QUrlQuery query(resolvedUrl);
            if (!query.hasQueryItem(QStringLiteral("api_key")))
            {
                query.addQueryItem(QStringLiteral("api_key"), profile.accessToken);
                resolvedUrl.setQuery(query);
            }
        }

        result.url = resolvedUrl;
        return result;
    }
} 

MediaService::MediaService(ServerManager *serverManager, QObject *parent)
    : QObject(parent), m_serverManager(serverManager)
{
    m_imageManager = new QNetworkAccessManager(this);
    auto *diskCache = new QNetworkDiskCache(this);
    QString cachePath = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/qEmby_ImageCache";
    QDir().mkpath(cachePath);
    diskCache->setCacheDirectory(cachePath);
    diskCache->setMaximumCacheSize(500 * 1024 * 1024);
    m_imageManager->setCache(diskCache);
    m_decodedImageCache.setMaxCost(kDecodedImageCacheCostKb);

    if (m_serverManager)
    {
        connect(m_serverManager, &ServerManager::activeServerChanged, this,
                [this](const ServerProfile &profile)
                {
                    qDebug() << "[MediaService] active session changed, "
                                "resetting user views cache"
                             << "| hasActiveSession=" << profile.isValid()
                             << "| cachedViewCount="
                             << m_userViewsCache.views.size();
                    clearUserViewsCache();
                    ++m_recommendGeneration;
                    m_recommendPreferences.clear();
                    const auto streams = m_liveStreams.keys();
                    for (const auto& id : streams) {
                        auto close = [](QPointer<MediaService> service, QString stream) -> QCoro::Task<void> {
                            try { if (service) co_await service->closeLiveStream(stream); }
                            catch (...) { qWarning() << "[MediaService] Live stream cleanup failed"; }
                        };
                        QCoro::connect(close(this, id), this, []() {});
                    }
                    m_additionalPartOwners.clear();
                    ++m_additionalPartsGeneration;
                });
    }
}

void MediaService::ensureValidProfile() const
{
    if (!m_serverManager || !m_serverManager->activeClient() || !m_serverManager->activeProfile().isValid())
    {
        throw std::runtime_error(tr("无效的服务器配置或用户未登录").toStdString());
    }
}

QCoro::Task<QList<MediaItem>> MediaService::getUserViews(bool includeHidden)
{
    ensureValidProfile();
    ServerProfile profile = m_serverManager->activeProfile();
    QPointer<MediaService> guard(this);

    if (m_userViewsCache.isValid(profile.id, profile.userId, includeHidden))
    {
        qDebug() << "[MediaService] getUserViews cache hit"
                 << "| includeHidden=" << includeHidden
                 << "| count=" << m_userViewsCache.views.size();
        
        
        co_return QList<MediaItem>(m_userViewsCache.views);
    }

    
    QString path = QString("/Users/%1/Views").arg(profile.userId);
    if (includeHidden)
    {
        path += QStringLiteral("?IncludeHidden=true");
    }

    const quint64 cacheGeneration = m_userViewsCacheGeneration;
    QJsonObject response = co_await m_serverManager->activeClient()->get(path);
    if (!guard) co_return QList<MediaItem>{};
    const QList<MediaItem> views = parseJsonArray<MediaItem>(response["Items"].toArray());
    const ServerProfile activeProfile = m_serverManager->activeProfile();
    const bool requestStillCurrent =
        cacheGeneration == m_userViewsCacheGeneration &&
        activeProfile.id == profile.id &&
        activeProfile.userId == profile.userId;
    if (requestStillCurrent)
    {
        updateUserViewsCache(views, profile.id, profile.userId, includeHidden);
    }
    else
    {
        qDebug() << "[MediaService] ignored stale user views cache update"
                 << "| includeHidden=" << includeHidden
                 << "| count=" << views.size()
                 << "| generation=" << cacheGeneration
                 << "| currentGeneration=" << m_userViewsCacheGeneration;
    }

    qDebug() << "[MediaService] getUserViews fetched"
             << "| includeHidden=" << includeHidden
             << "| count=" << views.size()
             << "| playlistViewId="
             << findUserViewIdByCollectionType(views, QStringLiteral("playlists"));
    co_return views;
}

void MediaService::clearUserViewsCache()
{
    ++m_userViewsCacheGeneration;
    m_userViewsCache.clear();
}

QCoro::Task<QList<MediaItem>> MediaService::getLibraryItems(QString parentId, QString sortBy,
                                                            QString sortOrder, QString filters,
                                                            QString includeItemTypes, int startIndex, int limit,
                                                            bool recursive, bool includeChildCount)
{
    const MediaQueryPage page =
        co_await getLibraryItemsPage(parentId, sortBy, sortOrder, filters,
                                     includeItemTypes, startIndex, limit,
                                     recursive, includeChildCount);
    co_return page.items;
}

QCoro::Task<MediaQueryPage> MediaService::getLibraryItemsPage(QString parentId, QString sortBy,
                                                              QString sortOrder, QString filters,
                                                              QString includeItemTypes, int startIndex, int limit,
                                                              bool recursive, bool includeChildCount,
                                                              QObject* requestContext, bool includePeople)
{
    ensureValidProfile();
    ServerProfile profile = m_serverManager->activeProfile();
    QPointer<MediaService> guard(this);
    QPointer<QObject> contextGuard(requestContext);
    const bool hasContext = requestContext != nullptr;

    QStringList fields = {QStringLiteral("BasicSyncInfo"), QStringLiteral("CanDelete"),
                          QStringLiteral("CanDownload"), QStringLiteral("PrimaryImageAspectRatio"),
                          QStringLiteral("ProductionYear"), QStringLiteral("Status"),
                          QStringLiteral("EndDate"), QStringLiteral("RecursiveItemCount"),
                          QStringLiteral("MediaType"),
                          QStringLiteral("DateCreated")};
    if (includeChildCount)
    {
        fields.append(QStringLiteral("ChildCount"));
    }
    if (includePeople)
        fields.append(QStringLiteral("People"));

    const QString fieldQuery =
        appendMediaCardTooltipFields(fields.join(QLatin1Char(',')));

    QString path = QString("/Users/%1/Items?ParentId=%2"
                           "&Fields=%3"
                           "&EnableImageTypes=Primary,Backdrop,Thumb&ImageTypeLimit=1")
                       .arg(profile.userId, parentId, fieldQuery);

    if (recursive)
        path += "&Recursive=true";
    if (startIndex > 0)
        path += QString("&StartIndex=%1").arg(startIndex);
    if (limit > 0)
        path += QString("&Limit=%1").arg(limit);
    if (!includeItemTypes.isEmpty())
        path += QString("&IncludeItemTypes=%1").arg(includeItemTypes);
    if (!sortBy.isEmpty())
        path += QString("&SortBy=%1").arg(sortBy);
    if (!sortOrder.isEmpty())
        path += QString("&SortOrder=%1").arg(sortOrder);
    if (!filters.isEmpty())
        path += QString("&Filters=%1").arg(filters);

    QJsonObject response = co_await m_serverManager->activeClient()->get(path, contextGuard);
    if (!guard || (hasContext && !contextGuard) || guard->m_serverManager->activeProfile().id != profile.id ||
        guard->m_serverManager->activeProfile().userId != profile.userId) co_return MediaQueryPage{};
    MediaQueryPage page = parseMediaQueryPage(response, startIndex, limit);
    bool rootLibrary = false;
    QString collectionType;
    for (const auto& view : m_userViewsCache.views) {
        if (view.id == parentId) { rootLibrary = true; collectionType = view.collectionType; break; }
    }
    if (rootLibrary) {
        for (auto& item : page.items) item.owningLibraryId = parentId;
        const auto types = includeItemTypes.split(',');
        const bool completeScope = filters.isEmpty() &&
            (includeItemTypes.isEmpty() ||
             (collectionType == "movies" && types.contains("Movie")) ||
             (collectionType == "tvshows" && types.contains("Series")) ||
             (collectionType == "homevideos" && types.contains("Video")));

        Q_EMIT libraryArtworkPage(parentId, page.items, startIndex,
                                  page.hasTotalRecordCount ? page.totalRecordCount : -1, completeScope);
    }
    qDebug() << "[MediaService] getLibraryItemsPage"
             << "| parentId=" << parentId
             << "| startIndex=" << startIndex
             << "| limit=" << limit
             << "| includePeople=" << includePeople
             << "| recursive=" << recursive
             << "| includeTypes=" << includeItemTypes
             << "| filters=" << filters
             << "| returned=" << page.items.size()
             << "| total=" << page.totalRecordCount;
    co_return page;
}

QCoro::Task<QList<MediaItem>> MediaService::searchMedia(QString searchTerm, QString includeItemTypes,
                                                        QString sortBy, QString sortOrder, int limit,
                                                        QStringList libraryIds)
{
    ensureValidProfile();
    QPointer<MediaService> guard(this);
    ServerProfile profile = m_serverManager->activeProfile();
    const auto client = m_serverManager->activeClientHandle();

    const QString basePath = QStringLiteral("/Users/%1/Items?SearchTerm=%2&Recursive=true&Fields=")
        .arg(profile.userId, QString::fromLatin1(QUrl::toPercentEncoding(searchTerm)));

    QString options;
    if (!includeItemTypes.isEmpty())
        options += QString("&IncludeItemTypes=%1").arg(includeItemTypes);

    if (!sortBy.isEmpty() && sortBy.toLower() != "relevance")
    {
        options += QString("&SortBy=%1").arg(sortBy);
        if (!sortOrder.isEmpty())
            options += QString("&SortOrder=%1").arg(sortOrder);
    }

    const QString path = basePath + appendMediaCardTooltipFields(
        QStringLiteral("ProductionYear,RecursiveItemCount,CanDownload,DateCreated,SortName")) +
        QStringLiteral("&EnableUserData=true&EnableTotalRecordCount=true") + options;

    libraryIds.removeAll(QString());
    libraryIds.removeDuplicates();
    if (libraryIds.isEmpty())
        libraryIds.append(QString());

    QList<MediaItem> items;
    QSet<QString> seenIds;
    for (qsizetype scopeIndex = 0; scopeIndex < libraryIds.size(); ++scopeIndex) {
        const QString libraryId = libraryIds.at(scopeIndex);
        QString scopedPath = path;
        if (!libraryId.isEmpty())
            scopedPath += QStringLiteral("&ParentId=%1").arg(QString::fromLatin1(QUrl::toPercentEncoding(libraryId)));

        QSet<QString> scopeItemIds;
        int startIndex = 0;
        while (true) {
            const int remaining = limit > 0 ? limit - static_cast<int>(items.size()) : 200;
            const int pageLimit = qMin(200, remaining);
            QJsonObject response;
            std::exception_ptr globalFailure;
            try {
                response = co_await client->get(
                    scopedPath + QString("&StartIndex=%1&Limit=%2").arg(startIndex).arg(pageLimit));
            } catch (const NetworkRequestError& error) {
                const int status = error.httpStatus();
                if (!libraryId.isEmpty() || status < 500 || status >= 600)
                    throw;
                qWarning() << "[MediaService] Paged global search failed"
                           << "| httpStatus=" << status << "| startIndex=" << startIndex;
                globalFailure = std::current_exception();
            }
            if (!guard) co_return QList<MediaItem>();
            const auto currentProfile = m_serverManager->activeProfile();
            if (currentProfile.id != profile.id || currentProfile.userId != profile.userId)
                co_return QList<MediaItem>();

            bool usedLegacyRequest = false;
            if (globalFailure) {
                
                
                QString legacyPath = basePath + appendMediaCardTooltipFields(
                    QStringLiteral("ProductionYear,RecursiveItemCount,CanDownload"));
                if (limit > 0)
                    legacyPath += QStringLiteral("&Limit=%1").arg(limit);
                legacyPath += options;
                try {
                    response = co_await client->get(legacyPath);
                    usedLegacyRequest = true;
                    globalFailure = nullptr;
                } catch (const NetworkRequestError& error) {
                    const int status = error.httpStatus();
                    if (status < 500 || status >= 600)
                        throw;
                    qWarning() << "[MediaService] Legacy global search failed"
                               << "| httpStatus=" << status;
                    globalFailure = std::current_exception();
                }
                if (!guard) co_return QList<MediaItem>();
                const auto activeProfile = m_serverManager->activeProfile();
                if (activeProfile.id != profile.id || activeProfile.userId != profile.userId)
                    co_return QList<MediaItem>();
            }

            if (globalFailure) {
                const QList<MediaItem> views = co_await getUserViews();
                if (!guard) co_return QList<MediaItem>();
                const auto fallbackProfile = m_serverManager->activeProfile();
                if (fallbackProfile.id != profile.id || fallbackProfile.userId != profile.userId)
                    co_return QList<MediaItem>();

                for (const auto& view : views) {
                    const QString id = view.id.trimmed();
                    if (!id.isEmpty() && !libraryIds.contains(id))
                        libraryIds.append(id);
                }
                const qsizetype fallbackCount = libraryIds.size() - scopeIndex - 1;
                qDebug() << "[MediaService] Global search fallback"
                         << "| libraryCount=" << fallbackCount
                         << "| retainedResults=" << items.size();
                if (fallbackCount == 0)
                    std::rethrow_exception(globalFailure);
                break;
            }

            const QJsonArray batch = response.value("Items").toArray();
            const int total = response.value("TotalRecordCount").toInt(-1);
            qDebug() << "[MediaService] Search page | libraryId:" << libraryId
                     << "| startIndex:" << startIndex
                     << "| returned:" << batch.size() << "| total:" << total
                     << "| legacy=" << usedLegacyRequest;
            if (batch.isEmpty()) {
                if (!usedLegacyRequest && total > startIndex)
                    throw std::runtime_error("Search ended before all results were received");
                break;
            }
            bool pageAdvanced = false;
            for (const auto& value : batch) {
                MediaItem item = MediaItem::fromJson(value.toObject());
                if (!item.id.isEmpty()) {
                    if (scopeItemIds.contains(item.id))
                        continue;
                    scopeItemIds.insert(item.id);
                    pageAdvanced = true;
                    if (seenIds.contains(item.id))
                        continue;
                    seenIds.insert(item.id);
                }
                pageAdvanced = true;
                if (!libraryId.isEmpty() && item.type != QLatin1String("Person"))
                    item.owningLibraryId = libraryId;
                items.append(std::move(item));
                if (limit > 0 && items.size() >= limit)
                    co_return items;
            }
            if (usedLegacyRequest)
                break;
            if (!pageAdvanced)
                throw std::runtime_error("Search pagination returned no new items");

            startIndex += static_cast<int>(batch.size());
            
            if (total > 0 && startIndex >= total)
                break;
        }
    }
    co_return items;
}




QCoro::Task<QList<MediaItem>> MediaService::getSeasons(const QString &seriesId)
{
    ensureValidProfile();
    const QString fieldQuery = appendMediaCardTooltipFields(
        QStringLiteral("PrimaryImageAspectRatio,RecursiveItemCount,CanDownload"));
    QString path = QString("/Shows/%1/"
                           "Seasons?UserId=%2&Fields=%3&"
                           "EnableImageTypes=Primary,Backdrop,Thumb&ImageTypeLimit=1")
                       .arg(seriesId, m_serverManager->activeProfile().userId,
                            fieldQuery);

    QJsonObject response = co_await m_serverManager->activeClient()->get(path);
    co_return parseJsonArray<MediaItem>(response["Items"].toArray());
}




QCoro::Task<QList<MediaItem>> MediaService::getEpisodes(const QString &seriesId, const QString &seasonId,
                                                        const QString &sortBy, const QString &sortOrder)
{
    ensureValidProfile();
    const QString fieldQuery = appendMediaCardTooltipFields(
        QStringLiteral("PrimaryImageAspectRatio,Overview,CanDownload,Path"));
    QString path = QString("/Shows/%1/"
                           "Episodes?SeasonId=%2&UserId=%3&Fields=%4&EnableImageTypes=Primary,Backdrop,Thumb&ImageTypeLimit=1")
                       .arg(seriesId, seasonId,
                            m_serverManager->activeProfile().userId, fieldQuery);

    if (!sortBy.isEmpty())
        path += QString("&SortBy=%1").arg(sortBy);
    if (!sortOrder.isEmpty())
        path += QString("&SortOrder=%1").arg(sortOrder);

    QJsonObject response = co_await m_serverManager->activeClient()->get(path);
    co_return parseJsonArray<MediaItem>(response["Items"].toArray());
}




QCoro::Task<QList<MediaItem>> MediaService::getNextUp(const QString &seriesId)
{
    ensureValidProfile();
    const QString fieldQuery = appendMediaCardTooltipFields(
        QStringLiteral("PrimaryImageAspectRatio,Overview,CanDownload,Path"));
    QString path = QString("/Shows/"
                           "NextUp?UserId=%1&Fields=%2&"
                           "EnableImageTypes=Primary,Backdrop,Thumb&ImageTypeLimit=1")
                       .arg(m_serverManager->activeProfile().userId, fieldQuery);

    if (!seriesId.isEmpty())
    {
        path += QString("&SeriesId=%1").arg(seriesId);
    }

    QJsonObject response = co_await m_serverManager->activeClient()->get(path);
    co_return parseJsonArray<MediaItem>(response["Items"].toArray());
}

QString MediaService::rawImageKey(QString itemId, QString type, QString tag, int width) const
{
    const auto profile = m_serverManager->activeProfile();
    const auto version = m_invalidatedImageRequestVersions.value(buildImageCacheKey(itemId.trimmed(), type.trimmed(), -1));
    const auto quality = ConfigStore::instance()->get<QString>(ConfigKeys::ImageQuality, "high");
    if (quality == "low") width /= 2;
    else if (quality == "medium") width = width * 3 / 4;
    else if (quality == "original") width = 0;
    return buildDecodedImageCacheKey(profile, itemId.trimmed(), type.trimmed(), tag, -1,
                                     bucketImageWidth(width), version) + QStringLiteral("|original-format");
}

QCoro::Task<DownloadedImageData> MediaService::fetchImageData(QString itemId, QString imageType,
    QString imageTag, int maxWidth, ImageRequestPriority priority, QObject* requestContext, ImageFetchPolicy policy)
{
    QPointer<MediaService> guard(this);
    const QString key = rawImageKey(itemId, imageType, imageTag, maxWidth);
    DownloadedImageData asset;
    asset.identity = key;
    if (policy != ImageFetchPolicy::NetworkOnly) {
        if (const auto* bytes = m_rawImageCache.object(key)) {
            asset.data = *bytes;
            co_return asset;
        }
    }
    ++m_rawImageRequests[key];
    const auto rawRequestCleanup = qScopeGuard([guard, key]() {
        if (guard && --guard->m_rawImageRequests[key] <= 0) guard->m_rawImageRequests.remove(key);
    });
    
    
    const QPixmap preview = co_await fetchImage(itemId, imageType, imageTag, maxWidth, -1,
                                               priority, requestContext, policy);
    if (!guard) co_return asset;
    asset.preview = preview.toImage();
    if (const auto* bytes = guard->m_rawImageCache.object(key)) asset.data = *bytes;
    co_return asset;
}

QCoro::Task<QPixmap> MediaService::fetchImage(QString itemId,
                                              QString imageType,
                                              QString imageTag,
                                              int maxWidth, int imageIndex,
                                              ImageRequestPriority priority,
                                              QObject *requestContext,
                                              ImageFetchPolicy fetchPolicy)
{
    ServerProfile profile = m_serverManager->activeProfile();
    if (!profile.isValid())
    {
        qWarning() << "[MediaService] fetchImage skipped: invalid active profile"
                   << "| itemId=" << itemId
                   << "| imageType=" << imageType;
        co_return QPixmap();
    }
    const bool hasRequestContext = requestContext != nullptr;
    QPointer<QObject> requestContextGuard(requestContext);

    
    QString quality = ConfigStore::instance()->get<QString>(ConfigKeys::ImageQuality, "high");
    int effectiveMaxWidth = maxWidth;
    if (quality == "low")
        effectiveMaxWidth = maxWidth / 2;
    else if (quality == "medium")
        effectiveMaxWidth = maxWidth * 3 / 4;
    else if (quality == "original")
        effectiveMaxWidth = 0; 
    effectiveMaxWidth = bucketImageWidth(effectiveMaxWidth);

    const QString trimmedItemId = itemId.trimmed();
    const QString trimmedImageType = imageType.trimmed();
    const QString imagePath =
        buildItemImagePath(trimmedItemId, trimmedImageType, imageIndex);
    const QString imageCacheKey =
        buildImageCacheKey(trimmedItemId, trimmedImageType, imageIndex);
    const quint64 cacheVersion =
        m_invalidatedImageRequestVersions.value(imageCacheKey, 0);
    const QString decodedCacheKey = buildDecodedImageCacheKey(
        profile, trimmedItemId, trimmedImageType, imageTag, imageIndex,
        effectiveMaxWidth, cacheVersion);
    const QString rawKey = rawImageKey(itemId, imageType, imageTag, maxWidth);
    const bool networkOnly = fetchPolicy == ImageFetchPolicy::NetworkOnly;

    if (!networkOnly)
    {
        if (QImage *cached = m_rawImageRequests.contains(rawKey) ? nullptr : m_decodedImageCache.object(decodedCacheKey))
        {
            
            
            
            const QImage cachedImage = *cached;
            QPixmap cachedPixmap = QPixmap::fromImage(cachedImage);
            qDebug() << "[MediaService] decoded image cache hit"
                     << "| itemId=" << trimmedItemId
                     << "| imageType=" << trimmedImageType
                     << "| maxWidth=" << effectiveMaxWidth
                     << "| imageSize=" << cachedImage.size()
                     << "| pixmapNull=" << cachedPixmap.isNull();
            if (!cachedPixmap.isNull())
            {
                co_return std::move(cachedPixmap);
            }

            
            
            
            qWarning() << "[MediaService] removing unusable decoded image "
                          "cache entry"
                       << "| itemId=" << trimmedItemId
                       << "| imageType=" << trimmedImageType
                       << "| imageSize=" << cachedImage.size();
            m_decodedImageCache.remove(decodedCacheKey);
        }
    }

    QPointer<MediaService> serviceGuard(this);
    
    
    
    
    
    const bool shareInFlightRequest =
        !networkOnly && !hasRequestContext;
    const auto inFlightIt = shareInFlightRequest
                                ? m_inFlightImageRequests.constFind(decodedCacheKey)
                                : m_inFlightImageRequests.constEnd();
    if (shareInFlightRequest && inFlightIt != m_inFlightImageRequests.constEnd())
    {
        const InFlightImageRequest sharedRequest = inFlightIt.value();
        if (!sharedRequest.future.isCanceled())
        {
            try
            {
                QFuture<QImage> inFlightFuture = sharedRequest.future;
                const QImage sharedImage = co_await inFlightFuture;
                if (!serviceGuard)
                {
                    co_return QPixmap();
                }

                QPixmap sharedPixmap;
                if (!inFlightFuture.isCanceled() && !sharedImage.isNull())
                {
                    sharedPixmap = QPixmap::fromImage(sharedImage);
                }
                if (!sharedPixmap.isNull())
                {
                    qDebug() << "[MediaService] reused in-flight image request"
                             << "| itemId=" << trimmedItemId
                             << "| imageType=" << trimmedImageType
                             << "| requestId=" << sharedRequest.requestId
                             << "| imageSize=" << sharedImage.size();
                    co_return std::move(sharedPixmap);
                }

                qWarning() << "[MediaService] joined image request became "
                              "cancelled or empty; starting a replacement"
                           << "| itemId=" << trimmedItemId
                           << "| imageType=" << trimmedImageType
                           << "| requestId=" << sharedRequest.requestId;
            }
            catch (...)
            {
                if (!serviceGuard)
                {
                    co_return QPixmap();
                }
                qWarning() << "[MediaService] in-flight image request was "
                              "cancelled; starting a replacement"
                           << "| itemId=" << trimmedItemId
                           << "| imageType=" << trimmedImageType
                           << "| requestId=" << sharedRequest.requestId;
            }
        }

        removeInFlightImageRequest(decodedCacheKey,
                                   sharedRequest.requestId);
    }

    if (hasRequestContext && !requestContextGuard)
    {
        qDebug() << "[MediaService] fetchImage cancelled before scheduling"
                 << "| itemId=" << trimmedItemId
                 << "| imageType=" << trimmedImageType;
        co_return QPixmap();
    }

    QPromise<QImage> sharedPromise;
    sharedPromise.start();
    QFuture<QImage> sharedFuture = sharedPromise.future();
    const quint64 inFlightRequestId = ++m_nextInFlightImageRequestId;
    if (shareInFlightRequest)
    {
        m_inFlightImageRequests.insert(
            decodedCacheKey,
            InFlightImageRequest {inFlightRequestId, sharedFuture});
    }
    auto inFlightCleanup = qScopeGuard(
        [serviceGuard, decodedCacheKey, inFlightRequestId,
         shareInFlightRequest]()
        {
            if (serviceGuard && shareInFlightRequest)
            {
                serviceGuard->removeInFlightImageRequest(
                    decodedCacheKey, inFlightRequestId);
            }
        });
    const quint64 memoryCacheGeneration = m_imageCacheGeneration;

    quint64 networkSlotRequestId = 0;
    bool networkSlotAcquired = true;
    
    
    
    
    if (!networkOnly && !hasRequestContext)
    {
        QFuture<bool> networkSlotFuture = acquireImageNetworkSlot(
            priority, requestContextGuard, hasRequestContext,
            &networkSlotRequestId);
        networkSlotAcquired = co_await networkSlotFuture;
    }
    auto networkSlotCleanup = qScopeGuard(
        [serviceGuard, networkSlotRequestId]()
        {
            if (serviceGuard && networkSlotRequestId > 0)
            {
                serviceGuard->releaseImageNetworkSlot(
                    networkSlotRequestId);
            }
        });
    if (!serviceGuard || !networkSlotAcquired)
    {
        if (serviceGuard)
        {
            qDebug() << "[MediaService] fetchImage cancelled by global scheduler"
                     << "| itemId=" << trimmedItemId
                     << "| imageType=" << trimmedImageType
                     << "| requestId=" << networkSlotRequestId
                     << "| contextAlive=" << bool(requestContextGuard);
        }
        sharedPromise.addResult(QImage());
        sharedPromise.finish();
        co_return QPixmap();
    }

    if (hasRequestContext && !requestContextGuard)
    {
        qDebug() << "[MediaService] fetchImage cancelled after scheduling"
                 << "| itemId=" << trimmedItemId
                 << "| imageType=" << trimmedImageType
                 << "| requestId=" << networkSlotRequestId;
        sharedPromise.addResult(QImage());
        sharedPromise.finish();
        co_return QPixmap();
    }

    QString urlStr;
    if (effectiveMaxWidth > 0)
    {
        if (!imageTag.isEmpty())
        {
            urlStr = QString("%1%2?tag=%3&maxWidth=%4&api_key=%5")
                         .arg(profile.url, imagePath, imageTag)
                         .arg(effectiveMaxWidth)
                         .arg(profile.accessToken);
        }
        else
        {
            urlStr = QString("%1%2?maxWidth=%3&api_key=%4")
                         .arg(profile.url, imagePath)
                         .arg(effectiveMaxWidth)
                         .arg(profile.accessToken);
        }
    }
    else
    {
        
        if (!imageTag.isEmpty())
        {
            urlStr = QString("%1%2?tag=%3&api_key=%4")
                         .arg(profile.url, imagePath, imageTag,
                              profile.accessToken);
        }
        else
        {
            urlStr = QString("%1%2?api_key=%3")
                         .arg(profile.url, imagePath, profile.accessToken);
        }
    }

    if (cacheVersion > 0)
    {
        urlStr += QStringLiteral("&qemby_image_rev=%1").arg(cacheVersion);
        qDebug() << "[MediaService] fetchImage using invalidated cache version"
                 << "| itemId=" << trimmedItemId
                 << "| imageType=" << trimmedImageType
                 << "| imageIndex=" << imageIndex
                 << "| version=" << cacheVersion;
    }
    if (networkOnly)
    {
        
        
        
        urlStr += QStringLiteral("&qemby_network_only=%1_%2")
                      .arg(QDateTime::currentMSecsSinceEpoch())
                      .arg(inFlightRequestId);
        qDebug() << "[MediaService] network-only image request"
                 << "| itemId=" << trimmedItemId
                 << "| imageType=" << trimmedImageType
                 << "| maxWidth=" << effectiveMaxWidth;
    }

    
    
    urlStr += QStringLiteral("&format=original");
    QNetworkRequest request((QUrl(urlStr)));
    const NetworkRequestOptions requestOptions =
        buildImageRequestOptions(profile, request.url());
    NetworkManager::applyRequestOptions(request, requestOptions);
    request.setAttribute(
        QNetworkRequest::CacheLoadControlAttribute,
        networkOnly
            ? QNetworkRequest::AlwaysNetwork
            : (cacheVersion > 0 ? QNetworkRequest::PreferNetwork
                                : QNetworkRequest::PreferCache));
    if (networkOnly)
    {
        request.setAttribute(QNetworkRequest::CacheSaveControlAttribute,
                             false);
    }
    request.setAttribute(QNetworkRequest::Http2AllowedAttribute, true);
    request.setTransferTimeout(kImageTransferTimeoutMs);
    switch (priority)
    {
    case ImageRequestPriority::High:
        request.setPriority(QNetworkRequest::HighPriority);
        break;
    case ImageRequestPriority::Low:
        request.setPriority(QNetworkRequest::LowPriority);
        break;
    case ImageRequestPriority::Normal:
        request.setPriority(QNetworkRequest::NormalPriority);
        break;
    }

    QElapsedTimer totalTimer;
    totalTimer.start();
    QElapsedTimer networkTimer;
    networkTimer.start();
    QNetworkReply *reply = m_imageManager->get(request);
    QPointer<QNetworkReply> replyGuard(reply);
    if (requestContextGuard)
    {
        QObject::connect(
            requestContextGuard.data(), &QObject::destroyed, reply,
            [replyGuard]()
            {
                if (replyGuard && !replyGuard->isFinished())
                {
                    replyGuard->abort();
                }
            });
    }
    auto replyCleanup = qScopeGuard(
        [replyGuard]()
        {
            if (!replyGuard)
            {
                return;
            }
            if (!replyGuard->isFinished())
            {
                replyGuard->abort();
            }
            replyGuard->deleteLater();
        });
    NetworkManager::attachReplyHandlers(reply, requestOptions,
                                        QStringLiteral("GET_IMAGE"));
    co_await reply;
    if (!serviceGuard || !replyGuard)
    {
        sharedPromise.addResult(QImage());
        sharedPromise.finish();
        co_return QPixmap();
    }
    const qint64 networkElapsedMs = networkTimer.elapsed();
    const bool loadedFromDiskCache =
        reply->attribute(QNetworkRequest::SourceIsFromCacheAttribute).toBool();

    QPixmap result;
    QImage decodedImage;
    qint64 decodeElapsedMs = 0;
    int imageBytes = 0;
    if (reply->error() == QNetworkReply::NoError)
    {
        QByteArray data = reply->readAll();
        if (imageIndex == -1 && data.size() <= 32 * 1024 * 1024 &&
            memoryCacheGeneration == m_imageCacheGeneration)
            m_rawImageCache.insert(rawKey, new QByteArray(data), qMax(1, int(data.size() / 1024)));
        imageBytes = data.size();
        
        
        
        
        QElapsedTimer decodeTimer;
        decodeTimer.start();
        auto future = QtConcurrent::run(
            [data = std::move(data)]() mutable
            {
                QImage decoded;
                decoded.loadFromData(data);
                return decoded;
            });
        decodedImage = co_await future;
        decodeElapsedMs = decodeTimer.elapsed();
        if (!decodedImage.isNull())
        {
            result = QPixmap::fromImage(decodedImage);
        }
        else
        {
            qWarning() << "[MediaService] fetchImage returned invalid image"
                       << "| itemId=" << trimmedItemId
                       << "| imageType=" << trimmedImageType
                       << "| imageIndex=" << imageIndex
                       << "| bytes=" << imageBytes
                       << "| fromDiskCache=" << loadedFromDiskCache;
            
            
            
            
            if (m_imageManager && m_imageManager->cache())
            {
                m_imageManager->cache()->remove(request.url());
            }
        }
    }
    else
    {
        const int httpStatus =
            reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        qWarning() << "[MediaService] fetchImage failed"
                   << "| itemId=" << trimmedItemId
                   << "| imageType=" << trimmedImageType
                   << "| imageIndex=" << imageIndex
                   << "| url=" << request.url().toString(QUrl::RemoveQuery)
                   << "| error="
                   << NetworkManager::buildReplyErrorMessage(reply, httpStatus);
    }

    if (!serviceGuard)
    {
        sharedPromise.addResult(decodedImage);
        sharedPromise.finish();
        co_return result;
    }

    if (!networkOnly && !result.isNull() && !decodedImage.isNull() &&
        memoryCacheGeneration == m_imageCacheGeneration)
    {
        m_decodedImageCache.insert(
            decodedCacheKey, new QImage(decodedImage),
            decodedImageCostKb(decodedImage));
    }

    sharedPromise.addResult(decodedImage);
    sharedPromise.finish();
    if (shareInFlightRequest)
    {
        removeInFlightImageRequest(decodedCacheKey, inFlightRequestId);
    }

    const qint64 totalElapsedMs = totalTimer.elapsed();
    if (!result.isNull())
    {
        qDebug() << "[MediaService] image request completed"
                 << "| itemId=" << trimmedItemId
                 << "| imageType=" << trimmedImageType
                 << "| maxWidth=" << effectiveMaxWidth
                 << "| bytes=" << imageBytes
                 << "| fromDiskCache=" << loadedFromDiskCache
                 << "| totalMs=" << totalElapsedMs;
    }
    if (totalElapsedMs >= kSlowImageRequestThresholdMs)
    {
        qWarning() << "[MediaService] slow image request"
                   << "| itemId=" << trimmedItemId
                   << "| imageType=" << trimmedImageType
                   << "| imageIndex=" << imageIndex
                   << "| maxWidth=" << effectiveMaxWidth
                   << "| bytes=" << imageBytes
                   << "| fromDiskCache=" << loadedFromDiskCache
                   << "| networkMs=" << networkElapsedMs
                   << "| decodeMs=" << decodeElapsedMs
                   << "| totalMs=" << totalElapsedMs;
    }

    co_return result;
}

void MediaService::invalidateImageCache(QString itemId, QString imageType,
                                        int imageIndex)
{
    itemId = itemId.trimmed();
    imageType = imageType.trimmed();
    if (itemId.isEmpty() || imageType.isEmpty())
    {
        qWarning() << "[MediaService] invalidateImageCache skipped"
                   << "| itemId=" << itemId
                   << "| imageType=" << imageType
                   << "| imageIndex=" << imageIndex;
        return;
    }

    const quint64 nextVersion = ++m_nextImageRequestVersion;
    Q_EMIT imageInvalidated(itemId);
    m_invalidatedImageRequestVersions.insert(
        buildImageCacheKey(itemId, imageType, imageIndex), nextVersion);
    if (imageIndex >= 0)
    {
        m_invalidatedImageRequestVersions.insert(
            buildImageCacheKey(itemId, imageType, -1), nextVersion);
    }

    qDebug() << "[MediaService] invalidateImageCache"
             << "| itemId=" << itemId
             << "| imageType=" << imageType
             << "| imageIndex=" << imageIndex
             << "| version=" << nextVersion;
}

void MediaService::clearImageCaches()
{
    const int decodedEntries = m_decodedImageCache.size();
    const int inFlightEntries = m_inFlightImageRequests.size();
    ++m_imageCacheGeneration;
    m_decodedImageCache.clear();
    m_rawImageCache.clear();
    m_inFlightImageRequests.clear();
    const QList<PendingImageNetworkSlot> pendingSlots =
        std::exchange(m_pendingImageNetworkSlots, {});
    for (const PendingImageNetworkSlot &slot : pendingSlots)
    {
        if (slot.promise)
        {
            slot.promise->addResult(false);
            slot.promise->finish();
        }
    }
    if (m_imageManager && m_imageManager->cache())
    {
        m_imageManager->cache()->clear();
    }

    qDebug() << "[MediaService] image caches cleared"
             << "| decodedEntries=" << decodedEntries
             << "| detachedInFlight=" << inFlightEntries;
}

void MediaService::removeInFlightImageRequest(const QString &cacheKey,
                                              quint64 requestId)
{
    const auto it = m_inFlightImageRequests.find(cacheKey);
    if (it == m_inFlightImageRequests.end() ||
        it->requestId != requestId)
    {
        return;
    }
    m_inFlightImageRequests.erase(it);
}

QFuture<bool> MediaService::acquireImageNetworkSlot(
    ImageRequestPriority priority,
    QPointer<QObject> requestContext,
    bool hasRequestContext,
    quint64 *outRequestId)
{
    auto promise = QSharedPointer<QPromise<bool>>::create();
    promise->start();
    QFuture<bool> future = promise->future();

    if (outRequestId)
    {
        *outRequestId = 0;
    }

    if (hasRequestContext && !requestContext)
    {
        promise->addResult(false);
        promise->finish();
        return future;
    }

    const quint64 slotRequestId = ++m_nextImageNetworkSlotRequestId;
    if (outRequestId)
    {
        *outRequestId = slotRequestId;
    }
    PendingImageNetworkSlot slot;
    slot.requestId = slotRequestId;
    slot.priority = priority;
    slot.hasRequestContext = hasRequestContext;
    slot.requestContext = requestContext;
    slot.promise = promise;
    m_pendingImageNetworkSlots.append(std::move(slot));

    if (requestContext)
    {
        QObject::connect(
            requestContext.data(), &QObject::destroyed, this,
            [this, slotRequestId]()
            {
                releaseImageNetworkSlot(slotRequestId);
            });
    }

    const bool hadToWait =
        m_activeImageNetworkRequests >= kMaxGlobalImageNetworkRequests;
    dispatchPendingImageNetworkSlots();

    if (hadToWait)
    {
        qDebug() << "[MediaService] image request queued by global scheduler"
                 << "| requestId=" << slotRequestId
                 << "| priority=" << static_cast<int>(priority)
                 << "| active=" << m_activeImageNetworkRequests
                 << "| pending=" << m_pendingImageNetworkSlots.size();
    }

    return future;
}

void MediaService::releaseImageNetworkSlot(quint64 requestId)
{
    for (int i = 0; i < m_pendingImageNetworkSlots.size(); ++i)
    {
        if (m_pendingImageNetworkSlots.at(i).requestId != requestId)
        {
            continue;
        }

        const PendingImageNetworkSlot slot =
            m_pendingImageNetworkSlots.takeAt(i);
        if (slot.promise)
        {
            slot.promise->addResult(false);
            slot.promise->finish();
        }

        qDebug() << "[MediaService] cancelled pending image request"
                 << "| requestId=" << requestId
                 << "| active=" << m_activeImageNetworkRequests
                 << "| pending=" << m_pendingImageNetworkSlots.size();
        dispatchPendingImageNetworkSlots();
        return;
    }

    if (!m_grantedImageNetworkSlots.remove(requestId))
    {
        return;
    }
    m_activeImageNetworkRequests =
        qMax(0, m_activeImageNetworkRequests - 1);
    dispatchPendingImageNetworkSlots();
}

void MediaService::dispatchPendingImageNetworkSlots()
{
    if (m_dispatchingImageNetworkSlots)
    {
        return;
    }

    m_dispatchingImageNetworkSlots = true;
    auto dispatchGuard = qScopeGuard(
        [this]()
        {
            m_dispatchingImageNetworkSlots = false;
        });

    while (m_activeImageNetworkRequests < kMaxGlobalImageNetworkRequests &&
           !m_pendingImageNetworkSlots.isEmpty())
    {
        int selectedIndex = -1;
        int selectedRank = 3;

        for (int i = 0; i < m_pendingImageNetworkSlots.size(); ++i)
        {
            const PendingImageNetworkSlot &candidate =
                m_pendingImageNetworkSlots.at(i);
            if (candidate.hasRequestContext && !candidate.requestContext)
            {
                continue;
            }

            int rank = 1;
            switch (candidate.priority)
            {
            case ImageRequestPriority::High:
                rank = 0;
                break;
            case ImageRequestPriority::Normal:
                rank = 1;
                break;
            case ImageRequestPriority::Low:
                rank = 2;
                break;
            }

            if (rank < selectedRank)
            {
                selectedRank = rank;
                selectedIndex = i;
                if (rank == 0)
                {
                    break;
                }
            }
        }

        if (selectedIndex < 0)
        {
            const QList<PendingImageNetworkSlot> cancelledSlots =
                std::exchange(m_pendingImageNetworkSlots, {});
            for (const PendingImageNetworkSlot &slot : cancelledSlots)
            {
                if (slot.promise)
                {
                    slot.promise->addResult(false);
                    slot.promise->finish();
                }
            }
            return;
        }

        PendingImageNetworkSlot slot =
            m_pendingImageNetworkSlots.takeAt(selectedIndex);
        ++m_activeImageNetworkRequests;
        m_grantedImageNetworkSlots.insert(slot.requestId);
        if (slot.promise)
        {
            slot.promise->addResult(true);
            slot.promise->finish();
        }
    }
}

QCoro::Task<QPixmap> MediaService::fetchImageByUrl(QString imageUrl)
{
    try
    {
        const DownloadedImageData downloadedImage =
            co_await downloadImageByUrl(std::move(imageUrl));

        
        
        
        
        auto future = QtConcurrent::run(
            [data = downloadedImage.data]() mutable
            {
                QImage decoded;
                decoded.loadFromData(data);
                return decoded;
            });
        QImage image = co_await future;
        if (image.isNull())
        {
            qWarning() << "[MediaService] fetchImageByUrl returned invalid image"
                       << "| bytes=" << downloadedImage.data.size();
            co_return QPixmap();
        }

        co_return QPixmap::fromImage(std::move(image));
    }
    catch (const std::exception &e)
    {
        qWarning() << "[MediaService] fetchImageByUrl failed"
                   << "| error=" << e.what();
        co_return QPixmap();
    }
}

QCoro::Task<DownloadedImageData> MediaService::downloadImageByUrl(QString imageUrl)
{
    const ResolvedImageRequest resolvedRequest =
        resolveImageRequest(m_serverManager, imageUrl);
    if (!resolvedRequest.isValid())
    {
        qWarning() << "[MediaService] downloadImageByUrl skipped invalid url"
                   << "| imageUrl=" << imageUrl;
        throw std::runtime_error(tr("Invalid image URL").toStdString());
    }

    QNetworkRequest request(resolvedRequest.url);
    const ServerProfile profile =
        m_serverManager ? m_serverManager->activeProfile() : ServerProfile{};
    const NetworkRequestOptions requestOptions =
        buildImageRequestOptions(profile, resolvedRequest.url);
    NetworkManager::applyRequestOptions(request, requestOptions);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute,
                         QNetworkRequest::PreferCache);
    request.setAttribute(QNetworkRequest::Http2AllowedAttribute, true);
    request.setTransferTimeout(kImageTransferTimeoutMs);

    qDebug() << "[MediaService] downloadImageByUrl"
             << "| url=" << resolvedRequest.url.toString(QUrl::RemoveQuery);

    QNetworkReply *reply = m_imageManager->get(request);
    NetworkManager::attachReplyHandlers(reply, requestOptions,
                                        QStringLiteral("GET_IMAGE_URL"));
    co_await reply;

    if (reply->error() != QNetworkReply::NoError)
    {
        const int httpStatus =
            reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString errorString =
            NetworkManager::buildReplyErrorMessage(reply, httpStatus).trimmed();
        qWarning() << "[MediaService] downloadImageByUrl failed"
                   << "| url=" << resolvedRequest.url.toString(QUrl::RemoveQuery)
                   << "| error=" << errorString;
        reply->deleteLater();
        throw std::runtime_error(errorString.toStdString());
    }

    DownloadedImageData result;
    result.data = reply->readAll();
    result.mimeType =
        sanitizeMimeType(reply->header(QNetworkRequest::ContentTypeHeader).toString());
    reply->deleteLater();

    if (!result.mimeType.startsWith(QStringLiteral("image/")))
    {
        result.mimeType = detectImageMimeType(result.data);
    }

    if (result.data.isEmpty() ||
        !result.mimeType.startsWith(QStringLiteral("image/")))
    {
        qWarning() << "[MediaService] downloadImageByUrl returned invalid image"
                   << "| url=" << resolvedRequest.url.toString(QUrl::RemoveQuery)
                   << "| bytes=" << result.data.size()
                   << "| mimeType=" << result.mimeType;
        throw std::runtime_error(
            tr("Downloaded data is not a valid image").toStdString());
    }

    co_return result;
}

QCoro::Task<MediaQueryPage> MediaService::fetchItemPage(
    QString basePath, int startIndex, int limit, QString context, QPointer<QObject> requestContext)
{
    ensureValidProfile();

    QString path = basePath;
    if (startIndex > 0)
    {
        path += QStringLiteral("&StartIndex=%1").arg(startIndex);
    }
    if (limit > 0)
    {
        path += QStringLiteral("&Limit=%1").arg(limit);
    }

    QElapsedTimer timer;
    timer.start();
    QJsonObject response = co_await m_serverManager->activeClient()->get(path, requestContext);
    const qint64 responseMs = timer.elapsed();
    const MediaQueryPage page = parseMediaQueryPage(response, startIndex, limit);

    qDebug() << "[MediaService] paged fetch page"
             << "| responseMs=" << responseMs << "| parseMs=" << timer.elapsed() - responseMs
             << "| context=" << context
             << "| startIndex=" << startIndex
             << "| limit=" << limit
             << "| returned=" << page.items.size()
             << "| total=" << page.totalRecordCount;
    co_return page;
}

QCoro::Task<QList<MediaItem>> MediaService::fetchPagedItemList(
    QString basePath, int requestedLimit, QString context, bool deduplicateItems)
{
    ensureValidProfile();
    QPointer<MediaService> guard(this);
    const auto profile = m_serverManager->activeProfile();

    QList<MediaItem> rawItems;
    int requestCount = 0;
    const int normalizedLimit = qMax(0, requestedLimit);
    int totalRecordCount = 0;
    int pageSize = 0;

    if (normalizedLimit > 0)
    {
        const MediaQueryPage initialPage =
            co_await fetchItemPage(basePath, 0, normalizedLimit, context);
        if (!guard || guard->m_serverManager->activeProfile().id != profile.id ||
            guard->m_serverManager->activeProfile().userId != profile.userId)
            co_return QList<MediaItem>{};
        ++requestCount;
        rawItems = initialPage.items;
        totalRecordCount =
            qMin(normalizedLimit,
                 qMax(initialPage.totalRecordCount, rawItems.size()));
        pageSize = initialPage.items.size();
    }
    else
    {
        const MediaQueryPage unboundedPage =
            co_await fetchItemPage(basePath, 0, 0, context);
        if (!guard || guard->m_serverManager->activeProfile().id != profile.id ||
            guard->m_serverManager->activeProfile().userId != profile.userId)
            co_return QList<MediaItem>{};
        ++requestCount;
        rawItems = unboundedPage.items;
        totalRecordCount =
            qMax(unboundedPage.totalRecordCount, rawItems.size());

        qDebug() << "[MediaService] unbounded fetch complete"
                 << "| context=" << context
                 << "| returned=" << rawItems.size()
                 << "| total=" << totalRecordCount;
    }

    QSet<QString> pageFingerprints;
    const QString initialFingerprint = mediaPageFingerprint(rawItems);
    if (!initialFingerprint.isEmpty())
    {
        pageFingerprints.insert(initialFingerprint);
    }

    if (normalizedLimit > 0 && rawItems.size() < totalRecordCount &&
        pageSize > 0)
    {
        qDebug() << "[MediaService] paged fetch server-side page cap detected"
                 << "| context=" << context
                 << "| pageSize=" << pageSize
                 << "| loaded=" << rawItems.size()
                 << "| total=" << totalRecordCount;

        while (rawItems.size() < totalRecordCount)
        {
            const int startIndex = rawItems.size();
            const int remainingCount = totalRecordCount - startIndex;
            const int pageLimit = qMin(pageSize, remainingCount);
            if (pageLimit <= 0)
            {
                break;
            }

            const MediaQueryPage page =
                co_await fetchItemPage(basePath, startIndex, pageLimit, context);
        if (!guard || guard->m_serverManager->activeProfile().id != profile.id ||
            guard->m_serverManager->activeProfile().userId != profile.userId)
            co_return QList<MediaItem>{};
            ++requestCount;
            if (page.items.isEmpty())
            {
                qWarning() << "[MediaService] paged fetch returned empty page"
                           << "| context=" << context
                           << "| startIndex=" << startIndex
                           << "| limit=" << pageLimit
                           << "| total=" << totalRecordCount;
                break;
            }

            const QString fingerprint = mediaPageFingerprint(page.items);
            if (!fingerprint.isEmpty())
            {
                if (pageFingerprints.contains(fingerprint))
                {
                    qWarning()
                        << "[MediaService] paged fetch repeated page detected"
                        << "| context=" << context
                        << "| startIndex=" << startIndex
                        << "| limit=" << pageLimit
                        << "| returned=" << page.items.size();
                    break;
                }
                pageFingerprints.insert(fingerprint);
            }

            rawItems.append(page.items);
            totalRecordCount =
                normalizedLimit > 0
                    ? qMin(normalizedLimit,
                           qMax(totalRecordCount, page.totalRecordCount))
                    : qMax(totalRecordCount, page.totalRecordCount);
        }
    }
    else if (normalizedLimit > 0 && rawItems.size() < totalRecordCount)
    {
        qWarning() << "[MediaService] paged fetch cannot continue"
                   << "| context=" << context
                   << "| loaded=" << rawItems.size()
                   << "| total=" << totalRecordCount
                   << "| pageSize=" << pageSize;
    }

    QList<MediaItem> items;
    if (deduplicateItems)
    {
        QSet<QString> itemIds;
        for (const MediaItem &item : std::as_const(rawItems))
        {
            const QString id = item.id.trimmed();
            if (!id.isEmpty())
            {
                if (itemIds.contains(id))
                {
                    continue;
                }
                itemIds.insert(id);
            }
            items.append(item);
        }
    }
    else
    {
        items = std::move(rawItems);
    }

    if (normalizedLimit > 0 && items.size() > normalizedLimit)
    {
        items = items.mid(0, normalizedLimit);
    }

    qDebug() << "[MediaService] paged fetch complete"
             << "| context=" << context
             << "| requestedLimit=" << requestedLimit
             << "| returned=" << items.size()
             << "| total=" << totalRecordCount
             << "| requests=" << requestCount;
    co_return items;
}

QCoro::Task<QList<MediaItem>> MediaService::getResumeItems(int limit, QString sortBy, QString sortOrder,
                                                           bool includePlayback)
{
    ensureValidProfile();
    const QString fieldQuery = appendMediaCardTooltipFields(
        QStringLiteral("ProductionYear,RecursiveItemCount,CanDownload"), includePlayback);
    QString path = QString("/Users/%1/Items/"
                           "Resume?Recursive=true&Fields=%2&MediaTypes=Video"
                           "&EnableImageTypes=Primary,Backdrop,Thumb"
                           "&ImageTypeLimit=1")
                       .arg(m_serverManager->activeProfile().userId, fieldQuery);
    if (!sortBy.isEmpty())
        path += QString("&SortBy=%1").arg(sortBy);
    if (!sortOrder.isEmpty())
        path += QString("&SortOrder=%1").arg(sortOrder);

    co_return co_await fetchPagedItemList(
        path, limit, QStringLiteral("resume"));
}

QCoro::Task<QList<MediaItem>> MediaService::getFeaturedCandidates()
{
    ensureValidProfile();
    QPointer<ServerManager> manager(m_serverManager);
    QPointer<ApiClient> client(manager->activeClient());
    if (!client) throw std::runtime_error("No active client for featured candidates");
    const ServerProfile profile = manager->activeProfile();
    const int perTypeLimit = 50;
    
    
    
    const QString fields = QString::fromLatin1(kFeaturedMetadataFields);
    QPointer<MediaService> guard(this);
    QList<MediaItem> items;
    QSet<QString> seen;
    const QStringList itemTypes {QStringLiteral("Movie"), QStringLiteral("Series")};
    
    for (const QString itemType : itemTypes) {
        const QString path = QStringLiteral(
            "/Users/%1/Items?Recursive=true&IncludeItemTypes=%2"
            "&ImageTypes=Backdrop&EnableImages=true&EnableImageTypes=Backdrop,Primary,Thumb,Logo"
            "&EnableUserData=true&ImageTypeLimit=1&Fields=%3"
            "&SortBy=DateCreated&SortOrder=Descending&Limit=%4")
            .arg(profile.userId, itemType, fields).arg(perTypeLimit);
        qDebug() << "[MediaService] Featured candidate query"
                 << "| serverType=" << (profile.type == ServerProfile::Jellyfin ? "Jellyfin" : "Emby")
                 << "| type=" << itemType << "| limit=" << perTypeLimit
                 << "| imageFilter=Backdrop | sort=DateCreated | userData=true | fields=" << fields;
        const QJsonObject response = co_await client->get(path);
        if (!guard || !manager || !client || manager->activeClient() != client.data()) {
            qDebug() << "[MediaService] Discarding featured candidates after client change";
            throw std::runtime_error("Featured candidate request context expired");
        }
        const ServerProfile activeProfile = manager->activeProfile();
        if (activeProfile.id != profile.id || activeProfile.userId != profile.userId) {
            qDebug() << "[MediaService] Discarding featured candidates from an inactive session";
            throw std::runtime_error("Featured candidate request context expired");
        }

        if (!response.value("Items").isArray())
            throw std::runtime_error("Invalid featured candidate response");
        const QJsonArray candidates = response.value("Items").toArray();
        int accepted = 0;
        int unplayed = 0;
        int missingPlayedState = 0;
        int missingProviderIds = 0;
        for (const QJsonValue& value : candidates) {
            const QJsonObject object = value.toObject();
            const MediaItem item = MediaItem::fromJson(object);
            
            if (item.id.isEmpty() || seen.contains(item.id) || item.type != itemType ||
                item.images.backdropTag.isEmpty()) continue;
            seen.insert(item.id);
            items.append(item);
            ++accepted;
            if (!item.userData.played) ++unplayed;
            if (!object.value("UserData").toObject().contains("Played")) ++missingPlayedState;
            if (item.providerIds.isEmpty()) ++missingProviderIds;
            if (accepted == perTypeLimit) break;
        }
        qDebug() << "[MediaService] Featured candidate response"
                 << "| type=" << itemType << "| returned=" << candidates.size()
                 << "| usable=" << accepted << "| unplayed=" << unplayed
                 << "| missingPlayedState=" << missingPlayedState
                 << "| missingProviderIds=" << missingProviderIds;
    }
    co_return items;
}

QCoro::Task<QList<MediaItem>> MediaService::getFeaturedItemsByIds(QStringList itemIds)
{
    return getItemsByIds(std::move(itemIds), QString::fromLatin1(kFeaturedMetadataFields));
}

QCoro::Task<MediaItem> MediaService::getFeaturedItemMetadata(MediaItem item)
{
    if (item.id.isEmpty()) co_return MediaItem{};
    QStringList missingFields;
    if (item.overview.trimmed().isEmpty()) missingFields.append(QStringLiteral("Overview"));
    if (item.premiereDate.trimmed().isEmpty()) missingFields.append(QStringLiteral("PremiereDate"));
    if (item.productionYear <= 0) missingFields.append(QStringLiteral("ProductionYear"));
    if (item.communityRating <= 0) missingFields.append(QStringLiteral("CommunityRating"));
    if (item.genres.isEmpty()) missingFields.append(QStringLiteral("Genres"));
    
    if (missingFields.isEmpty()) co_return MediaItem{};

    ensureValidProfile();
    QPointer<MediaService> guard(this);
    QPointer<ServerManager> manager(m_serverManager);
    QPointer<ApiClient> client(manager->activeClient());
    if (!client) co_return MediaItem{};
    const ServerProfile profile = manager->activeProfile();
    const QString path = QStringLiteral("/Users/%1/Items/%2?Fields=%3")
        .arg(profile.userId, item.id, QString::fromLatin1(kFeaturedMetadataFields));
    qDebug() << "[MediaService] Featured metadata fallback request | itemId=" << item.id
             << "| type=" << item.type << "| missingFields=" << missingFields;
    const QJsonObject response = co_await client->get(path);
    if (!guard || !manager || !client || manager->activeClient() != client.data()) {
        qDebug() << "[MediaService] Discarding featured metadata after client change";
        co_return MediaItem{};
    }
    const ServerProfile activeProfile = manager->activeProfile();
    if (activeProfile.id != profile.id || activeProfile.userId != profile.userId) {
        qDebug() << "[MediaService] Discarding featured metadata from an inactive session";
        co_return MediaItem{};
    }
    const MediaItem detail = MediaItem::fromJson(response);
    if (detail.id != item.id || (!detail.type.isEmpty() && detail.type != item.type)) {
        qWarning() << "[MediaService] Featured metadata identity mismatch"
                   << "| requestedId=" << item.id << "| returnedId=" << detail.id
                   << "| expectedType=" << item.type << "| returnedType=" << detail.type;
        co_return MediaItem{};
    }
    qDebug() << "[MediaService] Featured metadata fallback response | itemId=" << item.id
             << "| hasOverview=" << response.contains("Overview")
             << "| overviewIsString=" << response.value("Overview").isString()
             << "| listOverviewChars=" << item.overview.simplified().size()
             << "| detailOverviewChars=" << detail.overview.simplified().size()
             << "| listRating=" << item.communityRating
             << "| detailRating=" << detail.communityRating
             << "| premiereDate=" << detail.premiereDate
             << "| genres=" << detail.genres.size() << "| tags=" << detail.tags.size();
    
    
    co_return detail;
}

QCoro::Task<QList<MediaItem>> MediaService::getLatestItems(int limit, QString sortBy, QString sortOrder)
{
    ensureValidProfile();
    const QString fieldQuery = appendMediaCardTooltipFields(
        QStringLiteral("ProductionYear,RecursiveItemCount,CanDownload"), false);
    QString path = QString("/Users/%1/"
                           "Items?Recursive=true&Fields=%2&IncludeItemTypes=Movie,Series")
                       .arg(m_serverManager->activeProfile().userId, fieldQuery);
    if (!sortBy.isEmpty())
        path += QString("&SortBy=%1").arg(sortBy);
    if (!sortOrder.isEmpty())
        path += QString("&SortOrder=%1").arg(sortOrder);

    co_return co_await fetchPagedItemList(
        path, limit, QStringLiteral("latest"));
}

QCoro::Task<MediaQueryPage> MediaService::getResumeItemsPage(
    QString sortBy, QString sortOrder, int startIndex, int limit)
{
    ensureValidProfile();
    const QString fieldQuery = appendMediaCardTooltipFields(
        QStringLiteral("ProductionYear,RecursiveItemCount,CanDownload"), false);
    QString path = QString("/Users/%1/Items/"
                           "Resume?Recursive=true&Fields=%2&MediaTypes=Video"
                           "&EnableImageTypes=Primary,Backdrop,Thumb"
                           "&ImageTypeLimit=1")
                       .arg(m_serverManager->activeProfile().userId, fieldQuery);
    if (!sortBy.isEmpty())
        path += QString("&SortBy=%1").arg(sortBy);
    if (!sortOrder.isEmpty())
        path += QString("&SortOrder=%1").arg(sortOrder);

    co_return co_await fetchItemPage(
        path, startIndex, limit, QStringLiteral("resume"));
}

QCoro::Task<MediaQueryPage> MediaService::getLatestItemsPage(
    QString sortBy, QString sortOrder, int startIndex, int limit)
{
    ensureValidProfile();
    const QString fieldQuery = appendMediaCardTooltipFields(
        QStringLiteral("ProductionYear,RecursiveItemCount,CanDownload"), false);
    QString path = QString("/Users/%1/"
                           "Items?Recursive=true&Fields=%2&IncludeItemTypes=Movie,Series")
                       .arg(m_serverManager->activeProfile().userId, fieldQuery);
    if (!sortBy.isEmpty())
        path += QString("&SortBy=%1").arg(sortBy);
    if (!sortOrder.isEmpty())
        path += QString("&SortOrder=%1").arg(sortOrder);

    co_return co_await fetchItemPage(
        path, startIndex, limit, QStringLiteral("latest"));
}

QCoro::Task<QList<MediaItem>> MediaService::getPlayedItems(int limit, QString sortBy, QString sortOrder)
{
    ensureValidProfile();
    const QString fieldQuery = appendMediaCardTooltipFields(
        QStringLiteral("ProductionYear,RecursiveItemCount,CanDownload"), false);
    const QString userId = m_serverManager->activeProfile().userId;
    const QString requestSortBy = sortBy;
    const QString requestSortOrder = sortOrder;
    const int queryLimit = limit > 0 ? qMax(limit * 2, 50) : 0;

    auto fetchPlayedItems =
        [this, fieldQuery, userId](QString includeItemTypes, int requestLimit,
                                   QString requestSortBy,
                                   QString requestSortOrder)
        -> QCoro::Task<QList<MediaItem>>
    {
        QString path =
            QString("/Users/%1/"
                    "Items?Recursive=true&Fields=%2&IncludeItemTypes=%3&Filters=IsPlayed")
                .arg(userId, fieldQuery, includeItemTypes);
        if (!requestSortBy.isEmpty())
            path += QString("&SortBy=%1").arg(requestSortBy);
        if (!requestSortOrder.isEmpty())
            path += QString("&SortOrder=%1").arg(requestSortOrder);

        co_return co_await fetchPagedItemList(
            path, requestLimit,
            QStringLiteral("played:%1").arg(includeItemTypes));
    };

    QList<PlayedItemEntry> entries;
    QHash<QString, int> seriesEntryIndexes;
    QHash<QString, bool> seriesCompletedCache;
    int sequence = 0;

    const auto appendEntry = [&entries, &sequence](MediaItem item)
    {
        PlayedItemEntry entry;
        entry.playedAt = mediaPlayedAt(item);
        entry.sequence = sequence++;
        entry.item = std::move(item);
        entries.append(std::move(entry));
    };

    const QList<MediaItem> movies =
        co_await fetchPlayedItems(QStringLiteral("Movie"), queryLimit,
                                  requestSortBy, requestSortOrder);
    for (MediaItem movie : movies)
    {
        appendEntry(std::move(movie));
    }

    const QList<MediaItem> directSeries =
        co_await fetchPlayedItems(QStringLiteral("Series"), queryLimit,
                                  requestSortBy, requestSortOrder);
    for (MediaItem series : directSeries)
    {
        const QString seriesId = series.id.trimmed();
        if (seriesId.isEmpty() || seriesEntryIndexes.contains(seriesId))
        {
            continue;
        }
        seriesEntryIndexes.insert(seriesId, entries.size());
        appendEntry(std::move(series));
    }

    const QList<MediaItem> episodes =
        co_await fetchPlayedItems(QStringLiteral("Episode"), queryLimit,
                                  requestSortBy, requestSortOrder);
    for (const MediaItem &episode : episodes)
    {
        const QString seriesId = episode.seriesId.trimmed();
        if (seriesId.isEmpty())
        {
            continue;
        }

        const QDateTime episodePlayedAt = mediaPlayedAt(episode);
        if (seriesEntryIndexes.contains(seriesId))
        {
            PlayedItemEntry &entry = entries[seriesEntryIndexes.value(seriesId)];
            if (!entry.playedAt.isValid() ||
                compareDateTime(entry.playedAt, episodePlayedAt) < 0)
            {
                entry.playedAt = episodePlayedAt;
                entry.item.userData.lastPlayedDate =
                    episode.userData.lastPlayedDate;
            }
            continue;
        }

        if (!seriesCompletedCache.contains(seriesId))
        {
            try
            {
                MediaItem series = co_await getItemDetail(seriesId);
                const bool seriesCompleted = series.userData.played;
                seriesCompletedCache.insert(seriesId, seriesCompleted);
                if (seriesCompleted)
                {
                    series.userData.played = true;
                    series.userData.playbackPositionTicks = 0;
                    series.userData.playedPercentage = 100.0;
                    series.userData.lastPlayedDate = episode.userData.lastPlayedDate;
                    seriesEntryIndexes.insert(seriesId, entries.size());
                    appendEntry(std::move(series));
                    continue;
                }
            }
            catch (const std::exception &e)
            {
                seriesCompletedCache.insert(seriesId, false);
                qWarning() << "[MediaService] failed to resolve played series"
                           << "| seriesId=" << seriesId
                           << "| error=" << e.what();
            }
        }
    }

    const bool descending =
        requestSortOrder.compare(QStringLiteral("Descending"),
                                 Qt::CaseInsensitive) == 0;
    std::stable_sort(entries.begin(), entries.end(),
                     [requestSortBy, descending](const PlayedItemEntry &lhs,
                                                 const PlayedItemEntry &rhs)
                     {
                         const int result =
                             comparePlayedEntries(lhs, rhs, requestSortBy);
                         if (result == 0)
                         {
                             return lhs.sequence < rhs.sequence;
                         }
                         return descending ? result > 0 : result < 0;
                     });

    QList<MediaItem> result;
    result.reserve(limit > 0 ? qMin(limit, entries.size()) : entries.size());
    for (const PlayedItemEntry &entry : std::as_const(entries))
    {
        if (limit > 0 && result.size() >= limit)
        {
            break;
        }
        result.append(entry.item);
    }

    qDebug() << "[MediaService] getPlayedItems"
             << "| limit=" << limit << "| queryLimit=" << queryLimit
             << "| sortBy=" << requestSortBy
             << "| sortOrder=" << requestSortOrder
             << "| movies=" << movies.size()
             << "| directSeries=" << directSeries.size()
             << "| episodes=" << episodes.size()
             << "| returned=" << result.size();
    co_return result;
}

QCoro::Task<MediaQueryPage> MediaService::getPlayedItemsPage(
    QString sortBy, QString sortOrder, int startIndex, int limit)
{
    ensureValidProfile();
    
    const QString types = sortBy == "DatePlayed" ? QStringLiteral("Movie,Series,Episode")
                                                 : QStringLiteral("Movie,Series");
    const QString fields = appendMediaCardTooltipFields(
        QStringLiteral("ProductionYear,RecursiveItemCount,CanDownload"), false);
    const QString path = QStringLiteral("/Users/%1/Items?Recursive=true&Filters=IsPlayed"
                                        "&IncludeItemTypes=%2&Fields=%3&SortBy=%4&SortOrder=%5")
        .arg(m_serverManager->activeProfile().userId, types, fields, sortBy, sortOrder);
    co_return co_await fetchItemPage(path, startIndex, limit, QStringLiteral("played"));
}

QCoro::Task<QList<MediaItem>> MediaService::resolveCompletedItems(QList<MediaItem> items)
{
    QStringList ids;
    QHash<QString, MediaItem> series;
    for (const auto &item : std::as_const(items)) {
        if (item.type == "Series")
            series.insert(item.id, item);
        else if (item.type == "Episode" && !item.seriesId.isEmpty())
            ids.append(item.seriesId);
    }
    ids.removeDuplicates();
    ids.removeIf([series](const QString &id) { return series.contains(id); });
    if (!ids.isEmpty()) {
        try {
            const auto resolved = co_await getItemsByIds(ids, appendMediaCardTooltipFields(
                QStringLiteral("ProductionYear,RecursiveItemCount,CanDownload"), false));
            for (const auto &item : resolved)
                if (item.type == "Series" && item.userData.played)
                    series.insert(item.id, item);
        } catch (const std::exception &) {
            qWarning() << "[MediaService] completed series lookup failed, keeping direct results"
                       << "| count=" << ids.size();
        }
    }
    
    QList<MediaItem> result;
    QSet<QString> emitted;
    for (auto &item : items) {
        if (item.type == "Episode") {
            if (!series.contains(item.seriesId) || emitted.contains(item.seriesId))
                continue;
            const QString playedAt = item.userData.lastPlayedDate;
            item = series.value(item.seriesId);
            item.userData.lastPlayedDate = playedAt;
        }
        if (emitted.contains(item.id))
            continue;
        emitted.insert(item.id);
        result.append(std::move(item));
    }
    co_return result;
}

QCoro::Task<MediaQueryPage> MediaService::getRecommendedMoviesPage(int startIndex, int limit)
{
    QPointer<MediaService> guard(this);
    const auto generation = m_recommendGeneration;
    
    if (startIndex == 0) {
        auto draw = co_await getRecommendedMovies(kDefaultRecommendFetchLimit);
        if (!guard || generation != m_recommendGeneration)
            co_return MediaQueryPage{};
        MediaQueryPage page;
        page.items = draw.mid(0, limit);
        page.limit = limit;
        page.hasTotalRecordCount = m_recommendCache.totalRecordCount >= 0;
        page.totalRecordCount = m_recommendCache.totalRecordCount;
        co_return page;
    }

    
    const int offset = qMax(0, startIndex - int(m_recommendCache.items.size()));
    const QString fields = appendMediaCardTooltipFields(
        QStringLiteral("ProductionYear,RecursiveItemCount,PrimaryImageAspectRatio,CanDownload"), false);
    const QString path = QStringLiteral("/Users/%1/Items?Recursive=true&IncludeItemTypes=Movie,Series"
                                        "&Fields=%2&SortBy=DateCreated,SortName&SortOrder=Descending"
                                        "&EnableImageTypes=Primary,Backdrop,Thumb&ImageTypeLimit=1")
        .arg(m_serverManager->activeProfile().userId, fields);
    auto page = co_await fetchItemPage(path, offset, limit, QStringLiteral("recommended"));
    if (!guard || generation != m_recommendGeneration)
        co_return MediaQueryPage{};
    if (!m_recommendPreferences && !page.items.isEmpty()) {
        WatchPreferences preferences;
        try {
            preferences = co_await getWatchPreferences();
        } catch (const std::exception &) {
            qWarning() << "[MediaService] Recommendation history unavailable";
        }
        if (!guard || generation != m_recommendGeneration)
            co_return MediaQueryPage{};
        m_recommendPreferences = QSharedPointer<WatchPreferences>::create(std::move(preferences));
    }
    if (m_recommendPreferences)
        m_recommendPreferences->orderCandidates(page.items);
    co_return page;
}

QCoro::Task<WatchPreferences> MediaService::getWatchPreferences()
{
    QPointer<MediaService> guard(this);
    const auto generation = m_recommendGeneration;
    const QString path = QStringLiteral("/Users/%1/Items?Recursive=true&IncludeItemTypes=Movie,Series,Episode"
                                        "&SortBy=DatePlayed&SortOrder=Descending&Fields=Genres,Tags"
                                        "&EnableImages=false&EnableUserData=true&EnableTotalRecordCount=false")
                             .arg(m_serverManager->activeProfile().userId);
    auto history = co_await fetchItemPage(path, 0, 60, QStringLiteral("recommendation history"));
    if (!guard || generation != guard->m_recommendGeneration) co_return WatchPreferences{};

    
    history.items.removeIf([](const MediaItem &item) {
        const auto &data = item.userData;
        return !data.played && data.playCount == 0 && data.playbackPositionTicks == 0 &&
               data.playedPercentage <= 0.0 && data.lastPlayedDate.isEmpty();
    });

    QStringList seriesIds;
    for (const MediaItem &item : std::as_const(history.items)) {
        if (item.type == QStringLiteral("Episode") && !item.seriesId.isEmpty() &&
            item.genres.isEmpty() && !seriesIds.contains(item.seriesId))
            seriesIds.append(item.seriesId);
    }
    QHash<QString, MediaItem> seriesById;
    if (!seriesIds.isEmpty()) {
        try {
            const auto series = co_await getItemsByIds(seriesIds, QStringLiteral("Genres,Tags"));
            for (const MediaItem &item : series)
                seriesById.insert(item.id, item);
        } catch (const std::exception &) {
            qWarning() << "[MediaService] Recommendation series metadata unavailable"
                       << "| requested=" << seriesIds.size();
        }
        if (!guard || generation != guard->m_recommendGeneration) co_return WatchPreferences{};
    }
    WatchPreferences preferences;
    for (const MediaItem &item : std::as_const(history.items)) {
        const auto series = seriesById.constFind(item.seriesId);
        preferences.record(item, series == seriesById.cend() ? item : series.value());
    }
    co_return preferences;
}

QCoro::Task<QList<MediaItem>> MediaService::getRecommendedMovies(int limit, const QString &sortBy,
                                                                 const QString &sortOrder)
{
    ensureValidProfile();

    QPointer<MediaService> guard(this);
    const auto generation = m_recommendGeneration;
    const QString currentServerId = m_serverManager->activeProfile().id;
    const QString currentUserId = m_serverManager->activeProfile().userId;

    
    int cacheDurationHours = ConfigStore::instance()->get<QString>(ConfigKeys::DataCacheDuration, "24").toInt();
    if (cacheDurationHours <= 0)
        cacheDurationHours = 24;

    if (!m_recommendCache.isValid(currentServerId, currentUserId, cacheDurationHours, limit))
        m_recommendCache.loadFromDisk(currentServerId, currentUserId, cacheDurationHours);
    if (m_recommendCache.isValid(currentServerId, currentUserId, cacheDurationHours, limit))
        co_return m_recommendCache.items.mid(0, limit > 0 ? limit : -1);

    
    const QString fieldQuery = appendMediaCardTooltipFields(
        QStringLiteral("ProductionYear,RecursiveItemCount,PrimaryImageAspectRatio,CanDownload"), false);
    QString path = QString("/Users/%1/Items?IncludeItemTypes=Movie,Series"
                           "&Recursive=true"
                           "&Fields=%2"
                           "&EnableImageTypes=Primary,Backdrop,Thumb"
                           "&ImageTypeLimit=1")
                       .arg(currentUserId, fieldQuery);
    const int requestLimit = kDefaultRecommendFetchLimit;
    path += "&SortBy=Random&SortOrder=Ascending";
    auto draw = co_await fetchItemPage(path, 0, requestLimit, QStringLiteral("recommended"));
    QList<MediaItem> allItems = std::move(draw.items);
    if (!guard || generation != guard->m_recommendGeneration || allItems.isEmpty())
        co_return QList<MediaItem>{};

    WatchPreferences preferences;
    try {
        preferences = co_await getWatchPreferences();
    } catch (const std::exception &) {
        qWarning() << "[MediaService] Recommendation history unavailable, using random candidates";
    }
    if (!guard || generation != guard->m_recommendGeneration) co_return QList<MediaItem>{};

    
    if (m_recommendCache.isValid(currentServerId, currentUserId, cacheDurationHours, limit))
        co_return m_recommendCache.items.mid(0, limit > 0 ? limit : -1);

    preferences.orderCandidates(allItems);
    
    m_recommendCache.items = allItems;
    m_recommendCache.fetchTime = QDateTime::currentDateTime();
    m_recommendCache.serverId = currentServerId;
    m_recommendCache.userId = currentUserId;
    m_recommendCache.requestLimit = requestLimit;
    m_recommendCache.totalRecordCount = draw.hasTotalRecordCount ? draw.totalRecordCount : -1;
    m_recommendPreferences = QSharedPointer<WatchPreferences>::create(std::move(preferences));
    m_recommendCache.saveToDisk();

    if (limit > 0 && allItems.size() > limit)
    {
        co_return allItems.mid(0, limit);
    }
    co_return allItems;
}

QCoro::Task<MediaQueryPage> MediaService::getFavoriteItemsPage(
    QString type, QString sortBy, QString sortOrder, int startIndex, int limit,
    FavoriteFields fields)
{
    ensureValidProfile();
    QString path = QStringLiteral("/Users/%1/Items?Recursive=true&Filters=IsFavorite&IncludeItemTypes=%2")
                       .arg(m_serverManager->activeProfile().userId, type);
    if (type == "Movie" || type == "Series")
    {
        path += QStringLiteral("&Fields=") + appendMediaCardTooltipFields(
            type == "Series" ? QStringLiteral("ProductionYear,RecursiveItemCount,CanDownload")
                             : QStringLiteral("ProductionYear,CanDownload"),
            fields == FavoriteFields::WithPlayback);
    }
    if (!sortBy.isEmpty())
        path += QStringLiteral("&SortBy=") + sortBy;
    if (!sortOrder.isEmpty())
        path += QStringLiteral("&SortOrder=") + sortOrder;

    co_return co_await fetchItemPage(path, startIndex, limit, QStringLiteral("favorites/") + type);
}

QCoro::Task<QList<MediaItem>> MediaService::getFavoriteMovies(
    int limit, QString sortBy, QString sortOrder)
{
    auto page = co_await getFavoriteItemsPage(QStringLiteral("Movie"), sortBy, sortOrder, 0, limit);
    co_return std::move(page.items);
}

QCoro::Task<QList<MediaItem>> MediaService::getFavoriteSeries(
    int limit, QString sortBy, QString sortOrder)
{
    auto page = co_await getFavoriteItemsPage(QStringLiteral("Series"), sortBy, sortOrder, 0, limit);
    co_return std::move(page.items);
}

QCoro::Task<QList<MediaItem>> MediaService::getFavoriteCollections(
    int limit, QString sortBy, QString sortOrder)
{
    auto page = co_await getFavoriteItemsPage(QStringLiteral("BoxSet"), sortBy, sortOrder, 0, limit);
    co_return std::move(page.items);
}

QCoro::Task<QList<MediaItem>> MediaService::getFavoritePlaylists(
    int limit, QString sortBy, QString sortOrder)
{
    auto page = co_await getFavoriteItemsPage(QStringLiteral("Playlist"), sortBy, sortOrder, 0, limit);
    co_return std::move(page.items);
}

QCoro::Task<QList<MediaItem>> MediaService::getFavoriteFolders(
    int limit, QString sortBy, QString sortOrder)
{
    auto page = co_await getFavoriteItemsPage(QStringLiteral("Folder"), sortBy, sortOrder, 0, limit);
    co_return std::move(page.items);
}

QCoro::Task<QList<MediaItem>> MediaService::getFavoritePeople(
    int limit, QString sortBy, QString sortOrder)
{
    auto page = co_await getFavoriteItemsPage(QStringLiteral("Person"), sortBy, sortOrder, 0, limit);
    co_return std::move(page.items);
}


QCoro::Task<MediaItem> MediaService::getSeriesDetail(QString seriesId)
{
    if (seriesId.isEmpty() || !m_serverManager) co_return MediaItem{};
    const auto profile = m_serverManager->activeProfile();
    const QString key = profile.id + QChar(u'\0') + profile.userId + QChar(u'\0') + seriesId;
    if (auto *entry = m_seriesDetails.object(key); entry && entry->expires > QDateTime::currentDateTimeUtc())
        co_return entry->item;

    QPointer<MediaService> guard(this);
    if (m_seriesRequests.contains(key)) {
        auto pending = m_seriesRequests.value(key);
        const MediaItem shared = co_await pending;
        co_return shared;
    }
    QPointer<ServerManager> server(m_serverManager);
    QPromise<MediaItem> promise;
    promise.start();
    m_seriesRequests.insert(key, promise.future());
    MediaItem detail;
    try {
        auto item = co_await getItemDetail(seriesId);
        if (guard && server && item.id == seriesId &&
            server->activeProfile().id == profile.id && server->activeProfile().userId == profile.userId) {
            detail = std::move(item);
            guard->m_seriesDetails.insert(key, new SeriesDetail{detail, QDateTime::currentDateTimeUtc().addSecs(900)});
        }
    } catch (const std::exception &) {
        qWarning() << "[MediaService] Series metadata unavailable, using episode metadata";
    }
    if (guard) guard->m_seriesRequests.remove(key);
    promise.addResult(detail);
    promise.finish();
    co_return detail;
}

QCoro::Task<MediaItem> MediaService::getItemDetail(QString itemId)
{
    QPointer<MediaService> guard(this);
    ensureValidProfile();
    const ServerProfile profile = m_serverManager->activeProfile();
    QString path = QString("/Users/%1/Items/"
                           "%2?Fields=MediaStreams,MediaSources,Path,People,Overview,Genres,"
                           "ProductionYear,OfficialRating,Tags,Studios,ExternalUrls,ProviderIds,CanDownload")
                       .arg(profile.userId, itemId);

    qDebug() << "[MediaService] getItemDetail request"
             << "| itemId=" << itemId << "| requestsOverview=true";
    QJsonObject response = co_await m_serverManager->activeClient()->get(path);
    MediaItem item = MediaItem::fromJson(response);
    qDebug() << "[MediaService] getItemDetail response"
             << "| requestedId=" << itemId << "| returnedId=" << item.id
             << "| type=" << item.type
             << "| hasOverview=" << response.contains("Overview")
             << "| overviewIsString=" << response.value("Overview").isString()
             << "| rawOverviewCharacters=" << response.value("Overview").toString().size()
             << "| parsedOverviewCharacters=" << item.overview.size()
             << "| communityRating=" << item.communityRating;
    if (guard && guard->m_serverManager->activeProfile().id == profile.id &&
        guard->m_serverManager->activeProfile().userId == profile.userId &&
        item.id == itemId) {
        guard->updateUserViewsCache(item, profile.id, profile.userId);
        guard->updateRecommendCacheItem(item, profile.id, profile.userId);
        Q_EMIT guard->itemDetailFetched(item, profile.id, profile.userId);
    }
    co_return item;
}

QCoro::Task<double> MediaService::getItemCommunityRating(QString itemId)
{
    ensureValidProfile();
    const ServerProfile profile = m_serverManager->activeProfile();
    QPointer<MediaService> guard(this);
    QPointer<ApiClient> client(m_serverManager->activeClient());
    const QString path = QStringLiteral("/Users/%1/Items/%2")
                             .arg(profile.userId, itemId);
    const QJsonObject response = co_await client->get(path);
    if (!guard || !client ||
        guard->m_serverManager->activeProfile().id != profile.id ||
        guard->m_serverManager->activeProfile().userId != profile.userId)
        co_return 0.0;

    const QJsonValue ratingValue = response.value(QStringLiteral("CommunityRating"));
    const double rating = ratingValue.toDouble();
    qDebug() << "[MediaService] community rating detail"
             << "| itemId=" << itemId
             << "| hasRating=" << (!ratingValue.isNull() && !ratingValue.isUndefined())
             << "| rating=" << rating;
    co_return rating;
}

QCoro::Task<QList<MediaItem>> MediaService::getItemsByIds(QStringList itemIds, QString fields)
{
    ensureValidProfile();
    QPointer<ServerManager> manager(m_serverManager);
    const ServerProfile profile = manager->activeProfile();
    QPointer<MediaService> guard(this);
    QPointer<ApiClient> client(manager->activeClient());
    if (!client) throw std::runtime_error("No active client for item lookup");
    const auto isCurrent = [guard, manager, client,
                            serverId = profile.id, userId = profile.userId]() {
        return guard && manager && client && manager->activeClient() == client.data() &&
            manager->activeProfile().id == serverId &&
            manager->activeProfile().userId == userId;
    };
    itemIds.removeAll(QString());
    itemIds.removeDuplicates();
    QList<MediaItem> items;
    int fallbackRequests = 0;
    int unavailableItems = 0;
    QUrlQuery detailQuery;
    detailQuery.addQueryItem(QStringLiteral("EnableUserData"), QStringLiteral("true"));
    detailQuery.addQueryItem(QStringLiteral("EnableImages"), QStringLiteral("true"));
    detailQuery.addQueryItem(QStringLiteral("EnableImageTypes"), QStringLiteral("Backdrop,Primary,Thumb,Logo"));
    detailQuery.addQueryItem(QStringLiteral("ImageTypeLimit"), QStringLiteral("1"));
    detailQuery.addQueryItem(QStringLiteral("Fields"), fields);
    
    for (qsizetype start = 0; start < itemIds.size(); start += 50)
    {
        const QStringList chunk = itemIds.mid(start, 50);
        QUrlQuery query = detailQuery;
        query.addQueryItem(QStringLiteral("Ids"), chunk.join(','));
        
        query.addQueryItem(QStringLiteral("Recursive"), QStringLiteral("true"));
        query.addQueryItem(QStringLiteral("Limit"), QString::number(chunk.size()));
        const QString path = QStringLiteral("/Users/%1/Items?%2")
                                 .arg(profile.userId, query.toString(QUrl::FullyEncoded));
        const QJsonObject response = co_await client->get(path);
        if (!isCurrent())
            throw std::runtime_error("Item lookup request context expired");
        
        if (!response.value("Items").isArray()) {
            qWarning() << "[MediaService] Item lookup returned no Items array";
            throw std::runtime_error("Invalid item list response");
        }
        const QJsonArray returned = response.value("Items").toArray();
        QHash<QString, MediaItem> byId;
        int unexpectedItems = 0;
        int duplicateItems = 0;
        int incompleteItems = 0;
        for (const QJsonValue& value : returned) {
            const MediaItem item = MediaItem::fromJson(value.toObject());
            if (item.id.isEmpty() || !chunk.contains(item.id)) {
                ++unexpectedItems;
                continue;
            }
            if (item.type.isEmpty()) {
                ++incompleteItems;
                continue;
            }
            if (byId.contains(item.id)) {
                ++duplicateItems;
                continue;
            }
            byId.insert(item.id, item);
        }
        qDebug() << "[MediaService] Item lookup batch response"
                 << "| serverType=" << profile.type << "| recursive=true"
                 << "| requested=" << chunk.size() << "| returned=" << returned.size()
                 << "| matched=" << byId.size() << "| unexpected=" << unexpectedItems
                 << "| duplicates=" << duplicateItems << "| incomplete=" << incompleteItems;

        
        
        
        for (const QString itemId : chunk) {
            if (byId.contains(itemId)) {
                items.append(byId.value(itemId));
                continue;
            }
            ++fallbackRequests;
            qDebug() << "[MediaService] Item lookup detail fallback | itemId=" << itemId;
            const QString detailPath = QStringLiteral("/Users/%1/Items/%2?%3")
                .arg(profile.userId, itemId, detailQuery.toString(QUrl::FullyEncoded));
            QJsonObject detailResponse;
            try {
                detailResponse = co_await client->get(detailPath);
            } catch (const NetworkRequestError& error) {
                if (!isCurrent())
                    throw std::runtime_error("Item lookup request context expired");
                
                
                if (error.httpStatus() != 404 && error.httpStatus() != 410) {
                    qWarning() << "[MediaService] Item lookup confirmation failed"
                               << "| itemId=" << itemId << "| httpStatus=" << error.httpStatus();
                    throw;
                }
                ++unavailableItems;
                qDebug() << "[MediaService] Item lookup confirmed unavailable"
                         << "| itemId=" << itemId << "| httpStatus=" << error.httpStatus();
                continue;
            }
            if (!isCurrent())
                throw std::runtime_error("Item lookup request context expired");
            const MediaItem detail = MediaItem::fromJson(detailResponse);
            if (detail.id != itemId || detail.type.isEmpty()) {
                qWarning() << "[MediaService] Invalid item lookup detail response"
                           << "| requestedId=" << itemId << "| returnedId=" << detail.id
                           << "| type=" << detail.type;
                throw std::runtime_error("Invalid item lookup detail response");
            }
            qDebug() << "[MediaService] Item lookup recovered from detail"
                     << "| itemId=" << itemId << "| type=" << detail.type
                     << "| hasBackdrop=" << !detail.images.backdropTag.isEmpty();
            items.append(detail);
        }
    }
    qDebug() << "[MediaService] getItemsByIds"
             << "| requested=" << itemIds.size() << "| returned=" << items.size()
             << "| serverType=" << profile.type << "| detailFallbacks=" << fallbackRequests
             << "| confirmedUnavailable=" << unavailableItems;
    co_return items;
}

QCoro::Task<bool> MediaService::toggleFavorite(QString itemId, bool isFavorite)
{
    ensureValidProfile();
    QString path = QString("/Users/%1/FavoriteItems/%2").arg(m_serverManager->activeProfile().userId, itemId);

    if (isFavorite)
    {
        co_await m_serverManager->activeClient()->post(path, QJsonObject());
    }
    else
    {
        co_await m_serverManager->activeClient()->deleteResource(path);
    }
    co_return isFavorite;
}

QCoro::Task<void> MediaService::markAsPlayed(const QString &itemId)
{
    ensureValidProfile();
    QString path = QString("/Users/%1/PlayedItems/%2").arg(m_serverManager->activeProfile().userId, itemId);
    co_await m_serverManager->activeClient()->post(path, QJsonObject());
}

QCoro::Task<void> MediaService::markAsUnplayed(const QString &itemId)
{
    ensureValidProfile();
    QString path = QString("/Users/%1/PlayedItems/%2").arg(m_serverManager->activeProfile().userId, itemId);
    co_await m_serverManager->activeClient()->deleteResource(path);
}

QCoro::Task<void> MediaService::removeFromResume(const QString &itemId)
{
    ensureValidProfile();

    
    
    QString path =
        QString("/Users/%1/Items/%2/HideFromResume?Hide=true").arg(m_serverManager->activeProfile().userId, itemId);

    co_await m_serverManager->activeClient()->post(path, QJsonObject());
}

QCoro::Task<QList<MediaItem>> MediaService::getSimilarItems(const QString &itemId, int limit)
{
    ensureValidProfile();
    const QString fieldQuery = appendMediaCardTooltipFields(
        QStringLiteral("PrimaryImageAspectRatio,ProductionYear,CanDownload"));
    QString path = QString("/Items/%1/"
                           "Similar?UserId=%2&Limit=%3&Fields=%4"
                           "&EnableImageTypes=Primary,Backdrop,Thumb"
                           "&ImageTypeLimit=1")
                       .arg(itemId, m_serverManager->activeProfile().userId)
                       .arg(limit)
                       .arg(fieldQuery);

    QJsonObject response = co_await m_serverManager->activeClient()->get(path);
    co_return parseJsonArray<MediaItem>(response["Items"].toArray());
}

QCoro::Task<QList<MediaItem>> MediaService::getItemCollections(const QString &itemId)
{
    ensureValidProfile();
    const QString fieldQuery = appendMediaCardTooltipFields(
        QStringLiteral("PrimaryImageAspectRatio,CanDownload"));
    QString path = QString("/Users/%1/"
                           "Items?IncludeItemTypes=Playlist,BoxSet&Recursive="
                           "true&ListItemIds=%2&Fields=%3"
                           "&EnableImageTypes=Primary,Backdrop,Thumb"
                           "&ImageTypeLimit=1")
                       .arg(m_serverManager->activeProfile().userId, itemId,
                            fieldQuery);

    QJsonObject response = co_await m_serverManager->activeClient()->get(path);
    co_return parseJsonArray<MediaItem>(response["Items"].toArray());
}

QCoro::Task<QList<MediaItem>> MediaService::getCollectionItems(const QString &collectionId)
{
    ensureValidProfile();
    const QString fieldQuery = appendMediaCardTooltipFields(
        QStringLiteral("PrimaryImageAspectRatio,ProductionYear,RecursiveItemCount,CanDownload"));
    QString path = QString("/Users/%1/"
                           "Items?ParentId=%2&Fields=%3&SortBy=SortName"
                           "&EnableImageTypes=Primary,Backdrop,Thumb"
                           "&ImageTypeLimit=1")
                       .arg(m_serverManager->activeProfile().userId, collectionId,
                            fieldQuery);

    QJsonObject response = co_await m_serverManager->activeClient()->get(path);
    co_return parseJsonArray<MediaItem>(response["Items"].toArray());
}

QCoro::Task<MediaResourceItems> MediaService::getLiveTvChannels(int limit)
{
    ensureValidProfile();
    try {
        const auto profile = m_serverManager->activeProfile();
        QPointer<MediaService> guard(this);
        const auto user = co_await m_serverManager->activeClient()->get(QStringLiteral("/Users/%1").arg(profile.userId));
        if (!guard || guard->m_serverManager->activeProfile().id != profile.id ||
            guard->m_serverManager->activeProfile().userId != profile.userId) co_return MediaResourceItems{};
        const auto policy = user["Policy"].toObject();
        if (policy.contains("EnableLiveTvAccess") && !policy["EnableLiveTvAccess"].toBool()) {
            co_return MediaResourceItems{{}, false};
        }
        const QString path = QStringLiteral("/LiveTv/Channels?UserId=%1&Fields=PrimaryImageAspectRatio,MediaSources&EnableImageTypes=Primary,Thumb&ImageTypeLimit=1")
                                 .arg(profile.userId);
        const auto items = co_await fetchPagedItemList(path, limit, QStringLiteral("LiveTvChannels"), true);
        co_return MediaResourceItems{items, true};
    } catch (const NetworkRequestError& error) {
        if (error.httpStatus() == 401 || error.httpStatus() == 403 || error.httpStatus() == 404)
            co_return MediaResourceItems{{}, false};
        throw;
    }

}

QCoro::Task<MediaResourceItems> MediaService::getMusicAlbums(int limit)
{
    ensureValidProfile();
    try {
        const auto profile = m_serverManager->activeProfile();
        QPointer<MediaService> guard(this);
        const auto views = co_await getUserViews();
        if (!guard || guard->m_serverManager->activeProfile().id != profile.id ||
            guard->m_serverManager->activeProfile().userId != profile.userId) co_return MediaResourceItems{};
        bool hasMusic = false;
        for (const auto& view : views) if (view.collectionType == "music") hasMusic = true;
        if (!hasMusic) {
            co_return MediaResourceItems{{}, false};
        }
        const QString path = QStringLiteral("/Users/%1/Items?Recursive=true&IncludeItemTypes=MusicAlbum&SortBy=DateCreated&SortOrder=Descending&Fields=PrimaryImageAspectRatio,Album,Artists,AlbumArtist&EnableImageTypes=Primary&ImageTypeLimit=1")
                                 .arg(profile.userId);
        const auto items = co_await fetchPagedItemList(path, limit, QStringLiteral("MusicAlbums"), true);
        co_return MediaResourceItems{items, true};
    } catch (const NetworkRequestError& error) {
        if (error.httpStatus() == 401 || error.httpStatus() == 403 || error.httpStatus() == 404)
            co_return MediaResourceItems{{}, false};
        throw;
    }

}

QCoro::Task<QList<MediaItem>> MediaService::getAlbumTracks(QString albumId, QObject* requestContext)
{
    ensureValidProfile();
    const auto profile = m_serverManager->activeProfile();
    const QString path = QStringLiteral("/Users/%1/Items?ParentId=%2&Recursive=true&IncludeItemTypes=Audio&SortBy=ParentIndexNumber,IndexNumber&SortOrder=Ascending&Fields=Album,AlbumId,Artists,AlbumArtist,MediaSources,ParentId")
                             .arg(profile.userId, QString::fromUtf8(QUrl::toPercentEncoding(albumId)));
    QPointer<MediaService> guard(this);
    QPointer<QObject> contextGuard(requestContext);
    const bool hasContext = requestContext != nullptr;
    QList<MediaItem> tracks;
    QSet<QString> seen;
    int offset = 0;
    for (;;) {
        if (hasContext && !contextGuard) co_return QList<MediaItem>{};
        const auto page = co_await fetchItemPage(path, offset, 200, QStringLiteral("AlbumTracks"), contextGuard);
        if (!guard || (hasContext && !contextGuard) || guard->m_serverManager->activeProfile().id != profile.id ||
            guard->m_serverManager->activeProfile().userId != profile.userId)
            co_return QList<MediaItem>{};
        int added = 0;
        for (auto track : page.items) {
            if (!track.id.isEmpty() && !seen.contains(track.id)) {
                if (track.albumId.isEmpty()) track.albumId = albumId;
                if (track.images.primaryTag.isEmpty()) track.images.primaryImageItemId = albumId;
                tracks.append(track);
                seen.insert(track.id);
                ++added;
            }
        }
        offset += page.items.size();
        if (!added && page.hasTotalRecordCount && offset < page.totalRecordCount)
            throw std::runtime_error("album pagination did not advance");
        if (!added || (page.hasTotalRecordCount && offset >= page.totalRecordCount) ||
            (!page.hasTotalRecordCount && page.items.size() < 200))
            break;
    }
    co_return tracks;
}

QCoro::Task<PlaybackInfo> MediaService::getPlaybackInfo(QString itemId, bool liveTv, QObject* requestContext,
                                                       VideoTranscodeRequest transcode)
{
    ensureValidProfile();
    ServerProfile profile = m_serverManager->activeProfile();
    QString path = QString("/Items/%1/PlaybackInfo?UserId=%2").arg(itemId, profile.userId);

    QJsonObject payload;
    payload["UserId"] = profile.userId;

    QPointer<MediaService> guard(this);
    QPointer<QObject> contextGuard(requestContext);
    const bool hasContext = requestContext != nullptr;
    const auto client = m_serverManager->activeClientHandle();
    payload["AutoOpenLiveStream"] = liveTv;
    payload["IsPlayback"] = true;
    const bool limitQuality = !liveTv && transcode.quality.maxBitrate > 0;
    if (liveTv || limitQuality) {
        payload["EnableDirectPlay"] = liveTv;
        payload["EnableDirectStream"] = liveTv;
        QJsonObject device;
        device["Name"] = "qEmby libmpv";
        device["MaxStreamingBitrate"] = liveTv ? 120000000 : transcode.quality.maxBitrate;
        if (liveTv) device["DirectPlayProfiles"] = QJsonArray{QJsonObject{
            {"Type", "Video"}, {"Container", "ts,mpegts,m3u8,mp4,mkv,webm"},
            {"VideoCodec", "h264,hevc,mpeg2video,av1,vp9"},
            {"AudioCodec", "aac,mp3,ac3,eac3,mp2,flac,opus"}}};
        QJsonObject hls{
            {"Type", "Video"}, {"Context", "Streaming"}, {"Protocol", "hls"},
            {"Container", "ts"}, {"VideoCodec", "h264"}, {"AudioCodec", "aac"}};
        if (limitQuality) {
            payload["EnableTranscoding"] = true;
            payload["AllowVideoStreamCopy"] = false;
            payload["MaxStreamingBitrate"] = transcode.quality.maxBitrate;
            payload["MediaSourceId"] = transcode.mediaSourceId;
            if (transcode.audioStreamIndex >= 0) payload["AudioStreamIndex"] = transcode.audioStreamIndex;
            
            payload["SubtitleStreamIndex"] = -1;
            hls["MaxHeight"] = transcode.quality.maxHeight;
            const QJsonObject heightLimit{{"Condition", "LessThanEqual"}, {"Property", "Height"},
                {"Value", QString::number(transcode.quality.maxHeight)}, {"IsRequired", true}};
            device["CodecProfiles"] = QJsonArray{QJsonObject{{"Type", "Video"}, {"Codec", "h264"},
                {"Conditions", QJsonArray{heightLimit}}}};
            QJsonArray subtitles;
            for (const auto format : {"ass", "ssa", "srt", "vtt", "sup"}) {
                subtitles.append(QJsonObject{{"Format", format}, {"Method", "External"}});
            }
            device["SubtitleProfiles"] = subtitles;
            qInfo() << "[MediaService] Request video transcode | maxHeight=" << transcode.quality.maxHeight
                    << "| maxBitrate=" << transcode.quality.maxBitrate << "| audioIndex=" << transcode.audioStreamIndex;
        }
        device["TranscodingProfiles"] = QJsonArray{hls};
        payload["DeviceProfile"] = device;
    }
    QJsonObject response = co_await client->post(path, payload, contextGuard);
    auto info = PlaybackInfo::fromJson(response);
    if (!guard || !client || (hasContext && !contextGuard) || guard->m_serverManager->activeProfile().id != profile.id ||
        guard->m_serverManager->activeProfile().userId != profile.userId) {
        if (guard && liveTv) co_await guard->releaseLiveStreams(info.mediaSources, client);
        co_return PlaybackInfo{};
    }
    if (liveTv) {
        if (info.mediaSources.size() > 1) info.mediaSources = info.mediaSources.mid(0, 1);
        for (qsizetype index = 0; index < info.mediaSources.size(); ++index) {
            auto source = info.mediaSources[index];
            if (source.requiresOpening && !source.openToken.isEmpty()) {
                QJsonObject open;
                open["OpenToken"] = source.openToken;
                open["UserId"] = profile.userId;
                open["ItemId"] = itemId;
                open["PlaySessionId"] = info.playSessionId;
                open["EnableDirectPlay"] = true;
                open["EnableDirectStream"] = true;
                const auto opened = co_await client->post("/LiveStreams/Open", open, contextGuard);
                source = MediaSourceInfo::fromJson(opened["MediaSource"].toObject());
                if (!guard || !client || (hasContext && !contextGuard) || guard->m_serverManager->activeProfile().id != profile.id ||
                    guard->m_serverManager->activeProfile().userId != profile.userId) {
                    if (guard) {
                        QList<MediaSourceInfo> staleSources;
                        staleSources.append(source);
                        co_await guard->releaseLiveStreams(staleSources, client);
                    }
                    co_return PlaybackInfo{};
                }
            }
            source.isInfiniteStream = true;
            source.playbackKind = PlaybackKind::LiveTv;
            const QString negotiated = source.directStreamUrl.isEmpty() ? source.transcodingUrl : source.directStreamUrl;
            if (!negotiated.isEmpty()) {
                const QUrl origin(profile.url);
                const QUrl destination = origin.resolved(QUrl(negotiated));
                if (origin.scheme() == destination.scheme() && origin.host() == destination.host() &&
                    origin.port(origin.scheme() == "https" ? 443 : 80) == destination.port(destination.scheme() == "https" ? 443 : 80))
                    source.requiredHttpHeaders.insert(QStringLiteral("X-Emby-Token"), profile.accessToken);
            }
            info.mediaSources[index] = source;
            if (!source.liveStreamId.isEmpty() && source.requiresClosing)
                guard->m_liveStreams.insert(source.liveStreamId, client);
        }
        qDebug() << "[MediaService] Live playback negotiated | sources=" << info.mediaSources.size();
    }
    for (auto& source : info.mediaSources) {
        source.playSessionId = info.playSessionId;
        if (limitQuality) {
            source.transcodingUrl = guard->playbackResourceUrl(source.transcodingUrl);
            
            source.requiredHttpHeaders.clear();
            if (isSameOrigin(QUrl(source.transcodingUrl), QUrl(profile.url)))
                source.requiredHttpHeaders.insert(QStringLiteral("X-Emby-Token"), profile.accessToken);
        }
    }
    co_return info;
}

QCoro::Task<void> MediaService::releaseLiveStreams(QList<MediaSourceInfo> sources, QSharedPointer<ApiClient> client)
{
    if (!client) co_return;
    for (auto source : sources) {
        if (source.liveStreamId.isEmpty() || !source.requiresClosing) continue;
        try {
            const QString closePath = QStringLiteral("/LiveStreams/Close?LiveStreamId=%1")
                .arg(QString::fromUtf8(QUrl::toPercentEncoding(source.liveStreamId)));
            QJsonObject closePayload;
            co_await client->post(closePath, closePayload);
        } catch (...) { qWarning() << "[MediaService] Stale live stream cleanup failed"; }
    }
}

QCoro::Task<void> MediaService::discardPlaybackSources(QList<MediaSourceInfo> sources)
{
    QPointer<MediaService> guard(this);
    for (auto source : sources) {
        if (!guard) co_return;
        if (!source.requiresClosing || source.liveStreamId.isEmpty()) continue;
        try { co_await guard->closeLiveStream(source.liveStreamId); }
        catch (...) { qWarning() << "[MediaService] Discarded playback source cleanup failed"; }
    }
}

QCoro::Task<void> MediaService::closeLiveStream(QString liveStreamId)
{
    if (liveStreamId.isEmpty()) co_return;
    const auto client = m_liveStreams.take(liveStreamId);
    if (!client) co_return;
    co_await client->post(
        QStringLiteral("/LiveStreams/Close?LiveStreamId=%1").arg(QString::fromUtf8(QUrl::toPercentEncoding(liveStreamId))), {});
}

QString MediaService::additionalPartsOwnerId(const QString &itemId) const
{
    return m_additionalPartOwners.value(itemId, itemId);
}

void MediaService::rememberAdditionalParts(const QString &itemId, const QList<MediaItem> &parts)
{
    if (itemId.isEmpty()) return;
    for (auto it = m_additionalPartOwners.begin(); it != m_additionalPartOwners.end();) {
        if (it.value() == itemId) it = m_additionalPartOwners.erase(it);
        else ++it;
    }
    for (const MediaItem &part : parts) {
        if (!part.id.isEmpty() && part.id != itemId)
            m_additionalPartOwners.insert(part.id, itemId);
    }
}

QCoro::Task<QList<MediaItem>> MediaService::getAdditionalParts(QString itemId)
{
    ensureValidProfile();
    QPointer<MediaService> guard(this);
    const ServerProfile profile = m_serverManager->activeProfile();
    const quint64 generation = m_additionalPartsGeneration;
    const QString path = QString("/Videos/%1/AdditionalParts?UserId=%2&Fields=Path").arg(itemId, profile.userId);
    qDebug() << "[MediaService] Additional parts request"
             << "| itemId=" << itemId << "| serverType=" << profile.type;

    QJsonObject response = co_await m_serverManager->activeClient()->get(path);
    if (!guard || guard->m_additionalPartsGeneration != generation ||
        guard->m_serverManager->activeProfile().id != profile.id ||
        guard->m_serverManager->activeProfile().userId != profile.userId) {
        co_return QList<MediaItem>{};
    }
    QList<MediaItem> parts;
    if (response.contains("Items"))
    {
        parts = parseJsonArray<MediaItem>(response["Items"].toArray());
    }
    else if (response.contains("data") && response["data"].isArray())
    {
        parts = parseJsonArray<MediaItem>(response["data"].toArray());
    }
    guard->rememberAdditionalParts(itemId, parts);
    qDebug() << "[MediaService] Additional parts response"
             << "| itemId=" << itemId << "| count=" << parts.size()
             << "| responseShape=" << (response.contains("Items") ? "Items" : "data");
    co_return parts;
}

QCoro::Task<QList<MediaItem>> MediaService::getItemsByPerson(QString personId, QString sortBy,
                                                             QString sortOrder)
{
    const MediaQueryPage page =
        co_await getItemsByPersonPage(personId, sortBy, sortOrder);
    co_return page.items;
}

QCoro::Task<MediaQueryPage> MediaService::getItemsByPersonPage(QString personId, QString sortBy,
                                                               QString sortOrder, int startIndex, int limit)
{
    ensureValidProfile();
    const QString fieldQuery = appendMediaCardTooltipFields(
        QStringLiteral("PrimaryImageAspectRatio,ProductionYear,RecursiveItemCount,CanDownload"));
    QString path = QString("/Users/%1/"
                           "Items?Recursive=true&PersonIds=%2&IncludeItemTypes="
                           "Movie,Series&Fields=%3")
                       .arg(m_serverManager->activeProfile().userId, personId,
                            fieldQuery);

    if (!sortBy.isEmpty())
        path += QString("&SortBy=%1").arg(sortBy);
    if (!sortOrder.isEmpty())
        path += QString("&SortOrder=%1").arg(sortOrder);
    if (startIndex > 0)
        path += QString("&StartIndex=%1").arg(startIndex);
    if (limit > 0)
        path += QString("&Limit=%1").arg(limit);

    QJsonObject response = co_await m_serverManager->activeClient()->get(path);
    const MediaQueryPage page = parseMediaQueryPage(response, startIndex, limit);
    qDebug() << "[MediaService] getItemsByPersonPage"
             << "| includeTypes=Movie,Series"
             << "| personId=" << personId
             << "| startIndex=" << startIndex
             << "| limit=" << limit
             << "| returned=" << page.items.size()
             << "| total=" << page.totalRecordCount;
    co_return page;
}

QCoro::Task<QList<MediaItem>> MediaService::getItemsByFilter(const QString &genreFilter, const QString &tagFilter,
                                                             const QString &studioFilter, const QString &sortBy,
                                                             const QString &sortOrder, int limit)
{
    const MediaQueryPage page =
        co_await getItemsByFilterPage(genreFilter, tagFilter, studioFilter,
                                      sortBy, sortOrder, 0, limit);
    co_return page.items;
}

QCoro::Task<MediaQueryPage> MediaService::getItemsByFilterPage(const QString &genreFilter, const QString &tagFilter,
                                                               const QString &studioFilter, const QString &sortBy,
                                                               const QString &sortOrder, int startIndex, int limit)
{
    ensureValidProfile();
    const QString fieldQuery = appendMediaCardTooltipFields(
        QStringLiteral("PrimaryImageAspectRatio,ProductionYear,RecursiveItemCount,CanDownload"));
    QString path = QString("/Users/%1/Items?Recursive=true"
                           "&IncludeItemTypes=Movie,Series"
                           "&Fields=%2"
                           "&EnableImageTypes=Primary,Backdrop,Thumb&ImageTypeLimit=1")
                       .arg(m_serverManager->activeProfile().userId, fieldQuery);

    if (!genreFilter.isEmpty())
        path += QString("&Genres=%1").arg(QString::fromUtf8(QUrl::toPercentEncoding(genreFilter)));
    if (!tagFilter.isEmpty())
        path += QString("&Tags=%1").arg(QString::fromUtf8(QUrl::toPercentEncoding(tagFilter)));
    if (!studioFilter.isEmpty())
        path += QString("&Studios=%1").arg(QString::fromUtf8(QUrl::toPercentEncoding(studioFilter)));

    if (!sortBy.isEmpty())
        path += QString("&SortBy=%1").arg(sortBy);
    if (!sortOrder.isEmpty())
        path += QString("&SortOrder=%1").arg(sortOrder);
    if (startIndex > 0)
        path += QString("&StartIndex=%1").arg(startIndex);
    if (limit > 0)
        path += QString("&Limit=%1").arg(limit);

    qDebug() << "[MediaService] getItemsByFilterPage"
             << "| genre=" << genreFilter
             << "| tag=" << tagFilter
             << "| studio=" << studioFilter
             << "| sortBy=" << sortBy
             << "| sortOrder=" << sortOrder
             << "| startIndex=" << startIndex
             << "| limit=" << limit;

    QJsonObject response = co_await m_serverManager->activeClient()->get(path);
    const MediaQueryPage page = parseMediaQueryPage(response, startIndex, limit);
    qDebug() << "[MediaService] getItemsByFilterPage result"
             << "| returned=" << page.items.size()
             << "| total=" << page.totalRecordCount;
    co_return page;
}

QString MediaService::getStreamUrl(const QString &itemId, const QString &mediaSourceId) const
{
    ServerProfile profile = m_serverManager->activeProfile();
    if (!profile.isValid() || itemId.isEmpty() || mediaSourceId.isEmpty())
    {
        return QString();
    }
    return QString("%1/Videos/%2/stream?static=true&mediaSourceId=%3&api_key=%4")
        .arg(profile.url, itemId, mediaSourceId, profile.accessToken);
}

QString MediaService::getStreamUrl(const QString &itemId, const MediaSourceInfo &sourceInfo) const
{
    ServerProfile profile = m_serverManager->activeProfile();
    if (!profile.isValid() || itemId.isEmpty() || sourceInfo.id.isEmpty())
    {
        return QString();
    }

    
    
    const QString negotiated = !sourceInfo.directStreamUrl.isEmpty()
                                   ? sourceInfo.directStreamUrl : sourceInfo.transcodingUrl;
    const bool negotiatedPlayback = sourceInfo.playbackKind != PlaybackKind::VideoOnDemand ||
        sourceInfo.isInfiniteStream || !sourceInfo.liveStreamId.isEmpty() ||
        (sourceInfo.directStreamUrl.isEmpty() && !sourceInfo.transcodingUrl.isEmpty());
    if (negotiatedPlayback && !negotiated.isEmpty()) {
        return playbackResourceUrl(negotiated);
    }
    if (sourceInfo.isInfiniteStream || !sourceInfo.liveStreamId.isEmpty()) {
        if (sourceInfo.supportsDirectPlay && sourceInfo.path.startsWith("http"))
            return sourceInfo.path;
        qWarning() << "[MediaService] No negotiated live stream | itemId=" << itemId;
        return {};
    }
    if (sourceInfo.playbackKind == PlaybackKind::Audio) {
        QUrl url(profile.url + QStringLiteral("/Audio/%1/stream").arg(itemId));
        QUrlQuery query;
        query.addQueryItem("static", "true");
        query.addQueryItem("MediaSourceId", sourceInfo.id);
        query.addQueryItem("api_key", profile.accessToken);
        url.setQuery(query);
        return url.toString(QUrl::FullyEncoded);
    }

    bool defaultStrmDirect = (profile.type == ServerProfile::Jellyfin);
    QSettings settings("qEmby", "Player");
    bool enableStrmDirect = settings.value("EnableStrmDirectPlay", defaultStrmDirect).toBool();

    if (enableStrmDirect)
    {
        if (sourceInfo.path.startsWith("http://", Qt::CaseInsensitive) ||
            sourceInfo.path.startsWith("https://", Qt::CaseInsensitive))
        {
            return sourceInfo.path;
        }

        if (!sourceInfo.directStreamUrl.isEmpty())
        {
            if (sourceInfo.directStreamUrl.startsWith("http://", Qt::CaseInsensitive) ||
                sourceInfo.directStreamUrl.startsWith("https://", Qt::CaseInsensitive))
            {
                return sourceInfo.directStreamUrl;
            }
            else
            {
                return profile.url + sourceInfo.directStreamUrl;
            }
        }
    }

    return getStreamUrl(itemId, sourceInfo.id);
}

QString MediaService::playbackResourceUrl(const QString &resource) const
{
    if (resource.isEmpty()) return {};
    const auto profile = m_serverManager->activeProfile();
    const QUrl base(profile.url.endsWith('/') ? profile.url : profile.url + '/');
    QUrl relative(resource);
    
    if (relative.isRelative() && relative.authority().isEmpty() && relative.path().startsWith('/') &&
        !relative.path().startsWith(base.path(), Qt::CaseInsensitive)) {
        relative = QUrl(resource.mid(1));
    }
    QUrl url = base.resolved(relative);
    if (!url.isValid() || url.host().isEmpty() || (url.scheme() != "http" && url.scheme() != "https")) return {};
    if (isSameOrigin(url, base) && !profile.accessToken.isEmpty()) {
        QUrlQuery query(url);
        if (!query.hasQueryItem("api_key")) query.addQueryItem("api_key", profile.accessToken);
        url.setQuery(query);
    }
    return url.toString(QUrl::FullyEncoded);
}

QCoro::Task<QString> MediaService::reportPlaybackStart(QString itemId, QString mediaSourceId, long long positionTicks,
    QString negotiatedSessionId, bool audio, bool canSeek, QString liveStreamId, bool transcoding)
{
    ensureValidProfile();
    QPointer<MediaService> guard(this);
    QPointer<ServerManager> serverManager(m_serverManager);
    if (!serverManager)
    {
        qWarning() << "[API Warning] Playback Start skipped: ServerManager is no "
                      "longer available."
                   << "ItemId:" << itemId << "MediaSourceId:" << mediaSourceId;
        co_return QString();
    }
    ServerProfile profile = serverManager->activeProfile();
    QString playSessionId = negotiatedSessionId;

    if (playSessionId.isEmpty() && profile.type == ServerProfile::Jellyfin)
    {
        
        try
        {
            PlaybackInfo pbInfo = co_await getPlaybackInfo(itemId);
            if (!serverManager)
            {
                qWarning() << "[API Warning] Playback Start aborted after "
                              "PlaybackInfo: ServerManager was destroyed."
                           << "ItemId:" << itemId;
                co_return QString();
            }
            playSessionId = pbInfo.playSessionId;
            qDebug() << "[API] Jellyfin PlaybackInfo retrieved. ServerSessionId:" << playSessionId;
        }
        catch (const std::exception &e)
        {
            qWarning() << "[API] Jellyfin getPlaybackInfo failed, will use local UUID:" << e.what();
        }
        if (playSessionId.isEmpty())
        {
            playSessionId = QUuid::createUuid().toString(QUuid::WithoutBraces);
            qWarning() << "[API] Jellyfin PlaybackInfo returned empty PlaySessionId, "
                          "using local UUID as fallback:"
                       << playSessionId;
        }
    }
    else if (playSessionId.isEmpty())
    {
        
        playSessionId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    }

    QJsonObject payload;
    payload["ItemId"] = itemId;
    payload["MediaSourceId"] = mediaSourceId;
    payload["PositionTicks"] = static_cast<qint64>(positionTicks);
    const QString playMethod = transcoding ? QStringLiteral("Transcode") : QStringLiteral("DirectPlay");
    payload["PlayMethod"] = playMethod;
    payload["IsPaused"] = false;
    payload["IsMuted"] = false;
    payload["CanSeek"] = canSeek;
    payload["PlaySessionId"] = playSessionId;
    if (!liveStreamId.isEmpty()) payload["LiveStreamId"] = liveStreamId;

    QJsonArray mediaTypes;
    mediaTypes.append(audio ? "Audio" : "Video");
    payload["QueueableMediaTypes"] = mediaTypes;

    if (!guard || !serverManager || serverManager->activeProfile().id != profile.id ||
        serverManager->activeProfile().userId != profile.userId) co_return QString();
    const auto client = serverManager->activeClientHandle();
    guard->m_playbackClients.insert(playSessionId, client);
    guard->m_playbackTraits.insert(playSessionId, {audio, canSeek, playMethod, transcoding ? profile.deviceId : QString()});
    guard->m_playbackClientOrder.removeAll(playSessionId);
    guard->m_playbackClientOrder.append(playSessionId);
    while (guard->m_playbackClientOrder.size() > 256) {
        const auto oldSession = guard->m_playbackClientOrder.takeFirst();
        guard->m_playbackClients.remove(oldSession);
        guard->m_playbackTraits.remove(oldSession);
    }
    if (!client)
    {
        qWarning() << "[API Warning] Playback Start skipped: active client is no "
                      "longer available."
                   << "ItemId:" << itemId << "MediaSourceId:" << mediaSourceId;
        co_return QString();
    }

    try
    {
        co_await client->post("/Sessions/Playing", payload);
        qDebug() << "[API] Playback Started successfully."
                 << "ServerType:" << (profile.type == ServerProfile::Jellyfin ? "Jellyfin" : "Emby")
                 << "SessionId:" << playSessionId << "ItemId:" << itemId << "MediaSourceId:" << mediaSourceId;
    }
    catch (const std::exception &e)
    {
        qDebug() << "[API Error] Playback Start failed:" << e.what();
    }
    co_return playSessionId;
}

QCoro::Task<void> MediaService::reportPlaybackProgress(QString itemId, QString mediaSourceId, long long positionTicks,
                                                       bool isPaused, QString playSessionId)
{
    if (playSessionId.isEmpty())
        co_return;


    const auto client = m_playbackClients.value(playSessionId);
    if (!client)
    {
        qWarning() << "[API Warning] Playback Progress skipped: active client is "
                      "no longer available."
                   << "ItemId:" << itemId << "MediaSourceId:" << mediaSourceId << "SessionId:" << playSessionId;
        co_return;
    }

    QJsonObject payload;
    payload["ItemId"] = itemId;
    payload["MediaSourceId"] = mediaSourceId;
    payload["PositionTicks"] = static_cast<qint64>(positionTicks);
    payload["IsPaused"] = isPaused;
    payload["IsMuted"] = false;
    const auto traits = m_playbackTraits.value(playSessionId);
    payload["PlayMethod"] = traits.playMethod;
    payload["CanSeek"] = traits.canSeek;
    payload["PlaySessionId"] = playSessionId;

    QJsonArray mediaTypes;
    mediaTypes.append(traits.audio ? "Audio" : "Video");
    payload["QueueableMediaTypes"] = mediaTypes;
    payload["EventName"] = isPaused ? "pause" : "timeupdate";

    try
    {
        co_await client->post("/Sessions/Playing/Progress", payload);
    }
    catch (const std::exception &e)
    {
        qDebug() << "[API Error] Playback Progress failed:" << e.what();
    }
}

QCoro::Task<void> MediaService::reportPlaybackStopped(QString itemId, QString mediaSourceId, long long positionTicks,
                                                      QString playSessionId)
{
    if (playSessionId.isEmpty())
        co_return;


    
    
    const auto client = m_playbackClients.value(playSessionId);
    if (!client)
    {
        qWarning() << "[API Warning] Playback Stopped skipped: active client is no "
                      "longer available."
                   << "ItemId:" << itemId << "MediaSourceId:" << mediaSourceId << "SessionId:" << playSessionId;
        co_return;
    }

    QJsonObject payload;
    payload["ItemId"] = itemId;
    payload["MediaSourceId"] = mediaSourceId;
    payload["PositionTicks"] = static_cast<qint64>(positionTicks);
    const auto traits = m_playbackTraits.value(playSessionId);
    payload["PlayMethod"] = traits.playMethod;
    payload["PlaySessionId"] = playSessionId;

    try
    {
        co_await client->post("/Sessions/Playing/Stopped", payload);
        qDebug() << "[API] Playback Stopped successfully. SessionId:" << playSessionId;
    }
    catch (const std::exception &e)
    {
        qDebug() << "[API Error] Playback Stop failed:" << e.what();
    }
    if (!traits.encodingDeviceId.isEmpty()) {
        QUrlQuery query;
        query.addQueryItem("DeviceId", traits.encodingDeviceId);
        query.addQueryItem("PlaySessionId", playSessionId);
        const QString path = QStringLiteral("/Videos/ActiveEncodings?") + query.toString(QUrl::FullyEncoded);
        try { co_await client->deleteResource(path); }
        catch (...) { qWarning() << "[MediaService] Failed to release video transcode"; }
    }
}

void MediaService::clearRecommendCache()
{
    ++m_recommendGeneration;
    m_recommendCache.clear();
    m_recommendPreferences.clear();
    Q_EMIT recommendCacheCleared();
}

void MediaService::removeRecommendCacheItem(const QString &itemId)
{
    const QString trimmedItemId = itemId.trimmed();
    if (trimmedItemId.isEmpty() || !m_serverManager ||
        !m_serverManager->activeProfile().isValid())
    {
        return;
    }

    const ServerProfile profile = m_serverManager->activeProfile();
    int cacheDurationHours =
        ConfigStore::instance()
            ->get<QString>(ConfigKeys::DataCacheDuration, "24")
            .toInt();
    if (cacheDurationHours <= 0)
    {
        cacheDurationHours = 24;
    }

    bool hasUsableCache =
        m_recommendCache.isValid(profile.id, profile.userId, cacheDurationHours);
    if (!hasUsableCache)
    {
        hasUsableCache =
            m_recommendCache.loadFromDisk(profile.id, profile.userId,
                                          cacheDurationHours);
    }

    if (!hasUsableCache)
    {
        qDebug() << "[MediaService] Skip recommend cache item removal"
                 << "| reason=no-usable-cache"
                 << "| itemId=" << trimmedItemId;
        return;
    }

    const int previousCount = m_recommendCache.items.size();
    for (int i = m_recommendCache.items.size() - 1; i >= 0; --i)
    {
        if (m_recommendCache.items.at(i).id == trimmedItemId)
        {
            m_recommendCache.items.removeAt(i);
        }
    }

    if (m_recommendCache.items.size() == previousCount)
    {
        qDebug() << "[MediaService] Skip recommend cache item removal"
                 << "| reason=item-not-found"
                 << "| itemId=" << trimmedItemId
                 << "| cachedCount=" << previousCount;
        return;
    }

    if (m_recommendCache.items.isEmpty())
    {
        m_recommendCache.clear();
    }
    else
    {
        m_recommendCache.saveToDisk();
    }

    qDebug() << "[MediaService] Removed item from recommend cache"
             << "| itemId=" << trimmedItemId
             << "| previousCount=" << previousCount
             << "| currentCount=" << m_recommendCache.items.size();
}

void MediaService::updateRecommendCacheItem(const MediaItem &item,
                                            const QString &serverId,
                                            const QString &userId)
{
    if (item.id.isEmpty())
        return;

    int cacheDurationHours = ConfigStore::instance()
                                 ->get<QString>(ConfigKeys::DataCacheDuration, "24")
                                 .toInt();
    if (cacheDurationHours <= 0)
        cacheDurationHours = 24;

    if (!m_recommendCache.isValid(serverId, userId, cacheDurationHours) &&
        !m_recommendCache.loadFromDisk(serverId, userId, cacheDurationHours))
        return;

    for (MediaItem &cachedItem : m_recommendCache.items)
    {
        if (cachedItem.id != item.id)
            continue;

        const bool cardChanged = cachedItem.name != item.name ||
                                 cachedItem.type != item.type ||
                                 cachedItem.productionYear != item.productionYear ||
                                 cachedItem.communityRating != item.communityRating ||
                                 cachedItem.images.primaryTag != item.images.primaryTag ||
                                 cachedItem.images.thumbTag != item.images.thumbTag ||
                                 cachedItem.images.backdropTag != item.images.backdropTag ||
                                 cachedItem.images.primaryImageAspectRatio !=
                                     item.images.primaryImageAspectRatio;
        cachedItem = item;
        if (cardChanged)
        {
            m_recommendCache.saveToDisk();
            qDebug() << "[MediaService] Updated recommended card from item detail"
                     << "| itemId=" << item.id
                     << "| hasPrimaryImage=" << !item.images.primaryTag.isEmpty()
                     << "| rating=" << item.communityRating;
        }
        return;
    }
}

void MediaService::updateUserViewsCache(QList<MediaItem> views, QString serverId,
                                        QString userId, bool includesHidden)
{
    m_userViewsCache.views = std::move(views);
    m_userViewsCache.serverId = std::move(serverId);
    m_userViewsCache.userId = std::move(userId);
    m_userViewsCache.includesHidden = includesHidden;
}

void MediaService::updateUserViewsCache(MediaItem view, QString serverId,
                                        QString userId)
{
    const QString viewId = view.id.trimmed();
    const QString viewType = view.type.trimmed();
    const QString collectionType = view.collectionType.trimmed();

    if (viewId.isEmpty() || collectionType.isEmpty())
    {
        return;
    }

    if (!m_userViewsCache.isValid(serverId, userId, false) || m_userViewsCache.views.isEmpty())
    {
        qDebug() << "[MediaService] Skipping partial user view cache update"
                 << "| reason=base-cache-missing"
                 << "| itemId=" << viewId
                 << "| itemType=" << viewType
                 << "| collectionType=" << collectionType;
        return;
    }

    for (MediaItem &cachedView : m_userViewsCache.views)
    {
        if (cachedView.id == viewId)
        {
            cachedView = std::move(view);
            qDebug() << "[MediaService] Patched cached user view"
                     << "| itemId=" << viewId
                     << "| itemType=" << viewType
                     << "| collectionType=" << collectionType
                     << "| cachedCount=" << m_userViewsCache.views.size();
            return;
        }
    }

    qDebug() << "[MediaService] Skipping partial user view cache update"
             << "| reason=view-not-found"
             << "| itemId=" << viewId
             << "| itemType=" << viewType
             << "| collectionType=" << collectionType
             << "| cachedCount=" << m_userViewsCache.views.size();
}




QString RecommendCache::cacheFilePath(const QString &serverId)
{
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) +
           QStringLiteral("/qEmby_RecommendCache_%1.json").arg(serverId);
}

void RecommendCache::clear()
{
    QString cachedServerId = serverId; 
    items.clear();
    fetchTime = QDateTime();
    userId.clear();
    serverId.clear();
    requestLimit = 0;
    totalRecordCount = -1;
    if (!cachedServerId.isEmpty())
    {
        QFile::remove(cacheFilePath(cachedServerId));
    }
}

void RecommendCache::saveToDisk() const
{
    QJsonArray itemsArray;
    for (const auto &item : items)
    {
        
        QJsonObject obj;
        obj["Id"] = item.id;
        obj["Name"] = item.name;
        obj["Type"] = item.type;
        obj["ProductionYear"] = item.productionYear;
        obj["RecursiveItemCount"] = item.recursiveItemCount;
        if (item.communityRating > 0.0)
            obj["CommunityRating"] = item.communityRating;
        
        QJsonObject imgTags;
        if (!item.images.primaryTag.isEmpty())
            imgTags["Primary"] = item.images.primaryTag;
        if (!item.images.thumbTag.isEmpty())
            imgTags["Thumb"] = item.images.thumbTag;
        if (!item.images.backdropTag.isEmpty())
            imgTags["Backdrop"] = item.images.backdropTag;
        if (!imgTags.isEmpty())
            obj["ImageTags"] = imgTags;
        if (item.images.primaryImageAspectRatio > 0)
            obj["PrimaryImageAspectRatio"] = item.images.primaryImageAspectRatio;
        itemsArray.append(obj);
    }

    QJsonObject root;
    root["formatVersion"] = kRecommendCacheFormatVersion;
    root["serverId"] = serverId;
    root["userId"] = userId;
    root["requestLimit"] = requestLimit;
    root["totalRecordCount"] = totalRecordCount;
    root["fetchTime"] = fetchTime.toString(Qt::ISODate);
    root["items"] = itemsArray;

    QString filePath = cacheFilePath(serverId);
    QDir().mkpath(QFileInfo(filePath).absolutePath());
    QFile file(filePath);
    if (file.open(QIODevice::WriteOnly))
    {
        file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
        qDebug() << "[RecommendCache] Saved" << items.size() << "items to disk for server" << serverId;
    }
}

bool RecommendCache::loadFromDisk(const QString &currentServerId, const QString &currentUserId, int cacheDurationHours)
{
    QFile file(cacheFilePath(currentServerId));
    if (!file.open(QIODevice::ReadOnly))
        return false;

    QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    file.close();

    const int formatVersion = root["formatVersion"].toInt();
    if (formatVersion < kRecommendCacheFormatVersion)
    {
        qDebug() << "[RecommendCache] Disk cache format is outdated, ignoring "
                    "cache for server"
                 << currentServerId << "| cachedVersion:" << formatVersion
                 << "| requiredVersion:" << kRecommendCacheFormatVersion;
        return false;
    }

    QString cachedServerId = root["serverId"].toString();
    QString cachedUserId = root["userId"].toString();
    const int cachedRequestLimit = root["requestLimit"].toInt(0);
    QDateTime cachedTime = QDateTime::fromString(root["fetchTime"].toString(), Qt::ISODate);

    
    if (cachedServerId != currentServerId)
        return false;
    if (cachedUserId != currentUserId)
        return false;
    if (cachedTime.secsTo(QDateTime::currentDateTime()) >= cacheDurationHours * 3600)
        return false;

    QJsonArray itemsArray = root["items"].toArray();
    QList<MediaItem> loadedItems;
    loadedItems.reserve(itemsArray.size());
    for (const auto &val : itemsArray)
    {
        loadedItems.append(MediaItem::fromJson(val.toObject()));
    }

    
    items = loadedItems;
    fetchTime = cachedTime;
    serverId = cachedServerId;
    userId = cachedUserId;
    requestLimit = cachedRequestLimit;
    totalRecordCount = root["totalRecordCount"].toInt(-1);
    qDebug() << "[RecommendCache] Loaded" << items.size() << "items from disk for server" << serverId;
    return true;
}
