#include "playerdanmakucontroller.h"

#include "mpvwidget.h"
#include "nativedanmakuoverlay.h"
#include "../utils/danmakurendererutils.h"
#include "../utils/mediasourcepreferenceutils.h"
#include "../utils/subtitlestyleutils.h"
#include <config/config_keys.h>
#include <config/configstore.h>
#include <qembycore.h>
#include <services/danmaku/danmakuservice.h>
#include <services/manager/servermanager.h>
#include <services/media/mediaservice.h>

#include <QCoreApplication>
#include <QDir>
#include <QDebug>
#include <QFileInfo>
#include <QTimer>
#include <QScopedValueRollback>
#include <QUrl>
#include <exception>
#include <utility>

namespace {

constexpr auto kDanmakuTrackTitle = "[qEmby] Danmaku";

bool trackSelected(const QVariantMap &trackMap)
{
    return trackMap.value(QStringLiteral("selected")).toBool();
}

QString contextTitle(const DanmakuMediaContext &context)
{
    const QString displayTitle = context.displayTitle().trimmed();
    return displayTitle.isEmpty() ? context.title.trimmed() : displayTitle;
}

QString dandanCredentialErrorMessage()
{
    return QCoreApplication::translate(
        "DandanplayProvider",
        "DandanPlay Open API now requires App ID and App Secret. Configure them in Danmaku Server settings.");
}

bool isDandanCredentialError(const QString &errorMessage)
{
    const QString trimmed = errorMessage.trimmed();
    return trimmed == dandanCredentialErrorMessage() ||
           trimmed == QStringLiteral(
               "DandanPlay Open API now requires App ID and App Secret. Configure them in Danmaku Server settings.");
}

QString danmakuEnabledConfigKey(const DanmakuMediaContext &context)
{
    const QString serverId = context.serverId.trimmed();
    if (serverId.isEmpty()) {
        return QString::fromLatin1(ConfigKeys::PlayerDanmakuEnabled);
    }
    return ConfigKeys::forServer(serverId, ConfigKeys::PlayerDanmakuEnabled);
}

bool readDanmakuEnabled(const DanmakuMediaContext &context)
{
    auto *store = ConfigStore::instance();
    const bool globalEnabled = store->get<bool>(ConfigKeys::PlayerDanmakuEnabled,
                                                false);
    return store->get<bool>(danmakuEnabledConfigKey(context), globalEnabled);
}

} 

PlayerDanmakuController::PlayerDanmakuController(QEmbyCore *core,
                                                 MpvWidget *mpvWidget,
                                                 NativeDanmakuOverlay *nativeDanmakuOverlay,
                                                 QObject *parent)
    : QObject(parent),
      m_core(core),
      m_mpvWidget(mpvWidget),
      m_nativeDanmakuOverlay(nativeDanmakuOverlay)
{
    if (!m_mpvWidget || !m_mpvWidget->controller()) {
        return;
    }

    if (m_nativeDanmakuOverlay && m_core && m_core->danmakuService()) {
        m_nativeDanmakuOverlay->setRenderOptions(
            m_core->danmakuService()->renderOptions(m_mediaContext.serverId));
        m_nativeDanmakuOverlay->setDanmakuVisible(false);
    }

    if (!ConfigStore::instance()->get<bool>(ConfigKeys::PlayerUseMpvConf, false)) {

        m_styledSubtitleTrackId = 0;
        m_styledSubtitleIsAss = false;
    }

    connect(m_mpvWidget->controller(), &MpvController::fileTracksReady, this,
            [this](const QVariantList &tracks) {
                m_fileLoaded = true;
                QScopedValueRollback<QVariant> notification(m_trackListNotification, tracks);
                syncSubtitleSelectionFromTrackList();
                
                updateDanmakuPresentation();
            });

    m_trackListDebounce.setSingleShot(true);
    m_trackListDebounce.setInterval(50);
    connect(&m_trackListDebounce, &QTimer::timeout, this, [this] {
        const auto tracks = std::exchange(m_pendingTrackList, QVariant());
        if (!m_fileLoaded) return;
        QScopedValueRollback<QVariant> notification(m_trackListNotification,
            prefersNativeRenderer() ? tracks : QVariant());
        onTrackListChanged();
    });
    const auto resetTrackNotifications = [this] {
        m_trackListDebounce.stop();
        m_pendingTrackList.clear();
        const bool useMpvConf = ConfigStore::instance()->get<bool>(ConfigKeys::PlayerUseMpvConf, false);
        if (useMpvConf || m_styledSubtitleIsAss || m_styledSubtitleTrackId < 0) {
            m_styledSubtitleTrackId = -1;
            m_styledSubtitleIsAss = false;
        } else {
            m_styledSubtitleTrackId = 0;
        }
        m_fileLoaded = false;
        m_assDanmakuUnavailable = false;
    };
    connect(m_mpvWidget->controller(), &MpvController::playbackStarting, this, resetTrackNotifications);
    connect(m_mpvWidget->controller(), &MpvController::playbackStopped, this, resetTrackNotifications);
    connect(m_mpvWidget->controller(), &MpvController::propertyChanged, this,
            [this](const QString &property, const QVariant &value) {
                if (property == QLatin1String("track-list")) {
                    m_pendingTrackList = value;
                    m_trackListDebounce.start();
                }
            });

    connect(ConfigStore::instance(), &ConfigStore::valueChanged, this,
            [this](const QString &key, const QVariant &) {
                if (key == QLatin1String(ConfigKeys::PlayerDanmakuRenderer)) {
                    qDebug().noquote()
                        << "[Danmaku][Player] Renderer changed"
                        << "| renderer:" << DanmakuRendererUtils::normalizeRendererId(
                               ConfigStore::instance()->get<QString>(
                                   ConfigKeys::PlayerDanmakuRenderer,
                                   DanmakuRendererUtils::defaultRendererId()));
                    updateDanmakuPresentation();
                    emit stateChanged();
                } else if (key == QLatin1String(ConfigKeys::PlayerHideSubtitles)) {
                    qDebug() << "[Subtitle][Player] Persistent visibility changed"
                             << "| hidden:" << ConfigStore::instance()->get<bool>(
                                    ConfigKeys::PlayerHideSubtitles, false);
                    applyTrackSelection();
                    emit stateChanged();
                } else if (key ==
                           QLatin1String(ConfigKeys::PlayerDanmakuDualSubtitle)) {
                    applyTrackSelection();
                    emit stateChanged();
                } else if (SubtitleStyleUtils::isSubtitleStyleKey(key)) {
                    applySubtitleStyleSettings();
                }
            });
}

