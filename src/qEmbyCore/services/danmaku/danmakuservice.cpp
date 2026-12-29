#include "danmakuservice.h"
#include "danmakumatchpolicy.h"
#include "../media/mediaservice.h"
#include <QElapsedTimer>
#include <QTimer>

#include "../../api/networkmanager.h"
#include "../../api/networkrequesterror.h"
#include "../../config/config_keys.h"
#include "../../config/configstore.h"
#include "../../models/media/mediaitem.h"
#include "../manager/servermanager.h"
#include "dandanplayprovider.h"
#include "danmakuasscomposer.h"
#include "danmakucachestore.h"
#include "danmakusettings.h"
#include "danmuapiprovider.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QMutexLocker>
#include <QPromise>
#include <QPointer>
#include <QRegularExpression>
#include <QSet>
#include <QSharedPointer>
#include <QStandardPaths>
#include <QXmlStreamReader>
#include <QtConcurrent/QtConcurrent>
#include <algorithm>
#include <exception>
#include <limits>
#include <optional>
#include <qcorofuture.h>
#include <stdexcept>
#include <utility>

namespace
{

constexpr auto kLocalDanmakuProvider = "local-file";
constexpr auto kDanmakuSourceModePreferOnline = "prefer-online";
constexpr auto kDanmakuSourceModePreferLocal = "prefer-local";
constexpr auto kDanmakuSourceModeOnlineOnly = "online-only";
constexpr auto kDanmakuSourceModeLocalOnly = "local-only";
constexpr int kDanmakuAssRenderVersion = 7;

QStringList parseBlockedKeywords(const QString &value)
{
    QString normalized = value;
    normalized.replace('\n', ',');
    QStringList parts = normalized.split(',', Qt::SkipEmptyParts);
    for (QString &part : parts)
    {
        part = part.trimmed();
    }
    parts.removeAll(QString());
    parts.removeDuplicates();
    return parts;
}

QString providerKey(const QString &serverId, const char *baseKey)
{
    return ConfigKeys::forServer(serverId, baseKey);
}

QString preferredProviderTitle(const DanmakuMatchCandidate &candidate)
{
    return candidate.displayText().trimmed();
}

QString safeDirectoryComponent(QString value)
{
    value = value.trimmed();
    value.replace(QRegularExpression(QStringLiteral(R"([^A-Za-z0-9._-])")), QStringLiteral("_"));
    return value.isEmpty() ? QStringLiteral("default") : value;
}

QString legacyLocalDanmakuRootPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/danmaku/local");
}

QString preferredLocalDanmakuRootPath()
{
    const QString appDir = QDir::cleanPath(QCoreApplication::applicationDirPath());
    if (appDir.isEmpty())
    {
        return legacyLocalDanmakuRootPath();
    }

    return QDir(appDir).filePath(QStringLiteral("qEmby-data/danmaku/local"));
}

QString legacyLocalDanmakuDirectoryPath(QString serverId)
{
    return QDir(legacyLocalDanmakuRootPath()).filePath(safeDirectoryComponent(serverId));
}

bool copyDirectoryRecursively(const QString &sourcePath, const QString &targetPath)
{
    const QDir sourceDir(sourcePath);
    if (!sourceDir.exists())
    {
        return false;
    }

    if (!QDir().mkpath(targetPath))
    {
        return false;
    }

    const QFileInfoList entries = sourceDir.entryInfoList(QDir::NoDotAndDotDot | QDir::AllEntries);
    for (const QFileInfo &entry : entries)
    {
        const QString sourceEntryPath = entry.absoluteFilePath();
        const QString targetEntryPath = QDir(targetPath).filePath(entry.fileName());

        if (entry.isDir())
        {
            if (!copyDirectoryRecursively(sourceEntryPath, targetEntryPath))
            {
                return false;
            }
            continue;
        }

        if (QFile::exists(targetEntryPath))
        {
            continue;
        }
        if (!QFile::copy(sourceEntryPath, targetEntryPath))
        {
            return false;
        }
    }
    return true;
}

QString normalizedSourceMode(QString value)
{
    value = value.trimmed().toLower();
    if (value == QLatin1String(kDanmakuSourceModePreferLocal) || value == QLatin1String(kDanmakuSourceModePreferOnline) ||
        value == QLatin1String(kDanmakuSourceModeOnlineOnly) || value == QLatin1String(kDanmakuSourceModeLocalOnly))
    {
        return value;
    }
    return QString::fromLatin1(kDanmakuSourceModePreferLocal);
}

QString endpointDisplayName(const DanmakuProviderConfig &config)
{
    const QString endpointName = config.endpointName.trimmed();
    if (!endpointName.isEmpty())
    {
        return endpointName;
    }

    const QString baseUrl = config.baseUrl.trimmed();
    return baseUrl.isEmpty() ? config.provider.trimmed() : baseUrl;
}

DanmakuProviderConfig providerConfigFromServerDefinition(const DanmakuServerDefinition &server, const QString &serverId,
                                                         bool allowLegacyCredentialFallback)
{
    auto *store = ConfigStore::instance();
    DanmakuProviderConfig config;
    config.provider =
        server.provider.trimmed().isEmpty() ? QStringLiteral("dandanplay") : server.provider.trimmed().toLower();
    config.baseUrl =
        server.baseUrl.trimmed().isEmpty() ? QStringLiteral("https://api.dandanplay.net") : server.baseUrl.trimmed();
    config.endpointId = server.id.trimmed();
    config.endpointName = server.displayName();
    config.enabled = server.enabled;
    config.appId = server.appId.trimmed();
    config.appSecret = server.appSecret.trimmed();
    config.accessToken = server.accessToken.trimmed();

    if (server.builtIn)
    {
        config.appId = server.appId.trimmed();
        config.appSecret = server.appSecret.trimmed();
    }
    else if (allowLegacyCredentialFallback)
    {
        if (config.appId.isEmpty())
        {
            config.appId = store->get<QString>(providerKey(serverId, ConfigKeys::DanmakuProviderAppId));
        }
        if (config.appSecret.isEmpty())
        {
            config.appSecret = store->get<QString>(providerKey(serverId, ConfigKeys::DanmakuProviderAppSecret));
        }
    }

    config.contentScope = server.contentScope.trimmed().toLower();
    config.withRelated = store->get<bool>(providerKey(serverId, ConfigKeys::DanmakuWithRelated), true);
    config.cacheHours =
        store->get<QString>(providerKey(serverId, ConfigKeys::DanmakuCacheHours), QStringLiteral("24")).toInt();
    return config;
}

void applyEndpointMetadata(DanmakuMatchCandidate *candidate, const DanmakuProviderConfig &config)
{
    if (!candidate)
    {
        return;
    }

    if (candidate->cacheScope.trimmed().isEmpty())
    {
        candidate->cacheScope = config.cacheScope();
    }
    if (candidate->endpointId.trimmed().isEmpty())
    {
        candidate->endpointId = config.endpointId.trimmed();
    }
    if (candidate->endpointName.trimmed().isEmpty())
    {
        candidate->endpointName = endpointDisplayName(config);
    }
}

bool candidateBelongsToConfig(const DanmakuMatchCandidate &candidate, const DanmakuProviderConfig &config)
{
    if (candidate.provider != config.provider) return false;
    const QString endpointId = candidate.endpointId.trimmed();
    if (!endpointId.isEmpty())
    {
        return endpointId == config.endpointId.trimmed();
    }

    const QString cacheScope = candidate.cacheScope.trimmed();
    if (cacheScope.isEmpty())
    {
        return false;
    }
    if (cacheScope == config.cacheScope())
    {
        return true;
    }
    const QString legacyBaseUrlScope = config.baseUrl.trimmed().toLower();
    return !legacyBaseUrlScope.isEmpty() && cacheScope == legacyBaseUrlScope;
}

QString localCandidateTitle(const QFileInfo &fileInfo)
{
    QString title = fileInfo.completeBaseName().trimmed();
    if (title.endsWith(QStringLiteral(".danmaku"), Qt::CaseInsensitive))
    {
        title.chop(QStringLiteral(".danmaku").size());
    }
    return title.trimmed().isEmpty() ? fileInfo.fileName() : title.trimmed();
}

QString firstNonEmpty(std::initializer_list<QString> values)
{
    for (const QString &value : values)
    {
        if (!value.trimmed().isEmpty())
        {
            return value.trimmed();
        }
    }
    return {};
}

QString jsonStringField(const QJsonObject &obj, std::initializer_list<const char *> keys)
{
    for (const char *key : keys)
    {
        const QString value = obj.value(QLatin1String(key)).toVariant().toString().trimmed();
        if (!value.isEmpty())
        {
            return value;
        }
    }
    return {};
}

int jsonIntField(const QJsonObject &obj, std::initializer_list<const char *> keys, int defaultValue = 0)
{
    for (const char *key : keys)
    {
        const QJsonValue value = obj.value(QLatin1String(key));
        if (!value.isUndefined() && !value.isNull())
        {
            return value.toVariant().toInt();
        }
    }
    return defaultValue;
}

qint64 jsonLongField(const QJsonObject &obj, std::initializer_list<const char *> keys, qint64 defaultValue = 0)
{
    for (const char *key : keys)
    {
        const QJsonValue value = obj.value(QLatin1String(key));
        if (!value.isUndefined() && !value.isNull())
        {
            return value.toVariant().toLongLong();
        }
    }
    return defaultValue;
}

QColor parseColor(const QJsonValue &value)
{
    if (value.isString())
    {
        const QColor color(value.toString());
        if (color.isValid())
        {
            return color;
        }

        bool ok = false;
        const uint rgb = value.toString().toUInt(&ok, 10);
        if (ok)
        {
            return QColor::fromRgb(rgb);
        }
    }

    bool ok = false;
    const uint rgb = value.toVariant().toUInt(&ok);
    return ok ? QColor::fromRgb(rgb) : QColor(Qt::white);
}

