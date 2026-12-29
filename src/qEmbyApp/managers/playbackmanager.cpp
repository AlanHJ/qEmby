#include "playbackmanager.h"
#include "musicplaybackmanager.h"
#include "libraryartworkmanager.h"
#include <qembycore.h>
#include <services/media/mediaservice.h>
#include <services/manager/servermanager.h>
#include <models/profile/serverprofile.h>
#include <config/configstore.h>
#include <config/config_keys.h>
#include <models/media/playbackinfo.h>
#include <models/media/playerlaunchcontext.h>
#include "../components/playerwindow.h"
#include "../utils/windowplacement.h"
#include "../components/mpvhttpstreamrelay.h"
#include <api/proxymanager.h>
#include "../components/moderntoast.h"
#include "../utils/logredactionutils.h"
#include "../utils/mediapathutils.h"
#include "../utils/playerpreferenceutils.h"
#include "../utils/mediasourcepreferenceutils.h"
#include <models/media/mediaitem.h>
#include <QProcess>
#include <QMetaMethod>
#include <QFile>
#include <QFileInfo>
#include <QUrl>
#include <QCoreApplication>
#include <QScopeGuard>
#include <QTimer>
#include <QDebug>
#include <qcorofuture.h>
#include <utility>
#include <QDateTime>


static constexpr long long TICKS_PER_SECOND = 10000000LL;

static constexpr int PROGRESS_REPORT_INTERVAL_MS = 10000;

PlaybackManager* PlaybackManager::instance()
{
    static PlaybackManager s_instance;
    return &s_instance;
}

PlaybackManager::PlaybackManager(QObject *parent)
    : QObject(parent)
{
    m_externalRelay = new MpvHttpStreamRelay(this);
    connect(this, &PlaybackManager::playbackFinished, MusicPlaybackManager::instance(),
            [this]() {
        if (m_videoOwners.isEmpty() && !m_videoPending && !m_externalUnconfirmed &&
            (!m_extProcess || m_extProcess->state() == QProcess::NotRunning))
            MusicPlaybackManager::instance()->setVideoActive(false);
    });
}

void PlaybackManager::init(QEmbyCore* core)
{
    if (m_core == core) return;
    clearCardSource();
    m_core = core;
    MusicPlaybackManager::instance()->init(core);
    LibraryArtworkManager::instance()->init(core);
    if (core) connect(core->serverManager(), &ServerManager::activeServerChanged, this, [this]() {
        clearCardSource();
        finishEmbeddedCard(m_preparingCard);
        ++m_playIntent;
        m_videoPending = false;
        stopExternalPlayer();
        closeIndependentWindow();
        MusicPlaybackManager::instance()->setVideoActive(!m_videoOwners.isEmpty() || m_externalUnconfirmed);
    });
}

void PlaybackManager::shutdown(QEmbyCore* core)
{
    if (m_core != core)
        return;
    clearCardSource();
    ++m_playIntent;
    m_preparingCard = 0;
    m_videoPending = false;
    stopExternalPlayer();
    
    
    auto *window = m_independentWindow.data();
    m_independentWindow.clear();
    delete window;
    m_core = nullptr;
    qInfo() << "[PlaybackManager] Players released before Core teardown";
}

PlaybackManager::CardKey PlaybackManager::cardKey(const QString &itemId) const
{
    const auto profile = m_core->serverManager()->activeProfile();
    return {itemId, profile.id, profile.userId};
}

void PlaybackManager::clearCardSource()
{
    ++m_cardGeneration;
    const auto pending = std::exchange(m_pendingPrefetch, {});
    m_cachedKey = {};
    m_cachedPath.clear();
    m_cachedSource = {};
    m_cardAge.invalidate();
    if (pending) pending->complete();
}

void PlaybackManager::prefetchCard(const MediaItem& item)
{
    if (!m_core || !m_core->mediaService() || m_preparingCard || m_pendingPrefetch || item.id.isEmpty() ||
        (item.type != "Movie" && item.type != "Episode") || item.mediaSources.size() > 1 ||
        MediaSourcePreferenceUtils::hasReadySingleSource(item.mediaSources) ||
        hasCachedCardSource(item.id))
        return;
    QCoro::connect(fetchCardSource(item.id, m_cardGeneration), this, []() {});
}

QCoro::Task<bool> PlaybackManager::awaitInFlightPrefetch(QString itemId)
{
    const auto pending = m_pendingPrefetch;
    if (!m_core || itemId.isEmpty() || !pending || pending->finished || pending->key != cardKey(itemId))
        co_return false;


    constexpr int joinBudgetMs = 120;
    auto future = pending->promise.future();
    QTimer::singleShot(joinBudgetMs, this, [pending]() {
        if (pending->finished) return;
        qDebug() << "[QuickPlay] Hover join timed out";
        pending->complete();
    });
    qDebug() << "[QuickPlay] Joining in-flight hover prefetch | budgetMs=" << joinBudgetMs;
    co_return co_await future;
}