void PlayerDanmakuController::setCommentPayload(QList<DanmakuComment> comments)
{
    m_commentPayload = std::move(comments);
    emit commentPayloadChanged(m_commentPayload);
}

void PlayerDanmakuController::setPlaybackContext(const PlayerLaunchContext &context, bool fileLoaded)
{
    m_assRenderSettingsDirty = false;
    m_activeCandidate = {};
    ++m_requestSerial;
    m_composingTrack = false;
    m_composeFailed = false;
    removeDanmakuTrack();
    m_launchContext = context;
    m_mediaContext = buildMediaContext(context);
    m_assFilePath.clear();
    setCommentPayload({});
    m_sourceTitle.clear();
    m_sourceProvider.clear();
    m_sourceServerId.clear();
    m_sourceServerName.clear();
    m_activeTargetId.clear();
    m_activeEndpointId.clear();
    m_commentCount = 0;
    m_selectedSubtitleTrackId = -1;
    m_fileLoaded = fileLoaded;
    m_visible = true;
    m_loading = false;
    m_nativePayloadDirty = false;
    if (m_nativeDanmakuOverlay) {
        m_nativeDanmakuOverlay->clearDanmaku(true);
    }

    qDebug().noquote()
        << "[Danmaku][Player] Set playback context"
        << "| media:" << contextTitle(m_mediaContext)
        << "| mediaId:" << m_mediaContext.mediaId
        << "| sourceId:" << m_mediaContext.mediaSourceId
        << "| enabled:" << isDanmakuEnabled();

    if (!isDanmakuEnabled()) {
        emit stateChanged();
        return;
    }

    const bool autoLoad = ConfigStore::instance()->get<bool>(
        ConfigKeys::forServer(m_mediaContext.serverId, ConfigKeys::DanmakuAutoLoad),
        true);
    if (!autoLoad) {
        qDebug().noquote()
            << "[Danmaku][Player] Auto load disabled for current server"
            << "| serverId:" << m_mediaContext.serverId;
        emit stateChanged();
        return;
    }

    launchTask(loadDanmakuTask(m_requestSerial));
}

void PlayerDanmakuController::clearPlaybackContext()
{
    m_assRenderSettingsDirty = false;
    m_activeCandidate = {};
    ++m_requestSerial;
    m_composingTrack = false;
    m_composeFailed = false;
    removeDanmakuTrack();
    m_launchContext = {};
    m_mediaContext = {};
    m_assFilePath.clear();
    setCommentPayload({});
    m_sourceTitle.clear();
    m_sourceProvider.clear();
    m_sourceServerId.clear();
    m_sourceServerName.clear();
    m_activeTargetId.clear();
    m_activeEndpointId.clear();
    m_commentCount = 0;
    m_selectedSubtitleTrackId = -1;
    m_fileLoaded = false;
    m_visible = true;
    m_loading = false;
    m_nativePayloadDirty = false;
    if (m_nativeDanmakuOverlay) {
        m_nativeDanmakuOverlay->clearDanmaku(true);
    }
    qDebug() << "[Danmaku][Player] Cleared playback context";
    emit stateChanged();
}

void PlayerDanmakuController::prepareForMediaReload()
{
    if (!hasPlaybackContext()) {
        return;
    }

    const bool hadTrack = m_danmakuTrackId > 0;
    const bool hasPreparedContent = hasPreparedDanmaku();

    
    
    
    removeDanmakuTrack();
    m_fileLoaded = false;
    m_selectedSubtitleTrackId = -1;
    if (m_nativeDanmakuOverlay) {
        m_nativeDanmakuOverlay->setDanmakuVisible(false);
    }

    qDebug().noquote()
        << "[Danmaku][Player] Prepared for media reload"
        << "| mediaId:" << m_mediaContext.mediaId
        << "| hadTrack:" << hadTrack
        << "| hasPreparedContent:" << hasPreparedContent
        << "| nativeRenderer:" << shouldUseNativeRenderer();
    emit stateChanged();
}

bool PlayerDanmakuController::isDanmakuEnabled() const
{
    return readDanmakuEnabled(m_mediaContext);
}

bool PlayerDanmakuController::isDanmakuVisible() const
{
    return isDanmakuEnabled() && m_visible;
}

bool PlayerDanmakuController::hasDanmakuTrack() const
{
    return m_danmakuTrackId > 0;
}

bool PlayerDanmakuController::hasPreparedDanmaku() const
{
    return !m_assFilePath.isEmpty() || !m_commentPayload.isEmpty();
}

bool PlayerDanmakuController::isLoading() const
{
    return m_loading;
}

bool PlayerDanmakuController::hasPlaybackContext() const
{
    return !m_mediaContext.mediaId.isEmpty();
}

