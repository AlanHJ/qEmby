#ifndef MEDIASERVICE_H
#define MEDIASERVICE_H

#include "../../qEmbyCore_global.h"
#include "../../models/media/mediaitem.h"
#include "../../models/media/playbackinfo.h"
#include <QHash>
#include <QCache>
#include <QImage>
#include <QObject>
#include <QList>
#include <QPixmap>
#include <QPointer>
#include <QDateTime>
#include <QFuture>
#include <QPromise>
#include <QSharedPointer>
#include <QSet>
#include <QStringList>
#include <qcorotask.h>


struct RecommendCache {
    QList<MediaItem> items;
    QDateTime fetchTime;
    QString userId;
    QString serverId;  
    int requestLimit = 0;
    int totalRecordCount = -1;

    bool isValid(const QString& currentServerId, const QString& currentUserId,
                 int hours = 24, int requiredLimit = -1) const {
        bool limitSatisfied = requiredLimit < 0;
        if (!limitSatisfied) {
            limitSatisfied = requiredLimit == 0
                                 ? requestLimit == 0
                                 : (requestLimit == 0 ||
                                    requestLimit >= requiredLimit);
        }

        return !items.isEmpty()
            && serverId == currentServerId
            && userId == currentUserId
            && limitSatisfied
            && fetchTime.secsTo(QDateTime::currentDateTime()) < hours * 3600;
    }

    void clear();
    void saveToDisk() const;
    bool loadFromDisk(const QString& currentServerId, const QString& currentUserId, int cacheDurationHours = 24);

    static QString cacheFilePath(const QString& serverId);
};

struct UserViewsCache {
    QList<MediaItem> views;
    QString userId;
    QString serverId;
    bool includesHidden = false;

    bool isValid(const QString& currentServerId, const QString& currentUserId,
                 bool requireHidden = false) const {
        return serverId == currentServerId
            && userId == currentUserId
            && (!requireHidden || includesHidden);
    }

    void clear() {
        views.clear();
        userId.clear();
        serverId.clear();
        includesHidden = false;
    }
};

struct QEMBYCORE_EXPORT DownloadedImageData {
    QByteArray data;
    QString mimeType;
    QImage preview;
    QString identity;

    bool isValid() const {
        return !data.isEmpty();
    }
};

struct QEMBYCORE_EXPORT MediaQueryPage {
    QList<MediaItem> items;
    int totalRecordCount = 0;
    int startIndex = 0;
    int limit = 0;
    bool hasTotalRecordCount = false;

    bool hasMore() const {
        return hasTotalRecordCount &&
               startIndex + items.size() < totalRecordCount;
    }
};

struct QEMBYCORE_EXPORT MediaResourceItems {
    QList<MediaItem> items;
    bool available = true;
};

class ServerManager;
class QNetworkAccessManager;
class ApiClient;
class WatchPreferences;

enum class ImageRequestPriority
{
    High,
    Normal,
    Low
};

enum class ImageFetchPolicy
{
    CachePreferred,
    NetworkOnly
};

class QEMBYCORE_EXPORT MediaService : public QObject
{
    Q_OBJECT
public:
    explicit MediaService(ServerManager* serverManager, QObject *parent = nullptr);

    
    
    
    QCoro::Task<QList<MediaItem>> getUserViews(bool includeHidden = false);
    void clearUserViewsCache();
    
    QCoro::Task<MediaQueryPage> getLibraryItemsPage(QString parentId, QString sortBy = "IsFolder,SortName", QString sortOrder = "Ascending", QString filters = "", QString includeItemTypes = "", int startIndex = 0, int limit = 50, bool recursive = false, bool includeChildCount = false, QObject* requestContext = nullptr, bool includePeople = false);
    QCoro::Task<QList<MediaItem>> getLibraryItems(QString parentId, QString sortBy = "IsFolder,SortName", QString sortOrder = "Ascending", QString filters = "", QString includeItemTypes = "", int startIndex = 0, int limit = 50, bool recursive = false, bool includeChildCount = false);
    