QCoro::Task<void> PlaybackManager::fetchCardSource(QString id, quint64 generation)
{
    QPointer<PlaybackManager> guard(this);
    QElapsedTimer timer;
    timer.start();
    auto pending = QSharedPointer<PendingPrefetch>::create();
    pending->promise.start();
    pending->key = cardKey(id);
    m_pendingPrefetch = pending;
    const auto finalize = qScopeGuard([guard, pending]() {
        if (guard && guard->m_pendingPrefetch == pending)
            guard->m_pendingPrefetch.clear();
        pending->complete();
    });
    try {
        
        const QStringList ids{id};
        const auto intent = m_playIntent;
        QPointer<MediaService> service(m_core->mediaService());
        const auto items = co_await service->getItemsByIds(ids, QStringLiteral("MediaSources,MediaStreams,Path"));
        if (!guard || generation != guard->m_cardGeneration) co_return;
        if (items.size() == 1 && items.first().id == id) {
            auto item = items.first();


            if (service && guard->m_playIntent == intent && item.mediaSources.size() <= 1 &&
                !MediaSourcePreferenceUtils::hasReadySingleSource(item.mediaSources)) {
                qDebug() << "[QuickPlay] Hover missing source tracks | sources:" << item.mediaSources.size();
                item = co_await service->getItemDetail(id);
                if (!guard || generation != guard->m_cardGeneration) co_return;
            }
            if (guard->m_core && item.id == id && guard->cardKey(id) == pending->key) {
                guard->cacheCardSource(item, false);
                pending->complete(guard->hasCachedCardSource(id));
            }
        }
    } catch (...) {
        if (!guard || generation != guard->m_cardGeneration) co_return;
        qDebug() << "[QuickPlay] hover metadata unavailable";
    }
    qDebug() << "[QuickPlay] hover ms=" << timer.elapsed() << "cached=" << guard->hasCachedCardSource(id);
}

void PlaybackManager::rememberPlayedSource(const MediaItem& item)
{
    cacheCardSource(item, true);
}

void PlaybackManager::cacheCardSource(const MediaItem& item, bool played)
{
    if (!m_core || item.id.isEmpty() || (item.type != "Movie" && item.type != "Episode"))
        return;

    const bool readySingleSource = MediaSourcePreferenceUtils::hasReadySingleSource(item.mediaSources);
    const QString mappingRules =
        ConfigStore::instance()->get<QString>(ConfigKeys::ExtPlayerUrlReplace);
    const bool mappedUnprobedSource =
        !readySingleSource && !played && prefersMappedInternalDirectPlay() &&
        MediaSourcePreferenceUtils::hasMappedSingleSource(item, mappingRules);
    if (!readySingleSource && !mappedUnprobedSource)
        return;

    auto source = item.mediaSources.first();
    if (played) {


        if (!source.directStreamUrl.isEmpty() || !source.requiredHttpHeaders.isEmpty() ||
            source.path.contains(QLatin1String("://")))
            return;
        for (const auto& stream : std::as_const(source.mediaStreams)) {
            if (!stream.deliveryUrl.isEmpty()) return;
        }
        source.playSessionId.clear();

        clearCardSource();
    } else if (!source.playSessionId.isEmpty()) {
        return;
    }

    m_cachedKey = cardKey(item.id);
    m_cachedPath = item.path;
    m_cachedSource = std::move(source);
    m_cardAge.start();
    qDebug() << "[QuickPlay] Cached single source | replay:" << played
             << "| mappedUnprobed:" << mappedUnprobedSource;
}

bool PlaybackManager::hasCachedCardSource(const QString& id) const
{
    return m_core && !id.isEmpty() && m_cachedKey.itemId == id &&
           !m_cardAge.hasExpired(CardCacheLifetimeMs) && m_cachedKey == cardKey(id);
}

bool PlaybackManager::applyCachedSource(MediaItem& item, bool allowMappedUnprobed) const
{
    if (!hasCachedCardSource(item.id) || (item.type != "Movie" && item.type != "Episode") ||
        item.mediaSources.size() > 1 || MediaSourcePreferenceUtils::hasReadySingleSource(item.mediaSources) ||
        (!allowMappedUnprobed && !MediaSourcePreferenceUtils::hasAudioTracks(m_cachedSource)))
        return false;
    if (!item.mediaSources.isEmpty()) {
        auto existing = item.mediaSources.first();
        if (existing.id.isEmpty()) existing.id = m_cachedSource.id;
        if (!MediaSourcePreferenceUtils::isReusableVideoSource(existing) || !existing.playSessionId.isEmpty())
            return false;
    }
    if (item.mediaSources.isEmpty() || item.mediaSources.first().id.isEmpty()) {
        item.mediaSources = {m_cachedSource};
    } else if (item.mediaSources.first().id == m_cachedSource.id) {
        if (!m_cachedSource.mediaStreams.isEmpty())
            item.mediaSources.first().mediaStreams = m_cachedSource.mediaStreams;
        if (item.mediaSources.first().path.isEmpty() && !m_cachedSource.path.isEmpty())
            item.mediaSources.first().path = m_cachedSource.path;
    } else {
        return false;
    }
    if (item.path.isEmpty() && !m_cachedPath.isEmpty())
        item.path = m_cachedPath;
    return true;
}