QString PlayerDanmakuController::sourceTitle() const
{
    return m_sourceTitle;
}

QString PlayerDanmakuController::sourceProvider() const
{
    return m_sourceProvider;
}

QString PlayerDanmakuController::sourceServerId() const
{
    return m_sourceServerId;
}

QString PlayerDanmakuController::sourceServerName() const
{
    return m_sourceServerName;
}

int PlayerDanmakuController::commentCount() const
{
    return m_commentCount;
}

DanmakuMediaContext PlayerDanmakuController::mediaContext() const
{
    return m_mediaContext;
}

QString PlayerDanmakuController::activeTargetId() const
{
    return m_activeTargetId;
}

QString PlayerDanmakuController::activeEndpointId() const
{
    return m_activeEndpointId;
}

QList<QVariantMap> PlayerDanmakuController::contentSubtitleTracks() const
{
    QList<QVariantMap> tracks;
    if (!m_mpvWidget || !m_mpvWidget->controller()) {
        return tracks;
    }

    const QVariantList trackList = (m_trackListNotification.isValid()
        ? m_trackListNotification
        : m_mpvWidget->controller()->getProperty(QStringLiteral("track-list"))).toList();
    for (const QVariant &value : trackList) {
        QVariantMap trackMap = value.toMap();
        if (trackMap.value(QStringLiteral("type")).toString() !=
            QLatin1String("sub")) {
            continue;
        }
        if (isDanmakuTrackMap(trackMap)) {
            continue;
        }
        if (m_selectedSubtitleTrackId > 0 &&
            trackMap.value(QStringLiteral("id")).toInt() == m_selectedSubtitleTrackId) {
            trackMap.insert(QStringLiteral("selected"), true);
        }
        if (ConfigStore::instance()->get<bool>(ConfigKeys::PlayerHideSubtitles, false)) {
            trackMap.insert(QStringLiteral("selected"), false);
        }
        tracks.append(trackMap);
    }
    return tracks;
}

void PlayerDanmakuController::selectSubtitleTrack(const QVariant &data)
{
    if (!m_mpvWidget || !m_mpvWidget->controller()) {
        return;
    }

    const QString valStr = data.toString();
    if (valStr == QLatin1String("no")) {
        m_selectedSubtitleTrackId = -1;
    } else {
        m_selectedSubtitleTrackId = data.toInt();
    }
    qDebug().noquote()
        << "[Danmaku][Player] Select subtitle track"
        << "| trackData:" << valStr
        << "| resolvedTrackId:" << m_selectedSubtitleTrackId;
    applyTrackSelection();
    emit stateChanged();
}

void PlayerDanmakuController::setDanmakuEnabled(bool enabled)
{
    const QString enabledKey = danmakuEnabledConfigKey(m_mediaContext);
    ConfigStore::instance()->set(enabledKey, enabled);
    
    m_visible = enabled;
    qDebug().noquote()
        << "[Danmaku][Player] Toggle danmaku"
        << "| configKey:" << enabledKey
        << "| serverId:" << m_mediaContext.serverId
        << "| enabled:" << enabled
        << "| hasAssFile:" << !m_assFilePath.isEmpty()
        << "| commentPayload:" << m_commentPayload.size()
        << "| fileLoaded:" << m_fileLoaded;
    if (!enabled) {
        updateDanmakuPresentation();
        emit toastRequested(tr("Danmaku Disabled"));
        emit stateChanged();
        return;
    }

    if (!hasPreparedDanmaku()) {
        reload();
        return;
    }

    updateDanmakuPresentation();
    if (!m_assDanmakuUnavailable) {
        emit toastRequested(tr("Danmaku Enabled"));
    }
    emit stateChanged();
}

void PlayerDanmakuController::setDanmakuVisible(bool visible)
{
    if (m_visible == visible) {
        return;
    }
    m_visible = visible;
    qDebug().noquote()
        << "[Danmaku][Player] Toggle danmaku visibility"
        << "| visible:" << visible
        << "| hasTrack:" << (m_danmakuTrackId > 0)
        << "| nativeRenderer:" << shouldUseNativeRenderer();
    updateDanmakuPresentation();
    if (!m_assDanmakuUnavailable) {
        emit toastRequested(visible ? tr("Danmaku Shown") : tr("Danmaku Hidden"));
    }
    emit stateChanged();
}

void PlayerDanmakuController::applyRenderSettings()
{
    if (!m_commentPayload.isEmpty() || m_loading) {
        ++m_renderRevision;
        m_assRenderSettingsDirty = true;
        m_composeFailed = false;
        updateDanmakuPresentation();
        emit stateChanged();
        return;
    }
    if (m_activeCandidate.isValid()) {
        loadFromCandidate(m_activeCandidate, false);
    } else {
        reload();
    }
}

void PlayerDanmakuController::reload(const QString &manualKeyword)
{
    if (m_mediaContext.mediaId.isEmpty()) {
        return;
    }
    const QString trimmedKeyword = manualKeyword.trimmed();
    if (!trimmedKeyword.isEmpty() && !isDanmakuEnabled()) {
        ConfigStore::instance()->set(danmakuEnabledConfigKey(m_mediaContext), true);
    }

    launchTask(loadDanmakuTask(++m_requestSerial, trimmedKeyword));
}

void PlayerDanmakuController::loadFromCandidate(
    DanmakuMatchCandidate candidate, bool saveAsManualMatch)
{
    if (m_mediaContext.mediaId.isEmpty() || !candidate.isValid()) return;
    if (!isDanmakuEnabled()) {
        ConfigStore::instance()->set(danmakuEnabledConfigKey(m_mediaContext), true);
        m_visible = true;
    }

    launchTask(loadDanmakuTask(++m_requestSerial, {}, std::move(candidate), saveAsManualMatch));
}