    QCoro::Task<QList<MediaItem>> getResumeItems(int limit = 0, QString sortBy = "", QString sortOrder = "",
                                                  bool includePlayback = true);
    QCoro::Task<QList<MediaItem>> getLatestItems(int limit = 1000, QString sortBy = "DateCreated", QString sortOrder = "Descending");
    
    
    QCoro::Task<QList<MediaItem>> getFeaturedCandidates();
    QCoro::Task<QList<MediaItem>> getFeaturedItemsByIds(QStringList itemIds);
    
    
    QCoro::Task<MediaItem> getFeaturedItemMetadata(MediaItem item);
    QCoro::Task<QList<MediaItem>> getPlayedItems(int limit = 0, QString sortBy = "DatePlayed", QString sortOrder = "Descending");
    QCoro::Task<QList<MediaItem>> getRecommendedMovies(int limit = 1000, const QString& sortBy = "Random", const QString& sortOrder = "Ascending");
    QCoro::Task<MediaQueryPage> getResumeItemsPage(QString sortBy = "", QString sortOrder = "", int startIndex = 0, int limit = 50);
    QCoro::Task<MediaQueryPage> getLatestItemsPage(QString sortBy = "DateCreated", QString sortOrder = "Descending", int startIndex = 0, int limit = 50);
    QCoro::Task<MediaQueryPage> getPlayedItemsPage(QString sortBy = "DatePlayed", QString sortOrder = "Descending", int startIndex = 0, int limit = 50);
    QCoro::Task<MediaQueryPage> getRecommendedMoviesPage(int startIndex, int limit);
    QCoro::Task<QList<MediaItem>> resolveCompletedItems(QList<MediaItem> items);
    
    QCoro::Task<QList<MediaItem>> searchMedia(QString searchTerm, QString includeItemTypes = "Movie,Series,BoxSet,Person", QString sortBy = "", QString sortOrder = "Ascending", int limit = 50, QStringList libraryIds = {});

    QCoro::Task<MediaItem> getItemDetail(QString itemId);
    QCoro::Task<MediaItem> getSeriesDetail(QString seriesId);
    QCoro::Task<double> getItemCommunityRating(QString itemId);
    QCoro::Task<QList<MediaItem>> getItemsByIds(
        QStringList itemIds, QString fields = QStringLiteral("Overview"));
    
    QCoro::Task<PlaybackInfo> getPlaybackInfo(QString itemId, bool liveTv = false, QObject* requestContext = nullptr,
                                               VideoTranscodeRequest transcode = {});
    QCoro::Task<void> closeLiveStream(QString liveStreamId);
    QCoro::Task<void> discardPlaybackSources(QList<MediaSourceInfo> sources);
    QCoro::Task<MediaResourceItems> getLiveTvChannels(int limit = 60);
    QCoro::Task<MediaResourceItems> getMusicAlbums(int limit = 30);
    QCoro::Task<QList<MediaItem>> getAlbumTracks(QString albumId, QObject* requestContext = nullptr);

    
    
    
    QCoro::Task<QList<MediaItem>> getSeasons(const QString& seriesId);
    QCoro::Task<QList<MediaItem>> getEpisodes(const QString& seriesId, const QString& seasonId, const QString& sortBy = "ParentIndexNumber,IndexNumber", const QString& sortOrder = "Ascending");
    
    
    QCoro::Task<QList<MediaItem>> getNextUp(const QString& seriesId = "");

    QCoro::Task<QList<MediaItem>> getAdditionalParts(QString itemId);
    
    QString additionalPartsOwnerId(const QString& itemId) const;
    void rememberAdditionalParts(const QString& itemId, const QList<MediaItem>& parts);

    
    QCoro::Task<bool> toggleFavorite(QString itemId, bool isFavorite);
    
    
    QCoro::Task<void> markAsPlayed(const QString& itemId);
    QCoro::Task<void> markAsUnplayed(const QString& itemId);
    QCoro::Task<void> removeFromResume(const QString& itemId);

    
    void clearRecommendCache();
    void removeRecommendCacheItem(const QString& itemId);