bool PlaybackManager::prefersMappedInternalDirectPlay() const
{
    auto *config = ConfigStore::instance();
    return !prefersExternalQuickPlay() &&
           config->get<bool>(ConfigKeys::PlayerPreferMappedFiles, false) &&
           !config->get<QString>(ConfigKeys::ExtPlayerUrlReplace).trimmed().isEmpty() &&
           PlayerPreferenceUtils::defaultVideoQuality().maxBitrate == 0;
}

bool PlaybackManager::prefersExternalQuickPlay() const
{
    auto *config = ConfigStore::instance();
    return config->get<bool>(ConfigKeys::ExtPlayerEnable, false) &&
           config->get<bool>(ConfigKeys::ExtPlayerQuickPlay, false);
}

bool PlaybackManager::prepareEmbeddedCard(quint64 intent, const MediaItem& item, QElapsedTimer elapsed)
{
    auto *config = ConfigStore::instance();
    if (!isCurrentVideoIntent(intent) || config->get<bool>(ConfigKeys::PlayerIndependentWindow, false) ||
        prefersExternalQuickPlay() ||
        !isSignalConnected(QMetaMethod::fromSignal(&PlaybackManager::prepareEmbeddedPlayer)))
        return false;
    closeIndependentWindow();
    m_preparingCard = intent;
    Q_EMIT prepareEmbeddedPlayer(intent, item.id, item.name, elapsed);
    return true;
}

void PlaybackManager::abandonEmbeddedCard(quint64 intent)
{
    if (!intent || intent != m_preparingCard || !isCurrentVideoIntent(intent)) return;
    m_preparingCard = 0;
    cancelVideoIntent(intent);
    ++m_playIntent;
    qDebug() << "[QuickPlay] abandoned intent=" << intent;
}

void PlaybackManager::finishEmbeddedCard(quint64 intent, const QString& id, const QString& title,
                                         const QString& url, long long ticks, const QVariant& data)
{
    if (!intent || intent != m_preparingCard) return;
    m_preparingCard = 0;
    Q_EMIT embeddedCardResolved(intent, id, title, url, ticks, data);
}

quint64 PlaybackManager::beginVideoIntent()
{
    finishEmbeddedCard(m_preparingCard);
    m_videoPending = true;
    MusicPlaybackManager::instance()->setVideoActive(true);
    return ++m_playIntent;
}

void PlaybackManager::registerVideoOwner(QObject* owner)
{
    m_videoPending = false;
    MusicPlaybackManager::instance()->setVideoActive(true);
    if (m_videoOwners.contains(owner)) return;
    m_videoOwners.insert(owner);
    connect(owner, &QObject::destroyed, this, [this, owner]() {
        m_videoOwners.remove(owner);
        if (m_videoOwners.isEmpty() && !m_videoPending && !m_externalUnconfirmed &&
            (!m_extProcess || m_extProcess->state() == QProcess::NotRunning))
            MusicPlaybackManager::instance()->setVideoActive(false);
    });
}

void PlaybackManager::cancelVideoIntent(quint64 generation)
{
    if (generation != m_playIntent) return;
    m_videoPending = false;
    if (m_videoOwners.isEmpty() && !m_externalUnconfirmed) MusicPlaybackManager::instance()->setVideoActive(false);
}

void PlaybackManager::acknowledgeExternalStop()
{
    if (!m_externalUnconfirmed) return;
    stopExternalPlayer();
    m_videoPending = false;
    if (m_videoOwners.isEmpty()) MusicPlaybackManager::instance()->setVideoActive(false);
}

void PlaybackManager::startPlayback(const QString& mediaId, const QString& title,
                                     const QString& streamUrl, long long startPositionTicks,
                                     const QVariant& extraData)
{
    if (!m_core) return;

    qDebug() << "[PlaybackManager] ===== startPlayback =====";
    const quint64 intent = beginVideoIntent();
    if (streamUrl.trimmed().isEmpty()) {
        cancelVideoIntent(intent);
        ModernToast::showMessage(tr("Unable to start playback."), 2500);
        return;
    }
    qDebug() << "[PlaybackManager] mediaId:" << mediaId;
    qDebug() << "[PlaybackManager] title:" << title;
    qDebug() << "[PlaybackManager] streamUrl:" << LogRedactionUtils::url(streamUrl);
    qDebug() << "[PlaybackManager] startPositionTicks:" << startPositionTicks
             << "(" << ticksToTimeString(startPositionTicks) << ")";

    
    
    
    if (prefersExternalQuickPlay()) {
        QString playerPath = ConfigStore::instance()->get<QString>(ConfigKeys::ExtPlayerPath);
        if (!playerPath.isEmpty() && QFile::exists(playerPath)) {
            qDebug() << "[PlaybackManager] → Mode: External player (quick play)";
            launchExternalPlayer(mediaId, title, streamUrl, startPositionTicks, extraData);
            return;
        }
        
        qDebug() << "[PlaybackManager] External player path invalid, falling back";
        ModernToast::showMessage(tr("External player not found, falling back to internal player"), 2000);
    }

    
    startInternalPlayback(mediaId, title, streamUrl, startPositionTicks, extraData);
}