bool contentScopeAllowsContext(const DanmakuProviderConfig &config, const DanmakuMediaContext &context)
{
    if (config.contentScope.compare(QStringLiteral("anime"), Qt::CaseInsensitive) != 0 || context.genres.isEmpty())
    {
        return true;
    }
    if (std::any_of(context.genres.cbegin(), context.genres.cend(), MediaItem::isAnimationCategory))
    {
        return true;
    }

    const bool hasTmdbId = context.isEpisode() ? !context.seriesTmdbId.isEmpty() :
                             !context.providerIds.value(QStringLiteral("Tmdb")).toString().trimmed().isEmpty() ||
                           !context.providerIds.value(QStringLiteral("TMDb")).toString().trimmed().isEmpty() ||
                           !context.providerIds.value(QStringLiteral("tmdb")).toString().trimmed().isEmpty();
    const bool localFileAccessible = !context.path.trimmed().isEmpty() && QFileInfo(context.path.trimmed()).isFile();
    const bool remoteSampleAvailable = context.fileSize > 0 && !context.mediaUrl.trimmed().isEmpty();
    const bool canUseFileFingerprint = localFileAccessible || remoteSampleAvailable;
    
    
    
    return hasTmdbId || canUseFileFingerprint;
}

int countAssDialogueLines(const QByteArray &rawData)
{
    int dialogueCount = 0;
    const QList<QByteArray> lines = rawData.split('\n');
    for (QByteArray line : lines)
    {
        line = line.trimmed();
        if (line.toLower().startsWith("dialogue:"))
        {
            ++dialogueCount;
        }
    }
    return dialogueCount;
}

int countAssDialogueLinesFromFile(const QString &filePath)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        return 0;
    }
    return countAssDialogueLines(file.readAll());
}

void updateCommentCountFromAss(DanmakuLoadResult *result)
{
    if (!result || result->commentCount > 0 || result->assFilePath.isEmpty())
    {
        return;
    }

    result->commentCount = countAssDialogueLinesFromFile(result->assFilePath);
}

bool isSupportedLocalDanmakuFile(const QFileInfo &fileInfo)
{
    if (!fileInfo.isFile())
    {
        return false;
    }

    const QString suffix = fileInfo.suffix().trimmed().toLower();
    return suffix == QLatin1String("ass") || suffix == QLatin1String("json") || suffix == QLatin1String("xml");
}

QList<DanmakuMatchCandidate> searchLocalDanmakuCandidates(const QString &directoryPath,
                                                          const DanmakuMediaContext &context,
                                                          const QString &manualKeyword)
{
    struct IndexedLocalFile
    {
        QString path;
        QString title;
        int seasonNumber = -1;
        int episodeNumber = -1;
    };
    struct LocalIndexCacheEntry
    {
        QDateTime indexedAt;
        QList<IndexedLocalFile> files;
    };
    static QMutex indexMutex;
    static QHash<QString, LocalIndexCacheEntry> indexCache;

    QList<DanmakuMatchCandidate> candidates;
    const QDir dir(directoryPath);
    if (!dir.exists())
    {
        return candidates;
    }

    QList<IndexedLocalFile> indexedFiles;
    bool indexCacheHit = false;
    {
        QMutexLocker locker(&indexMutex);
        const auto existing = indexCache.constFind(directoryPath);
        if (existing != indexCache.constEnd() && existing->indexedAt.secsTo(QDateTime::currentDateTimeUtc()) < 60)
        {
            indexedFiles = existing->files;
            indexCacheHit = true;
        }
    }

    if (!indexCacheHit)
    {
        QDirIterator iterator(directoryPath, QDir::Files, QDirIterator::Subdirectories);
        while (iterator.hasNext())
        {
            iterator.next();
            const QFileInfo fileInfo = iterator.fileInfo();
            if (!isSupportedLocalDanmakuFile(fileInfo))
            {
                continue;
            }
            IndexedLocalFile indexed;
            indexed.path = fileInfo.canonicalFilePath();
            if (indexed.path.isEmpty())
            {
                indexed.path = fileInfo.absoluteFilePath();
            }
            indexed.title = localCandidateTitle(fileInfo);
            const DanmakuTitle parsed(indexed.title);
            indexed.seasonNumber = parsed.season;
            indexed.episodeNumber = parsed.episode;
            indexedFiles.append(indexed);
        }
        QMutexLocker locker(&indexMutex);
        indexCache.insert(directoryPath, {QDateTime::currentDateTimeUtc(), indexedFiles});
    }

    const DanmakuMatchPolicy policy(DanmakuMatchPolicy(context).searchContext(manualKeyword));
    candidates.reserve(indexedFiles.size());
    for (const IndexedLocalFile &indexed : std::as_const(indexedFiles))
    {
        DanmakuMatchCandidate candidate;
        candidate.provider = QString::fromLatin1(kLocalDanmakuProvider);
        candidate.cacheScope = QDir::fromNativeSeparators(directoryPath);
        candidate.targetId = indexed.path;
        candidate.title = indexed.title;
        candidate.seasonNumber = indexed.seasonNumber;
        candidate.episodeNumber = indexed.episodeNumber;
        candidate.matchReason = QStringLiteral("local-file");
        policy.evaluate(candidate);
        if (candidate.isValid())
        {
            candidates.append(candidate);
        }
    }

    return candidates;
}

bool parsePField(QString p, qint64 *timeMs, int *mode, QColor *color, int *fontLevel, QDateTime *createdAt)
{
    if (!timeMs || !mode || !color || !fontLevel || !createdAt)
    {
        return false;
    }

    const QStringList parts = p.split(',', Qt::KeepEmptyParts);
    if (parts.isEmpty())
    {
        return false;
    }

    *timeMs = static_cast<qint64>(parts[0].toDouble() * 1000.0);
    if (parts.size() > 1)
    {
        bool ok = false;
        const int parsedMode = parts[1].toInt(&ok);
        if (ok)
        {
            *mode = parsedMode;
        }
    }

    const bool looksLikeBilibiliLayout = parts.size() >= 8;
    if (looksLikeBilibiliLayout)
    {
        if (parts.size() > 2)
        {
            bool ok = false;
            const int parsedFontLevel = parts[2].toInt(&ok);
            if (ok)
            {
                *fontLevel = parsedFontLevel;
            }
        }
        if (parts.size() > 3)
        {
            *color = parseColor(parts[3]);
        }
        if (parts.size() > 4)
        {
            bool ok = false;
            const qint64 timestamp = parts[4].toLongLong(&ok);
            if (ok && timestamp > 0)
            {
                *createdAt = QDateTime::fromSecsSinceEpoch(timestamp, QTimeZone(0));
            }
        }
        return true;
    }

    if (parts.size() > 2)
    {
        *color = parseColor(parts[2]);
    }
    if (parts.size() > 3)
    {
        bool ok = false;
        const int parsedFontLevel = parts[3].toInt(&ok);
        if (ok)
        {
            *fontLevel = parsedFontLevel;
        }
    }
    return true;
}

DanmakuComment commentFromJsonObject(const QJsonObject &obj)
{
    DanmakuComment comment;
    comment.text = firstNonEmpty({jsonStringField(obj, {"m", "text", "comment", "content"})});

    const QString p = jsonStringField(obj, {"p"});
    if (!p.isEmpty())
    {
        parsePField(p, &comment.timeMs, &comment.mode, &comment.color, &comment.fontLevel, &comment.createdAt);
    }
    else
    {
        comment.timeMs = jsonLongField(obj, {"timeMs", "time", "position"}, 0);
        if (comment.timeMs > 0 && comment.timeMs < 1000)
        {
            comment.timeMs *= 1000;
        }
        comment.mode = jsonIntField(obj, {"mode", "positionType"}, 1);
        comment.color = parseColor(obj.value(QStringLiteral("color")));
        comment.fontLevel = jsonIntField(obj, {"size", "fontLevel"}, 25);

        const QString createdAtString = jsonStringField(obj, {"dateTime", "createdAt", "date", "timeStamp"});
        if (!createdAtString.isEmpty())
        {
            comment.createdAt = QDateTime::fromString(createdAtString, Qt::ISODate);
            if (!comment.createdAt.isValid())
            {
                bool ok = false;
                const qint64 timestamp = createdAtString.toLongLong(&ok);
                if (ok && timestamp > 0)
                {
                    comment.createdAt = QDateTime::fromSecsSinceEpoch(timestamp, QTimeZone(0));
                }
            }
        }
        else
        {
            const QJsonValue createdAtValue = obj.value(QStringLiteral("timeStamp"));
            const qint64 timestamp = createdAtValue.toVariant().toLongLong();
            if (timestamp > 0)
            {
                comment.createdAt = QDateTime::fromSecsSinceEpoch(timestamp, QTimeZone(0));
            }
        }
    }

    comment.sender = jsonStringField(obj, {"sender", "user", "author", "nickname"});
    return comment;
}

QList<DanmakuComment> parseLocalJsonComments(const QByteArray &rawData)
{
    QList<DanmakuComment> comments;
    const QJsonDocument document = QJsonDocument::fromJson(rawData);
    if (document.isNull())
    {
        return comments;
    }

    QJsonArray array;
    if (document.isArray())
    {
        array = document.array();
    }
    else
    {
        const QJsonObject root = document.object();
        array = root.value(QStringLiteral("comments")).toArray();
        if (array.isEmpty())
        {
            array = root.value(QStringLiteral("data")).toArray();
        }
        if (array.isEmpty())
        {
            array = root.value(QStringLiteral("result")).toArray();
        }
    }

    comments.reserve(array.size());
    for (const QJsonValue &value : array)
    {
        const DanmakuComment comment = commentFromJsonObject(value.toObject());
        if (comment.isValid())
        {
            comments.append(comment);
        }
    }
    return comments;
}

QList<DanmakuComment> parseLocalXmlComments(const QByteArray &rawData)
{
    QList<DanmakuComment> comments;
    QXmlStreamReader reader(rawData);
    while (!reader.atEnd())
    {
        reader.readNext();
        if (!reader.isStartElement() || reader.name() != QLatin1String("d"))
        {
            continue;
        }

        DanmakuComment comment;
        const QString p = reader.attributes().value(QStringLiteral("p")).toString();
        parsePField(p, &comment.timeMs, &comment.mode, &comment.color, &comment.fontLevel, &comment.createdAt);
        comment.text = reader.readElementText().trimmed();
        if (comment.isValid())
        {
            comments.append(comment);
        }
    }
    return comments;
}

} 

DanmakuService::DanmakuService(NetworkManager *networkManager, ServerManager *serverManager,
                               QObject *parent, MediaService *mediaService)
    : QObject(parent), m_mediaService(mediaService), m_serverManager(serverManager),
      m_dandanplayProvider(new DandanplayProvider(networkManager)),
      m_danmuApiProvider(new DanmuApiProvider(networkManager)), m_cacheStore(new DanmakuCacheStore())
{
}