void PlayerDanmakuController::prefetchNextEpisode(QString mediaId)
{
    if (!isDanmakuEnabled() || !m_mediaContext.isEpisode() || mediaId.isEmpty() ||
        mediaId == m_mediaContext.mediaId || m_mediaContext.seriesId.isEmpty() ||
        m_activeCandidate.provider == QLatin1String("local-file")) return;
    auto *store = ConfigStore::instance();
    if (!store->get<bool>(ConfigKeys::forServer(m_mediaContext.serverId, ConfigKeys::DanmakuAutoLoad), true) ||
        !store->get<bool>(ConfigKeys::forServer(m_mediaContext.serverId, ConfigKeys::DanmakuAutoMatch), true)) return;
    launchTask(prefetchTask(mediaId, m_requestSerial));
}

QCoro::Task<void> PlayerDanmakuController::prefetchTask(QString mediaId, quint64 requestId)
{
    QPointer<PlayerDanmakuController> guard(this);
    QPointer<QEmbyCore> core(m_core);
    if (!core || !core->mediaService() || !core->serverManager()) co_return;
    const auto media = m_mediaContext;
    const auto current = [guard, core, requestId, server = media.serverId, user = media.userId] {
        return guard && core && core->serverManager() && guard->m_requestSerial == requestId &&
            core->serverManager()->activeProfile().id == server &&
            core->serverManager()->activeProfile().userId == user;
    };
    if (!current()) co_return;
    try {
        const auto item = co_await core->mediaService()->getItemDetail(mediaId);
        if (!current() || !core->danmakuService() || item.id != mediaId || item.seriesId != media.seriesId ||
            item.parentIndexNumber != media.seasonNumber || item.mediaSources.isEmpty()) co_return;
        int index = MediaSourcePreferenceUtils::resolvePreferredMediaSourceIndex(
            item.mediaSources, ConfigStore::instance()->get<QString>(ConfigKeys::PlayerPreferredVersion).trimmed(),
            MediaSourcePreferenceUtils::rememberedMediaSourceId(media.serverId, mediaId));
        if (index < 0 || index >= item.mediaSources.size()) index = 0;
        auto next = guard->buildMediaContext(PlayerLaunchContext{item, item.mediaSources.at(index)});
        next.mediaUrl.clear();
        co_await core->danmakuService()->prefetchEpisode(next, current);
    } catch (const std::exception &) {
        qDebug() << "[Danmaku][Player] Next episode metadata unavailable";
    }
}

void PlayerDanmakuController::loadLocalFile(QString filePath)
{
    if (!m_core || !m_core->danmakuService()) {
        return;
    }

    const DanmakuMatchCandidate candidate =
        m_core->danmakuService()->createLocalFileCandidate(filePath.trimmed());
    if (!candidate.isValid()) {
        emit toastRequested(tr("Unsupported danmaku file"));
        return;
    }

    loadFromCandidate(candidate, true);
}

void PlayerDanmakuController::launchTask(QCoro::Task<void> &&task)
{
    QCoro::connect(std::move(task), this, []() {});
}

DanmakuMediaContext PlayerDanmakuController::buildMediaContext(
    const PlayerLaunchContext &context) const
{
    DanmakuMediaContext mediaContext;
    if (!m_core || !m_core->serverManager()) {
        return mediaContext;
    }

    const MediaItem &item = context.mediaItem;
    const MediaSourceInfo &source = context.selectedSource;
    const auto profile = m_core->serverManager()->activeProfile();
    mediaContext.serverId = profile.id;
    mediaContext.userId = profile.userId;
    mediaContext.seriesId = item.seriesId;
    mediaContext.mediaId = item.id;
    mediaContext.mediaSourceId = source.id;
    mediaContext.itemType = item.type;
    mediaContext.title = item.name;
    mediaContext.originalTitle = item.originalTitle;
    mediaContext.seriesName = item.seriesName;
    mediaContext.productionYear = item.productionYear;
    mediaContext.seasonNumber = item.parentIndexNumber;
    mediaContext.episodeNumber = item.indexNumber;
    mediaContext.durationMs =
        (source.runTimeTicks > 0 ? source.runTimeTicks : item.runTimeTicks) / 10000;
    mediaContext.path = !source.path.isEmpty() ? source.path : item.path;
    QString normalizedMediaPath = mediaContext.path;
    const QUrl mediaPathUrl = QUrl::fromUserInput(normalizedMediaPath);
    if (mediaPathUrl.scheme().compare(QStringLiteral("http"),
                                      Qt::CaseInsensitive) == 0 ||
        mediaPathUrl.scheme().compare(QStringLiteral("https"),
                                      Qt::CaseInsensitive) == 0) {
        normalizedMediaPath = mediaPathUrl.path();
    }
    normalizedMediaPath.replace(QLatin1Char('\\'), QLatin1Char('/'));
    mediaContext.fileName =
        QFileInfo(normalizedMediaPath).completeBaseName().trimmed();
    if (mediaContext.fileName.isEmpty() && !item.name.trimmed().isEmpty()) {
        mediaContext.fileName = item.name.trimmed();
    }
    mediaContext.fileSize = source.size > 0 ? source.size : item.size;
    mediaContext.mediaModifiedAt = source.dateModified;
    mediaContext.genres = item.genres;
    if (m_core->mediaService() && !item.id.isEmpty() && !source.id.isEmpty()) {
        mediaContext.mediaUrl =
            m_core->mediaService()->getStreamUrl(item.id, source);
    }
    mediaContext.providerIds = item.providerIds;
    if (mediaContext.isEpisode()) {
        for (auto it = item.providerIds.cbegin(); it != item.providerIds.cend(); ++it) {
            if (it.key().compare(QStringLiteral("Tmdb"), Qt::CaseInsensitive) == 0)
                mediaContext.episodeTmdbId = it.value().toString().trimmed();
        }
    }
    return mediaContext;
}