void PlaybackManager::startInternalPlayback(const QString& mediaId, const QString& title,
                                             const QString& streamUrl, long long startPositionTicks,
                                             const QVariant& extraData)
{
    if (!m_core) return;

    qDebug() << "[PlaybackManager] ===== startInternalPlayback =====";
    const quint64 intent = beginVideoIntent();
    if (streamUrl.trimmed().isEmpty()) {
        cancelVideoIntent(intent);
        ModernToast::showMessage(tr("Unable to start playback."), 2500);
        return;
    }
    qDebug() << "[PlaybackManager] mediaId:" << mediaId << "title:" << title;
    qDebug() << "[PlaybackManager] streamUrl:" << LogRedactionUtils::url(streamUrl);

    
    bool independent = ConfigStore::instance()->get<bool>(ConfigKeys::PlayerIndependentWindow, false);
    if (independent) {
        qDebug() << "[PlaybackManager] → Mode: Independent window (internal)";
        launchIndependentWindow(mediaId, title, streamUrl, startPositionTicks, extraData);
        return;
    }
    qDebug() << "[PlaybackManager] → Mode: Embedded player (internal)";
    closeIndependentWindow();
    Q_EMIT requestEmbeddedPlay(mediaId, title, streamUrl, startPositionTicks, extraData);
}

void PlaybackManager::closeIndependentWindow()
{
    if (!m_independentWindow) return;

    qDebug() << "[PlaybackManager] Closing independent window for playback mode change";
    
    auto window = m_independentWindow;
    m_independentWindow.clear();
    window->close();
}

void PlaybackManager::stopExternalPlayer()
{
    if (m_extProcess && m_extProcess->state() != QProcess::NotRunning) {
        m_extProcess->kill();
        m_extProcess->waitForFinished(3000);
    }
    if (m_core && !m_currentPlaySessionId.isEmpty()) {
        QCoro::connect(m_core->mediaService()->reportPlaybackStopped(m_currentMediaId,
            m_currentMediaSourceId, m_ipc ? m_ipc->currentPositionTicks() : 0, m_currentPlaySessionId),
            m_core, []() {});
    }
    cleanupExternalPlayerState();
}

void PlaybackManager::cleanupExternalPlayerState()
{
    m_externalUnconfirmed = false;
    Q_EMIT externalCompletionUnconfirmed(false);
    m_externalRelay->stop();
    if (!m_externalLiveStreamId.isEmpty() && m_core) {
        const QString id = std::exchange(m_externalLiveStreamId, {});
        auto closeLive = [](QPointer<MediaService> service, QString live) -> QCoro::Task<void> {
            try { if (service) co_await service->closeLiveStream(live); }
            catch (...) { qWarning() << "[PlaybackManager] External live stream cleanup failed"; }
        };
        QCoro::connect(closeLive(m_core->mediaService(), id), m_core, []() {});
    }
    if (m_progressTimer) {
        m_progressTimer->stop();
        m_progressTimer->deleteLater();
        m_progressTimer = nullptr;
    }
    if (m_ipc) {
        m_ipc->stop();
        m_ipc->deleteLater();
        m_ipc = nullptr;
    }
    m_currentMediaId.clear();
    m_currentMediaSourceId.clear();
    m_currentPlaySessionId.clear();
}




PlayerType PlaybackManager::identifyPlayerType(const QString& playerPath)
{
    QString baseName = QFileInfo(playerPath).baseName().toLower();

    if (baseName.contains("potplayer"))
        return PlayerType::PotPlayer;
    if (baseName == "vlc")
        return PlayerType::VLC;
    if (baseName.contains("mpc-hc") || baseName == "mpc-hc64")
        return PlayerType::MPC_HC;
    if (baseName.contains("mpc-be") || baseName == "mpc-be64")
        return PlayerType::MPC_BE;
    if (baseName == "mpv")
        return PlayerType::MPV;
    if (baseName == "iina")
        return PlayerType::IINA;
    if (baseName.contains("mpc-qt"))
        return PlayerType::MPC_Qt;

    return PlayerType::Unknown;
}




QString PlaybackManager::ticksToTimeString(long long ticks)
{
    long long totalSeconds = ticks / TICKS_PER_SECOND;
    int h = static_cast<int>(totalSeconds / 3600);
    int m = static_cast<int>((totalSeconds % 3600) / 60);
    int s = static_cast<int>(totalSeconds % 60);
    return QString("%1:%2:%3")
        .arg(h, 2, 10, QChar('0'))
        .arg(m, 2, 10, QChar('0'))
        .arg(s, 2, 10, QChar('0'));
}

double PlaybackManager::ticksToSeconds(long long ticks)
{
    return static_cast<double>(ticks) / TICKS_PER_SECOND;
}





int PlaybackManager::computeRelativeStreamIndex(const MediaSourceInfo& source,
                                                 const QString& streamType,
                                                 int globalIndex)
{
    int count = 0;
    for (const auto& stream : source.mediaStreams) {
        if (stream.type == streamType) {
            if (stream.index == globalIndex)
                return count;
            count++;
        }
    }
    return -1; 
}