DanmakuService::~DanmakuService()
{
    delete m_dandanplayProvider;
    delete m_danmuApiProvider;
    delete m_cacheStore;
}

DanmakuMatchCandidate DanmakuService::createLocalFileCandidate(QString filePath)
{
    DanmakuMatchCandidate candidate;
    const QFileInfo fileInfo(filePath.trimmed());
    if (!fileInfo.exists() || !fileInfo.isFile() || !isSupportedLocalDanmakuFile(fileInfo))
    {
        return candidate;
    }

    candidate.provider = QString::fromLatin1(kLocalDanmakuProvider);
    candidate.targetId = fileInfo.canonicalFilePath();
    if (candidate.targetId.isEmpty())
    {
        candidate.targetId = fileInfo.absoluteFilePath();
    }
    candidate.cacheScope = QDir::fromNativeSeparators(fileInfo.absolutePath());
    candidate.title = localCandidateTitle(fileInfo);
    candidate.matchReason = QStringLiteral("manual-local-file");
    const DanmakuTitle parsed(candidate.title);
    candidate.seasonNumber = parsed.season;
    candidate.episodeNumber = parsed.episode;
    return candidate;
}

QString DanmakuService::localDanmakuDirectoryPath(QString serverId)
{
    return QDir(preferredLocalDanmakuRootPath()).filePath(safeDirectoryComponent(serverId));
}

bool DanmakuService::ensureLocalDanmakuDirectory(QString serverId)
{
    const QString targetPath = localDanmakuDirectoryPath(serverId);
    if (QDir(targetPath).exists())
    {
        return true;
    }

    const QString legacyPath = legacyLocalDanmakuDirectoryPath(serverId);
    if (QDir(legacyPath).exists())
    {
        const QString targetParentPath = QFileInfo(targetPath).absolutePath();
        if (QDir().mkpath(targetParentPath) && QDir().rename(legacyPath, targetPath))
        {
            qDebug().noquote() << "[Danmaku][Service] Migrated local danmaku directory"
                               << "| from:" << legacyPath << "| to:" << targetPath;
            return true;
        }

        if (copyDirectoryRecursively(legacyPath, targetPath))
        {
            qDebug().noquote() << "[Danmaku][Service] Copied legacy local danmaku directory"
                               << "| from:" << legacyPath << "| to:" << targetPath;
            return true;
        }

        qWarning().noquote() << "[Danmaku][Service] Failed to migrate legacy local danmaku directory"
                             << "| from:" << legacyPath << "| to:" << targetPath;
    }

    const bool created = QDir().mkpath(targetPath);
    if (!created)
    {
        qWarning().noquote() << "[Danmaku][Service] Failed to create local danmaku directory"
                             << "| path:" << targetPath;
    }
    return created;
}

DanmakuRenderOptions DanmakuService::renderOptions(QString serverId) const
{
    DanmakuRenderOptions options;
    auto *store = ConfigStore::instance();
    options.enabled = store->get<bool>(ConfigKeys::PlayerDanmakuEnabled, false);
    if (!serverId.isEmpty())
        options.enabled = store->get<bool>(providerKey(serverId, ConfigKeys::PlayerDanmakuEnabled), options.enabled);
    options.opacity = store->get<QString>(ConfigKeys::PlayerDanmakuOpacity, QString::number(options.opacity * 100)).toDouble() / 100.0;
    options.fontScale =
        store->get<QString>(ConfigKeys::PlayerDanmakuFontScale, QString::number(options.fontScale * 100)).toDouble() / 100.0;
    options.fontWeight = store->get<QString>(ConfigKeys::PlayerDanmakuFontWeight, QString::number(options.fontWeight)).toInt();
    options.outlineSize =
        store->get<QString>(ConfigKeys::PlayerDanmakuOutlineSize, QString::number(options.outlineSize * 10)).toDouble() / 10.0;
    options.shadowOffset =
        store->get<QString>(ConfigKeys::PlayerDanmakuShadowOffset, QString::number(options.shadowOffset * 10)).toDouble() / 10.0;
    options.areaPercent = store->get<QString>(ConfigKeys::PlayerDanmakuAreaPercent, QString::number(options.areaPercent)).toInt();
    options.density = store->get<QString>(ConfigKeys::PlayerDanmakuDensity, QString::number(options.density)).toInt();
    options.speedScale =
        store->get<QString>(ConfigKeys::PlayerDanmakuSpeedScale, QString::number(options.speedScale * 100)).toDouble() / 100.0;
    options.offsetMs = store->get<QString>(ConfigKeys::PlayerDanmakuOffsetMs, QString::number(options.offsetMs)).toInt();
    options.hideScroll = store->get<bool>(ConfigKeys::PlayerDanmakuHideScroll, options.hideScroll);
    options.hideTop = store->get<bool>(ConfigKeys::PlayerDanmakuHideTop, options.hideTop);
    options.hideBottom = store->get<bool>(ConfigKeys::PlayerDanmakuHideBottom, options.hideBottom);
    options.dualSubtitle = store->get<bool>(ConfigKeys::PlayerDanmakuDualSubtitle, options.dualSubtitle);
    options.blockedKeywords = parseBlockedKeywords(store->get<QString>(ConfigKeys::PlayerDanmakuBlockedKeywords));
    return options;
}

DanmakuProviderConfig DanmakuService::providerConfig(QString serverId) const
{
    DanmakuProviderConfig config;
    if (!m_serverManager)
    {
        return config;
    }

    if (serverId.trimmed().isEmpty())
    {
        serverId = m_serverManager->activeProfile().id;
    }
    const DanmakuServerDefinition selectedServer = DanmakuSettings::selectedServer(serverId);
    return providerConfigFromServerDefinition(selectedServer, serverId, true);
}

QList<DanmakuProviderConfig> DanmakuService::enabledProviderConfigs(QString serverId) const
{
    QList<DanmakuProviderConfig> configs;
    if (!m_serverManager)
    {
        return configs;
    }

    serverId = serverId.trimmed();
    if (serverId.isEmpty())
    {
        serverId = m_serverManager->activeProfile().id;
    }

    const QList<DanmakuServerDefinition> servers = DanmakuSettings::loadServers(serverId);
    const QString selectedId = DanmakuSettings::selectedServerId(serverId);
    auto appendServerConfig = [&configs, &serverId](const DanmakuServerDefinition &server)
    {
        if (!server.enabled || !server.isValid())
        {
            return;
        }
        configs.append(providerConfigFromServerDefinition(server, serverId, false));
    };

    for (const DanmakuServerDefinition &server : servers)
    {
        if (!selectedId.isEmpty() && server.id == selectedId)
        {
            appendServerConfig(server);
            break;
        }
    }

    for (const DanmakuServerDefinition &server : servers)
    {
        if (!selectedId.isEmpty() && server.id == selectedId)
        {
            continue;
        }
        appendServerConfig(server);
    }
    return configs;
}

DanmakuProviderConfig DanmakuService::providerConfigForCandidate(QString serverId,
                                                                 const DanmakuMatchCandidate &candidate) const
{
    const QList<DanmakuProviderConfig> configs = enabledProviderConfigs(serverId);
    for (const DanmakuProviderConfig &config : configs)
    {
        if (candidateBelongsToConfig(candidate, config))
        {
            return config;
        }
    }
    if (candidate.provider == QLatin1String(kLocalDanmakuProvider) ||
        (candidate.endpointId.isEmpty() && candidate.cacheScope.isEmpty()))
        return providerConfig(serverId);
    DanmakuProviderConfig missing;
    missing.enabled = false;
    return missing;
}

bool DanmakuService::autoMatchEnabled(const QString &serverId) const
{
    QString resolvedServerId = serverId.trimmed();
    if (resolvedServerId.isEmpty() && m_serverManager)
    {
        resolvedServerId = m_serverManager->activeProfile().id;
    }

    return ConfigStore::instance()->get<bool>(providerKey(resolvedServerId, ConfigKeys::DanmakuAutoMatch), true);
}