    QCoro::Task<QList<MediaItem>> getSimilarItems(const QString& itemId, int limit = 15);
    QCoro::Task<QList<MediaItem>> getItemCollections(const QString& itemId);
    QCoro::Task<QList<MediaItem>> getCollectionItems(const QString& collectionId);
    QCoro::Task<MediaQueryPage> getItemsByPersonPage(QString personId, QString sortBy = "SortName", QString sortOrder = "Ascending", int startIndex = 0, int limit = 0);
    QCoro::Task<QList<MediaItem>> getItemsByPerson(QString personId, QString sortBy = "SortName", QString sortOrder = "Ascending");
    QCoro::Task<MediaQueryPage> getItemsByFilterPage(const QString& genreFilter = "", const QString& tagFilter = "", const QString& studioFilter = "", const QString& sortBy = "SortName", const QString& sortOrder = "Ascending", int startIndex = 0, int limit = 0);
    QCoro::Task<QList<MediaItem>> getItemsByFilter(const QString& genreFilter = "", const QString& tagFilter = "", const QString& studioFilter = "", const QString& sortBy = "SortName", const QString& sortOrder = "Ascending", int limit = 0);

    QCoro::Task<QPixmap> fetchImage(QString itemId, QString imageType,
                                    QString imageTag, int maxWidth,
                                    int imageIndex = -1,
                                    ImageRequestPriority priority =
                                        ImageRequestPriority::Normal,
                                    QObject* requestContext = nullptr,
                                    ImageFetchPolicy fetchPolicy =
                                        ImageFetchPolicy::CachePreferred);
    QCoro::Task<QPixmap> fetchImageByUrl(QString imageUrl);
    QCoro::Task<DownloadedImageData> fetchImageData(QString itemId, QString imageType,
        QString imageTag, int maxWidth, ImageRequestPriority priority = ImageRequestPriority::Normal,
        QObject* requestContext = nullptr, ImageFetchPolicy policy = ImageFetchPolicy::CachePreferred);
    QCoro::Task<DownloadedImageData> downloadImageByUrl(QString imageUrl);
    void clearImageCaches();
    void invalidateImageCache(QString itemId, QString imageType,
                              int imageIndex = -1);
    
    enum class FavoriteFields { Cards, WithPlayback };
    QCoro::Task<MediaQueryPage> getFavoriteItemsPage(
        QString type, QString sortBy, QString sortOrder, int startIndex, int limit,
        FavoriteFields fields = FavoriteFields::WithPlayback);
    QCoro::Task<QList<MediaItem>> getFavoriteMovies(int limit = 50, QString sortBy = "SortName", QString sortOrder = "Ascending");
    QCoro::Task<QList<MediaItem>> getFavoriteSeries(int limit = 50, QString sortBy = "SortName", QString sortOrder = "Ascending");
    QCoro::Task<QList<MediaItem>> getFavoriteCollections(int limit = 50, QString sortBy = "SortName", QString sortOrder = "Ascending");
    
    
    QCoro::Task<QList<MediaItem>> getFavoritePlaylists(int limit = 50, QString sortBy = "SortName", QString sortOrder = "Ascending");
    QCoro::Task<QList<MediaItem>> getFavoriteFolders(int limit = 50, QString sortBy = "SortName", QString sortOrder = "Ascending");
    
    QCoro::Task<QList<MediaItem>> getFavoritePeople(int limit = 50, QString sortBy = "SortName", QString sortOrder = "Ascending");

    QString getStreamUrl(const QString& itemId, const QString& mediaSourceId) const;
    QString getStreamUrl(const QString& itemId, const MediaSourceInfo& sourceInfo) const;
    QString playbackResourceUrl(const QString& resource) const;

    QCoro::Task<QString> reportPlaybackStart(QString itemId, QString mediaSourceId, long long positionTicks,
        QString negotiatedSessionId = {}, bool audio = false, bool canSeek = true, QString liveStreamId = {},
        bool transcoding = false);
    QCoro::Task<void> reportPlaybackProgress(QString itemId, QString mediaSourceId, long long positionTicks, bool isPaused, QString playSessionId);
    QCoro::Task<void> reportPlaybackStopped(QString itemId, QString mediaSourceId, long long positionTicks, QString playSessionId);

Q_SIGNALS:
    