bool PlayerDanmakuController::isDanmakuTrackMap(const QVariantMap &trackMap) const
{
    const QString title = trackMap.value(QStringLiteral("title")).toString();
    if (title == QLatin1String(kDanmakuTrackTitle)) {
        return true;
    }

    const QString externalFilename =
        trackMap.value(QStringLiteral("external-filename")).toString();
    return !m_assFilePath.isEmpty() &&
           QDir::fromNativeSeparators(externalFilename) ==
               QDir::fromNativeSeparators(m_assFilePath);
}

void PlayerDanmakuController::onTrackListChanged()
{
    
    if (ConfigStore::instance()->get<bool>(ConfigKeys::PlayerHideSubtitles, false)) {
        if (m_danmakuTrackId <= 0) {
            refreshDanmakuTrackId(0);
        }
        const QVariantList tracks = (m_trackListNotification.isValid()
            ? m_trackListNotification
            : m_mpvWidget->controller()->getProperty(QStringLiteral("track-list"))).toList();
        for (const QVariant &value : tracks) {
            const QVariantMap track = value.toMap();
            if (track.value(QStringLiteral("type")).toString() == QLatin1String("sub") &&
                !isDanmakuTrackMap(track) && trackSelected(track)) {
                applyTrackSelection();
                break;
            }
        }
        return;
    }
    syncSubtitleSelectionFromTrackList();
    refreshDanmakuTrackId(0);
    if ((isDanmakuVisible() && m_danmakuTrackId > 0) || shouldUseNativeRenderer()) {
        applyTrackSelection();
    } else if (!subtitleStyleMatchesNotification()) {
        applySubtitleStyleSettings();
    }
}

bool PlayerDanmakuController::subtitleStyleMatchesNotification() const
{



    if (!m_trackListNotification.isValid() || m_danmakuTrackId > 0 || m_styledSubtitleTrackId < 0 ||
        ConfigStore::instance()->get<bool>(ConfigKeys::PlayerUseMpvConf, false))
        return false;

    const auto tracks = m_trackListNotification.toList();
    int selected = 0;
    for (const auto &value : tracks) {
        const auto track = value.toMap();
        if (track.value(QStringLiteral("type")).toString() != QLatin1String("sub")) continue;
        if (!track.contains(QStringLiteral("selected"))) return false;
        if (!trackSelected(track)) continue;
        if (selected || isDanmakuTrackMap(track)) return false;
        selected = track.value(QStringLiteral("id")).toInt();
        if (selected <= 0) return false;
    }
    return selected == m_styledSubtitleTrackId &&
           SubtitleStyleUtils::isAssTrack(tracks, selected) == m_styledSubtitleIsAss;
}

void PlayerDanmakuController::syncSubtitleSelectionFromTrackList()
{
    if (ConfigStore::instance()->get<bool>(ConfigKeys::PlayerHideSubtitles, false)) {
        return;
    }
    const QList<QVariantMap> tracks = contentSubtitleTracks();
    const int previousTrackId = m_selectedSubtitleTrackId;
    m_selectedSubtitleTrackId = -1;
    for (const QVariantMap &trackMap : tracks) {
        if (trackSelected(trackMap)) {
            m_selectedSubtitleTrackId = trackMap.value(QStringLiteral("id")).toInt();
            break;
        }
    }

    if (m_selectedSubtitleTrackId <= 0 && previousTrackId > 0) {
        for (const QVariantMap &trackMap : tracks) {
            if (trackMap.value(QStringLiteral("id")).toInt() == previousTrackId) {
                m_selectedSubtitleTrackId = previousTrackId;
                break;
            }
        }
    }
}

void PlayerDanmakuController::attachDanmakuTrack()
{
    if (shouldUseNativeRenderer()) {
        applyTrackSelection();
        return;
    }

    if (!m_fileLoaded || m_assFilePath.isEmpty() || !m_mpvWidget ||
        !m_mpvWidget->controller()) {
        return;
    }

    removeDanmakuTrack();
    qDebug().noquote()
        << "[Danmaku][Player] Attach danmaku track"
        << "| path:" << m_assFilePath;
    m_mpvWidget->controller()->command(QVariantList{
        QStringLiteral("sub-add"),
        QDir::toNativeSeparators(m_assFilePath),
        QStringLiteral("auto"),
        QString::fromLatin1(kDanmakuTrackTitle),
        QStringLiteral("qdm")});
    QScopedValueRollback<QVariant> clearNotification(m_trackListNotification, QVariant());
    refreshDanmakuTrackId(5);
}

void PlayerDanmakuController::refreshDanmakuTrackId(int remainingRetries)
{
    if (!m_mpvWidget || !m_mpvWidget->controller() || m_danmakuTrackId > 0) {
        return;
    }

    const QVariantList trackList = (m_trackListNotification.isValid()
        ? m_trackListNotification
        : m_mpvWidget->controller()->getProperty(QStringLiteral("track-list"))).toList();
    for (const QVariant &value : trackList) {
        const QVariantMap trackMap = value.toMap();
        if (trackMap.value(QStringLiteral("type")).toString() !=
            QLatin1String("sub")) {
            continue;
        }
        if (!isDanmakuTrackMap(trackMap)) {
            continue;
        }

        bool ok = false;
        const int trackId =
            trackMap.value(QStringLiteral("id")).toInt(&ok);
        m_danmakuTrackId = ok ? trackId : -1;
        qDebug().noquote()
            << "[Danmaku][Player] Danmaku track discovered"
            << "| trackId:" << m_danmakuTrackId
            << "| title:" << trackMap.value(QStringLiteral("title")).toString();
        applyTrackSelection();
        emit stateChanged();
        return;
    }

    if (remainingRetries > 0) {
        QTimer::singleShot(80, this, [this, remainingRetries]() {
            refreshDanmakuTrackId(remainingRetries - 1);
        });
    }
}