QString PlaybackManager::generateIpcEndpoint(PlayerType type)
{
    qint64 pid = QCoreApplication::applicationPid();
    switch (type) {
    case PlayerType::MPV:
    case PlayerType::IINA:
#ifdef Q_OS_WIN
        return QString("\\\\.\\pipe\\qemby-mpv-%1").arg(pid);
#else
        return QString("/tmp/qemby-mpv-%1.sock").arg(pid);
#endif
    case PlayerType::VLC: {
        
        int port = 42900 + static_cast<int>(pid % 1000);
        return QString::number(port);
    }
    default:
        return {};
    }
}




QStringList PlaybackManager::buildPlayerArgs(PlayerType type,
                                              long long startPositionTicks,
                                              int audioStreamIndex,
                                              int subtitleStreamIndex,
                                              bool subtitleDisabled,
                                              const MediaSourceInfo* sourceInfo)
{
    QStringList args;
    if (startPositionTicks <= 0 && audioStreamIndex < 0 && subtitleStreamIndex < 0)
        return args;

    QString timeStr = ticksToTimeString(startPositionTicks);
    double seconds = ticksToSeconds(startPositionTicks);

    
    int relAudio = -1;
    int relSub = -1;
    if (sourceInfo) {
        if (audioStreamIndex >= 0)
            relAudio = computeRelativeStreamIndex(*sourceInfo, "Audio", audioStreamIndex);
        if (subtitleStreamIndex >= 0)
            relSub = computeRelativeStreamIndex(*sourceInfo, "Subtitle", subtitleStreamIndex);
    }

    switch (type) {
    case PlayerType::MPV:
        if (startPositionTicks > 0)
            args << QString("--start=%1").arg(timeStr);
        if (relAudio >= 0)
            args << QString("--aid=%1").arg(relAudio + 1); 
        if (relSub >= 0)
            args << QString("--sid=%1").arg(relSub + 1);
        else if (subtitleDisabled)
            args << "--sid=no";
        break;

    case PlayerType::IINA:
        if (startPositionTicks > 0)
            args << QString("--mpv-start=%1").arg(timeStr);
        if (relAudio >= 0)
            args << QString("--mpv-aid=%1").arg(relAudio + 1);
        if (relSub >= 0)
            args << QString("--mpv-sid=%1").arg(relSub + 1);
        else if (subtitleDisabled)
            args << "--mpv-sid=no";
        break;

    case PlayerType::PotPlayer:
        if (startPositionTicks > 0)
            args << QString("/seek=%1").arg(timeStr);
        
        break;

    case PlayerType::VLC:
        if (startPositionTicks > 0)
            args << QString("--start-time=%1").arg(static_cast<int>(seconds));
        if (relAudio >= 0)
            args << QString("--audio-track=%1").arg(relAudio);
        if (relSub >= 0)
            args << QString("--sub-track=%1").arg(relSub);
        break;

    case PlayerType::MPC_HC:
        if (startPositionTicks > 0)
            args << "/startpos" << timeStr;
        break;

    case PlayerType::MPC_BE:
        if (startPositionTicks > 0)
            args << "/startpos" << timeStr;
        break;

    default:
        break; 
    }

    return args;
}



void PlaybackManager::startExternalPlayback(const QString& playerPath,
                                              const QString& mediaId, const QString& title,
                                              const QString& streamUrl, long long startPositionTicks,
                                              const QVariant& extraData)
{
    if (!m_core) return;
    const quint64 intent = beginVideoIntent();
    if (streamUrl.trimmed().isEmpty()) {
        cancelVideoIntent(intent);
        ModernToast::showMessage(tr("Unable to start playback."), 2500);
        return;
    }
    if (playerPath.isEmpty() || !QFile::exists(playerPath)) {
        cancelVideoIntent(intent);
        ModernToast::showMessage(tr("External player not found"), 2000);
        return;
    }
    launchExternalPlayer(mediaId, title, streamUrl, startPositionTicks, extraData, playerPath);
}