QCoro::Task<DanmakuLoadResult> DanmakuService::prepareDanmaku(
    DanmakuMediaContext context, QString manualKeyword, bool requireAss, std::function<bool()> stillCurrent)
{
    QPointer<DanmakuService> guard(this);
    const auto canceled = [guard, stillCurrent] { return !guard || (stillCurrent && !stillCurrent()); };
    DanmakuLoadResult loadResult;
    const DanmakuRenderOptions options = renderOptions(context.serverId);
    context = DanmakuMatchPolicy(context).context;
    qDebug().noquote() << "[Danmaku][Service] Prepare start"
                       << "| media:" << context.displayTitle() << "| mediaId:" << context.mediaId
                       << "| sourceId:" << context.mediaSourceId << "| serverId:" << context.serverId
                       << "| localDir:" << localDanmakuDirectoryPath(context.serverId)
                       << "| manualKeyword:" << manualKeyword.trimmed();
    if (!options.enabled)
    {
        qDebug() << "[Danmaku][Service] Danmaku disabled globally, skip prepare";
        co_return loadResult;
    }

    const DanmakuProviderConfig config = providerConfig(context.serverId);
    const QList<DanmakuProviderConfig> enabledConfigs = enabledProviderConfigs(context.serverId);
    qDebug().noquote() << "[Danmaku][Service] Provider config"
                       << "| provider:" << config.provider << "| endpointId:" << config.endpointId
                       << "| endpointName:" << config.endpointName << "| enabled:" << config.enabled
                       << "| contentScope:" << config.contentScope << "| withRelated:" << config.withRelated
                       << "| cacheHours:" << config.cacheHours << "| enabledProviderCount:" << enabledConfigs.size()
                       << "| hasAppId:" << !config.appId.trimmed().isEmpty()
                       << "| hasAppSecret:" << !config.appSecret.trimmed().isEmpty()
                       << "| hasAccessToken:" << !config.accessToken.trimmed().isEmpty();

    QElapsedTimer timer;
    timer.start();
    DanmakuMatchResult matchResult = co_await resolveMatch(context, manualKeyword);
    qDebug() << "[Danmaku][Service] Decision | ms:" << timer.elapsed()
             << "| cached:" << matchResult.cacheHit << "| reason:" << matchResult.selected.matchReason;
    if (canceled()) co_return DanmakuLoadResult{};
    loadResult.matchResult = matchResult;
    loadResult.needManualMatch = !matchResult.matched;
    if (!matchResult.matched)
    {
        qDebug().noquote() << "[Danmaku][Service] No match resolved"
                           << "| mediaId:" << context.mediaId << "| candidateCount:" << matchResult.candidates.size()
                           << "| manualKeyword:" << manualKeyword.trimmed();
        co_return loadResult;
    }

    qDebug().noquote() << "[Danmaku][Service] Match selected"
                       << "| provider:" << matchResult.selected.provider
                       << "| targetId:" << matchResult.selected.targetId
                       << "| title:" << preferredProviderTitle(matchResult.selected)
                       << "| score:" << matchResult.selected.score << "| cacheHit:" << matchResult.cacheHit
                       << "| manualOverride:" << matchResult.manualOverride;

    std::exception_ptr staleTargetException;
    try
    {
        loadResult = co_await prepareDanmakuForCandidate(context, matchResult.selected, requireAss, stillCurrent);
    }
    catch (const NetworkRequestError &e)
    {
        if (matchResult.selected.provider != QLatin1String("danmu_api") || e.httpStatus() != 404)
        {
            throw;
        }
        staleTargetException = std::current_exception();
        qWarning().noquote() << "[Danmaku][Service] DanmuApi target expired, rematching once"
                             << "| mediaId:" << context.mediaId << "| endpointId:" << matchResult.selected.endpointId
                             << "| targetId:" << matchResult.selected.targetId;
    }

    
    
    if (canceled()) co_return DanmakuLoadResult{};
    if (staleTargetException)
    {
        DanmakuMatchCandidate current;
        bool manual = false;
        if (m_cacheStore->loadMatch(context, &current, &manual) &&
            current.endpointId == matchResult.selected.endpointId &&
            current.targetId == matchResult.selected.targetId && manual == matchResult.manualOverride)
            m_cacheStore->removeMatch(context);
        DanmakuMatchResult refreshedMatch = co_await resolveMatch(context, context.displayTitle());
        if (canceled()) co_return DanmakuLoadResult{};
        if (!refreshedMatch.matched || !refreshedMatch.selected.isValid())
        {
            std::rethrow_exception(staleTargetException);
        }
        loadResult = co_await prepareDanmakuForCandidate(context, refreshedMatch.selected, requireAss, stillCurrent);
        if (canceled()) co_return DanmakuLoadResult{};
        matchResult = refreshedMatch;
    }
    else if (loadResult.emptyResponse && !matchResult.manualOverride &&
             matchResult.selected.provider == QLatin1String("danmu_api") && manualKeyword.trimmed().isEmpty())
    {


        const DanmakuMatchPolicy policy(context);
        auto first = matchResult.selected;
        if (!context.isEpisode() && !first.workYear) first.workYear = context.productionYear;
        const DanmakuMatchPreferences preferences(context.serverId);
        const auto alternative = [policy, first, preferences](QList<DanmakuMatchCandidate> items) {
            items.removeIf([policy, first](const DanmakuMatchCandidate &other) {
                return other.confirmedEmpty || !policy.sameDanmuApiRelease(first, other) ||
                       (first.endpointId == other.endpointId && first.targetId == other.targetId);
            });
            return policy.select(items, preferences);
        };
        auto next = alternative(matchResult.candidates);
        const auto subject = context.isEpisode() ? context.seriesName : context.title;
        if (!next.isValid() && first.workYear > 0 && !subject.trimmed().isEmpty() &&
            (matchResult.cacheHit || first.matchReason == QLatin1String("filename"))) {
            const auto source = providerConfigForCandidate(context.serverId, first);
            const auto items = co_await searchCandidatesForConfig(context, source, subject);
            if (canceled()) co_return DanmakuLoadResult{};
            next = alternative(items);
        }
        if (next.isValid()) {
            qDebug() << "[Danmaku][Service] Empty source, trying same release | cached:" << next.commentsCached;
            loadResult = co_await prepareDanmakuForCandidate(context, next, requireAss, stillCurrent);
            if (canceled()) co_return DanmakuLoadResult{};
            matchResult.selected = next;
            matchResult.cacheHit = false;
        }
    }
    qDebug() << "[Danmaku][Service] Prepared | totalMs:" << timer.elapsed()
             << "| requestedAss:" << requireAss << "| payload:" << loadResult.comments.size();
    loadResult.matchResult = matchResult;
    if (!loadResult.success && loadResult.retryAfterSeconds == 0 && loadResult.commentCount <= 0 &&
        matchResult.selected.provider != QLatin1String(kLocalDanmakuProvider))
    {
        loadResult.needManualMatch = true;
    }
    co_return loadResult;
}