    void recommendCacheCleared();
    void itemDetailFetched(const MediaItem& item, const QString& serverId,
                           const QString& userId);
    void imageInvalidated(const QString& itemId);
    void libraryArtworkPage(const QString& libraryId, const QList<MediaItem>& items,
                            int startIndex, int total, bool completeScope);

private:
    struct InFlightImageRequest {
        quint64 requestId = 0;
        
        
        QFuture<QImage> future;
    };

    struct PendingImageNetworkSlot {
        quint64 requestId = 0;
        ImageRequestPriority priority = ImageRequestPriority::Normal;
        bool hasRequestContext = false;
        QPointer<QObject> requestContext;
        QSharedPointer<QPromise<bool>> promise;
    };

    ServerManager* m_serverManager;
    QNetworkAccessManager* m_imageManager;
    RecommendCache m_recommendCache; 
    quint64 m_recommendGeneration = 0;
    QSharedPointer<WatchPreferences> m_recommendPreferences;
    UserViewsCache m_userViewsCache;
    struct SeriesDetail {
        MediaItem item;
        QDateTime expires;
    };
    QCache<QString, SeriesDetail> m_seriesDetails{32};
    QHash<QString, QFuture<MediaItem>> m_seriesRequests;
    QHash<QString, QString> m_additionalPartOwners;
    QHash<QString, QSharedPointer<ApiClient>> m_liveStreams;
    QHash<QString, QSharedPointer<ApiClient>> m_playbackClients;
    struct PlaybackTraits {
        bool audio = false;
        bool canSeek = true;
        QString playMethod;
        QString encodingDeviceId;
    };
    QHash<QString, PlaybackTraits> m_playbackTraits;
    QStringList m_playbackClientOrder;
    quint64 m_additionalPartsGeneration = 0;
    quint64 m_userViewsCacheGeneration = 0;
    QHash<QString, quint64> m_invalidatedImageRequestVersions;
    
    
    
    QCache<QString, QImage> m_decodedImageCache;
    QCache<QString, QByteArray> m_rawImageCache{32768};
    QHash<QString, int> m_rawImageRequests;
    QString rawImageKey(QString itemId, QString type, QString tag, int width) const;
    QCoro::Task<void> releaseLiveStreams(QList<MediaSourceInfo> sources, QSharedPointer<ApiClient> client);
    QHash<QString, InFlightImageRequest> m_inFlightImageRequests;
    quint64 m_imageCacheGeneration = 0;
    quint64 m_nextInFlightImageRequestId = 0;
    quint64 m_nextImageNetworkSlotRequestId = 0;
    quint64 m_nextImageRequestVersion = 0;
    QList<PendingImageNetworkSlot> m_pendingImageNetworkSlots;
    QSet<quint64> m_grantedImageNetworkSlots;
    int m_activeImageNetworkRequests = 0;
    bool m_dispatchingImageNetworkSlots = false;
    
    
    void ensureValidProfile() const;
    QCoro::Task<WatchPreferences> getWatchPreferences();
    QCoro::Task<MediaQueryPage> fetchItemPage(QString basePath,
                                              int startIndex, int limit,
                                              QString context, QPointer<QObject> requestContext = {});
    QCoro::Task<QList<MediaItem>> fetchPagedItemList(QString basePath,
                                                     int requestedLimit,
                                                     QString context,
                                                     bool deduplicateItems = false);
    void updateUserViewsCache(QList<MediaItem> views, QString serverId,
                              QString userId, bool includesHidden);
    void updateUserViewsCache(MediaItem view, QString serverId,
                              QString userId);
    void updateRecommendCacheItem(const MediaItem& item, const QString& serverId,
                                  const QString& userId);
    void removeInFlightImageRequest(const QString& cacheKey,
                                    quint64 requestId);
    QFuture<bool> acquireImageNetworkSlot(
        ImageRequestPriority priority,
        QPointer<QObject> requestContext,
        bool hasRequestContext,
        quint64* outRequestId);
    void releaseImageNetworkSlot(quint64 requestId);
    void dispatchPendingImageNetworkSlots();
};

#endif 