void PlaybackManager::launchExternalPlayer(const QString& mediaId, const QString& title,
                                            const QString& streamUrl, long long startPositionTicks,
                                            const QVariant& extraData,
                                            const QString& playerPathOverride)
{
    closeIndependentWindow();

    
    stopExternalPlayer();

    QString playerPath = playerPathOverride.isEmpty()
        ? ConfigStore::instance()->get<QString>(ConfigKeys::ExtPlayerPath)
        : playerPathOverride;
    QString argsStr = ConfigStore::instance()->get<QString>(ConfigKeys::ExtPlayerArgs);

    
    PlayerType playerType = identifyPlayerType(playerPath);

    
    int selectedAudioIdx = -1;
    int selectedSubIdx = -1;
    bool subtitleDisabled = false; 
    QString mediaSourceId = mediaId;
    MediaSourceInfo sourceInfo;
    bool hasSourceInfo = false;

    QVariant sourceData = extraData;
    if (extraData.canConvert<PlayerLaunchContext>())
        sourceData = QVariant::fromValue(extraData.value<PlayerLaunchContext>().selectedSource);
    if (sourceData.canConvert<MediaSourceInfo>()) {
        sourceInfo = sourceData.value<MediaSourceInfo>();
        hasSourceInfo = true;
        mediaSourceId = sourceInfo.id;

        
        bool hasSubtitleStreams = false;
        for (const auto& stream : sourceInfo.mediaStreams) {
            if (stream.type == "Audio" && stream.isDefault) {
                selectedAudioIdx = stream.index;
            } else if (stream.type == "Subtitle") {
                hasSubtitleStreams = true;
                if (stream.isDefault) {
                    selectedSubIdx = stream.index;
                }
            }
        }
        
        
        
        
    }

    if (hasSourceInfo && selectedSubIdx < 0) {
        subtitleDisabled = PlayerPreferenceUtils::isSubtitleDisabled(
            ConfigStore::instance()->get<QString>(ConfigKeys::PlayerSubLang,
                                                  "auto"));
    }

    if (hasSourceInfo && m_core->serverManager()) {
        const PlayerPreferenceUtils::RememberedStreamSelection remembered =
            PlayerPreferenceUtils::validatedRememberedStreamSelection(
                m_core->serverManager()->activeProfile().id, mediaId,
                sourceInfo);
        if (remembered.audioIndex.has_value()) {
            selectedAudioIdx = *remembered.audioIndex;
        }
        if (remembered.subtitleIndex.has_value()) {
            selectedSubIdx = *remembered.subtitleIndex;
            subtitleDisabled = *remembered.subtitleIndex < 0;
        }
    }

    
    QStringList args;
    
    if (!argsStr.trimmed().isEmpty()) {
        args = QProcess::splitCommand(argsStr);
    }

    
    QStringList playerArgs = buildPlayerArgs(
        playerType, startPositionTicks,
        selectedAudioIdx, selectedSubIdx,
        subtitleDisabled,
        hasSourceInfo ? &sourceInfo : nullptr);
    args << playerArgs;

    
    QString ipcEndpoint = generateIpcEndpoint(playerType);

    switch (playerType) {
    case PlayerType::MPV:
        if (!ipcEndpoint.isEmpty())
            args << QString("--input-ipc-server=%1").arg(ipcEndpoint);
        break;
    case PlayerType::IINA:
        if (!ipcEndpoint.isEmpty())
            args << QString("--mpv-input-ipc-server=%1").arg(ipcEndpoint);
        break;
    
    default:
        break;
    }

    
    switch (playerType) {
    case PlayerType::MPV:
        args << "--autofit=1280x720";
        break;
    case PlayerType::IINA:
        args << "--mpv-autofit=1280x720";
        break;
    default:
        break; 
    }

    
    if (!title.isEmpty()) {
        switch (playerType) {
        case PlayerType::MPV:
            args << QString("--force-media-title=%1").arg(title);
            break;
        case PlayerType::IINA:
            args << QString("--mpv-force-media-title=%1").arg(title);
            break;
        case PlayerType::VLC:
            args << QString("--meta-title=%1").arg(title);
            break;
        default:
            break; 
        }
    }

    
    QString actualStreamUrl = streamUrl;
    qDebug() << "[PlaybackManager] Original streamUrl:"
             << LogRedactionUtils::url(streamUrl);
    if (ConfigStore::instance()->get<bool>(ConfigKeys::ExtPlayerDirectStream, false) && hasSourceInfo && !sourceInfo.isInfiniteStream && sourceInfo.playbackKind == PlaybackKind::VideoOnDemand) {
        qDebug() << "[PlaybackManager] DirectStream enabled, sourceInfo.path:" << LogRedactionUtils::url(sourceInfo.path);
        qDebug() << "[PlaybackManager] sourceInfo.directStreamUrl:"
                 << LogRedactionUtils::url(sourceInfo.directStreamUrl);
        
        if (!sourceInfo.path.isEmpty()) {
            actualStreamUrl = sourceInfo.path;
            qDebug() << "[PlaybackManager] Using sourceInfo.path as preferred direct source:" << LogRedactionUtils::url(actualStreamUrl);
        } else if (!sourceInfo.directStreamUrl.isEmpty()) {
            
            if (sourceInfo.directStreamUrl.startsWith("http://", Qt::CaseInsensitive) ||
                sourceInfo.directStreamUrl.startsWith("https://", Qt::CaseInsensitive)) {
                actualStreamUrl = sourceInfo.directStreamUrl;
                qDebug() << "[PlaybackManager] Using directStreamUrl (absolute):"
                         << LogRedactionUtils::url(actualStreamUrl);
            } else {
                auto profile = m_core->serverManager()->activeProfile();
                if (profile.isValid()) {
                    actualStreamUrl = profile.url + sourceInfo.directStreamUrl;
                    qDebug() << "[PlaybackManager] Using directStreamUrl (relative, joined):"
                             << LogRedactionUtils::url(actualStreamUrl);
                }
            }
        } else {
            
            auto profile = m_core->serverManager()->activeProfile();
            if (profile.isValid()) {
                actualStreamUrl = QString("%1/Videos/%2/stream?static=true&mediaSourceId=%3&api_key=%4")
                    .arg(profile.url, mediaId, sourceInfo.id, profile.accessToken);
                qDebug() << "[PlaybackManager] Using fallback static stream URL:"
                         << LogRedactionUtils::url(actualStreamUrl);
            }
        }
    }

    
    const QString replaceRules = ConfigStore::instance()->get<QString>(ConfigKeys::ExtPlayerUrlReplace);
    if (!replaceRules.isEmpty()) {
        const QString replaced = MediaPathUtils::replacePlaybackUrl(actualStreamUrl, replaceRules);
        qDebug() << "[PlaybackManager] Applied URL replacement rules" << "changed=" << (replaced != actualStreamUrl);
        actualStreamUrl = replaced;
    }

    
    
    
    {
        bool isFinalLocalPath = !actualStreamUrl.startsWith("http://", Qt::CaseInsensitive) &&
                                !actualStreamUrl.startsWith("https://", Qt::CaseInsensitive) &&
                                !actualStreamUrl.contains("://");
        if (isFinalLocalPath && !QFileInfo::exists(actualStreamUrl)) {
            qWarning() << "[PlaybackManager] Final local path does NOT exist:" << actualStreamUrl
                       << "- falling back to original streamUrl";
            actualStreamUrl = streamUrl;
        } else if (isFinalLocalPath) {
            qDebug() << "[PlaybackManager] Final local path verified exists:" << actualStreamUrl;
        }
    }

    const auto profile = m_core->serverManager()->activeProfile();
    const QUrl remote(actualStreamUrl);
    const auto proxy = ProxyManager::instance()->resolveForServer(profile);
    if ((remote.scheme() == "http" || remote.scheme() == "https") &&
        (sourceInfo.isInfiniteStream || !sourceInfo.requiredHttpHeaders.isEmpty() || proxy.type() != QNetworkProxy::NoProxy)) {
        const auto relay = m_externalRelay->prepare(remote, profile.id, proxy, sourceInfo.requiredHttpHeaders,
                                                   QUrl(profile.url), profile.ignoreSslVerification);
        if (!relay.isEmpty()) actualStreamUrl = relay.toString(QUrl::FullyEncoded);
    }
    if (sourceInfo.requiresClosing) m_externalLiveStreamId = sourceInfo.liveStreamId;

    
    
    bool isLocalPath = !actualStreamUrl.startsWith("http://", Qt::CaseInsensitive) &&
                       !actualStreamUrl.startsWith("https://", Qt::CaseInsensitive) &&
                       !actualStreamUrl.contains("://");

    if (isLocalPath) {
        qDebug() << "[PlaybackManager] Detected local path, adapting format...";
        
#ifdef Q_OS_WIN
        actualStreamUrl.replace('/', '\\');
#endif
        switch (playerType) {
        case PlayerType::MPV:
        case PlayerType::IINA:
        case PlayerType::MPC_Qt:
            
            actualStreamUrl = QUrl::fromLocalFile(actualStreamUrl).toString();
            qDebug() << "[PlaybackManager] Converted to file:// URI:" << actualStreamUrl;
            break;
        default:
            
            break;
        }
    }

    qDebug() << "[PlaybackManager] Final playback URL:"
             << LogRedactionUtils::url(actualStreamUrl);

    
    args << actualStreamUrl;

    
    m_currentMediaId = mediaId;
    m_currentMediaSourceId = mediaSourceId;

#ifdef Q_OS_WIN
    if (playerType == PlayerType::MPC_HC) {
        
        
        auto* mpcIpc = new MpcSlaveIPC(this);
        mpcIpc->start(startPositionTicks);
        QString hwnd = mpcIpc->hwndString();
        if (!hwnd.isEmpty()) {
            args.insert(args.size() - 1, "/slave"); 
            args.insert(args.size() - 1, hwnd);
        }
        m_ipc = mpcIpc;
    } else
#endif
    {
        m_ipc = ExternalPlayerIPC::create(playerType, ipcEndpoint, this);
        m_ipc->start(startPositionTicks);
    }

    
    auto *process = new QProcess(this);
    process->setProperty("externalStartedAt", QDateTime::currentMSecsSinceEpoch());
    process->setProgram(playerPath);
    process->setArguments(args);

    
    
    QCoro::connect(m_core->mediaService()->reportPlaybackStart(mediaId, mediaSourceId, startPositionTicks,
                        sourceInfo.playSessionId, false, !sourceInfo.isInfiniteStream, sourceInfo.liveStreamId),
                   this, [this, intent = m_playIntent, mediaId, mediaSourceId, startPositionTicks,
                          service = QPointer<MediaService>(m_core->mediaService()),
                          processGuard = QPointer<QProcess>(process)](const QString &sessionId) {
        if (intent == m_playIntent && mediaId == m_currentMediaId &&
            ((processGuard && m_extProcess == processGuard) || m_externalUnconfirmed)) {
            m_currentPlaySessionId = sessionId;
        } else if (service) {
            QCoro::connect(service->reportPlaybackStopped(mediaId, mediaSourceId,
                              startPositionTicks, sessionId), service.data(), []() {});
        }
    });

    
    m_progressTimer = new QTimer(this);
    connect(m_progressTimer, &QTimer::timeout, this, [this]() {
        if (!m_core || !m_ipc || m_currentMediaId.isEmpty() || m_currentPlaySessionId.isEmpty()) return;
        long long currentTicks = m_ipc->currentPositionTicks();
        m_core->mediaService()->reportPlaybackProgress(
            m_currentMediaId, m_currentMediaSourceId, currentTicks, false, m_currentPlaySessionId);
    });

    
    connect(process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
            this, [this, process, playerType](int exitCode, QProcess::ExitStatus status) {
        qDebug() << "[PlaybackManager] External player exited, code:" << exitCode
                 << "status:" << (status == QProcess::NormalExit ? "NormalExit" : "CrashExit");
        const qint64 lifetime = QDateTime::currentMSecsSinceEpoch() - process->property("externalStartedAt").toLongLong();
        if (status == QProcess::NormalExit && exitCode == 0 && lifetime < 2000 &&
            (playerType == PlayerType::Unknown || playerType == PlayerType::IINA || playerType == PlayerType::PotPlayer)) {
            
            
            
            m_videoPending = true;
            m_externalUnconfirmed = true;
            Q_EMIT externalCompletionUnconfirmed(true);
            if (m_extProcess == process) m_extProcess = nullptr;
            process->deleteLater();
            qInfo() << "[PlaybackManager] External handoff retained; completion is unconfirmed";
            return;
        }

        
        long long finalTicks = 0;
        if (m_ipc) {
            finalTicks = m_ipc->currentPositionTicks();
        }
        qDebug() << "[PlaybackManager] Final position:" << finalTicks
                 << "(" << ticksToTimeString(finalTicks) << ")";

        
        if (!m_currentMediaId.isEmpty() && !m_currentPlaySessionId.isEmpty()) {
            qDebug() << "[PlaybackManager] Reporting playback stopped, sessionId:" << m_currentPlaySessionId;
            m_core->mediaService()->reportPlaybackStopped(
                m_currentMediaId, m_currentMediaSourceId, finalTicks, m_currentPlaySessionId);
        }

        cleanupExternalPlayerState();

        if (m_extProcess == process) {
            m_extProcess = nullptr;
        }
        process->deleteLater();

        
        Q_EMIT playbackFinished();
    });

    
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        qDebug() << "[PlaybackManager] External player error:" << error;
        if (error == QProcess::FailedToStart) {
            ModernToast::showMessage(tr("Failed to launch external player"), 2000);
        }
        cleanupExternalPlayerState();
        if (m_extProcess == process) {
            m_extProcess = nullptr;
        }
        process->deleteLater();
    });

    m_extProcess = process;
    registerVideoOwner(process);
    process->start();
    m_progressTimer->start(PROGRESS_REPORT_INTERVAL_MS);

    
    QString playerName = QFileInfo(playerPath).baseName();
    ModernToast::showMessage(tr("Launching %1...").arg(playerName), 1500);

    qDebug() << "[PlaybackManager] Launching external player:"
             << playerPath
             << "Type:" << static_cast<int>(playerType)
             << "Args:" << LogRedactionUtils::stringList(args)
             << "IPC:" << (m_ipc ? (m_ipc->isPrecise() ? "precise" : "estimation") : "none");
}