QCoro::Task<DanmakuLoadResult> DanmakuService::prepareDanmakuForCandidate(
    DanmakuMediaContext context, DanmakuMatchCandidate candidate, bool requireAss,
    std::function<bool()> stillCurrent)
{
    QPointer<DanmakuService> guard(this);
    DanmakuLoadResult loadResult;
    const DanmakuRenderOptions options = renderOptions(context.serverId);
    if (!candidate.isValid() || !options.enabled)
    {
        co_return loadResult;
    }

    const DanmakuProviderConfig config = providerConfigForCandidate(context.serverId, candidate);
    if (candidate.provider != QLatin1String(kLocalDanmakuProvider))
    {
        if (!config.enabled || config.provider != candidate.provider) co_return loadResult;
        applyEndpointMetadata(&candidate, config);
        if (candidate.provider == QLatin1String("dandanplay")) {
            
            
            candidate.cacheScope = config.cacheScope(true);
        }
    }
    loadResult.provider = candidate.provider;
    loadResult.sourceServerId = candidate.endpointId;
    loadResult.sourceServerName = candidate.endpointName;
    loadResult.sourceTitle = preferredProviderTitle(candidate);

    qDebug().noquote() << "[Danmaku][Service] Prepare candidate start"
                       << "| mediaId:" << context.mediaId << "| provider:" << candidate.provider
                       << "| endpointId:" << candidate.endpointId << "| endpointName:" << candidate.endpointName
                       << "| targetId:" << candidate.targetId << "| title:" << loadResult.sourceTitle;

    if (candidate.provider == QLatin1String(kLocalDanmakuProvider))
    {
        const QFileInfo localFileInfo(candidate.targetId);
        if (!localFileInfo.exists() || !localFileInfo.isFile())
        {
            qWarning().noquote() << "[Danmaku][Service] Local danmaku file missing"
                                 << "| path:" << candidate.targetId;
            co_return loadResult;
        }

        const QString localFilePath = localFileInfo.canonicalFilePath().isEmpty() ? localFileInfo.absoluteFilePath()
                                                                                  : localFileInfo.canonicalFilePath();
        const QString suffix = localFileInfo.suffix().trimmed().toLower();
        if (suffix == QLatin1String("ass"))
        {
            loadResult.success = true;
            loadResult.assFilePath = localFilePath;
            updateCommentCountFromAss(&loadResult);
            qDebug().noquote() << "[Danmaku][Service] Using local ASS file directly"
                               << "| path:" << localFilePath << "| commentCount:" << loadResult.commentCount;
            co_return loadResult;
        }

        const QString assKey = assCacheKey(candidate, options);
        QString cachedAssPath;
        if (requireAss && m_cacheStore->loadAssPath(assKey, &cachedAssPath, config.cacheHours))
        {
            loadResult.success = true;
            loadResult.assFilePath = cachedAssPath;
            updateCommentCountFromAss(&loadResult);
            qDebug().noquote() << "[Danmaku][Service] Local ASS cache hit"
                               << "| assKey:" << assKey << "| path:" << cachedAssPath
                               << "| commentCount:" << loadResult.commentCount;
            
            
        }

        
        struct LocalParseResult
        {
            QList<DanmakuComment> comments;
            QString assPath;
            QString errorMessage;
        };

        auto localParseFuture = QtConcurrent::run(
            [localFilePath, suffix, options, assKey, cachedAssPath, requireAss]() -> LocalParseResult
            {
                LocalParseResult result;
                result.assPath = cachedAssPath;
                QFile localFile(localFilePath);
                if (!localFile.open(QIODevice::ReadOnly | QIODevice::Text))
                {
                    result.errorMessage = localFile.errorString();
                    return result;
                }

                const QByteArray rawData = localFile.readAll();
                if (suffix == QLatin1String("json"))
                {
                    result.comments = parseLocalJsonComments(rawData);
                }
                else if (suffix == QLatin1String("xml"))
                {
                    result.comments = parseLocalXmlComments(rawData);
                }

                if (requireAss && !result.comments.isEmpty() && result.assPath.isEmpty())
                {
                    const QString assContent = DanmakuAssComposer::composeAss(result.comments, options);
                    DanmakuCacheStore store;
                    result.assPath = store.saveAssFile(assKey, assContent);
                }
                return result;
            });
        LocalParseResult parseResult = co_await localParseFuture;
        if (!guard) co_return DanmakuLoadResult{};

        if (!parseResult.errorMessage.isEmpty())
        {
            qWarning().noquote() << "[Danmaku][Service] Failed to open local danmaku file"
                                 << "| path:" << localFilePath << "| error:" << parseResult.errorMessage;
            throw std::runtime_error(parseResult.errorMessage.toStdString());
        }

        qDebug().noquote() << "[Danmaku][Service] Parsed local danmaku file"
                           << "| path:" << localFilePath << "| suffix:" << suffix
                           << "| count:" << parseResult.comments.size();

        if (parseResult.comments.isEmpty())
        {
            qWarning().noquote() << "[Danmaku][Service] Local danmaku file contains no comments"
                                 << "| path:" << localFilePath;
            co_return loadResult;
        }

        loadResult.comments = parseResult.comments;
        loadResult.commentCount = parseResult.comments.size();
        if (!requireAss) {
            loadResult.success = true;
            co_return loadResult;
        }
        if (!parseResult.assPath.isEmpty())
        {
            loadResult.assFilePath = parseResult.assPath;
            loadResult.success = true;
            qDebug().noquote() << "[Danmaku][Service] Prepared ASS file from local danmaku"
                               << "| assKey:" << assKey << "| commentCount:" << parseResult.comments.size()
                               << "| reusedAss:" << !cachedAssPath.isEmpty()
                               << "| path:" << parseResult.assPath;
        }
        else
        {
            qWarning().noquote() << "[Danmaku][Service] Failed to save ASS file for local danmaku"
                                 << "| assKey:" << assKey << "| path:" << localFilePath;
        }

        qDebug().noquote() << "[Danmaku][Service] Prepare candidate finished"
                           << "| mediaId:" << context.mediaId << "| success:" << loadResult.success
                           << "| commentCount:" << loadResult.commentCount << "| assPath:" << loadResult.assFilePath;
        co_return loadResult;
    }

    const QString assKey = assCacheKey(candidate, options);
    QString cachedAssPath;
    if (m_cacheStore->loadAssPath(assKey, &cachedAssPath, config.cacheHours))
    {
        loadResult.success = true;
        loadResult.assFilePath = cachedAssPath;
        qDebug().noquote() << "[Danmaku][Service] ASS cache hit"
                           << "| assKey:" << assKey << "| path:" << cachedAssPath;
    }

    
    const QString cProvider = candidate.provider;
    const QString cCacheScope = candidate.cacheScope;
    const QString cTargetId = candidate.targetId;
    const int cCacheHours = config.cacheHours;
    auto commentCacheFuture = QtConcurrent::run(
        [cProvider, cCacheScope, cTargetId, cCacheHours]()
        {
            DanmakuCacheStore store;
            return store.loadComments(cProvider, cCacheScope, cTargetId, cCacheHours);
        });
    QList<DanmakuComment> comments = co_await commentCacheFuture;

    if (!guard || (stillCurrent && !stillCurrent())) co_return DanmakuLoadResult{};
    qDebug().noquote() << "[Danmaku][Service] Comment cache"
                       << "| provider:" << candidate.provider << "| cacheScope:" << candidate.cacheScope
                       << "| targetId:" << candidate.targetId << "| count:" << comments.size();

    if (comments.isEmpty())
    {

        const auto endpoint = qMakePair(config.provider, config.cacheScope());
        const qint64 remaining = m_commentCooldowns.value(endpoint).remainingTime();
        if (remaining > 0) {
            if (loadResult.hasRenderableTrack()) updateCommentCountFromAss(&loadResult);
            else loadResult.retryAfterSeconds = int((remaining + 999) / 1000);
            qDebug() << "[Danmaku][Service] Comment cooldown | provider:" << config.provider
                     << "| remainingMs:" << remaining;
            co_return loadResult;
        }
        m_commentCooldowns.remove(endpoint);
        try
        {
            if (config.provider == QStringLiteral("dandanplay"))
            {
                qDebug().noquote() << "[Danmaku][Service] Fetching comments from provider"
                                   << "| provider:" << config.provider << "| endpointId:" << config.endpointId
                                   << "| endpointName:" << config.endpointName << "| targetId:" << candidate.targetId;
                comments = co_await m_dandanplayProvider->fetchComments(candidate, config);
                if (!guard) co_return DanmakuLoadResult{};
            }
            else if (config.provider == QStringLiteral("danmu_api"))
            {
                qDebug().noquote() << "[Danmaku][Service] Fetching comments from provider"
                                   << "| provider:" << config.provider << "| endpointId:" << config.endpointId
                                   << "| endpointName:" << config.endpointName << "| targetId:" << candidate.targetId;
                comments = co_await m_danmuApiProvider->fetchComments(candidate, config);
                if (!guard) co_return DanmakuLoadResult{};
            }
            if (!comments.isEmpty())
            {
                
                const QString sProvider = candidate.provider;
                const QString sCacheScope = candidate.cacheScope;
                const QString sTargetId = candidate.targetId;
                const QString sSourceTitle = loadResult.sourceTitle;
                (void)QtConcurrent::run(
                    [sProvider, sCacheScope, sTargetId, sSourceTitle, savedComments = comments]()
                    {
                        DanmakuCacheStore store;
                        store.saveComments(sProvider, sCacheScope, sTargetId, sSourceTitle, savedComments);
                    });
                qDebug().noquote() << "[Danmaku][Service] Saved comments to cache"
                                   << "| provider:" << candidate.provider << "| cacheScope:" << candidate.cacheScope
                                   << "| targetId:" << candidate.targetId << "| count:" << comments.size();
            }
        }
        catch (const std::exception &e)
        {
            if (!guard) co_return DanmakuLoadResult{};
            const auto *networkError = dynamic_cast<const NetworkRequestError *>(&e);
            if (networkError && networkError->httpStatus() == 404 && config.provider == QLatin1String("danmu_api"))
                m_danmuApiProvider->clearSearchCache();
            if (networkError && networkError->httpStatus() == 429) {
                const int seconds = std::max(1, networkError->retryAfterSeconds(30));
                const QDeadlineTimer deadline(qint64(seconds) * 1000);
                if (deadline > m_commentCooldowns.value(endpoint))
                    m_commentCooldowns.insert(endpoint, deadline);
                if (!loadResult.hasRenderableTrack()) {
                    loadResult.retryAfterSeconds = int((m_commentCooldowns.value(endpoint).remainingTime() + 999) / 1000);
                    qWarning() << "[Danmaku][Service] HTTP 429 | provider:" << config.provider
                               << "| retryAfterSeconds:" << loadResult.retryAfterSeconds;
                    co_return loadResult;
                }
            }
            qWarning().noquote() << "[Danmaku][Service] Fetch comments failed"
                                 << "| provider:" << config.provider << "| targetId:" << candidate.targetId
                                 << "| error:" << e.what();
            if (loadResult.hasRenderableTrack())
            {
                updateCommentCountFromAss(&loadResult);
                qWarning().noquote() << "[Danmaku][Service] Reusing cached ASS after fetch failure"
                                     << "| path:" << loadResult.assFilePath
                                     << "| commentCount:" << loadResult.commentCount;
                co_return loadResult;
            }
            throw;
        }
    }

    if (!comments.isEmpty() || !loadResult.hasRenderableTrack()) {
        m_recentDanmuCounts.insert(qMakePair(candidate.cacheScope, candidate.targetId),
                                   new CommentSample{int(comments.size()), QDeadlineTimer(30000)});
    }
    if (comments.isEmpty())
    {
        if (loadResult.hasRenderableTrack())
        {
            updateCommentCountFromAss(&loadResult);
            qDebug().noquote() << "[Danmaku][Service] Reusing cached ASS without comment payload"
                               << "| path:" << loadResult.assFilePath << "| commentCount:" << loadResult.commentCount;
            co_return loadResult;
        }

        loadResult.emptyResponse = true;
        qDebug().noquote() << "[Danmaku][Service] No comments available for selected candidate"
                           << "| provider:" << candidate.provider << "| targetId:" << candidate.targetId;
        co_return loadResult;
    }

    loadResult.commentCount = comments.size();
    loadResult.comments = comments;

    if (!requireAss) {
        loadResult.success = true;
        co_return loadResult;
    }
    if (!loadResult.success)
    {
        const QString assPath = co_await composeTrack(context, candidate, std::move(comments));
        if (!guard) co_return DanmakuLoadResult{};
        if (assPath.isEmpty())
        {
            qWarning().noquote() << "[Danmaku][Service] Failed to save ASS file"
                                 << "| assKey:" << assKey;
            co_return loadResult;
        }
        loadResult.assFilePath = assPath;
        loadResult.success = true;
        qDebug().noquote() << "[Danmaku][Service] Generated ASS file"
                           << "| assKey:" << assKey << "| commentCount:" << loadResult.commentCount
                           << "| path:" << assPath;
    }

    qDebug().noquote() << "[Danmaku][Service] Prepare candidate finished"
                       << "| mediaId:" << context.mediaId << "| success:" << loadResult.success
                       << "| commentCount:" << loadResult.commentCount << "| assPath:" << loadResult.assFilePath;
    co_return loadResult;
}

QCoro::Task<QList<DanmakuMatchCandidate>> DanmakuService::searchCandidates(DanmakuMediaContext context,
                                                                           QString manualKeyword)
{
    QPointer<DanmakuService> guard(this);
    context = DanmakuMatchPolicy(context).context;
    const auto config = providerConfig(context.serverId);
    if (config.enabled && config.provider == QLatin1String("dandanplay") && m_dandanplayProvider->canSearch(config))
        context = co_await prepareDandanContext(context, manualKeyword.trimmed().isEmpty());
    if (!guard) co_return QList<DanmakuMatchCandidate>{};
    const auto candidates = co_await guard->searchCandidatesForConfig(context, config, manualKeyword);
    co_return candidates;
}

QCoro::Task<QList<DanmakuMatchCandidate>> DanmakuService::searchCandidatesForConfig(DanmakuMediaContext context,
                                                                                    DanmakuProviderConfig config,
                                                                                    QString manualKeyword)
{
    QList<DanmakuMatchCandidate> candidates;
    if (!config.enabled)
    {
        qDebug().noquote() << "[Danmaku][Service] Online provider disabled, skip search"
                           << "| mediaId:" << context.mediaId << "| provider:" << config.provider
                           << "| endpointId:" << config.endpointId;
        co_return candidates;
    }

    if (manualKeyword.trimmed().isEmpty() && !contentScopeAllowsContext(config, context))
    {
        qDebug().noquote() << "[Danmaku][Service] Provider content scope rejected media"
                           << "| mediaId:" << context.mediaId << "| itemType:" << context.itemType
                           << "| contentScope:" << config.contentScope
                           << "| genres:" << context.genres.join(QStringLiteral(", "));
        co_return candidates;
    }

    QPointer<DanmakuService> guard(this);
    if (config.provider == QStringLiteral("dandanplay"))
    {
        candidates = co_await m_dandanplayProvider->searchCandidates(context, config, manualKeyword);
    }
    else if (config.provider == QStringLiteral("danmu_api"))
    {
        candidates = co_await m_danmuApiProvider->searchCandidates(context, config, manualKeyword);
    }
    if (!guard) co_return QList<DanmakuMatchCandidate>{};
    const QString scope = config.cacheScope(true);
    for (auto &candidate : candidates) {
        applyEndpointMetadata(&candidate, config);
        const auto *sample = m_recentDanmuCounts.object(qMakePair(scope, candidate.targetId));
        if (sample && !sample->expires.hasExpired()) {
            candidate.commentCount = sample->count;
            candidate.confirmedEmpty = sample->count == 0;
        }
    }
    const bool manual = !manualKeyword.trimmed().isEmpty();
    const bool readCount = manual || DanmakuMatchPreferences(context.serverId).mostComments;
    if (!context.seriesLookup && !candidates.isEmpty() && config.cacheHours > 0 &&
        (readCount || candidates.size() > 1)) {
        auto hints = QtConcurrent::run([items = std::move(candidates), hours = config.cacheHours,
                                        scope, manual, readCount]() mutable {
            DanmakuCacheStore store;
            for (auto &item : items)
                if (manual || item.plausible) store.applyCommentHint(item, scope, hours, readCount);
            return items;
        });
        candidates = co_await hints;
        if (!guard) co_return QList<DanmakuMatchCandidate>{};
    }
    qDebug().noquote() << "[Danmaku][Service] Search candidates"
                       << "| mediaId:" << context.mediaId << "| provider:" << config.provider
                       << "| endpointId:" << config.endpointId << "| endpointName:" << config.endpointName
                       << "| manual:" << manual << "| readCount:" << readCount
                       << "| count:" << candidates.size();
    co_return candidates;
}