void PlayerDanmakuController::removeDanmakuTrack()
{
    if (!m_mpvWidget || !m_mpvWidget->controller()) {
        m_danmakuTrackId = -1;
        m_motionStabilityProfileApplied = false;
        m_optionsBeforeMotionProfile.clear();
        return;
    }

    if (m_danmakuTrackId > 0) {
        qDebug().noquote()
            << "[Danmaku][Player] Remove danmaku track"
            << "| trackId:" << m_danmakuTrackId;
        m_mpvWidget->controller()->command(
            QVariantList{QStringLiteral("sub-remove"), m_danmakuTrackId});
    }
    m_danmakuTrackId = -1;
    m_mpvWidget->controller()->leaveDanmakuPrimarySubtitleProtection();
    clearDanmakuMotionStabilityProfile();
}

bool PlayerDanmakuController::prefersNativeRenderer() const
{
    return m_nativeDanmakuOverlay &&
           DanmakuRendererUtils::isNativeRenderer(
               ConfigStore::instance()->get<QString>(
                   ConfigKeys::PlayerDanmakuRenderer,
                   DanmakuRendererUtils::defaultRendererId()));
}

bool PlayerDanmakuController::shouldUseNativeRenderer() const
{
    return prefersNativeRenderer() && !m_commentPayload.isEmpty();
}

void PlayerDanmakuController::syncNativeDanmaku()
{
    if (m_core && m_core->danmakuService()) {
        m_nativeDanmakuOverlay->setRenderOptions(m_core->danmakuService()->renderOptions(m_mediaContext.serverId));
    }
    if (m_nativePayloadDirty) {
        if (m_commentPayload.isEmpty()) {
            m_nativeDanmakuOverlay->clearDanmaku();
        } else {
            m_nativeDanmakuOverlay->setComments(m_commentPayload);
        }
        m_nativePayloadDirty = false;
    }
}

QCoro::Task<void> PlayerDanmakuController::composeTrackTask(quint64 requestId, quint64 revision)
{
    QPointer<PlayerDanmakuController> guard(this);
    if (!m_core || !m_core->danmakuService()) co_return;
    m_composingTrack = true;
    QString path;
    try {
        path = co_await m_core->danmakuService()->composeTrack(m_mediaContext, m_activeCandidate, m_commentPayload);
    } catch (const std::exception &) {
        qWarning() << "[Danmaku][Player] ASS composition failed";
    }
    if (!guard || guard->m_requestSerial != requestId) co_return;
    guard->m_composingTrack = false;
    if (guard->m_renderRevision == revision) {
        guard->m_assFilePath = path;
        guard->m_composeFailed = path.isEmpty();
        if (path.isEmpty() && !guard->prefersNativeRenderer())
            emit guard->toastRequested(tr("Failed to load danmaku"));
    }
    if (guard) guard->updateDanmakuPresentation();
}

void PlayerDanmakuController::updateDanmakuPresentation()
{
    const bool nativeRendererPreferred = prefersNativeRenderer();
    if (!nativeRendererPreferred && !m_commentPayload.isEmpty() && !m_loading) {
        if (m_assRenderSettingsDirty) {
            m_assRenderSettingsDirty = false;
            if (m_danmakuTrackId > 0) removeDanmakuTrack();
            m_assFilePath.clear();
        }
        if (m_assFilePath.isEmpty() && m_activeCandidate.isValid() && isDanmakuVisible()) {
            if (!m_composingTrack && !m_composeFailed)
                launchTask(composeTrackTask(m_requestSerial, m_renderRevision));
            return;
        }
    }
    if (nativeRendererPreferred && m_nativeDanmakuOverlay) {
        syncNativeDanmaku();
    } else if (m_nativeDanmakuOverlay && m_nativePayloadDirty &&
               m_commentPayload.isEmpty()) {
        m_nativeDanmakuOverlay->clearDanmaku();
        m_nativePayloadDirty = false;
    }

    if (shouldUseNativeRenderer()) {
        if (m_danmakuTrackId > 0) {
            removeDanmakuTrack();
        } else {
            clearDanmakuMotionStabilityProfile();
        }
        applyTrackSelection();
        return;
    }

    if (m_nativeDanmakuOverlay) {
        m_nativeDanmakuOverlay->setDanmakuVisible(false);
    }

    if (isDanmakuVisible() && m_fileLoaded && !m_assFilePath.isEmpty() &&
        m_danmakuTrackId <= 0) {
        attachDanmakuTrack();
        return;
    }

    applyTrackSelection();
}