void PlaybackManager::launchIndependentWindow(const QString& mediaId, const QString& title,
                                                const QString& streamUrl, long long startPositionTicks,
                                                const QVariant& extraData)
{
    qDebug() << "[PlaybackManager] ===== launchIndependentWindow =====";
    qDebug() << "[PlaybackManager] mediaId:" << mediaId << "title:" << title;
    qDebug() << "[PlaybackManager] streamUrl:" << LogRedactionUtils::url(streamUrl);
    qDebug() << "[PlaybackManager] startPositionTicks:" << startPositionTicks
             << "(" << ticksToTimeString(startPositionTicks) << ")";

    
    if (m_independentWindow) {
        qDebug() << "[PlaybackManager] Reusing existing independent window";
        m_independentWindow->playMedia(mediaId, title, streamUrl, startPositionTicks, extraData);
        m_independentWindow->raise();
        m_independentWindow->activateWindow();
        return;
    }

    qDebug() << "[PlaybackManager] Creating new independent window";
    
    auto* playerWindow = new PlayerWindow(m_core);
    playerWindow->setAttribute(Qt::WA_DeleteOnClose, true);
    const auto placement = WindowUtils::initialPlacement(playerWindow, WindowUtils::WindowRole::Independent);
    WindowUtils::applyMinimumSize(playerWindow, WindowUtils::WindowRole::Independent, placement.geometry);
    playerWindow->setGeometry(placement.geometry);

    
    connect(playerWindow, &QObject::destroyed, this, [this]() {
        
        qDebug() << "[PlaybackManager] Independent window destroyed";
        Q_EMIT playbackFinished();
    });

    m_independentWindow = playerWindow;

    if (placement.fullscreen) playerWindow->showFullScreen();
    else if (placement.maximized) playerWindow->showMaximized();
    else playerWindow->show();
    playerWindow->playMedia(mediaId, title, streamUrl, startPositionTicks, extraData);
}