QCoro::Task<DanmakuMediaContext> DanmakuService::prepareDandanContext(
    DanmakuMediaContext context, bool fingerprint)
{
    QPointer<DanmakuService> guard(this);
    QElapsedTimer timer;
    timer.start();

    std::optional<QCoro::Task<MediaItem>> series;
    if (context.isEpisode() && !context.seriesId.isEmpty() && m_mediaService &&
        m_serverManager && m_serverManager->activeProfile().id == context.serverId &&
        m_serverManager->activeProfile().userId == context.userId)
        series.emplace(m_mediaService->getSeriesDetail(context.seriesId));
    if (fingerprint && context.fileHash.isEmpty()) {
        const bool cached = m_cacheStore->loadFingerprint(context, &context.fileHash);
        if (!cached) {
            context = co_await m_dandanplayProvider->enrichMediaFingerprint(context);
            if (!guard) co_return context;
            if (!context.fileHash.isEmpty()) guard->m_cacheStore->saveFingerprint(context, context.fileHash);
        }
        qDebug() << "[Danmaku][Service] Fingerprint | ms:" << timer.elapsed()
                 << "| cached:" << cached << "| available:" << !context.fileHash.isEmpty();
    }
    if (series) {
        const auto detail = co_await *series;
        if (detail.id == context.seriesId && detail.type == QLatin1String("Series")) {
            for (auto it = detail.providerIds.cbegin(); it != detail.providerIds.cend(); ++it) {
                if (it.key().compare(QStringLiteral("Tmdb"), Qt::CaseInsensitive) == 0)
                    context.seriesTmdbId = it.value().toString().trimmed();
            }
            context.seriesOriginalTitle = detail.originalTitle;
            context.seriesProductionYear = detail.productionYear;
            if (!detail.name.isEmpty()) context.seriesName = detail.name;
            if (context.genres.isEmpty()) context.genres = detail.genres;
        }
    }
    co_return context;
}

QCoro::Task<QList<DanmakuService::ProviderSearchOutcome>>
DanmakuService::searchProvidersInParallel(DanmakuMediaContext context, QList<DanmakuProviderConfig> configs,
                                          QString manualKeyword, bool automatic, SearchProgress progress)
{
    QPointer<DanmakuService> guard(this);
    if (configs.isEmpty()) co_return QList<ProviderSearchOutcome>{};
    struct SharedSearchState {
        QPromise<QList<ProviderSearchOutcome>> promise;
        QList<ProviderSearchOutcome> outcomes;
        int remaining = 0;
        int pendingHash = 0;
        bool strongId = false;
        void finish() {
            if (remaining < 0) return;
            remaining = -1;
            promise.addResult(outcomes);
            promise.finish();
        }
    };
    QObject searchLifetime;
    for (auto &config : configs) config.searchLifetime = &searchLifetime;
    const auto state = QSharedPointer<SharedSearchState>::create();
    state->remaining = configs.size();
    const bool compareSources = automatic && DanmakuMatchPreferences(context.serverId).compareSources();
    state->pendingHash = std::count_if(configs.cbegin(), configs.cend(), [](const auto &config) {
        return config.provider == QLatin1String("dandanplay");
    });
    auto future = state->promise.future();
    state->promise.start();
    const auto destroyed = connect(this, &QObject::destroyed, [state] { state->finish(); });
    const auto start = [guard, state, manualKeyword, automatic, compareSources, progress](
                           DanmakuMediaContext media, DanmakuProviderConfig config) {
        if (!guard || state->remaining <= 0) return;
        QCoro::connect(guard->searchProviderSafely(media, config, manualKeyword), guard.data(),
            [guard, state, automatic, compareSources, progress, media](ProviderSearchOutcome outcome) {
                if (!guard || state->remaining <= 0) return;
                if (outcome.config.provider == QLatin1String("dandanplay")) --state->pendingHash;
                const auto best = automatic && !compareSources ? DanmakuMatchPolicy(media).select(outcome.candidates)
                                            : DanmakuMatchCandidate{};
                const bool exact = best.isHashMatch() && outcome.candidates.size() == 1;
                const bool strong = best.isProviderIdMatch() && media.isEpisode() &&
                    media.seasonNumber > 0 && best.seasonNumber == media.seasonNumber &&
                    best.episodeNumber == media.episodeNumber && !best.inferredEpisode;
                state->outcomes.append(std::move(outcome));
                --state->remaining;
                if (state->remaining == 0 || exact) {
                    qDebug() << "[Danmaku][Service] Search complete | exact:" << exact
                             << "| pending:" << state->remaining;
                    state->finish();
                    return;
                }
                if (progress) {
                    QList<DanmakuMatchCandidate> partial;
                    for (const auto &entry : std::as_const(state->outcomes)) partial.append(entry.candidates);
                    if (!partial.isEmpty()) progress(partial);
                }

                if (strong) state->strongId = true;
                if (guard && state->strongId && state->pendingHash == 0) {
                    state->strongId = false;
                    QTimer::singleShot(180, guard.data(), [state] { state->finish(); });
                }
            });
    };

    for (const auto &config : std::as_const(configs))
        if (config.provider != QLatin1String("dandanplay")) start(context, config);
    if (guard && state->pendingHash > 0) {
        const bool usable = std::any_of(configs.cbegin(), configs.cend(), [guard](const auto &config) {
            return config.provider == QLatin1String("dandanplay") &&
                   guard->m_dandanplayProvider->canSearch(config);
        });
        if (usable)
            context = co_await guard->prepareDandanContext(context, manualKeyword.trimmed().isEmpty());
        for (const auto &config : std::as_const(configs))
            if (config.provider == QLatin1String("dandanplay")) start(context, config);
    }
    const auto results = co_await future;
    QObject::disconnect(destroyed);
    co_return results;
}

QCoro::Task<DanmakuService::ProviderSearchOutcome>
DanmakuService::searchProviderSafely(DanmakuMediaContext context, DanmakuProviderConfig config, QString manualKeyword)
{
    ProviderSearchOutcome outcome;
    QElapsedTimer timer;
    timer.start();
    outcome.config = config;
    try
    {
        outcome.candidates = co_await searchCandidatesForConfig(context, config, manualKeyword);
    }
    catch (const std::exception &e)
    {
        outcome.errorMessage = QString::fromUtf8(e.what()).trimmed();
    }
    qDebug() << "[Danmaku][Service] Provider finished | provider:" << config.provider
             << "| ms:" << timer.elapsed() << "| count:" << outcome.candidates.size()
             << "| failed:" << !outcome.errorMessage.isEmpty();
    co_return outcome;
}

QCoro::Task<QList<DanmakuMatchCandidate>> DanmakuService::searchAllCandidates(
    DanmakuMediaContext context, QString manualKeyword, SearchProgress progress)
{
    context = DanmakuMatchPolicy(context).context;
    QPointer<DanmakuService> guard(this);
    QList<DanmakuMatchCandidate> aggregatedCandidates;
    const QString trimmedManualKeyword = manualKeyword.trimmed();
    const QList<DanmakuProviderConfig> onlineProviders = enabledProviderConfigs(context.serverId);
    const QString sourceMode = normalizedSourceMode(
        ConfigStore::instance()->get<QString>(providerKey(context.serverId, ConfigKeys::DanmakuSourceMode),
                                              QString::fromLatin1(kDanmakuSourceModePreferLocal)));
    const bool allowLocal = sourceMode != QLatin1String(kDanmakuSourceModeOnlineOnly);
    const bool allowOnline = sourceMode != QLatin1String(kDanmakuSourceModeLocalOnly) && !onlineProviders.isEmpty();
    std::exception_ptr remoteSearchException;
    QString remoteSearchError;
    const DanmakuMatchPolicy policy(context);
    struct PartialResults {
        QList<DanmakuMatchCandidate> local;
        QList<DanmakuMatchCandidate> online;
    };
    const auto partial = QSharedPointer<PartialResults>::create();
    const auto publish = [progress, partial, policy, trimmedManualKeyword] {
        if (!progress) return;
        auto items = partial->local;
        items.append(partial->online);
        if (!items.isEmpty()) {
            policy.prepareForDisplay(items, trimmedManualKeyword, true);
            if (!items.isEmpty()) progress(items);
        }
    };
    std::optional<QCoro::Task<QList<ProviderSearchOutcome>>> online;
    if (allowOnline) {
        auto report = [partial, publish](QList<DanmakuMatchCandidate> items) {
            partial->online = std::move(items);
            publish();
        };
        online.emplace(searchProvidersInParallel(context, onlineProviders, trimmedManualKeyword, false, report));
    }
    if (allowLocal) {
        const QString localDirectory = localDanmakuDirectoryPath(context.serverId);
        auto localFuture = QtConcurrent::run([localDirectory, context, trimmedManualKeyword] {
            return searchLocalDanmakuCandidates(localDirectory, context, trimmedManualKeyword);
        });
        partial->local = co_await localFuture;
        if (!guard) co_return QList<DanmakuMatchCandidate>{};
        aggregatedCandidates = partial->local;
        if (online && !partial->local.isEmpty()) publish();
    }
    if (online) {
        const auto outcomes = co_await *online;
        if (!guard) co_return QList<DanmakuMatchCandidate>{};
        for (const auto &outcome : outcomes) {
            if (outcome.errorMessage.isEmpty()) {
                aggregatedCandidates.append(outcome.candidates);
            } else {
                remoteSearchError = outcome.errorMessage;
                remoteSearchException = std::make_exception_ptr(std::runtime_error(remoteSearchError.toStdString()));
                qWarning() << "[Danmaku][Service] Search failed | provider:" << outcome.config.provider;
            }
        }
    }
    qDebug() << "[Danmaku][Service] Manual results | local:" << partial->local.size()
             << "| total:" << aggregatedCandidates.size() << "| sources:" << onlineProviders.size();

    if (aggregatedCandidates.isEmpty() && remoteSearchException)
    {
        std::rethrow_exception(remoteSearchException);
    }

    if (!aggregatedCandidates.isEmpty() && remoteSearchException)
    {
        qWarning().noquote() << "[Danmaku][Service] Search all candidates keeping partial results"
                             << "| mediaId:" << context.mediaId << "| candidateCount:" << aggregatedCandidates.size()
                             << "| error:" << remoteSearchError;
    }
    policy.prepareForDisplay(aggregatedCandidates, trimmedManualKeyword);

    co_return aggregatedCandidates;
}