void PlayerDanmakuController::applyDanmakuMotionStabilityProfile()
{
    if (m_motionStabilityProfileApplied || !m_mpvWidget || !m_mpvWidget->controller()) {
        return;
    }

    auto *controller = m_mpvWidget->controller();
    
    
    const auto overrideOption = [this, controller](const QString &name, const QVariant &value) {
        if (controller->isOptionLockedByMpvConf(name)) {
            return;
        }
        const QVariant original = controller->getProperty(name);
        if (original.isValid() && original != value && controller->setProperty(name, value) >= 0) {
            m_optionsBeforeMotionProfile.insert(name, original);
        }
    };
    overrideOption(QStringLiteral("video-sync"), QStringLiteral("audio"));
    overrideOption(QStringLiteral("interpolation"), false);
    overrideOption(QStringLiteral("blend-subtitles"), QStringLiteral("no"));
    overrideOption(QStringLiteral("sub-hinting"), QStringLiteral("none"));
    overrideOption(QStringLiteral("sub-ass-hinting"), QStringLiteral("none"));
    overrideOption(QStringLiteral("sub-blur"), 0.0);
    overrideOption(QStringLiteral("sub-gauss"), 0.0);
    m_motionStabilityProfileApplied = true;
    qDebug() << "[Danmaku][Player] Applied ASS motion profile | changed options:"
             << m_optionsBeforeMotionProfile.keys();
}

void PlayerDanmakuController::clearDanmakuMotionStabilityProfile()
{
    if (!m_motionStabilityProfileApplied) {
        return;
    }

    if (m_mpvWidget && m_mpvWidget->controller()) {
        for (auto it = m_optionsBeforeMotionProfile.cbegin(); it != m_optionsBeforeMotionProfile.cend(); ++it) {
            m_mpvWidget->controller()->setProperty(it.key(), it.value());
        }
    }
    qDebug() << "[Danmaku][Player] Left ASS motion profile | saved options:"
             << m_optionsBeforeMotionProfile.keys();
    m_optionsBeforeMotionProfile.clear();
    m_motionStabilityProfileApplied = false;
}

void PlayerDanmakuController::applyTrackSelection()
{
    if (!m_mpvWidget || !m_mpvWidget->controller()) {
        return;
    }

    const int selectedSubtitleTrackId = ConfigStore::instance()->get<bool>(
        ConfigKeys::PlayerHideSubtitles, false) ? -1 : m_selectedSubtitleTrackId;
    const bool dualSubtitle = ConfigStore::instance()->get<bool>(
        ConfigKeys::PlayerDanmakuDualSubtitle, true);
    auto *controller = m_mpvWidget->controller();
    const bool hasVisibleAssDanmaku = isDanmakuVisible() && m_danmakuTrackId > 0;
    const bool assDisabledByMpv = hasVisibleAssDanmaku &&
        controller->supportsOption(QStringLiteral("sub-ass")) &&
        !controller->getProperty(QStringLiteral("sub-ass")).toBool();
    const bool legacyAssSecondary = hasVisibleAssDanmaku && dualSubtitle &&
        selectedSubtitleTrackId > 0 &&
        !controller->supportsOption(QStringLiteral("secondary-sub-ass-override")) &&
        SubtitleStyleUtils::isAssTrack(controller->getProperty(QStringLiteral("track-list")).toList(),
                                       selectedSubtitleTrackId);
    const bool needsFallback = assDisabledByMpv || legacyAssSecondary;
    const bool hasNativePayload = m_nativeDanmakuOverlay && !m_commentPayload.isEmpty();
    const bool useNativeRenderer = isDanmakuVisible() &&
        (shouldUseNativeRenderer() || (needsFallback && hasNativePayload));

    const bool assDanmakuUnavailable = needsFallback && !hasNativePayload;
    if (assDanmakuUnavailable && !m_assDanmakuUnavailable) {
        emit toastRequested(tr("ASS danmaku is unavailable with the current mpv subtitle settings."));
    }
    m_assDanmakuUnavailable = assDanmakuUnavailable;

    if (m_nativeDanmakuOverlay) {
        if (useNativeRenderer && needsFallback) {
            syncNativeDanmaku();
        }
        m_nativeDanmakuOverlay->setBottomSubtitleProtected(
            useNativeRenderer && dualSubtitle && selectedSubtitleTrackId > 0);
        m_nativeDanmakuOverlay->setDanmakuVisible(useNativeRenderer);
    }

    const bool assPrimary = !useNativeRenderer && hasVisibleAssDanmaku && !needsFallback;
    const int content = qMax(0, selectedSubtitleTrackId);
    const int primary = assPrimary ? m_danmakuTrackId : (useNativeRenderer && !dualSubtitle ? 0 : content);
    const int secondary = assPrimary && dualSubtitle ? content : 0;
    const bool matched = m_trackListNotification.isValid() &&
        SubtitleStyleUtils::matchesSelection(m_trackListNotification.toList(), primary, secondary);
    qDebug() << "[Danmaku][Player] Apply subtitle selection | native:" << useNativeRenderer
             << "| assPrimary:" << assPrimary << "| primary:" << primary << "| secondary:" << secondary
             << "| skippedTrackWrite:" << matched;
    if (!matched) {
        if (!assPrimary) controller->setProperty(QStringLiteral("secondary-sid"), QStringLiteral("no"));
        controller->setProperty(QStringLiteral("sid"), primary > 0 ? QVariant(primary) : QVariant(QStringLiteral("no")));
        if (assPrimary)
            controller->setProperty(QStringLiteral("secondary-sid"),
                                    secondary > 0 ? QVariant(secondary) : QVariant(QStringLiteral("no")));
    }
    if (assPrimary) applyDanmakuMotionStabilityProfile();
    else clearDanmakuMotionStabilityProfile();
    if (!matched || !subtitleStyleMatchesNotification()) applySubtitleStyleSettings();
}