DanmakuMatchCandidate DanmakuService::chooseFromResults(
    DanmakuMediaContext context, QList<DanmakuMatchCandidate> candidates) const
{
    const DanmakuMatchPolicy policy(context);
    const DanmakuMatchPreferences preferences(context.serverId);
    QList<DanmakuMatchCandidate> local, online;
    for (auto &item : candidates) {

        policy.evaluate(item);
        (item.provider == QLatin1String(kLocalDanmakuProvider) ? local : online).append(item);
    }
    const auto mode = normalizedSourceMode(preferences.sourceMode);
    if (mode == QLatin1String(kDanmakuSourceModeLocalOnly)) return policy.select(local, preferences);
    if (mode == QLatin1String(kDanmakuSourceModeOnlineOnly)) return policy.select(online, preferences);
    const bool localFirst = mode == QLatin1String(kDanmakuSourceModePreferLocal);
    auto result = policy.select(localFirst ? local : online, preferences);
    return result.isValid() ? result : policy.select(localFirst ? online : local, preferences);
}

QCoro::Task<DanmakuMatchResult> DanmakuService::resolveMatch(
    DanmakuMediaContext context, QString manualKeyword, bool prefetch)
{
    const DanmakuMatchPolicy policy(context);
    context = policy.context;
    QPointer<DanmakuService> guard(this);
    DanmakuMatchResult result;
    const DanmakuMatchPreferences preferences(context.serverId);
    const QString trimmedManualKeyword = manualKeyword.trimmed();
    const QList<DanmakuProviderConfig> onlineProviders = enabledProviderConfigs(context.serverId);
    const QString sourceMode = normalizedSourceMode(preferences.sourceMode);
    const auto cachedCandidateAvailable = [](const DanmakuMatchCandidate &candidate)
    {
        if (!candidate.isValid())
        {
            return false;
        }
        if (candidate.provider == QLatin1String(kLocalDanmakuProvider))
        {
            return QFileInfo::exists(candidate.targetId);
        }
        return true;
    };
    const auto sourceModeAllowsCandidate = [sourceMode, onlineProviders](const DanmakuMatchCandidate &candidate)
    {
        const bool isLocalCandidate = candidate.provider == QLatin1String(kLocalDanmakuProvider);
        if (isLocalCandidate)
        {
            return sourceMode != QLatin1String(kDanmakuSourceModeOnlineOnly);
        }
        if (sourceMode == QLatin1String(kDanmakuSourceModeLocalOnly) || onlineProviders.isEmpty())
        {
            return false;
        }
        if (candidate.endpointId.trimmed().isEmpty() && candidate.cacheScope.trimmed().isEmpty())
        {
            return true;
        }
        for (const DanmakuProviderConfig &config : onlineProviders)
        {
            if (candidateBelongsToConfig(candidate, config))
            {
                return true;
            }
        }
        return false;
    };

    DanmakuMatchCandidate cachedCandidate;
    bool manualOverride = false;
    const bool hasCachedMatch = trimmedManualKeyword.isEmpty() &&
        m_cacheStore->loadMatch(context, &cachedCandidate, &manualOverride);
    if (hasCachedMatch && !manualOverride) {
        auto cachedContext = context;
        if (cachedCandidate.isSeriesMatch()) {
            DanmakuMatchCandidate work;
            int offset = 0;
            bool manual = false;
            if (!m_cacheStore->loadSeriesMatch(context, &work, &offset, &manual) ||
                work.workId != cachedCandidate.workId || work.endpointId != cachedCandidate.endpointId ||
                qint64(context.episodeNumber) + offset != cachedCandidate.episodeNumber)
                cachedCandidate = {};
            else if (offset > 0)
                cachedContext.absoluteEpisodeNumber = cachedCandidate.episodeNumber;
        }
        DanmakuMatchPolicy(cachedContext).evaluate(cachedCandidate);
    }
    const bool cachedCandidateTrusted = manualOverride ||
        (autoMatchEnabled(context.serverId) && policy.eligible(cachedCandidate));
    if (trimmedManualKeyword.isEmpty() && hasCachedMatch && cachedCandidateAvailable(cachedCandidate) &&
        sourceModeAllowsCandidate(cachedCandidate) &&
        cachedCandidateTrusted)
    {
        result.matched = true;
        result.cacheHit = true;
        result.manualOverride = manualOverride;
        result.selected = cachedCandidate;
        qDebug().noquote() << "[Danmaku][Service] Match cache hit"
                           << "| mediaId:" << context.mediaId << "| matched:" << result.matched
                           << "| manualOverride:" << result.manualOverride
                           << "| endpointId:" << result.selected.endpointId
                           << "| endpointName:" << result.selected.endpointName
                           << "| targetId:" << result.selected.targetId;
        co_return result;
    }

    if (trimmedManualKeyword.isEmpty() && !autoMatchEnabled(context.serverId))
    {
        qDebug().noquote() << "[Danmaku][Service] Auto match disabled"
                           << "| mediaId:" << context.mediaId << "| serverId:" << context.serverId;
        co_return result;
    }

    const bool allowLocal = sourceMode != QLatin1String(kDanmakuSourceModeOnlineOnly);
    const bool allowOnline = sourceMode != QLatin1String(kDanmakuSourceModeLocalOnly) && !onlineProviders.isEmpty();
    const QStringList sourceOrder = (sourceMode == QLatin1String(kDanmakuSourceModePreferLocal) ||
                                     sourceMode == QLatin1String(kDanmakuSourceModeLocalOnly))
                                        ? QStringList{QStringLiteral("local"), QStringLiteral("online")}
                                        : QStringList{QStringLiteral("online"), QStringLiteral("local")};

    qDebug().noquote() << "[Danmaku][Service] Resolve match"
                       << "| mediaId:" << context.mediaId << "| sourceMode:" << sourceMode
                       << "| allowLocal:" << allowLocal << "| allowOnline:" << allowOnline
                       << "| enabledProviderCount:" << onlineProviders.size();

    QList<DanmakuMatchCandidate> aggregatedCandidates;
    std::exception_ptr remoteSearchException;
    QString remoteSearchError;

    const auto select = [policy, preferences](const QList<DanmakuMatchCandidate> &candidates) {
        const auto best = policy.select(candidates, preferences);
        if (!best.isValid() && !candidates.isEmpty()) {
            int plausible = 0;
            int eligible = 0;
            double topScore = 0;
            for (const auto &item : candidates) {
                plausible += item.plausible;
                eligible += policy.eligible(item);
                topScore = std::max(topScore, item.score);
            }
            qDebug() << "[Danmaku][Service] No selection | count:" << candidates.size()
                     << "| plausible:" << plausible << "| eligible:" << eligible
                     << "| topScore:" << topScore << "| ambiguous:" << (eligible > 1);
        } else {
            qDebug() << "[Danmaku][Service] Evaluated candidates | count:" << candidates.size()
                     << "| accepted:" << best.isValid() << "| score:" << best.score
                     << "| reason:" << best.matchReason << "| cachedComments:" << best.commentsCached
                     << "| mostComments:" << preferences.mostComments << "| comments:" << best.commentCount
                     << "| preferred:" << (!preferences.preferredEndpoint.isEmpty() &&
                                              best.endpointId == preferences.preferredEndpoint);
        }
        return best;
    };

    for (const QString source : sourceOrder)
    {
        if (source == QLatin1String("local"))
        {
            if (!allowLocal)
            {
                continue;
            }

            const QString localDirectory = localDanmakuDirectoryPath(context.serverId);
            auto localSearchFuture = QtConcurrent::run(
                [localDirectory, context, trimmedManualKeyword]()
                { return searchLocalDanmakuCandidates(localDirectory, context, trimmedManualKeyword); });
            const QList<DanmakuMatchCandidate> localCandidates = co_await localSearchFuture;
            if (!guard) co_return DanmakuMatchResult{};
            aggregatedCandidates.append(localCandidates);
            result.selected = select(localCandidates);
            if (result.selected.isValid())
            {
                result.matched = true;
                result.candidates = aggregatedCandidates;
                co_return result;
            }
            continue;
        }

        if (!allowOnline)
        {
            continue;
        }

        if (trimmedManualKeyword.isEmpty() && context.isEpisode()) {
            result.selected = co_await lookupSeries(context, onlineProviders);
            if (!guard) co_return DanmakuMatchResult{};
            if (result.selected.isValid()) {
                result.selected.selectionKey = preferences.cacheKey();
                result.matched = true;
                co_return result;
            }
        }

        if (prefetch) continue;
        QList<DanmakuMatchCandidate> onlineCandidates;
        const auto outcomes = co_await searchProvidersInParallel(context, onlineProviders, trimmedManualKeyword, true);
        if (!guard) co_return DanmakuMatchResult{};
        for (const ProviderSearchOutcome &outcome : outcomes)
        {
            if (outcome.errorMessage.isEmpty())
            {
                onlineCandidates.append(outcome.candidates);
                qDebug().noquote() << "[Danmaku][Service] Resolve online candidates"
                                   << "| mediaId:" << context.mediaId << "| endpointId:" << outcome.config.endpointId
                                   << "| endpointName:" << outcome.config.endpointName
                                   << "| count:" << outcome.candidates.size();
            }
            else
            {
                remoteSearchError = outcome.errorMessage;
                remoteSearchException = std::make_exception_ptr(std::runtime_error(remoteSearchError.toStdString()));
                qWarning().noquote() << "[Danmaku][Service] Search candidates failed"
                                     << "| mediaId:" << context.mediaId << "| endpointId:" << outcome.config.endpointId
                                     << "| endpointName:" << outcome.config.endpointName
                                     << "| sourceMode:" << sourceMode << "| manualKeyword:" << trimmedManualKeyword
                                     << "| error:" << remoteSearchError;
            }
        }

        aggregatedCandidates.append(onlineCandidates);
        result.selected = select(onlineCandidates);
        if (result.selected.isValid())
        {
            result.matched = true;
            result.candidates = aggregatedCandidates;
            co_return result;
        }
    }

    result.candidates = aggregatedCandidates;
    if (aggregatedCandidates.isEmpty())
    {
        if (remoteSearchException)
        {
            std::rethrow_exception(remoteSearchException);
        }
    }
    else if (remoteSearchException)
    {
        qWarning().noquote() << "[Danmaku][Service] Keep available candidates after remote search failure"
                             << "| mediaId:" << context.mediaId << "| candidateCount:" << aggregatedCandidates.size()
                             << "| error:" << remoteSearchError;
    }

    co_return result;
}

QCoro::Task<DanmakuMatchCandidate> DanmakuService::lookupSeries(
    DanmakuMediaContext context, QList<DanmakuProviderConfig> configs)
{
    DanmakuMatchCandidate work;
    int offset = 0;
    bool manual = false;
    if (!m_cacheStore->loadSeriesMatch(context, &work, &offset, &manual))
        co_return DanmakuMatchCandidate{};
    if (!manual && DanmakuMatchPreferences(context.serverId).compareSources())
        co_return DanmakuMatchCandidate{};
    DanmakuProviderConfig endpoint;
    for (const auto &config : std::as_const(configs)) {
        if (config.provider == work.provider && candidateBelongsToConfig(work, config)) {
            endpoint = config;
            break;
        }
    }
    if (endpoint.endpointId.isEmpty() || !endpoint.enabled ||
        (!manual && !work.isHashMatch() && !work.isProviderIdMatch() &&
         !contentScopeAllowsContext(endpoint, context))) co_return DanmakuMatchCandidate{};
    const qint64 mapped = qint64(context.episodeNumber) + offset;
    if (mapped <= 0 || mapped > 9999 || (context.absoluteEpisodeNumber > 0 &&
        mapped != context.absoluteEpisodeNumber)) co_return DanmakuMatchCandidate{};

    auto query = context;
    query.seriesLookup = true;
    query.seriesName = work.subtitle;
    if (work.provider == QLatin1String("danmu_api")) {


        const DanmakuTitle saved(work.subtitle);
        query.seriesName = saved.key == DanmakuTitle(context.seriesName).key
            ? context.seriesName : saved.subject;
        if (query.seriesName.isEmpty()) co_return DanmakuMatchCandidate{};
    }
    query.episodeNumber = int(mapped);
    query.seriesTmdbId.clear();
    if (offset) context.absoluteEpisodeNumber = int(mapped);
    const DanmakuMatchPolicy policy(context);
    QPointer<DanmakuService> guard(this);
    QElapsedTimer timer;
    timer.start();
    const auto outcome = co_await searchProviderSafely(query, endpoint, work.subtitle);
    if (!guard) co_return DanmakuMatchCandidate{};
    QList<DanmakuMatchCandidate> matches;
    for (auto candidate : outcome.candidates) {
        if (candidate.workId != work.workId || candidate.episodeNumber != mapped ||
            (candidate.partNumber > 0 && candidate.partNumber != context.partNumber) ||
            candidate.seasonNumber == 0 || (candidate.inferredEpisode && outcome.candidates.size() != 1))
            continue;
        candidate.matchReason = QStringLiteral("series");
        policy.evaluate(candidate);
        if (policy.eligible(candidate)) matches.append(candidate);
    }
    qDebug() << "[Danmaku][Service] Series lookup | ms:" << timer.elapsed()
             << "| manual:" << manual << "| offset:" << offset << "| matches:" << matches.size();
    if (matches.size() != 1) co_return DanmakuMatchCandidate{};
    co_return matches.first();
}

QCoro::Task<void> DanmakuService::prefetchEpisode(DanmakuMediaContext context, std::function<bool()> stillPlaying)
{
    QPointer<DanmakuService> guard(this);
    const auto current = [guard, server = context.serverId, user = context.userId, stillPlaying] {
        const auto store = ConfigStore::instance();
        return guard && stillPlaying() && guard->m_serverManager && guard->m_serverManager->activeProfile().id == server &&
            guard->m_serverManager->activeProfile().userId == user &&
            guard->autoMatchEnabled(server) &&
            store->get<bool>(ConfigKeys::PlayerContinuousPlay, true) &&
            store->get<bool>(providerKey(server, ConfigKeys::DanmakuAutoLoad), true) &&
            store->get<bool>(providerKey(server, ConfigKeys::PlayerDanmakuEnabled),
                             store->get<bool>(ConfigKeys::PlayerDanmakuEnabled, false));
    };
    if (!current() || !context.isEpisode() || context.mediaSourceId.isEmpty()) co_return;
    try {
        context.seriesLookupTimeoutMs = 5000;
        const auto match = co_await resolveMatch(context, QString(), true);
        if (!current() || !match.matched || match.selected.provider == QLatin1String(kLocalDanmakuProvider))
            co_return;
        const auto config = guard->providerConfigForCandidate(context.serverId, match.selected);
        if (!config.enabled || config.cacheHours <= 0 || !candidateBelongsToConfig(match.selected, config))
            co_return;
        const auto result = co_await guard->prepareDanmakuForCandidate(context, match.selected, false, current);
        if (!current() || !result.hasCommentPayload()) co_return;
        if (!match.cacheHit) guard->rememberAutomaticMatch(context, match.selected);
        qDebug() << "[Danmaku][Service] Next episode cached | count:" << result.commentCount;
    } catch (const std::exception &) {
        qDebug() << "[Danmaku][Service] Skipped unavailable next episode";
    }
}

void DanmakuService::rememberAutomaticMatch(DanmakuMediaContext context, DanmakuMatchCandidate candidate)
{
    if (!candidate.isValid()) return;
    context = DanmakuMatchPolicy(context).context;
    DanmakuMatchCandidate existing;
    bool manual = false;

    if (m_cacheStore->loadMatch(context, &existing, &manual) && (manual ||
        (candidate.isSeriesMatch() && existing.isHashMatch()))) return;
    m_cacheStore->saveMatch(context, candidate, false);
    m_cacheStore->saveSeriesMatch(context, candidate, false);
}

QCoro::Task<QString> DanmakuService::composeTrack(DanmakuMediaContext context,
                                                 DanmakuMatchCandidate candidate,
                                                 QList<DanmakuComment> comments)
{
    if (comments.isEmpty() || !candidate.isValid()) co_return QString{};
    const auto config = providerConfigForCandidate(context.serverId, candidate);
    if (candidate.provider != QLatin1String(kLocalDanmakuProvider)) {
        applyEndpointMetadata(&candidate, config);
        if (candidate.provider == QLatin1String("dandanplay"))
            candidate.cacheScope = config.cacheScope(true);
    }
    const auto options = renderOptions(context.serverId);
    const auto key = assCacheKey(candidate, options);
    auto future = QtConcurrent::run([comments = std::move(comments), options, key, hours = config.cacheHours] {
        DanmakuCacheStore store;
        QString path;
        if (store.loadAssPath(key, &path, hours)) return path;
        return store.saveAssFile(key, DanmakuAssComposer::composeAss(comments, options));
    });
    const auto path = co_await future;
    co_return path;
}

void DanmakuService::saveManualMatch(const DanmakuMediaContext &context, const DanmakuMatchCandidate &candidate)
{
    if (!candidate.isValid())
    {
        return;
    }
    m_cacheStore->saveMatch(context, candidate, true);
    m_cacheStore->saveSeriesMatch(DanmakuMatchPolicy(context).context, candidate, true);
    qDebug().noquote() << "[Danmaku][Service] Manual match saved"
                       << "| mediaId:" << context.mediaId << "| endpointId:" << candidate.endpointId
                       << "| endpointName:" << candidate.endpointName << "| targetId:" << candidate.targetId;
}

void DanmakuService::clearCache()
{
    m_danmuApiProvider->clearSearchCache();
    m_recentDanmuCounts.clear();
    m_cacheStore->clearAll();
    qDebug() << "[Danmaku][Service] Cache cleared";
}

QString DanmakuService::assCacheKey(const DanmakuMatchCandidate &candidate, const DanmakuRenderOptions &options) const
{
    QJsonObject obj;
    obj["assRenderVersion"] = kDanmakuAssRenderVersion;
    obj["provider"] = candidate.provider;
    obj["cacheScope"] = candidate.cacheScope;
    obj["endpointId"] = candidate.endpointId;
    obj["targetId"] = candidate.targetId;
    obj["opacity"] = options.opacity;
    obj["fontScale"] = options.fontScale;
    obj["fontWeight"] = options.fontWeight;
    obj["outlineSize"] = options.outlineSize;
    obj["shadowOffset"] = options.shadowOffset;
    obj["areaPercent"] = options.areaPercent;
    obj["density"] = options.density;
    obj["speedScale"] = options.speedScale;
    obj["offsetMs"] = options.offsetMs;
    obj["hideScroll"] = options.hideScroll;
    obj["hideTop"] = options.hideTop;
    obj["hideBottom"] = options.hideBottom;
    if (candidate.provider == QLatin1String(kLocalDanmakuProvider))
    {
        const QFileInfo fileInfo(candidate.targetId);
        obj["localPath"] = QDir::fromNativeSeparators(
            fileInfo.canonicalFilePath().isEmpty() ? fileInfo.absoluteFilePath() : fileInfo.canonicalFilePath());
        obj["localSize"] = QString::number(fileInfo.size());
        obj["localModifiedAt"] = QString::number(fileInfo.lastModified().toMSecsSinceEpoch());
    }
    QJsonArray blocked;
    for (const QString &keyword : options.blockedKeywords)
    {
        blocked.append(keyword);
    }
    obj["blockedKeywords"] = blocked;

    return QString::fromLatin1(
        QCryptographicHash::hash(QJsonDocument(obj).toJson(QJsonDocument::Compact), QCryptographicHash::Sha1).toHex());
}