void PlayerDanmakuController::applySubtitleStyleSettings()
{
    if (!m_mpvWidget || !m_mpvWidget->controller()) {
        return;
    }

    auto *controller = m_mpvWidget->controller();
    const int primaryTrackId = controller->getProperty(QStringLiteral("sid")).toInt();
    const bool danmakuOnPrimary = m_danmakuTrackId > 0 && primaryTrackId == m_danmakuTrackId;
    const int contentTrackId = danmakuOnPrimary
        ? controller->getProperty(QStringLiteral("secondary-sid")).toInt() : primaryTrackId;
    const QVariantList tracks = contentTrackId > 0
        ? controller->getProperty(QStringLiteral("track-list")).toList() : QVariantList();
    const bool contentIsAss = SubtitleStyleUtils::isAssTrack(tracks, contentTrackId);
    SubtitleStyleUtils::applyToController(controller, danmakuOnPrimary, contentIsAss);
    m_styledSubtitleTrackId = danmakuOnPrimary ? -1 : contentTrackId;
    m_styledSubtitleIsAss = contentIsAss;
}

QCoro::Task<void> PlayerDanmakuController::loadDanmakuTask(
    quint64 requestId, QString manualKeyword, DanmakuMatchCandidate candidate, bool saveAsManualMatch)
{
    QPointer<PlayerDanmakuController> safeThis(this);
    QPointer<DanmakuService> service(m_core ? m_core->danmakuService() : nullptr);
    const DanmakuMediaContext mediaContext = m_mediaContext;
    if (!service || mediaContext.mediaId.isEmpty()) co_return;

    const auto current = [safeThis, requestId] {
        return safeThis && safeThis->m_requestSerial == requestId;
    };
    const bool explicitSelection = candidate.isValid();
    const quint64 revision = m_renderRevision;
    m_composingTrack = false;
    m_loading = true;
    qDebug() << "[Danmaku][Player] Load task start | explicit:" << explicitSelection
             << "| provider:" << candidate.provider << "| saveManualMatch:" << saveAsManualMatch;
    emit stateChanged();
    if (!current() || !service) co_return;

    DanmakuLoadResult result;
    QString failure;
    try {
        if (explicitSelection) {
            result = co_await service->prepareDanmakuForCandidate(
                mediaContext, candidate, !prefersNativeRenderer(), current);
        } else {
            result = co_await service->prepareDanmaku(
                mediaContext, manualKeyword, !prefersNativeRenderer(), current);
            candidate = result.matchResult.selected;
        }
    } catch (const std::exception &e) {
        if (!current()) co_return;
        const QString error = QString::fromUtf8(e.what()).trimmed();
        qWarning() << "[Danmaku][Player] Load task failed | explicit:" << explicitSelection
                   << "| provider:" << candidate.provider << "| error:" << error;
        failure = isDandanCredentialError(error) ? error : tr("Failed to load danmaku");
    }
    if (!current()) co_return;
    safeThis->m_loading = false;
    qDebug() << "[Danmaku][Player] Load task finished | explicit:" << explicitSelection
             << "| success:" << result.success << "| commentCount:" << result.commentCount
             << "| provider:" << result.provider << "| retryAfterSeconds:" << result.retryAfterSeconds
             << "| needManualMatch:" << result.needManualMatch << "| payloadCount:" << result.comments.size();



    if (!result.hasRenderableContent()) {
        if (result.retryAfterSeconds > 0) {
            failure = tr("Danmaku server rate limit reached. Try again in %1 s.").arg(result.retryAfterSeconds);
        } else if (failure.isEmpty()) {
            failure = result.needManualMatch && !result.matchResult.matched
                ? tr("No matching danmaku found") : tr("No danmaku available");
        }
        if (safeThis->hasPreparedDanmaku()) safeThis->updateDanmakuPresentation();
        if (current()) emit safeThis->toastRequested(failure);
        if (current()) emit safeThis->stateChanged();
        co_return;
    }

    if (candidate.endpointId.isEmpty()) candidate.endpointId = result.sourceServerId;
    if (candidate.endpointName.isEmpty()) candidate.endpointName = result.sourceServerName;
    safeThis->removeDanmakuTrack();
    if (!current()) co_return;
    safeThis->m_assRenderSettingsDirty = revision != safeThis->m_renderRevision;
    safeThis->m_composeFailed = false;
    safeThis->m_assFilePath = result.assFilePath;
    safeThis->m_sourceTitle = result.sourceTitle;
    safeThis->m_sourceProvider = result.provider;
    safeThis->m_sourceServerId = result.sourceServerId;
    safeThis->m_sourceServerName = result.sourceServerName;
    safeThis->m_activeTargetId = candidate.targetId;
    safeThis->m_activeEndpointId = candidate.endpointId;
    safeThis->m_activeCandidate = candidate;
    safeThis->m_commentCount = result.commentCount;
    safeThis->m_nativePayloadDirty = true;
    safeThis->setCommentPayload(std::move(result.comments));
    if (!current()) co_return;

    if (service && saveAsManualMatch) {
        service->saveManualMatch(mediaContext, candidate);
    } else if (service && !explicitSelection && !result.matchResult.cacheHit && !result.matchResult.manualOverride) {
        service->rememberAutomaticMatch(mediaContext, candidate);
    }
    safeThis->updateDanmakuPresentation();
    if (!current()) co_return;
    const QString source = result.sourceServerName.trimmed();
    if (!source.isEmpty() && result.commentCount > 0) {
        emit safeThis->toastRequested(tr("Danmaku Loaded from %1 (%2)").arg(source).arg(result.commentCount));
    } else if (!source.isEmpty()) {
        emit safeThis->toastRequested(tr("Danmaku Loaded from %1").arg(source));
    } else if (result.commentCount > 0) {
        emit safeThis->toastRequested(tr("Danmaku Loaded (%1)").arg(result.commentCount));
    } else {
        emit safeThis->toastRequested(tr("Danmaku Loaded"));
    }
    if (current()) emit safeThis->stateChanged();
}
