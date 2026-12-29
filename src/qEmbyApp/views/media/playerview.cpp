#include "playerview.h"
#include "../../managers/playbackmanager.h"
#include "../../utils/playbackpluginutils.h"
#include "../../utils/playerfiledialogutils.h"
#include "../../components/mpvinfodialog.h"
#include "../../../plugins/pluginplaybackhudapi.h"
#include "../../managers/pluginhost.h"
#include "../../../plugins/aisubtitlesplugin.h"
#include "../../components/elidedlabel.h"
#include "../../components/recognitionstatuslabel.h"
#include <QDynamicPropertyChangeEvent>
#include "../../components/danmakuprogressslider.h"
#include "../../components/modernscrollpanel.h"
#include "../../components/nativedanmakuoverlay.h"
#include "../../components/playerdanmakuidentifydialog.h"
#include "../../components/playerdanmakusettingsdialog.h"
#include "../../components/playereffecttextbutton.h"
#include "../../components/playereffecttransition.h"
#include "../../components/playerglassbackdrop.h"
#include "../../components/playerlongpresshandler.h"
#include "../../components/playermediaswitcherpanel.h"
#include "../../components/playerosdlayer.h"
#include "../../components/playerseekindicator.h"
#include "../../components/playerpreviewcontroller.h"
#include "../../components/playerstatisticsoverlay.h"
#include "../../components/playersubtitlesettingsdialog.h"
#include "../../utils/mediaitemutils.h"
#include "../../utils/mediapartutils.h"
#include "../../utils/mediasourcepreferenceutils.h"
#include "../../utils/playerpreferenceutils.h"
#include "../../utils/subtitlestyleutils.h"
#include "../../utils/powerinhibitutils.h"
#include "../../utils/windowutils.h"
#include "../../mainwindow.h"
#include <QScreen>
#include <QScrollArea>
#include "qembycore.h"
#include <QAbstractAnimation>
#include <QApplication>
#include <QCursor>
#include <QDebug>
#include <QDir>
#include <QEasingCurve>
#include <QElapsedTimer>
#include <algorithm>
#include <QEvent>
#include <QFileInfo>
#include <QFontMetrics>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QListWidget>
#include <QMainWindow>
#include <QMouseEvent>
#include <QPalette>
#include <QPointer> 
#include <QPromise>
#include <QScopeGuard>
#include <QSharedPointer>
#include <QSettings>
#include <QSignalBlocker>
#include <QStyle>
#include <QTime>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <fileutils.h>

#include <QVector>
#include <QWindow>
#include <cmath>
#include <config/config_keys.h>
#include <config/configstore.h>
#include <QCoreApplication>
#include <initializer_list>
#include <stdexcept>
#include <utility>
#include <vector>
#include <models/media/playbackinfo.h>
#include <models/media/playerlaunchcontext.h>
#include <models/profile/serverprofile.h>
#include <services/danmaku/danmakuservice.h>
#include <services/manager/servermanager.h>
#include <services/media/mediaservice.h>
#include <qcorofuture.h>

namespace
{
constexpr int kHudAutoHideDelayMs = 1800;
constexpr int kMediaSwitcherTimeoutMs = 30000;
constexpr qsizetype kSeasonRequestBatchSize = 4;

bool isDanmakuEnabledConfigKey(const QString &key)
{
    static const QString kDanmakuEnabledSuffix =
        QStringLiteral("/") + QString::fromLatin1(ConfigKeys::PlayerDanmakuEnabled);
    return key == QLatin1String(ConfigKeys::PlayerDanmakuEnabled) || key.endsWith(kDanmakuEnabledSuffix);
}

QString trimOrDash(QString value)
{
    value = value.trimmed();
    return value.isEmpty() ? QStringLiteral("-") : value;
}

QString firstNonEmpty(const QStringList &values)
{
    for (QString value : values)
    {
        value = value.trimmed();
        if (!value.isEmpty())
        {
            return value;
        }
    }
    return {};
}

QString joinNonEmpty(const QStringList &values, const QString &separator)
{
    QStringList filtered;
    for (QString value : values)
    {
        value = value.trimmed();
        if (!value.isEmpty())
        {
            filtered.append(value);
        }
    }
    return filtered.join(separator);
}

QString stripTrailingZeros(QString text)
{
    if (!text.contains(QLatin1Char('.')))
    {
        return text;
    }

    while (text.endsWith(QLatin1Char('0')))
    {
        text.chop(1);
    }
    if (text.endsWith(QLatin1Char('.')))
    {
        text.chop(1);
    }
    return text;
}

QString formatBitrateValue(qint64 bitsPerSecond)
{
    if (bitsPerSecond <= 0)
    {
        return {};
    }

    if (bitsPerSecond < 1000000)
    {
        return QStringLiteral("%1 kbps").arg(stripTrailingZeros(QString::number(bitsPerSecond / 1000.0, 'f', 1)));
    }

    return QStringLiteral("%1 Mbps").arg(stripTrailingZeros(QString::number(bitsPerSecond / 1000000.0, 'f', 2)));
}

QString formatDataRateValue(qint64 bytesPerSecond)
{
    if (bytesPerSecond <= 0)
    {
        return QStringLiteral("0.0 KB/s");
    }

    if (bytesPerSecond < 1024 * 1024)
    {
        return QStringLiteral("%1 KB/s").arg(stripTrailingZeros(QString::number(bytesPerSecond / 1024.0, 'f', 1)));
    }

    return QStringLiteral("%1 MB/s").arg(stripTrailingZeros(QString::number(bytesPerSecond / 1048576.0, 'f', 1)));
}

QString formatFrameRateValue(double fps)
{
    if (!std::isfinite(fps) || fps <= 0.0)
    {
        return {};
    }

    return QStringLiteral("%1 fps").arg(stripTrailingZeros(QString::number(fps, 'f', fps >= 100.0 ? 1 : 3)));
}

QString formatDurationValue(double seconds)
{
    if (!std::isfinite(seconds) || seconds <= 0.0)
    {
        return {};
    }

    return QStringLiteral("%1 s").arg(stripTrailingZeros(QString::number(seconds, 'f', seconds >= 100.0 ? 0 : 1)));
}

QString formatAvSyncValue(double seconds)
{
    if (!std::isfinite(seconds))
    {
        return {};
    }

    const double milliseconds = seconds * 1000.0;
    return QStringLiteral("%1%2 ms")
        .arg(milliseconds >= 0.0 ? QStringLiteral("+") : QString())
        .arg(stripTrailingZeros(QString::number(milliseconds, 'f', 1)));
}

QString formatLevelValue(int level)
{
    if (level <= 0)
    {
        return {};
    }

    if (level % 10 == 0)
    {
        return QString::number(level / 10);
    }

    return QStringLiteral("%1.%2").arg(level / 10).arg(level % 10);
}

QString formatDimensionValue(int width, int height)
{
    if (width <= 0 || height <= 0)
    {
        return {};
    }

    return QStringLiteral("%1 x %2").arg(width).arg(height);
}

QString formatAspectValue(double width, double height, QString explicitAspect = {})
{
    explicitAspect = explicitAspect.trimmed();
    if (!explicitAspect.isEmpty())
    {
        return explicitAspect;
    }

    if (!std::isfinite(width) || !std::isfinite(height) || width <= 0.0 || height <= 0.0)
    {
        return {};
    }

    const double ratio = width / height;
    struct KnownRatio
    {
        double value;
        const char *label;
    };

    static const KnownRatio knownRatios[] = {
        {4.0 / 3.0, "4:3"}, {16.0 / 9.0, "16:9"}, {21.0 / 9.0, "21:9"}, {1.0, "1:1"}};

    for (const KnownRatio &known : knownRatios)
    {
        if (std::fabs(ratio - known.value) < 0.03)
        {
            return QString::fromLatin1(known.label);
        }
    }

    return QStringLiteral("%1:1").arg(stripTrailingZeros(QString::number(ratio, 'f', 2)));
}

qint64 variantToLongLong(const QVariant &value)
{
    bool ok = false;
    const qint64 result = value.toLongLong(&ok);
    return ok ? result : 0;
}

double variantToDouble(const QVariant &value)
{
    bool ok = false;
    const double result = value.toDouble(&ok);
    return ok ? result : 0.0;
}

const MediaStreamInfo *findFirstStreamByType(const MediaSourceInfo &source, const QString &type)
{
    for (const MediaStreamInfo &stream : source.mediaStreams)
    {
        if (stream.type.compare(type, Qt::CaseInsensitive) == 0)
        {
            return &stream;
        }
    }
    return nullptr;
}

QVariantMap findSelectedTrackByType(const QVariantList &tracks, const QString &type)
{
    for (const QVariant &trackValue : tracks)
    {
        const QVariantMap track = trackValue.toMap();
        if (track.value(QStringLiteral("type")).toString() == type && track.value(QStringLiteral("selected")).toBool())
        {
            return track;
        }
    }
    return {};
}

bool hasValidAnimationTarget(const QPropertyAnimation *animation)
{
    return animation && animation->targetObject();
}

bool fadeGroupHasValidTargets(const QParallelAnimationGroup *group)
{
    if (!group)
    {
        return false;
    }

    for (int i = 0; i < group->animationCount(); ++i)
    {
        const auto *animation = qobject_cast<QPropertyAnimation *>(group->animationAt(i));
        if (!hasValidAnimationTarget(animation))
        {
            return false;
        }
    }

    return true;
}

void stopPropertyAnimationSafely(QPropertyAnimation *animation)
{
    if (!hasValidAnimationTarget(animation) || animation->state() == QAbstractAnimation::Stopped)
    {
        return;
    }

    animation->stop();
}

void stopFadeGroupSafely(QParallelAnimationGroup *group)
{
    if (!group || group->state() == QAbstractAnimation::Stopped || !fadeGroupHasValidTargets(group))
    {
        return;
    }

    group->stop();
}

void detachPropertyAnimationTarget(QPropertyAnimation *animation)
{
    if (!animation)
    {
        return;
    }

    if (animation->state() != QAbstractAnimation::Stopped)
    {
        animation->stop();
    }

    animation->setTargetObject(nullptr);
}

void detachFadeGroupTargets(QParallelAnimationGroup *group)
{
    if (!group)
    {
        return;
    }

    if (group->state() != QAbstractAnimation::Stopped)
    {
        group->stop();
    }

    for (int i = 0; i < group->animationCount(); ++i)
    {
        auto *animation = qobject_cast<QPropertyAnimation *>(group->animationAt(i));
        detachPropertyAnimationTarget(animation);
    }
}
} 

PlayerView::PlayerView(QEmbyCore *core, QWidget *parent)
    : BaseView(core, parent), m_isPlaying(false), m_currentPosition(0.0), m_totalDuration(0.0), m_activePopup(nullptr)
{
    if (WindowUtils::useNativeEmbeddedPlayer() && qobject_cast<QMainWindow *>(window()))
    {
        
        
        setAttribute(Qt::WA_DontCreateNativeAncestors);
        setAttribute(Qt::WA_NativeWindow);
    }

    PlaybackManager::instance()->registerVideoOwner(this);
    setProperty("isImmersive", true);
    setMouseTracking(true);
    setAutoFillBackground(true);
    setFocusPolicy(Qt::StrongFocus); 

    m_isRightSidebarVisible = false; 

    m_hideTimer = new QTimer(this);
    m_hideTimer->setSingleShot(true);
    connect(m_hideTimer, &QTimer::timeout, this, &PlayerView::hideControls);

    m_reportTimer = new QTimer(this);
    m_reportTimer->setInterval(10000); 
    connect(m_reportTimer, &QTimer::timeout, this, &PlayerView::reportProgressToServer);

    
    m_longPressHandler = new PlayerLongPressHandler(this);
    connect(m_longPressHandler, &PlayerLongPressHandler::seekRequested, this, &PlayerView::seekRelative);
    connect(m_longPressHandler, &PlayerLongPressHandler::toastRequested, this, &PlayerView::showToast);

    
    m_bufferTimer = new QTimer(this);
    m_bufferTimer->setInterval(500);
    connect(m_bufferTimer, &QTimer::timeout, this, &PlayerView::requestPlaybackMetrics);

    
    m_mousePollTimer = new QTimer(this);
    m_mousePollTimer->setInterval(100);
    connect(m_mousePollTimer, &QTimer::timeout, this,
            [this]()
            {
                if (areControlsFullyVisible() && this->cursor().shape() != Qt::BlankCursor &&
                    (!m_mpvWidget || m_mpvWidget->cursor().shape() != Qt::BlankCursor))
                {
                    return;
                }

                QPoint currentPos = QCursor::pos();
                if (currentPos == m_lastMousePos)
                {
                    return; 
                }

                m_lastMousePos = currentPos;

                
                if (this->window()->isMinimized() || !this->isVisible())
                {
                    return;
                }

                QPoint localPos = this->mapFromGlobal(currentPos);
                bool isMouseInside = this->rect().contains(localPos);

                
                if (isMouseInside)
                {
                    handlePointerActivity(currentPos);
                }
            });

    m_toastTimer = new QTimer(this);
    m_toastTimer->setSingleShot(true);
    connect(m_toastTimer, &QTimer::timeout, this, [this]() {
        m_toastLabel->setFullText(QString());
        m_toastLabel->hide();
        if (m_toastAboveProgress) updateOverlayLayout();
    });

    
    m_singleClickTimer = new QTimer(this);
    m_singleClickTimer->setSingleShot(true);
    m_singleClickTimer->setInterval(200);
    connect(m_singleClickTimer, &QTimer::timeout, this, &PlayerView::togglePlayPause);

    setupUi();
    m_videoResize.setEnabled(ConfigStore::instance()->get<bool>(ConfigKeys::PlayerKeepVideoAspectOnResize, false));
    connect(ConfigStore::instance(), &ConfigStore::valueChanged, this,
            [this](const QString &key, const QVariant &value)
            {
                if (key == ConfigKeys::PlayerKeepVideoAspectOnResize)
                    m_videoResize.setEnabled(value.toBool());
                if (isDanmakuEnabledConfigKey(key))
                {
                    updateDanmakuButtonState();
                }
                if (key == ConfigKeys::PlayerMediaSwitcherMode)
                {
                    applyMediaSwitcherMode();
                }
                if (key == QLatin1String(ConfigKeys::PlayerDanmakuOffsetMs))
                {
                    m_progressSlider->setDanmakuOffset(value.toInt());
                }
            });
    applyMediaSwitcherMode();
    this->installEventFilter(this);
    syncWindowControlIcons();
}


PlayerView::~PlayerView()
{
    disconnect(this, &PlayerView::playerChromeVisibilityChanged, nullptr, nullptr);
    beginViewTeardown();
    stopAndReport();
}

void PlayerView::prepareForStackLeave()
{
    if (m_isViewTearingDown && m_hasReportedStop)
    {
        return;
    }

    qDebug() << "[PlayerView] Prepare for stack leave"
             << "| mediaId=" << m_currentMediaId << "| isTearingDown=" << m_isViewTearingDown
             << "| hasReportedStop=" << m_hasReportedStop;

    if (!m_windowPrefs.mode.isEmpty()) {
        if (auto *host = qobject_cast<MainWindow *>(window()))
            host->endEmbeddedPlayback();
    }
    beginViewTeardown();
    stopAndReport();
}

void PlayerView::clearMediaSwitcherCache()
{
    ++m_switcherLoadGeneration;
    m_switcherCacheMediaId.clear();
    m_switcherCacheReady = false;
    if (m_switcherHudPrepared && m_mediaSwitchDrawer) m_mediaSwitchDrawer->clearArtworkCache();
    m_switcherHudPrepared = false;
    m_switcherLoadError.clear();
    const auto promise = m_switcherLoadPromise;
    m_switcherLoadPromise.reset();
    m_switcherLoadFuture = {};
    m_switcherResumeItems.clear();
    m_switcherSeriesSeasons.clear();
    m_switcherSeasonEpisodes.clear();
    if (promise && !promise->future().isFinished()) promise->finish();
}

void PlayerView::setMediaSwitcherError(const QString &message)
{
    m_switcherCacheReady = false;
    m_switcherLoadError = message;
    if (m_mediaSwitchDrawer && !m_mediaSwitchDrawer->isHidden()) {
        m_mediaSwitchDrawer->setErrorState(message);
        updateOverlayLayout();
    }
    if (m_isRightSidebarVisible && m_resumeList) {
        m_resumeList->clear();
        auto *errorItem = new QListWidgetItem(message);
        errorItem->setFlags(Qt::NoItemFlags);
        m_resumeList->addItem(errorItem);
        auto *retryItem = new QListWidgetItem(tr("Retry"));
        retryItem->setData(Qt::UserRole + 3, true);
        m_resumeList->addItem(retryItem);
    }
}

void PlayerView::retryMediaSwitcherLoad()
{
    if (m_isViewTearingDown || m_hasReportedStop || m_switcherLoadError.isEmpty()) return;
    qInfo() << "[PlayerView] Retrying media switcher load" << "| mediaId=" << m_currentMediaId;
    clearMediaSwitcherCache();
    if (useHudMediaSwitcher()) showHudMediaSwitcher();
    else showRightSidebar();
}

bool PlayerView::useHudMediaSwitcher() const
{
    return ConfigStore::instance()->get<QString>(ConfigKeys::PlayerMediaSwitcherMode, "sidebar") ==
           QStringLiteral("hud");
}

void PlayerView::applyMediaSwitcherMode()
{
    const bool hudMode = useHudMediaSwitcher();

    if (m_mediaSwitchBtn)
    {
        m_mediaSwitchBtn->setVisible(hudMode);
    }
    if (m_rightTrigger)
    {
        m_rightTrigger->setVisible(!hudMode);
    }
    if (hudMode)
    {
        hideRightSidebar();
    }
    if (!hudMode)
    {
        hideHudMediaSwitcher();
    }

    updateMediaSwitcherButton();
}

void PlayerView::updateMediaSwitcherButton()
{
    if (!m_mediaSwitchBtn)
    {
        return;
    }

    m_mediaSwitchBtn->setProperty("drawerActive",
                                  m_mediaSwitchDrawer && m_mediaSwitchDrawer->isVisible() && useHudMediaSwitcher());
    m_mediaSwitchBtn->style()->unpolish(m_mediaSwitchBtn);
    m_mediaSwitchBtn->style()->polish(m_mediaSwitchBtn);
    m_mediaSwitchBtn->update();

    const QString tooltip = m_playbackParts.size() > 1 ? tr("Switch chapter")
                            : m_isSeriesMode ? tr("Switch season and episode") : tr("Switch media");
    m_mediaSwitchBtn->setToolTip(tooltip);
}

QString PlayerView::formatMediaSwitcherPlaybackTitle(const MediaItem &item) const
{
    const int partIndex = MediaPartUtils::indexOf(m_playbackParts, item.id);
    if (partIndex >= 0) return MediaPartUtils::displayTitle(m_playbackParts, partIndex);
    return MediaItemUtils::playbackTitle(item, item.seriesId == m_seriesId ? m_seriesName : QString());
}

QString PlayerView::mediaSequenceAnchorId() const
{
    return m_playbackParts.isEmpty() || m_partsOwnerId.isEmpty() ? m_currentMediaId : m_partsOwnerId;
}

bool PlayerView::findAdjacentPart(int direction, QString &mediaId, QString &title,
                                  long long &startPositionTicks) const
{
    const int currentIndex = MediaPartUtils::indexOf(m_playbackParts, m_currentMediaId);
    const int targetIndex = currentIndex + (direction < 0 ? -1 : 1);
    if (currentIndex < 0 || targetIndex < 0 || targetIndex >= m_playbackParts.size()) return false;
    const MediaItem part = m_playbackParts.at(targetIndex);
    mediaId = part.id;
    title = MediaPartUtils::displayTitle(m_playbackParts, targetIndex);
    startPositionTicks = MediaPartUtils::resumeTicks(part);
    return true;
}

void PlayerView::showHudMediaSwitcher()
{
    if (m_isViewTearingDown || m_hasReportedStop || m_currentMediaId.isEmpty() ||
        !useHudMediaSwitcher() || !m_mediaSwitchDrawer)
    {
        return;
    }

    closePlayerMenu();
    closeActivePlayerDialog();
    const bool cached = m_switcherCacheReady && m_switcherCacheMediaId == m_currentMediaId;
    if (cached)
    {
        syncHudMediaSwitcherContent();
    } else if (!m_switcherLoadError.isEmpty()) {
        m_mediaSwitchDrawer->setErrorState(m_switcherLoadError);
    } else {
        m_mediaSwitchDrawer->setLoadingState(tr("Media Switcher"), tr("Loading..."), m_isSeriesMode);
    }
    m_mediaSwitchDrawer->show();
    updateOverlayLayout();
    updateMediaSwitcherButton();
    showControls();
    if (!cached) ensureMediaSwitcherDataLoaded();
}

void PlayerView::hideHudMediaSwitcher()
{
    if (m_isViewTearingDown)
    {
        if (m_mediaSwitchDrawer)
        {
            m_mediaSwitchDrawer->hide();
        }
        return;
    }

    if (!m_mediaSwitchDrawer || m_mediaSwitchDrawer->isHidden())
    {
        return;
    }

    m_mediaSwitchDrawer->hide();
    updateMediaSwitcherButton();
    updateOverlayLayout();
}

void PlayerView::syncHudMediaSwitcherContent()
{
    if (!m_mediaSwitchDrawer || m_switcherHudPrepared)
    {
        return;
    }

    if (m_isSeriesMode && !m_seriesId.isEmpty())
    {
        m_mediaSwitchDrawer->setSeriesData(m_seriesName, m_switcherSeriesSeasons, m_switcherSeasonEpisodes,
                                           mediaSequenceAnchorId());
    }
    else
    {
        m_mediaSwitchDrawer->setMovieItems(m_switcherResumeItems, m_currentMediaId);
    }
    m_mediaSwitchDrawer->setVideoParts(m_playbackParts, m_currentMediaId);
    m_switcherHudPrepared = true;

    updateMediaSwitcherButton();
    updateOverlayLayout();
}

bool PlayerView::findAdjacentMediaFromCache(int direction, QString &mediaId, QString &title,
                                            long long &startPositionTicks) const
{
    mediaId.clear();
    title.clear();
    startPositionTicks = 0;

    
    
    if (findAdjacentPart(direction, mediaId, title, startPositionTicks)) return true;

    if (!m_switcherCacheReady || m_switcherCacheMediaId != m_currentMediaId)
    {
        return false;
    }

    if (m_isSeriesMode && !m_seriesId.isEmpty())
    {
        const QString currentId = mediaSequenceAnchorId();
        MediaItem previousItem;
        MediaItem nextItem;
        bool foundCurrent = false;

        for (const MediaItem &season : m_switcherSeriesSeasons)
        {
            const QList<MediaItem> episodes = m_switcherSeasonEpisodes.value(season.id);
            for (const MediaItem &episode : episodes)
            {
                if (episode.id == currentId)
                {
                    foundCurrent = true;
                }
                else if (!foundCurrent)
                {
                    previousItem = episode;
                }
                else if (foundCurrent && nextItem.id.isEmpty())
                {
                    nextItem = episode;
                    break;
                }
            }
            if (foundCurrent && !nextItem.id.isEmpty())
            {
                break;
            }
        }

        const MediaItem targetItem = direction < 0 ? previousItem : nextItem;
        if (!foundCurrent || targetItem.id.isEmpty())
        {
            return false;
        }

        mediaId = targetItem.id;
        title = formatMediaSwitcherPlaybackTitle(targetItem);
        startPositionTicks = targetItem.userData.playbackPositionTicks;
        return true;
    }

    if (m_switcherResumeItems.isEmpty())
    {
        return false;
    }

    QVector<int> filteredIndexes;
    filteredIndexes.reserve(m_switcherResumeItems.size());
    int currentFilteredIndex = -1;
    const QString anchorId = mediaSequenceAnchorId();
    const int ownerIndex = MediaPartUtils::indexOf(m_playbackParts, anchorId);
    const QString currentType = ownerIndex >= 0 ? m_playbackParts.at(ownerIndex).type : m_currentMediaItem.type;

    for (int i = 0; i < m_switcherResumeItems.size(); ++i)
    {
        const MediaItem &item = m_switcherResumeItems.at(i);
        if (item.id != anchorId && MediaPartUtils::indexOf(m_playbackParts, item.id) >= 0) continue;
        if (!currentType.isEmpty() && item.type != currentType)
        {
            continue;
        }

        const int filteredIndex = filteredIndexes.size();
        filteredIndexes.append(i);
        if (item.id == anchorId)
        {
            currentFilteredIndex = filteredIndex;
        }
    }

    if (currentFilteredIndex < 0)
    {
        return false;
    }

    const int step = direction < 0 ? -1 : 1;
    const int targetFilteredIndex = currentFilteredIndex + step;
    if (targetFilteredIndex < 0 || targetFilteredIndex >= filteredIndexes.size())
    {
        return false;
    }

    const MediaItem &targetItem = m_switcherResumeItems.at(filteredIndexes.at(targetFilteredIndex));
    if (targetItem.id.isEmpty())
    {
        return false;
    }

    mediaId = targetItem.id;
    title = formatMediaSwitcherPlaybackTitle(targetItem);
    startPositionTicks = targetItem.userData.playbackPositionTicks;
    return true;
}

bool PlayerView::findNextResumeMediaFromCache(QString &mediaId,
                                              QString &title,
                                              long long &startPositionTicks,
                                              bool skipCurrentSeries) const
{
    mediaId.clear();
    title.clear();
    startPositionTicks = 0;

    if (!m_switcherCacheReady || m_switcherCacheMediaId != m_currentMediaId || m_switcherResumeItems.isEmpty())
    {
        return false;
    }

    const auto isEligible = [this, skipCurrentSeries](const MediaItem &item)
    {
        if (item.id.isEmpty() || item.id == m_currentMediaId ||
            MediaPartUtils::indexOf(m_playbackParts, item.id) >= 0)
        {
            return false;
        }

        if (skipCurrentSeries && !m_seriesId.isEmpty() &&
            (item.seriesId == m_seriesId || item.id == m_seriesId))
        {
            return false;
        }

        return true;
    };

    int currentIndex = -1;
    for (int i = 0; i < m_switcherResumeItems.size(); ++i)
    {
        if (m_switcherResumeItems.at(i).id == mediaSequenceAnchorId())
        {
            currentIndex = i;
            break;
        }
    }

    const int startIndex = currentIndex >= 0 ? currentIndex + 1 : 0;
    for (int i = startIndex; i < m_switcherResumeItems.size(); ++i)
    {
        const MediaItem &item = m_switcherResumeItems.at(i);
        if (!isEligible(item))
        {
            continue;
        }

        mediaId = item.id;
        title = MediaItemUtils::playbackTitle(item);
        if (title.isEmpty())
        {
            title = item.name;
        }
        startPositionTicks = item.userData.playbackPositionTicks;
        return true;
    }

    return false;
}


bool PlayerView::isMediaPlaying() const
{
    return m_isPlaying;
}

void PlayerView::updatePowerInhibition()
{
    const bool shouldHold = !m_isViewTearingDown && !m_hasReportedStop && m_isPlaying && !m_currentMediaId.isEmpty();

    if (shouldHold == m_powerInhibitionHeld)
    {
        return;
    }

    if (shouldHold)
    {
        m_powerInhibitionHeld = PowerInhibitUtils::acquirePlaybackInhibition(QStringLiteral("qEmby video playback"));
    }
    else
    {
        PowerInhibitUtils::releasePlaybackInhibition();
        m_powerInhibitionHeld = false;
    }
}

QCoro::Task<void> PlayerView::autoPlayNextMediaIfEnabled()
{
    if (m_isViewTearingDown || m_hasReportedStop || m_currentMediaId.isEmpty())
    {
        co_return;
    }

    if (m_autoPlayAdvanceInProgress)
    {
        qDebug().noquote() << "[PlayerView] Continuous playback already advancing"
                           << "| mediaId:" << m_currentMediaId;
        co_return;
    }

    m_autoPlayAdvanceInProgress = true;

    QPointer<PlayerView> guard(this);
    const QString finishedMediaId = m_currentMediaId;
    const quint64 generation = m_playbackGeneration;
    const quint64 switchRequest = m_switcherRequestGeneration;

    qInfo().noquote() << "[PlayerView] Continuous playback resolving next item"
                      << "| mediaId:" << finishedMediaId
                      << "| seriesMode:" << m_isSeriesMode
                      << "| seriesId:" << m_seriesId;

    if (!m_switcherCacheReady || m_switcherCacheMediaId != finishedMediaId)
    {
        co_await ensureMediaSwitcherDataLoaded();
        if (!guard || guard->m_playbackGeneration != generation || guard->m_isViewTearingDown ||
            guard->m_hasReportedStop)
        {
            co_return;
        }
    }

    QString targetId;
    QString targetTitle;
    long long startTicks = 0;
    if (guard->m_switcherRequestGeneration != switchRequest || !guard->m_switcherPendingItemId.isEmpty() ||
        !guard->m_isPlaybackFinished) {
        guard->m_autoPlayAdvanceInProgress = false;
        co_return;
    }
    const bool finishedSeriesMode = guard->m_isSeriesMode && !guard->m_seriesId.isEmpty();
    const bool nextPart = guard->findAdjacentPart(1, targetId, targetTitle, startTicks);
    bool hasTarget = nextPart;
    if (nextPart) {
        
        startTicks = 0;
    } else if (ConfigStore::instance()->get<bool>(ConfigKeys::PlayerContinuousPlay, true))
    {
        hasTarget = guard->findAdjacentMediaFromCache(1, targetId, targetTitle, startTicks);
        if (!hasTarget)
            hasTarget = guard->findNextResumeMediaFromCache(targetId, targetTitle, startTicks, finishedSeriesMode);
    }

    if (!hasTarget)
    {
        qInfo().noquote() << "[PlayerView] Continuous playback has no next item"
                          << "| mediaId:" << finishedMediaId
                          << "| seriesMode:" << finishedSeriesMode;
        guard->m_autoPlayAdvanceInProgress = false;
        co_return;
    }

    qInfo().noquote() << "[PlayerView] Continuous playback switching item"
                      << "| from:" << finishedMediaId
                      << "| to:" << targetId
                      << "| nextPart:" << nextPart
                      << "| title:" << targetTitle
                      << "| startTicks:" << startTicks;

    co_await guard->switchFromMediaSwitcher(targetId, targetTitle, startTicks, true);
    if (guard && !guard->m_hasReportedStop && guard->m_playbackGeneration == generation)
    {
        guard->m_autoPlayAdvanceInProgress = false;
    }
}

QCoro::Task<void> PlayerView::switchAdjacentMedia(int direction)
{
    QPointer<PlayerView> guard(this);
    const quint64 generation = m_playbackGeneration;
    co_await ensureMediaSwitcherDataLoaded();
    if (!guard || guard->m_playbackGeneration != generation || guard->m_hasReportedStop ||
        guard->m_isViewTearingDown) co_return;

    QString targetId;
    QString targetTitle;
    long long startTicks = 0;
    if (!guard->findAdjacentMediaFromCache(direction, targetId, targetTitle, startTicks)) {
        guard->showToast(direction < 0
            ? (guard->m_isSeriesMode ? tr("No previous episode") : tr("No previous media"))
            : (guard->m_isSeriesMode ? tr("No next episode") : tr("No next media")));
        co_return;
    }
    co_await guard->switchFromMediaSwitcher(targetId, targetTitle, startTicks);
}

QCoro::Task<void> PlayerView::requestIntroDBSegments()
{
    QPointer<IntroDBService> introDB = m_core ? m_core->introDBService() : nullptr;
    QPointer<MediaService> mediaService = m_core ? m_core->mediaService() : nullptr;
    if (m_segmentsRequested || !introDB)
        co_return;

    const bool skipIntro = ConfigStore::instance()->get<bool>(ConfigKeys::PlayerSkipIntro, false);
    const bool skipOutro = ConfigStore::instance()->get<bool>(ConfigKeys::PlayerSkipOutro, false);
    if (!skipIntro && !skipOutro)
    {
        qInfo("IntroDB: both skip intro and skip outro disabled, skipping");
        co_return;
    }

    const QString currentMediaId = m_currentMediaId;
    const MediaItem currentItem = m_currentMediaItem;
    const int season = currentItem.parentIndexNumber;
    const int episode = currentItem.indexNumber;
    if (season <= 0 || episode <= 0)
    {
        qInfo("IntroDB: invalid season/episode: S%02dE%02d", season, episode);
        co_return;
    }

    m_segmentsRequested = true;
    QPointer<PlayerView> safeThis(this);

    const auto providerIdValue = [](const QVariantMap &providerIds, std::initializer_list<const char *> keys)
    {
        for (const char *key : keys)
        {
            const QString value = providerIds.value(QString::fromLatin1(key)).toString().trimmed();
            if (!value.isEmpty())
            {
                return value;
            }
        }
        return QString();
    };

    const QString episodeImdbId = providerIdValue(currentItem.providerIds, {"Imdb", "IMDb", "imdb", "imdbid"});
    QString imdbId;
    if (mediaService && !currentItem.seriesId.trimmed().isEmpty())
    {
        try
        {
            const MediaItem seriesDetail = co_await mediaService->getSeriesDetail(currentItem.seriesId);
            if (!safeThis || safeThis->m_currentMediaId != currentMediaId)
                co_return;
            imdbId = providerIdValue(seriesDetail.providerIds, {"Imdb", "IMDb", "imdb", "imdbid"});
            if (!imdbId.isEmpty())
            {
                qInfo("IntroDB: using series IMDb ID imdb=%s seriesId=%s", qPrintable(imdbId),
                      qPrintable(currentItem.seriesId));
            }
        }
        catch (const std::exception &e)
        {
            if (!safeThis || safeThis->m_currentMediaId != currentMediaId)
                co_return;
            qWarning("IntroDB: failed to fetch series detail for IMDb ID: %s", e.what());
        }
    }

    if (imdbId.isEmpty())
    {
        imdbId = episodeImdbId;
        if (!imdbId.isEmpty())
        {
            qInfo("IntroDB: using episode IMDb ID fallback imdb=%s", qPrintable(imdbId));
        }
    }

    if (imdbId.isEmpty())
    {
        qInfo("IntroDB: no IMDb ID in providerIds, episodeKeys=%s",
              qPrintable(currentItem.providerIds.keys().join(", ")));
        co_return;
    }

    qInfo("IntroDB: requesting segments imdb=%s S%02dE%02d", qPrintable(imdbId), season, episode);

    if (!introDB)
        co_return;
    const IntroDBService::EpisodeSegments segments = co_await introDB->fetchSegments(imdbId, season, episode);
    if (!safeThis || safeThis->m_currentMediaId != currentMediaId)
        co_return;
    safeThis->m_episodeSegments = segments;
    qInfo("IntroDB: segments fetched=%d notFound=%d intro=[%.1f-%.1f] outro=[%.1f-%.1f]",
          safeThis->m_episodeSegments.fetched, safeThis->m_episodeSegments.notFound,
          safeThis->m_episodeSegments.intro.startSec, safeThis->m_episodeSegments.intro.endSec,
          safeThis->m_episodeSegments.outro.startSec, safeThis->m_episodeSegments.outro.endSec);
}

void PlayerView::checkAndSkipSegment(double position)
{
    if (!m_episodeSegments.fetched || m_episodeSegments.notFound)
        return;

    const bool skipIntro = ConfigStore::instance()->get<bool>(ConfigKeys::PlayerSkipIntro, false);
    const bool skipOutro = ConfigStore::instance()->get<bool>(ConfigKeys::PlayerSkipOutro, false);

    const auto skipIfInRange =
        [this, position](const IntroDBService::SegmentInfo &seg, const char *label, bool enabled, bool &flag)
    {
        if (m_isLiveTv || !enabled || flag || !m_mpvWidget || !std::isfinite(seg.startSec) || !std::isfinite(seg.endSec) ||
            seg.startSec < 0 || seg.endSec <= seg.startSec)
            return;
        if (position >= seg.startSec && position < seg.endSec)
        {
            qInfo("IntroDB: skipping %s [%.1f-%.1f] at pos=%.1f", label, seg.startSec, seg.endSec, position);
            m_mpvWidget->seek(seg.endSec, MpvWidget::SeekAccuracy::Exact);
            flag = true;
        }
    };

    skipIfInRange(m_episodeSegments.intro, "intro", skipIntro, m_introSkipped);
    skipIfInRange(m_episodeSegments.outro, "outro", skipOutro, m_outroSkipped);
}


void PlayerView::pausePlayback()
{
    if (m_mpvWidget)
        m_mpvWidget->pause();
}




void PlayerView::resumePlayback()
{
    if (!m_mpvWidget || m_currentMediaId.isEmpty() || m_isViewTearingDown || m_hasReportedStop)
        return;

    qInfo().noquote() << "[PlayerView] Resume after window restore"
                      << "| mediaId:" << m_currentMediaId
                      << "| position:" << m_currentPosition;

    updateOverlayLayout();
    m_mpvWidget->update();
    showControls();
    m_mpvWidget->resumeAfterContextRestore();
}

void PlayerView::restoreAfterWindowShow(bool shouldResumePlaying)
{
    if (!m_mpvWidget || m_currentMediaId.isEmpty() || m_isViewTearingDown || m_hasReportedStop)
        return;
    if (m_waitingForInitialStream) {
        if (shouldResumePlaying) m_mpvWidget->play();
        else m_mpvWidget->pause();
        return;
    }
    if (!m_reloadPending) capturePlaybackTracks();
    reloadCurrentStream(shouldResumePlaying);
}

void PlayerView::reloadCurrentStream(bool shouldPlay)
{
    const auto profile = m_core->serverManager()->activeProfile();
    if (profile.id != m_playbackProfileId || profile.userId != m_playbackUserId) return;
    const double restorePosition = m_reloadPending ? m_pendingSeekSeconds : qMax(0.0, m_currentPosition);
    QString streamUrl = m_transcodeSource.transcodingUrl;
    if (streamUrl.isEmpty()) {
        streamUrl = m_core->mediaService()->getStreamUrl(m_currentMediaId, m_currentMediaSourceInfo);
        if (streamUrl.isEmpty()) streamUrl = m_originalStreamUrl;
    }

    if (streamUrl.isEmpty())
    {
        qWarning().noquote() << "[PlayerView] Cannot restore playback: stream URL is empty"
                             << "| mediaId:" << m_currentMediaId;
        return;
    }

    qInfo().noquote() << "[PlayerView] Reload playback stream"
                      << "| mediaId:" << m_currentMediaId
                      << "| position:" << restorePosition
                      << "| shouldPlay:" << shouldPlay;

    m_pendingSeekSeconds = restorePosition;
    m_reloadPending = true;
    m_reloadShouldPlay = shouldPlay;
    m_openingStream = true;
    m_isBuffering = false;
    m_isSeeking = false;
    updateLoadingState();
    updateOverlayLayout();
    showControls();

    if (m_danmakuController) {
        m_danmakuController->prepareForMediaReload();
    }

    loadPlaybackStream(streamUrl);
}


QPushButton *PlayerView::createHudButton(const QString &iconPath, const QSize &size)
{
    auto *btn = new QPushButton(this);
    btn->setProperty("class", "player-hud-btn");
    btn->setIcon(QIcon(iconPath));
    btn->setIconSize(size);
    btn->setCursor(Qt::PointingHandCursor);
    btn->setFocusPolicy(Qt::NoFocus); 
    btn->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    btn->setFixedSize(size.width() + 16, size.height() + 16);
    m_hudIconButtons.append(btn);
    return btn;
}

void PlayerView::setupUi()
{
    m_mpvWidget = new MpvWidget(this);
    connect(m_mpvWidget, &MpvWidget::videoOutputSizeChanged, this, &PlayerView::adjustWindowToVideo);
    connect(m_mpvWidget, &MpvWidget::errorOccurred, this, [this](const QString &message) {
        if (m_isViewTearingDown || m_hasReportedStop) return;
        showControls();
        showToast(message);
    }, Qt::QueuedConnection);
    m_mpvWidget->setAutoFillBackground(true);
    m_mpvWidget->installEventFilter(this); 
    m_mpvWidget->setMouseTracking(true);
    m_nativeDanmakuOverlay = new NativeDanmakuOverlay(m_mpvWidget, this);
    m_glassBackdrop = new PlayerGlassBackdrop(this, m_mpvWidget, m_nativeDanmakuOverlay);
    m_danmakuController = new PlayerDanmakuController(m_core, m_mpvWidget, m_nativeDanmakuOverlay, this);
    const QPointer<PlayerView> view(this);
    const auto pluginIds = PluginHost::installedPluginIds();
    for (const auto &id : pluginIds) {
        const auto pluginId = id.toUtf8();
        const auto *hud = PluginHost::playbackHud(pluginId.constData());
        const auto scope = hud ? PluginHost::InterfaceScope::Installed : PluginHost::InterfaceScope::Enabled;
        const auto *provider = static_cast<const QEmbyPluginPlayback::Provider *>(
            PluginHost::findInterface(QEmbyPluginPlayback::InterfaceId, QEmbyPluginPlayback::InterfaceVersion,
                                      pluginId.constData(), scope));
        if (!provider) continue;
        auto *session = PlaybackPluginUtils::create(*provider, pluginId.constData(), m_mpvWidget->controller(),
            m_danmakuController, this, [view, hasHud = hud != nullptr](const QString &message) {
                if (!view || view->m_isViewTearingDown) return;
                if (hasHud) view->showControls();
                view->showToast(message);
            });
        if (!session) continue;
        m_playbackPlugins.append(session);
        if (hud) {
            const auto *presentation = static_cast<const QEmbyPluginPlaybackHud::Presentation *>(
                PluginHost::findInterface(QEmbyPluginPlaybackHud::PresentationInterfaceId,
                                          QEmbyPluginPlaybackHud::PresentationInterfaceVersion, pluginId.constData(), scope));
            if (presentation && presentation->framePresented) {
                connect(m_mpvWidget, &MpvWidget::surfaceFrameSwapped, session,
                        [session, presentation, widget = m_mpvWidget] {
                    if (!session->enabled()) return;
                    presentation->framePresented(session, widget->effectTransitionActive()
                        ? QEmbyPluginPlaybackHud::TransitionActiveHz : widget->continuousRefreshHz());
                });
            }
            const auto *options = static_cast<const QEmbyPluginPlaybackHud::Options *>(
                PluginHost::findInterface(QEmbyPluginPlaybackHud::OptionsInterfaceId,
                                          QEmbyPluginPlaybackHud::OptionsInterfaceVersion, pluginId.constData(), scope));
            const auto *quickToggle = static_cast<const QEmbyPluginPlaybackHud::QuickToggle *>(
                PluginHost::findInterface(QEmbyPluginPlaybackHud::QuickToggleInterfaceId,
                                          QEmbyPluginPlaybackHud::QuickToggleInterfaceVersion, pluginId.constData(), scope));
            const auto *reveal = static_cast<const QEmbyPluginPlaybackHud::Reveal *>(
                PluginHost::findInterface(QEmbyPluginPlaybackHud::RevealInterfaceId,
                                          QEmbyPluginPlaybackHud::RevealInterfaceVersion, pluginId.constData(), scope));
            m_playbackHudToggles.insert(id, {session, hud, options, quickToggle, reveal, false, {}, {}});
            session->setEnabled(!quickToggle && PluginHost::isEnabled(id));
            if (!quickToggle)
                PluginHost::observeEnabled(id, session, [session](bool enabled) { session->setEnabled(enabled); });
        }
        if (pluginId == QEmbyAiSubtitles::PluginId) {
            m_aiSubtitles = session;
            session->installEventFilter(this);
        }
    }
    connect(m_danmakuController, &PlayerDanmakuController::toastRequested, this,
            [this](const QString &message) {
                auto *dialog = qobject_cast<PlayerDanmakuIdentifyDialog *>(m_activePlayerDialog.data());
                if (dialog && dialog->isVisible()) {
                    dialog->showDanmakuMessage(message);
                    return;
                }
                showToast(message);
            });
    connect(m_danmakuController, &PlayerDanmakuController::stateChanged, this, &PlayerView::updateDanmakuButtonState);

    
    m_loadingOverlay = new LoadingOverlay(this);
    m_loadingOverlay->setObjectName("playerLoadingOverlay");
    
    m_loadingOverlay->setImmersive(true);
    
    m_loadingOverlay->setAttribute(Qt::WA_TransparentForMouseEvents, true);

    
    connect(m_mpvWidget, &MpvWidget::mappedOpenFailed, this,
            [this](const QString &url, double seconds) {
                if (m_mappingFailed || m_hasReportedStop || m_isViewTearingDown) return;
                m_mappingFailed = true;
                m_previewController->setSource({}, {});
                QCoro::connect(retryMappedStream(url, seconds), this, []() {});
            });
    connect(m_mpvWidget->controller(), &MpvController::fileLoaded, this,
            [this]()
            {
                if (m_isViewTearingDown || m_hasReportedStop || m_waitingForInitialStream) return;
                if (!m_mpvWidget->matchesOpeningEntry()) return;
                if (m_deferredMappedStartTicks >= 0) {
                    const auto ticks = std::exchange(m_deferredMappedStartTicks, -1);
                    QCoro::connect(startPlaybackSession(m_currentMediaSourceInfo.playSessionId, ticks),
                                   this, []() {});
                }
                if (m_reloadPending)
                {
                    const auto accuracy = std::exchange(m_reloadSeekAccuracy, MpvWidget::SeekAccuracy::Exact);
                    const double restorePosition = m_pendingSeekSeconds;
                    m_reloadPending = false;
                    m_pendingSeekSeconds = 0.0;
                    if (!m_isLiveTv && restorePosition > 0.0)
                        m_mpvWidget->seek(restorePosition, accuracy);
                    if (m_reloadShouldPlay)
                        m_mpvWidget->play();
                    else
                        m_mpvWidget->pause();
                    if (m_isPlaying != m_reloadShouldPlay)
                        onPlaybackStateChanged(!m_reloadShouldPlay);

                    qInfo().noquote() << "[PlayerView] Stream reload state applied"
                                      << "| position:" << restorePosition
                                      << "| playing:" << m_reloadShouldPlay;
                }
            });
    connect(m_mpvWidget->controller(), &MpvController::fileTracksReady, this,
            [this](const QVariantList &tracks) {
                if (m_isViewTearingDown || m_hasReportedStop || m_waitingForInitialStream) return;
                if (!m_mpvWidget->matchesOpeningEntry()) return;
                applyPlaybackTracks(tracks);
            });
    

    
    m_osdLayer = new PlayerOsdLayer(this);
    m_seekHoverIndicator = new PlayerSeekIndicator(this);
    m_previewController = new PlayerPreviewController(this);
    connect(m_mpvWidget, &MpvWidget::cacheUnderrun,
            m_previewController, &PlayerPreviewController::onCacheUnderrun);
    connect(m_mpvWidget, &MpvWidget::previewThrottledChanged,
            m_previewController, &PlayerPreviewController::setRelayThrottled);
    connect(m_mpvWidget, &MpvWidget::previewSourceChanged,
            this, [this](const QString &url, const QVariantMap &options) {
                
                const bool transcode = playbackSourceKind() == MpvWidget::SourceKind::Transcode;
                m_previewController->setSource(m_isLiveTv || transcode ? QString() : url, options);
                const QEmbyPluginPlayback::Source source{
                    url, options, m_isLiveTv || transcode, m_isLiveTv,
                    m_playbackProfileId, m_playbackUserId, m_currentMediaId, m_currentMediaSourceId,
                    m_fullTitle, m_playbackGeneration,
                    m_videoQuality.maxHeight > 0 ? m_targetAudioStreamIndex : -1
                };
                for (const auto &session : std::as_const(m_playbackPlugins)) {
                    if (session) session->setSource(source);
                }
            });
    connect(m_previewController, &PlayerPreviewController::frameChanged, this,
            [this](const QImage &image) {
                if (image.isNull() || (!m_isViewTearingDown && m_playerChromeVisible &&
                                      m_seekHoverIndicator->isVisible())) {
                    m_seekHoverIndicator->setPreviewImage(image);
                }
            });
    connect(m_mpvWidget, &MpvWidget::videoPresentationChanged, this, [this](bool presented) {
        if (presented && !m_isViewTearingDown && m_mpvWidget->usingMappedFile()) {
            m_previewController->warmupLocalSource();
        }
    });

    

    

    setupRightSidebar();

    
    m_rightTrigger = new QWidget(this);
    m_rightTrigger->setFixedWidth(15);
    m_rightTrigger->setCursor(Qt::PointingHandCursor);
    m_rightTrigger->setAttribute(Qt::WA_TransparentForMouseEvents, false);
    m_rightTrigger->installEventFilter(this);

    
    m_logoLabel = new QLabel(this);
    m_logoLabel->setObjectName("playerLogoLabel");
    m_logoLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_logoLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_logoLabel->hide();

    
    m_networkSpeedLabel = new QLabel("0.0 KB/s", this); 
    m_networkSpeedLabel->setObjectName("playerNetworkSpeed");
    m_networkSpeedLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true); 
    m_networkSpeedLabel->setAlignment(Qt::AlignRight | Qt::AlignTop);

    
    m_topHUD = new QWidget(this);
    m_topHUD->setObjectName("playerTopHUD");
    
    m_topHUD->setFixedHeight(32);
    m_topHUD->installEventFilter(this); 

    auto *topLayout = new QHBoxLayout(m_topHUD);
    topLayout->setContentsMargins(0, 0, 0, 0); 
    topLayout->setSpacing(0);

    
    m_backBtn = new QPushButton(m_topHUD);
    m_backBtn->setObjectName("hud-back-btn");
    m_backBtn->setIcon(QIcon(":/svg/player/back.svg"));
    m_backBtn->setIconSize(QSize(16, 16)); 
    m_backBtn->setFixedSize(38, 28);       
    m_backBtn->setFocusPolicy(Qt::NoFocus);
    m_backBtn->setToolTip(tr("Back"));
    connect(m_backBtn, &QPushButton::clicked, this, &PlayerView::onBackClicked);

    m_titleLabel = new QLabel(m_topHUD);
    m_titleLabel->setObjectName("playerTitleLabel");
    m_titleLabel->setTextFormat(Qt::PlainText);
    m_titleLabel->setMinimumWidth(0);
    m_titleLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_titleLabel->setFixedHeight(m_backBtn->height());
    m_titleLabel->setAlignment(Qt::AlignCenter);
    m_titleLabel->installEventFilter(this);

    
    auto *sysLayout = new QHBoxLayout();
    sysLayout->setSpacing(0);
    sysLayout->setContentsMargins(0, 0, 0, 0);

    
    m_minBtn = new QPushButton(m_topHUD);
    m_minBtn->setObjectName("hud-min-btn");
    m_minBtn->setIcon(QIcon(":/svg/player/min.svg"));
    m_minBtn->setIconSize(QSize(12, 12)); 
    m_minBtn->setFixedSize(38, 28);
    m_minBtn->setFocusPolicy(Qt::NoFocus);
    m_minBtn->setToolTip(tr("Minimize"));

    m_maxBtn = new QPushButton(m_topHUD);
    m_maxBtn->setObjectName("hud-max-btn");
    m_maxBtn->setIcon(QIcon(":/svg/player/max.svg"));
    m_maxBtn->setIconSize(QSize(12, 12));
    m_maxBtn->setFixedSize(38, 28);
    m_maxBtn->setFocusPolicy(Qt::NoFocus);
    m_maxBtn->setToolTip(tr("Maximize"));

    m_closeBtn = new QPushButton(m_topHUD);
    m_closeBtn->setObjectName("hud-close-btn");
    m_closeBtn->setIcon(QIcon(":/svg/player/close.svg"));
    m_closeBtn->setIconSize(QSize(12, 12));
    m_closeBtn->setFixedSize(38, 28);
    m_closeBtn->setFocusPolicy(Qt::NoFocus);
    m_closeBtn->setToolTip(tr("Close"));

#if defined(Q_OS_MACOS) || defined(Q_OS_MAC)
    m_minBtn->hide();
    m_maxBtn->hide();
    m_closeBtn->hide();
#else
    connect(m_minBtn, &QPushButton::clicked, this, [this]() { window()->showMinimized(); });

    connect(m_maxBtn, &QPushButton::clicked, this,
            [this]()
            {
                
                if (window()->isMaximized())
                {
                    window()->showNormal();
                }
                else
                {
                    window()->showMaximized();
                }
            });

    
    
    
    connect(m_closeBtn, &QPushButton::clicked, this,
            [this]()
            {
                window()->close();
            });
#endif

#if defined(Q_OS_MACOS) || defined(Q_OS_MAC)
    delete sysLayout;
#else
    sysLayout->addWidget(m_minBtn, 0, Qt::AlignTop);
    sysLayout->addWidget(m_maxBtn, 0, Qt::AlignTop);
    sysLayout->addWidget(m_closeBtn, 0, Qt::AlignTop);
#endif

    
#if defined(Q_OS_MACOS) || defined(Q_OS_MAC)
    auto *macLeftTitlebarArea = new QWidget(m_topHUD);
    macLeftTitlebarArea->setObjectName("playerMacTitlebarLeftArea");
    macLeftTitlebarArea->setFixedWidth(118);

    auto *macRightTitlebarArea = new QWidget(m_topHUD);
    macRightTitlebarArea->setObjectName("playerMacTitlebarRightArea");
    macRightTitlebarArea->setFixedWidth(118);
    auto *macRightLayout = new QHBoxLayout(macRightTitlebarArea);
    macRightLayout->setContentsMargins(0, 0, 0, 0);
    macRightLayout->setSpacing(0);
    macRightLayout->addStretch();
    macRightLayout->addWidget(m_backBtn, 0, Qt::AlignTop);

    topLayout->addWidget(macLeftTitlebarArea, 0, Qt::AlignTop);
    topLayout->addWidget(m_titleLabel, 1, Qt::AlignTop);
    topLayout->addWidget(macRightTitlebarArea, 0, Qt::AlignTop);
#else
    topLayout->addWidget(m_backBtn, 0, Qt::AlignTop);
    
    const int windowButtonsWidth = m_minBtn->width() + m_maxBtn->width() + m_closeBtn->width();
    topLayout->addSpacing(windowButtonsWidth - m_backBtn->width());
    topLayout->addWidget(m_titleLabel, 1, Qt::AlignTop);
    topLayout->addLayout(sysLayout, 0);
#endif

    
    m_bottomHUD = new QWidget(this);
    m_bottomHUD->setObjectName("playerBottomHUD");
    m_bottomHUD->setFixedHeight(m_bottomHudBaseHeight);

    
    m_bottomHUD->installEventFilter(this);

    auto *bottomLayout = new QVBoxLayout(m_bottomHUD);
    bottomLayout->setContentsMargins(32, 10, 32, 16);
    bottomLayout->setSpacing(8);

    m_mediaSwitchScroll = new QScrollArea(m_bottomHUD);
    m_mediaSwitchScroll->setObjectName("playerMediaSwitcherScroll");
    m_mediaSwitchScroll->setFrameShape(QFrame::NoFrame);
    m_mediaSwitchScroll->setWidgetResizable(true);
    m_mediaSwitchScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_mediaSwitchScroll->setFocusPolicy(Qt::NoFocus);
    m_mediaSwitchScroll->viewport()->setAutoFillBackground(false);

    m_glassBackdrop->attach(m_mediaSwitchScroll->viewport(), 16);
    m_mediaSwitchScroll->hide();
    m_mediaSwitchDrawer = new PlayerMediaSwitcherPanel(m_core, m_mediaSwitchScroll);
    m_mediaSwitchScroll->setWidget(m_mediaSwitchDrawer);
    m_mediaSwitchDrawer->setAutoFillBackground(false);
    m_mediaSwitchDrawer->hide();
    connect(m_mediaSwitchDrawer, &PlayerMediaSwitcherPanel::retryRequested,
            this, &PlayerView::retryMediaSwitcherLoad);
    connect(m_mediaSwitchDrawer, &PlayerMediaSwitcherPanel::preferredHeightChanged,
            this, &PlayerView::updateOverlayLayout, Qt::QueuedConnection);
    connect(m_mediaSwitchDrawer, &PlayerMediaSwitcherPanel::playRequested, this,
            [this](QString mediaId, QString title, long long startPositionTicks) -> QCoro::Task<void>
            { co_await switchFromMediaSwitcher(mediaId, title, startPositionTicks); });
    bottomLayout->addWidget(m_mediaSwitchScroll);

    
    auto *progressLayout = new QHBoxLayout();
    progressLayout->setSpacing(16);

    m_currentTimeLabel = new QLabel("00:00", m_bottomHUD);
    m_currentTimeLabel->setObjectName("playerTimeLabel");
    m_currentTimeLabel->setAlignment(Qt::AlignLeft | Qt::AlignBottom);
    m_currentTimeLabel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_currentTimeLabel->setFixedHeight(40);

    m_progressSlider = new DanmakuProgressSlider(m_bottomHUD);
    m_progressSlider->setObjectName("playerSlider");
    m_progressSlider->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_progressSlider->setFixedHeight(40);
    m_progressSlider->installEventFilter(this);
    m_progressSlider->setFocusPolicy(Qt::NoFocus); 
    m_progressSlider->setCursor(Qt::PointingHandCursor);
    m_progressSlider->setSingleStep(1); 
    m_progressSlider->setPageStep(10);
    m_progressSlider->setRange(0, 1000);
    connect(m_progressSlider, &DanmakuProgressSlider::hoverPositionChanged, this,
            [this](int position, const QPoint &globalTrackPosition)
            {
                if (m_isViewTearingDown || m_hasReportedStop || !m_playerChromeVisible ||
                    (m_activePopup && m_activePopup->isVisible()) ||
                    (m_activePlayerDialog && m_activePlayerDialog->isVisible())) {
                    m_seekHoverIndicator->hide();
                    m_previewController->cancel();
                    return;
                }
                m_seekHoverIndicator->setTimeText(formatTime(position, m_totalDuration));
                m_seekHoverIndicator->setAnchor(mapFromGlobal(globalTrackPosition));
                m_seekHoverIndicator->show();
                m_seekHoverIndicator->raise();
                if (!m_isLiveTv) m_previewController->requestFrame(position, m_totalDuration);
            });
    connect(m_progressSlider, &DanmakuProgressSlider::hoverEnded,
            m_seekHoverIndicator, &QWidget::hide);
    connect(m_progressSlider, &DanmakuProgressSlider::hoverEnded,
            m_previewController, &PlayerPreviewController::cancel);
    connect(m_previewController, &PlayerPreviewController::modeChanged,
            m_progressSlider, &DanmakuProgressSlider::refreshHoverPosition);
    connect(m_progressSlider, &DanmakuProgressSlider::heatmapChanged,
            m_osdLayer, &PlayerOsdLayer::setSeekHeatmap);
    m_osdLayer->setSeekHeatmap(m_progressSlider->heatmapPath());
    m_progressSlider->setDanmakuOffset(
        ConfigStore::instance()->get<int>(ConfigKeys::PlayerDanmakuOffsetMs, 0));
    connect(m_danmakuController, &PlayerDanmakuController::commentPayloadChanged,
            m_progressSlider, &DanmakuProgressSlider::setComments);
    connect(m_mpvWidget->controller(), &MpvController::playbackStarting, m_progressSlider,
            [this]() { m_progressSlider->setMediaDuration(0.0); });

    m_totalTimeLabel = new QLabel("00:00", m_bottomHUD);
    m_totalTimeLabel->setObjectName("playerTimeLabel");
    m_totalTimeLabel->setAlignment(Qt::AlignRight | Qt::AlignBottom);
    m_totalTimeLabel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_totalTimeLabel->setFixedHeight(40);
    updateTimeLabelWidths();

    progressLayout->addWidget(m_currentTimeLabel);
    progressLayout->addWidget(m_progressSlider, 1);
    progressLayout->addWidget(m_totalTimeLabel);

    
    auto *transportLayout = new QHBoxLayout();
    transportLayout->setSpacing(8);
    auto *controlLayout = new QHBoxLayout();
    controlLayout->setSpacing(8);

    m_prevMediaBtn = createHudButton(":/svg/player/prev.svg");
    m_prevMediaBtn->setToolTip(tr("Previous"));
    m_rewindBtn = createHudButton(":/svg/player/fast-rewind.svg");
    m_rewindBtn->setToolTip(tr("Rewind"));
    m_playPauseBtn = createHudButton(":/svg/player/pause.svg", QSize(28, 28));
    m_playPauseBtn->setToolTip(tr("Play/Pause"));
    m_forwardBtn = createHudButton(":/svg/player/fast-forward.svg");
    m_forwardBtn->setToolTip(tr("Forward"));
    m_nextMediaBtn = createHudButton(":/svg/player/next.svg");
    m_nextMediaBtn->setToolTip(tr("Next"));

    
    m_volumeBtn = createHudButton(":/svg/player/volume.svg");
    m_volumeBtn->setToolTip(tr("Mute/Unmute"));
    m_volumeBtn->installEventFilter(this); 

    m_volumeSlider = new ModernSlider(Qt::Horizontal, m_bottomHUD);
    m_volumeSlider->setObjectName("volumeSlider"); 
    m_volumeSlider->setFocusPolicy(Qt::NoFocus);
    m_volumeSlider->setCursor(Qt::PointingHandCursor);
    m_volumeSlider->setRange(0, 100);
    m_volumeSlider->setValue(100);
    m_volumeSlider->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_volumeSlider->setFixedWidth(80);
    m_volumeSlider->installEventFilter(this);

    m_speedBtn = new QPushButton("1.0X", m_bottomHUD);
    m_speedBtn->setObjectName("playerSpeedBtn");
    m_speedBtn->setProperty("class", "player-hud-btn");
    m_speedBtn->setCursor(Qt::PointingHandCursor);
    m_speedBtn->setFocusPolicy(Qt::NoFocus);
    m_speedBtn->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_speedBtn->setFixedSize(48, 40);
    m_speedBtn->setToolTip(tr("Playback Speed"));

    m_qualityBtn = new QPushButton(m_bottomHUD);
    m_qualityBtn->setObjectName("playerQualityBtn");
    m_qualityBtn->setProperty("class", "player-hud-btn");
    m_qualityBtn->setFocusPolicy(Qt::NoFocus);
    m_qualityBtn->setCursor(Qt::PointingHandCursor);
    m_qualityBtn->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_qualityBtn->setFixedHeight(40);
    updateQualityButton();

    m_mediaSwitchBtn = createHudButton(":/svg/player/media-switcher.svg");
    m_mediaSwitchBtn->setObjectName("playerMediaSwitchBtn");
    m_mediaSwitchBtn->setToolTip(tr("Media Switcher"));

    m_audioBtn = createHudButton(":/svg/player/audio.svg");
    m_audioBtn->setToolTip(tr("Audio Track"));
    m_subtitleBtn = createHudButton(":/svg/player/subtitle.svg");
    m_subtitleBtn->setToolTip(tr("Subtitles"));
    m_danmakuBtn = createHudButton(":/svg/player/danmaku.svg");
    m_danmakuBtn->setToolTip(tr("Danmaku"));
    m_settingsBtn = createHudButton(":/svg/player/settings.svg");
    m_settingsBtn->setToolTip(tr("Settings"));

    
    m_scaleBtn = createHudButton(":/svg/player/scale-fit.svg");
    m_scaleBtn->setToolTip(tr("Aspect Ratio"));
    m_fullscreenBtn = createHudButton(":/svg/player/fullscreen.svg");
    m_fullscreenBtn->setToolTip(tr("Fullscreen"));

    m_toastSlot = new QWidget(m_bottomHUD);
    m_toastSlot->setObjectName("playerToastSlot");
    m_toastSlot->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_toastSlot->setMinimumWidth(0);
    m_toastSlotLayout = new QHBoxLayout(m_toastSlot);
    m_toastSlotLayout->setContentsMargins(0, 0, 0, 0);
    m_toastSlotLayout->setSpacing(0);

    m_toastLabel = new ElidedLabel(m_toastSlot);
    m_toastLabel->setObjectName("playerToastLabel");
    m_toastLabel->setTextFormat(Qt::PlainText);
    m_toastLabel->setAlignment(Qt::AlignCenter);
    m_toastLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_toastLabel->setMinimumWidth(0);
    m_toastLabel->hide();
    m_toastSlotLayout->addWidget(m_toastLabel);

    
    transportLayout->addWidget(m_prevMediaBtn);
    transportLayout->addWidget(m_rewindBtn);
    transportLayout->addWidget(m_playPauseBtn);
    transportLayout->addWidget(m_forwardBtn);
    transportLayout->addWidget(m_nextMediaBtn);

    
    transportLayout->addSpacing(8);

    transportLayout->addWidget(m_volumeBtn);
    transportLayout->addWidget(m_volumeSlider);
    transportLayout->addStretch();

    m_recognitionStatus = new RecognitionStatusLabel(m_bottomHUD);
    m_recognitionStatus->setObjectName("playerRecognitionStatus");
    m_recognitionStatus->setTextFormat(Qt::PlainText);
    m_recognitionStatus->hide();
    m_recognitionStatus->setAlignment(Qt::AlignCenter);
    controlLayout->addStretch();

    controlLayout->addWidget(m_mediaSwitchBtn);
    controlLayout->addWidget(m_speedBtn);
    controlLayout->addWidget(m_qualityBtn);
    controlLayout->addWidget(m_audioBtn);
    controlLayout->addWidget(m_subtitleBtn);
    controlLayout->addWidget(m_danmakuBtn);
    addPlaybackQuickToggles(controlLayout);
    controlLayout->addWidget(m_settingsBtn);
    controlLayout->addWidget(m_scaleBtn);
    controlLayout->addWidget(m_fullscreenBtn);

    
    m_bottomControlsLayout = new QVBoxLayout();
    m_bottomControlsLayout->setContentsMargins(0, 0, 0, 0);
    m_bottomControlsLayout->setSpacing(0);
    m_bottomControlsLayout->addLayout(progressLayout);
    m_bottomControlsLayout->addWidget(m_recognitionStatus);
    m_transportLayout = transportLayout;
    m_actionLayout = controlLayout;
    m_controlGroups = new QHBoxLayout;
    m_controlGroups->setSpacing(4);
    m_controlGroups->addLayout(transportLayout);
    m_controlGroups->addWidget(m_toastSlot, 1);
    m_controlGroups->addLayout(controlLayout);
    m_bottomControlsLayout->addLayout(m_controlGroups);
    bottomLayout->addLayout(m_bottomControlsLayout);

    
    m_statisticsOverlay = new PlayerStatisticsOverlay(this);
    m_statisticsOverlay->setObjectName("playerStatisticsOverlay");
    m_statisticsOverlay->hide();

    
    m_topOpacity = new QGraphicsOpacityEffect(m_topHUD);
    m_bottomOpacity = new QGraphicsOpacityEffect(m_bottomHUD);
    m_logoOpacity = new QGraphicsOpacityEffect(m_logoLabel);
    m_speedOpacity = new QGraphicsOpacityEffect(m_networkSpeedLabel); 

    m_topHUD->setGraphicsEffect(m_topOpacity);
    m_bottomHUD->setGraphicsEffect(m_bottomOpacity);
    m_logoLabel->setGraphicsEffect(m_logoOpacity);
    m_networkSpeedLabel->setGraphicsEffect(m_speedOpacity); 

    m_fadeGroup = new QParallelAnimationGroup(this);

    auto *topAnim = new QPropertyAnimation(m_topOpacity, "opacity", this);
    topAnim->setDuration(250);

    auto *bottomAnim = new QPropertyAnimation(m_bottomOpacity, "opacity", this);
    bottomAnim->setDuration(250);

    auto *logoAnim = new QPropertyAnimation(m_logoOpacity, "opacity", this);
    logoAnim->setDuration(250);

    auto *speedAnim = new QPropertyAnimation(m_speedOpacity, "opacity", this);
    speedAnim->setDuration(250);

    m_fadeGroup->addAnimation(topAnim);
    m_fadeGroup->addAnimation(bottomAnim);
    m_fadeGroup->addAnimation(logoAnim);
    m_fadeGroup->addAnimation(speedAnim); 

    
    connect(m_playPauseBtn, &QPushButton::clicked, this, &PlayerView::togglePlayPause);


    connect(m_progressSlider, &QSlider::sliderMoved, this, [this](int position) {
        m_currentTimeLabel->setText(formatTime(position, m_totalDuration));
        showControls();
    });
    connect(m_progressSlider, &QSlider::sliderReleased, this, &PlayerView::commitSliderSeek);

    
    connect(m_rewindBtn, &QPushButton::pressed, this,
            [this]()
            {
                if (!m_longPressHandler)
                {
                    double step = ConfigStore::instance()->get<QString>(ConfigKeys::PlayerSeekStep, "10").toDouble();
                    seekRelative(-step);
                    return;
                }

                bool isHudVisible = (m_topOpacity && m_topOpacity->opacity() > 0.0);
                m_longPressHandler->startKeyLongPress(-1, !isHudVisible);
            });

    connect(m_forwardBtn, &QPushButton::pressed, this,
            [this]()
            {
                if (!m_longPressHandler)
                {
                    double step = ConfigStore::instance()->get<QString>(ConfigKeys::PlayerSeekStep, "10").toDouble();
                    seekRelative(step);
                    return;
                }

                bool isHudVisible = (m_topOpacity && m_topOpacity->opacity() > 0.0);
                m_longPressHandler->startKeyLongPress(1, !isHudVisible);
            });

    connect(m_rewindBtn, &QPushButton::released, this,
            [this]()
            {
                if (m_longPressHandler)
                {
                    m_longPressHandler->stopKeyLongPress();
                }
            });

    connect(m_forwardBtn, &QPushButton::released, this,
            [this]()
            {
                if (m_longPressHandler)
                {
                    m_longPressHandler->stopKeyLongPress();
                }
            });

    connect(m_prevMediaBtn, &QPushButton::clicked, this,
            [this]() { switchAdjacentMedia(-1); });
    connect(m_nextMediaBtn, &QPushButton::clicked, this,
            [this]() { switchAdjacentMedia(1); });

    
    connect(m_volumeBtn, &QPushButton::clicked, this, &PlayerView::toggleMute);
    connect(m_volumeSlider, &QSlider::valueChanged, this, &PlayerView::onVolumeSliderMoved);

    connect(m_qualityBtn, &QPushButton::clicked, this, &PlayerView::showQualityMenu);
    connect(m_speedBtn, &QPushButton::clicked, this, &PlayerView::showSpeedMenu);
    connect(m_mediaSwitchBtn, &QPushButton::clicked, this,
            [this]()
            {
                if (m_mediaSwitchDrawer && m_mediaSwitchDrawer->isVisible())
                {
                    hideHudMediaSwitcher();
                    return;
                }
                showHudMediaSwitcher();
            });
    connect(m_audioBtn, &QPushButton::clicked, this, &PlayerView::showAudioMenu);
    connect(m_subtitleBtn, &QPushButton::clicked, this, &PlayerView::showSubtitleMenu);
    connect(m_danmakuBtn, &QPushButton::clicked, this, &PlayerView::showDanmakuMenu);
    connect(m_settingsBtn, &QPushButton::clicked, this, &PlayerView::showSettingsMenu);
    connect(m_scaleBtn, &QPushButton::clicked, this, &PlayerView::cycleVideoScale);             
    connect(m_fullscreenBtn, &QPushButton::clicked, this, &PlayerView::toggleFullscreenWindow); 

    
    connect(m_mpvWidget, &MpvWidget::positionChanged, this, &PlayerView::onPositionChanged);
    connect(m_mpvWidget, &MpvWidget::durationChanged, this, &PlayerView::onDurationChanged);
    connect(m_mpvWidget, &MpvWidget::playbackStateChanged, this, &PlayerView::onPlaybackStateChanged);
    connect(m_mpvWidget, &MpvWidget::relayActiveChanged, this,
            [this](bool active)
            {
                m_useRelayNetworkSpeed = active;
                if (!active && m_networkSpeedLabel)
                {
                    m_effectiveNetworkSpeed = 0;
                    m_networkSpeedLabel->setText(formatDataRateValue(0));
                }
            });
    connect(m_mpvWidget, &MpvWidget::networkSpeedChanged, this,
            [this](qint64 bytesPerSecond)
            {
                if (m_useRelayNetworkSpeed && m_networkSpeedLabel)
                {
                    m_effectiveNetworkSpeed = bytesPerSecond;
                    m_networkSpeedLabel->setText(formatDataRateValue(bytesPerSecond));
                }
            });
    
    connect(m_mpvWidget->controller(), &MpvController::propertyChanged, this, &PlayerView::onMpvPropertyChanged);
    auto resetFileMetrics = [this]() {
        m_fileLoaded = false;
        m_pendingVideoSize = {};
        m_videoResize.setVideoSize({});
        discardPlaybackMetrics();
        m_progressSlider->setBufferValue(0);
        m_statisticsOverlay->setLines({});
        if (auto *dialog = activeMpvInfoDialog()) dialog->setSections({});
    };
    connect(m_mpvWidget, &MpvWidget::previewSourceChanged, this,
            [resetFileMetrics](const QString &url, const QVariantMap &) {
                if (url.isEmpty()) resetFileMetrics();
            });
    auto *controller = m_mpvWidget->controller();
    connect(controller, &MpvController::playbackStarting, this, resetFileMetrics);
    connect(controller, &MpvController::playbackStopped, this, resetFileMetrics);
    connect(controller, &MpvController::fileLoaded, this, [this]() {
        if (!m_mpvWidget->matchesOpeningEntry()) return;
        m_fileLoaded = true;
        requestPlaybackMetrics();


        if (m_openingStream && !m_waitingForInitialStream)
            ensureMediaSwitcherDataLoaded();
    });
    connect(controller, &MpvController::playbackRestarted, this, [this]() {
        if (m_openingStream && m_fileLoaded && !m_waitingForInitialStream && !m_reloadPending) {
            if (m_cardIntent) {
                qDebug() << "[QuickPlay] playbackRestarted intent=" << m_cardIntent
                         << "ms=" << m_cardElapsed.elapsed();
                m_cardIntent = 0;
            }
            m_openingStream = false;
            updateLoadingState();
        }
    });
    connect(controller, &MpvController::playbackSeeked, this, &PlayerView::discardPlaybackMetrics);
    connect(controller, &MpvController::scopedPropertyRead, this,
            [this](quint64 scope, const QString &property, const QVariant &value) {
        if (scope != m_metricsScope || m_isViewTearingDown || m_hasReportedStop) return;
        m_playbackMetrics.insert(property, value);
        --m_metricsPending;
        if (property == QLatin1String("demuxer-cache-state") && !value.isValid()) {
            
            ++m_metricsPending;
            m_mpvWidget->controller()->requestProperty(QStringLiteral("demuxer-cache-duration"), scope);
            return;
        }
        if (m_metricsPending != 0) return;
        m_metricsScope = 0;
        const QVariantMap cache = m_playbackMetrics.value(QStringLiteral("demuxer-cache-state")).toMap();
        bool hasDuration = false;
        const double duration = cache.value(QStringLiteral("cache-duration"),
            m_playbackMetrics.value(QStringLiteral("demuxer-cache-duration"))).toDouble(&hasDuration);
        bool hasEnd = false;
        double end = cache.value(QStringLiteral("cache-end")).toDouble(&hasEnd);
        const double buffered = hasDuration && std::isfinite(duration) ? qMax(0.0, duration) :
            (hasEnd && std::isfinite(end) ? qMax(0.0, end - m_currentPosition) : -1.0);
        m_previewController->setBufferSeconds(buffered, cache.value(QStringLiteral("eof")).toBool());
        if (m_totalDuration > 0.0) {
            if (!hasEnd || !std::isfinite(end)) {
                end = m_currentPosition + qMax(0.0, buffered);
                
                const auto ranges = cache.value(QStringLiteral("seekable-ranges")).toList();
                for (const QVariant &range : ranges) {
                    const auto bounds = range.toMap();
                    bool hasStart = false;
                    const double start = bounds.value(QStringLiteral("start")).toDouble(&hasStart);
                    const double finish = bounds.value(QStringLiteral("end")).toDouble();
                    if (hasStart && start <= m_currentPosition && std::isfinite(finish))
                        end = qMax(end, finish);
                }
            }
            m_progressSlider->setBufferValue(static_cast<int>(std::clamp(
                qMax(m_currentPosition, end), 0.0, m_totalDuration)));
        }
        const auto *mpvInfoDialog = activeMpvInfoDialog();
        if (m_showStatisticsOverlay || (mpvInfoDialog && mpvInfoDialog->isVisible()))
            updateStatisticsDisplay(m_playbackMetrics);
    });
    connect(m_mpvWidget, &MpvWidget::endOfFile, this,
            [this](const QString &reason)
            {
                if (m_waitingForInitialStream) return;
                qDebug() << "[PlayerView] MPV end of file"
                         << "| reason=" << reason;
                if (reason == QLatin1String("error") && m_videoQuality.maxHeight > 0 &&
                    !m_hasReportedStop && !m_isViewTearingDown) {
                    showToast(tr("The transcoded stream could not be played. Choose another quality or Original."));
                }
                m_isPlaybackFinished = (reason == QLatin1String("eof"));
                m_isPlaying = false;
                m_openingStream = false;
                m_isBuffering = false;
                m_isSeeking = false;
                updatePowerInhibition();
                updateLoadingState();
                if (m_playPauseBtn)
                {
                    m_playPauseBtn->setIcon(QIcon(":/svg/player/play.svg"));
                }
                if (m_isPlaybackFinished)
                {
                    autoPlayNextMediaIfEnabled();
                }
            });

    setScaleIcon();
    updateDanmakuButtonState();
    updateMediaSwitcherButton();
    m_rightSidebar->raise();
}


void PlayerView::showPlaybackPreparation(quint64 intent, const QString &title, QElapsedTimer elapsed)
{
    m_cardIntent = intent;
    m_cardElapsed = elapsed;
    m_fullTitle = title;
    updateTitleElision();
    m_waitingForInitialStream = true;
    updateLoadingState();
}

void PlayerView::updateLoadingState()
{
    if (m_isViewTearingDown || m_hasReportedStop || (m_currentMediaId.isEmpty() && !m_waitingForInitialStream))
    {
        if (m_loadingOverlay)
        {
            m_loadingOverlay->forceStop();
        }
        return;
    }

    const bool opening = m_openingStream || m_waitingForInitialStream;
    const bool busy = opening || m_isBuffering || m_isSeeking;
    m_previewController->setPlaybackBusy(busy);
    if (busy)
    {
        constexpr int kPlaybackWaitRevealMs = 1000;
        m_loadingOverlay->start(opening ? 0 : kPlaybackWaitRevealMs);

        
        
        m_topHUD->raise();
        m_bottomHUD->raise();
        m_logoLabel->raise();         
        m_networkSpeedLabel->raise(); 
        m_rightSidebar->raise();
        m_rightTrigger->raise();
        if (m_activePopup)
            m_activePopup->raise();
    }
    else
    {
        m_loadingOverlay->stop();
    }
}

QString PlayerView::formatDanmakuProviderLabel(QString provider) const
{
    provider = provider.trimmed();
    if (provider == QLatin1String("local-file"))
    {
        return tr("Local File");
    }
    if (provider == QLatin1String("dandanplay"))
    {
        return tr("DandanPlay");
    }
    if (provider == QLatin1String("danmu_api"))
    {
        return tr("LogVar / danmu_api");
    }
    return provider.isEmpty() ? tr("Unknown Source") : provider;
}

QString PlayerView::formatDanmakuSourceServiceLabel(QString provider, QString serverName) const
{
    provider = provider.trimmed();
    serverName = serverName.trimmed();
    if (!serverName.isEmpty())
    {
        return tr("Server: %1").arg(serverName);
    }
    return formatDanmakuProviderLabel(provider);
}

QString PlayerView::buildDanmakuMenuLabelText() const
{
    if (!m_danmakuController)
    {
        return tr("No danmaku loaded");
    }

    if (m_danmakuController->isLoading())
    {
        return tr("Loading danmaku...");
    }

    if (!m_danmakuController->hasPreparedDanmaku())
    {
        return tr("No danmaku loaded");
    }

    const int commentCount = m_danmakuController->commentCount();
    return commentCount > 0
               ? tr("%1 comments").arg(commentCount)
               : tr("Comment count unavailable");
}

QString PlayerView::buildDanmakuTooltipText() const
{
    if (!m_danmakuController)
    {
        return tr("Danmaku");
    }

    if (m_danmakuController->isLoading())
    {
        return tr("Danmaku (Loading...)");
    }

    if (!m_danmakuController->isDanmakuVisible())
    {
        return tr("Danmaku (Hidden)");
    }

    if (!m_danmakuController->hasPreparedDanmaku())
    {
        return tr("Danmaku");
    }

    const QString sourceTitle = m_danmakuController->sourceTitle().trimmed().isEmpty()
                                    ? tr("Unknown Danmaku")
                                    : m_danmakuController->sourceTitle().trimmed();
    const QString countText = m_danmakuController->commentCount() > 0
                                  ? tr("%1 comments").arg(m_danmakuController->commentCount())
                                  : tr("Comment count unavailable");
    const QString serverName = m_danmakuController->sourceServerName().trimmed();
    if (!serverName.isEmpty())
    {
        return tr("Danmaku\nSource: %1\nServer: %2\nProvider: %3\nComments: %4")
            .arg(sourceTitle, serverName, formatDanmakuProviderLabel(m_danmakuController->sourceProvider()), countText);
    }
    return tr("Danmaku\nSource: %1\nProvider: %2\nComments: %3")
        .arg(sourceTitle, formatDanmakuProviderLabel(m_danmakuController->sourceProvider()), countText);
}

void PlayerView::closeActivePlayerDialog()
{
    if (m_activePlayerDialog)
    {
        m_activePlayerDialog->close();
        m_activePlayerDialog = nullptr;
    }
}

void PlayerView::trackPlayerDialog(PlayerOverlayDialog *dialog)
{
    if (!dialog)
    {
        return;
    }

    closeActivePlayerDialog();
    m_activePlayerDialog = dialog;
    m_glassBackdrop->attach(dialog->surfaceWidget(), 16);

    connect(dialog, &PlayerOverlayDialog::finished, this,
            [this, dialog](int)
            {
                if (m_activePlayerDialog == dialog)
                {
                    m_activePlayerDialog = nullptr;
                    if (!m_isViewTearingDown)
                    {
                        showControls();
                    }
                }
            });

    showControls();
    dialog->open();
}

MpvInfoDialog *PlayerView::activeMpvInfoDialog() const
{
    return qobject_cast<MpvInfoDialog *>(m_activePlayerDialog.data());
}

bool PlayerView::shouldShowDanmakuHudControls() const
{
    if (m_danmakuController)
    {
        return m_danmakuController->isDanmakuEnabled();
    }

    return ConfigStore::instance()->get<bool>(ConfigKeys::PlayerDanmakuEnabled, false);
}

void PlayerView::updateDanmakuButtonState()
{
    if (m_isViewTearingDown || !m_danmakuBtn)
    {
        return;
    }

    const bool showDanmakuControls = shouldShowDanmakuHudControls();
    m_danmakuBtn->setVisible(showDanmakuControls);
    if (!showDanmakuControls || !m_danmakuController)
    {
        return;
    }

    const bool visible = m_danmakuController->isDanmakuVisible();
    const bool loading = m_danmakuController->isLoading();
    const bool loaded = m_danmakuController->hasDanmakuTrack() || m_danmakuController->hasPreparedDanmaku();

    
    
    
    
    m_danmakuBtn->setEnabled(true);
    if (loading)
    {
        m_danmakuBtn->setToolTip(tr("Danmaku (Loading...)"));
    }
    else if (!visible)
    {
        m_danmakuBtn->setToolTip(tr("Danmaku (Hidden)"));
    }
    else if (loaded && !m_danmakuController->sourceTitle().isEmpty())
    {
        m_danmakuBtn->setToolTip(buildDanmakuTooltipText());
    }
    else if (loaded)
    {
        m_danmakuBtn->setToolTip(buildDanmakuTooltipText());
    }
    else
    {
        m_danmakuBtn->setToolTip(tr("Danmaku"));
    }
}

void PlayerView::closePlayerMenu()
{
    if (!m_activePopup) return;
    const bool restoreFocus = m_activePopup->isAncestorOf(QApplication::focusWidget());
    m_activePopup->hide();
    m_activePopup->deleteLater();
    m_activePopup = nullptr;
    m_menuAnchor = nullptr;
    if (restoreFocus && !m_isViewTearingDown && isVisible()) setFocus(Qt::PopupFocusReason);
}

void PlayerView::showPlayerMenu(ModernScrollPanel *panel, QPushButton *anchor)
{
    const bool alreadyOpen = m_activePopup && m_menuAnchor == anchor;
    closePlayerMenu();
    if (alreadyOpen || m_isViewTearingDown) {
        panel->deleteLater();
        return;
    }
    hideHudMediaSwitcher();
    m_activePopup = panel;
    m_glassBackdrop->attach(panel, 14);
    m_menuAnchor = anchor;
    connect(panel, &ModernScrollPanel::dismissRequested, this, &PlayerView::closePlayerMenu);
    m_bottomHUD->layout()->activate();
    panel->placeAbove(anchor, m_topHUD ? m_topHUD->height() : 0);
    panel->show();
    panel->raise();
    showControls();
}

void PlayerView::populateRightSidebarFromCache()
{
    if (!m_resumeList || !m_sidebarTitleLabel)
    {
        return;
    }

    m_resumeList->clear();

    QListWidgetItem *partScrollTarget = nullptr;
    if (m_playbackParts.size() > 1) {
        auto *header = new QListWidgetItem(tr("Chapters"));
        header->setFlags(Qt::NoItemFlags);
        QFont headerFont = m_resumeList->font();
        headerFont.setBold(true);
        header->setFont(headerFont);
        m_resumeList->addItem(header);
        for (int i = 0; i < m_playbackParts.size(); ++i) {
            const MediaItem part = m_playbackParts.at(i);
            const QString title = MediaPartUtils::displayTitle(m_playbackParts, i);
            auto *entry = new QListWidgetItem(title);
            entry->setData(Qt::UserRole, part.id);
            entry->setData(Qt::UserRole + 1, MediaPartUtils::resumeTicks(part));
            entry->setData(Qt::UserRole + 2, title);
            entry->setToolTip(title);
            if (part.id == m_currentMediaId) {
                entry->setFont(headerFont);
                partScrollTarget = entry;
            }
            m_resumeList->addItem(entry);
        }
    }

    if (m_isSeriesMode && !m_seriesId.isEmpty())
    {
        m_sidebarTitleLabel->setText(m_seriesName.isEmpty() ? tr("Episodes") : m_seriesName);

        QListWidgetItem *scrollTarget = partScrollTarget;
        for (const MediaItem &season : m_switcherSeriesSeasons)
        {
            auto *seasonHeader = new QListWidgetItem(season.name);
            seasonHeader->setFlags(Qt::NoItemFlags);
            QFont headerFont = m_resumeList->font();
            headerFont.setBold(true);
            headerFont.setPixelSize(13);
            seasonHeader->setFont(headerFont);
            m_resumeList->addItem(seasonHeader);

            const auto episodes = m_switcherSeasonEpisodes.value(season.id);
            for (const MediaItem &episode : episodes)
            {
                QString label = tr("  S%1E%2  %3")
                                    .arg(episode.parentIndexNumber, 2, 10, QChar('0'))
                                    .arg(episode.indexNumber, 2, 10, QChar('0'))
                                    .arg(episode.name);
                auto *epItem = new QListWidgetItem(label);
                epItem->setData(Qt::UserRole, episode.id);
                epItem->setData(Qt::UserRole + 1, episode.userData.playbackPositionTicks);
                epItem->setData(Qt::UserRole + 2, formatMediaSwitcherPlaybackTitle(episode));
                epItem->setToolTip(formatMediaSwitcherPlaybackTitle(episode));

                if (episode.id == m_currentMediaId)
                {
                    QFont boldFont = m_resumeList->font();
                    boldFont.setBold(true);
                    epItem->setFont(boldFont);
                    if (!scrollTarget) scrollTarget = epItem;
                }

                m_resumeList->addItem(epItem);
            }
        }

        if (m_resumeList->count() == 0)
        {
            auto *empty = new QListWidgetItem(tr("No episodes found."));
            empty->setFlags(Qt::NoItemFlags);
            m_resumeList->addItem(empty);
            return;
        }

        if (scrollTarget)
        {
            m_resumeList->setCurrentItem(scrollTarget);
            m_resumeList->scrollToItem(scrollTarget, QAbstractItemView::PositionAtCenter);
        }
        return;
    }

    m_sidebarTitleLabel->setText(tr("Continue Watching"));
    if (partScrollTarget) {
        m_sidebarTitleLabel->setText(tr("Media Switcher"));
        auto *header = new QListWidgetItem(tr("Continue Watching"));
        header->setFlags(Qt::NoItemFlags);
        m_resumeList->addItem(header);
    }
    for (const MediaItem &item : m_switcherResumeItems)
    {
        const QString displayTitle = formatMediaSwitcherPlaybackTitle(item);
        auto *listItem = new QListWidgetItem(displayTitle);
        listItem->setData(Qt::UserRole, item.id);
        listItem->setData(Qt::UserRole + 1, item.userData.playbackPositionTicks);
        listItem->setData(Qt::UserRole + 2, displayTitle);
        listItem->setToolTip(displayTitle);
        m_resumeList->addItem(listItem);
    }

    if (m_switcherResumeItems.isEmpty())
    {
        auto *empty = new QListWidgetItem(tr("No active media found."));
        empty->setFlags(Qt::NoItemFlags);
        m_resumeList->addItem(empty);
    }
    if (partScrollTarget) {
        m_resumeList->setCurrentItem(partScrollTarget);
        m_resumeList->scrollToItem(partScrollTarget, QAbstractItemView::PositionAtCenter);
    }
}

QCoro::Task<void> PlayerView::ensureMediaSwitcherDataLoaded()
{
    if (m_isViewTearingDown || m_hasReportedStop || m_currentMediaId.isEmpty() ||
        !m_core || !m_core->mediaService()) co_return;

    if ((m_switcherCacheReady && m_switcherCacheMediaId == m_currentMediaId) ||
        !m_switcherLoadError.isEmpty()) co_return;

    auto future = m_switcherLoadFuture;
    if (!future.isStarted() || future.isFinished()) {
        auto promise = QSharedPointer<QPromise<void>>::create();
        promise->start();
        m_switcherLoadPromise = promise;
        m_switcherLoadFuture = future = promise->future();
        loadMediaSwitcherData(++m_switcherLoadGeneration, promise);
    }
    
    
    co_await future;
}

QCoro::Task<void> PlayerView::loadMediaSwitcherData(
    quint64 loadGeneration, QSharedPointer<QPromise<void>> promise)
{
    QPointer<PlayerView> guard(this);
    QPointer<MediaService> service(m_core->mediaService());
    const ServerProfile profile = m_core->serverManager()->activeProfile();
    const quint64 generation = m_playbackGeneration;
    const QString currentMediaId = m_currentMediaId;
    const auto isCurrent = [guard, service, profile, generation, loadGeneration]() {
        return guard && service && !guard->m_isViewTearingDown && !guard->m_hasReportedStop &&
               guard->m_playbackGeneration == generation &&
               guard->m_switcherLoadGeneration == loadGeneration &&
               guard->m_core->serverManager()->activeProfile().id == profile.id &&
               guard->m_core->serverManager()->activeProfile().userId == profile.userId;
    };
    QPointer<QTimer> timeoutTimer(new QTimer(this));
    timeoutTimer->setSingleShot(true);
    connect(timeoutTimer.data(), &QTimer::timeout, this,
            [guard, isCurrent, promise, currentMediaId, loadGeneration]() {
                if (isCurrent()) {
                    ++guard->m_switcherLoadGeneration;
                    qWarning() << "[PlayerView] Media switcher load timed out"
                               << "| mediaId=" << currentMediaId
                               << "| request=" << loadGeneration
                               << "| timeoutMs=" << kMediaSwitcherTimeoutMs;
                    guard->setMediaSwitcherError(tr("Loading timed out. Please try again."));
                }
                if (!promise->future().isFinished()) promise->finish();
            });
    connect(timeoutTimer.data(), &QTimer::timeout, timeoutTimer.data(), &QObject::deleteLater);
    timeoutTimer->start(kMediaSwitcherTimeoutMs);
    QElapsedTimer loadTimer;
    loadTimer.start();
    const auto finishLoading = qScopeGuard([promise, timeoutTimer]() {
        if (timeoutTimer) {
            timeoutTimer->stop();
            timeoutTimer->deleteLater();
        }
        if (!promise->future().isFinished()) promise->finish();
    });

    qDebug() << "[PlayerView] Loading media switcher data"
             << "| mediaId=" << currentMediaId << "| generation=" << generation
             << "| request=" << loadGeneration;
    QString loadStage = QStringLiteral("detail");
    try {
        MediaItem currentItem = m_currentMediaItem;
        const bool missingCategories = !m_playbackHudToggles.isEmpty() &&
                                       currentItem.genres.isEmpty() && currentItem.tags.isEmpty();
        if (currentItem.id != currentMediaId || currentItem.type.isEmpty()) {
            currentItem = co_await service->getItemDetail(currentMediaId);
            if (!isCurrent()) co_return;
        } else if (missingCategories || currentItem.images.logoTag.isEmpty()) {
            try {
                const QStringList itemIds{currentMediaId};
                const auto items = co_await service->getItemsByIds(itemIds, QStringLiteral("Genres,Tags"));
                if (!isCurrent()) co_return;
                if (!items.isEmpty() && items.first().id == currentMediaId) {
                    if (missingCategories) {
                        currentItem.genres = items.first().genres;
                        currentItem.tags = items.first().tags;
                    }
                    if (currentItem.images.logoTag.isEmpty())
                        currentItem.images.logoTag = items.first().images.logoTag;
                }
            } catch (const std::exception &) {
                if (!isCurrent()) co_return;
                qDebug() << "[PlayerView] Optional playback metadata unavailable";
            }
        }
        if (currentItem.id != currentMediaId)
            throw std::runtime_error("Invalid current media detail");
        guard->m_currentMediaItem = currentItem;
        if (!currentItem.images.logoTag.isEmpty())
            guard->fetchPlaybackLogo(currentMediaId, currentItem.images.logoTag);
        if (!guard->m_playbackHudToggles.isEmpty() && currentItem.hasAnimationMetadata())
            guard->setPlaybackPluginAnimation(true);

        QList<MediaItem> parts = guard->m_playbackParts;
        MediaItem primary = currentItem;
        if (MediaPartUtils::indexOf(parts, currentMediaId) >= 0) {
            parts[MediaPartUtils::indexOf(parts, currentMediaId)] = currentItem;
            const int ownerIndex = MediaPartUtils::indexOf(parts, guard->m_partsOwnerId);
            if (ownerIndex >= 0) primary = parts.at(ownerIndex);
        } else {
            parts.clear();
            loadStage = QStringLiteral("chapters");
            const QString ownerId = service->additionalPartsOwnerId(currentMediaId);
            try {
                if (ownerId != currentMediaId) {
                    primary = co_await service->getItemDetail(ownerId);
                    if (!isCurrent()) co_return;
                    if (primary.id != ownerId)
                        throw std::runtime_error("Invalid primary video detail");
                }
                const QList<MediaItem> additionalParts = co_await service->getAdditionalParts(primary.id);
                if (!isCurrent()) co_return;
                parts = MediaPartUtils::sequence(primary, additionalParts);
                if (MediaPartUtils::indexOf(parts, currentMediaId) < 0) {
                    parts.clear();
                    if (primary.partCount > 1 || ownerId != currentMediaId)
                        throw std::runtime_error("Video parts do not contain the current media");
                }
            } catch (const std::exception &) {
                if (!isCurrent()) co_return;
                qWarning() << "[PlayerView] Video parts lookup failed"
                           << "| mediaId=" << currentMediaId << "| expectedParts=" << primary.partCount;
                
                if (primary.partCount > 1 || ownerId != currentMediaId) throw;
            }
        }
        if (!isCurrent()) co_return;

        if (!guard->m_playbackHudToggles.isEmpty() && !guard->m_playbackPluginAnimation) {
            if (primary.hasAnimationMetadata()) {
                guard->setPlaybackPluginAnimation(true);
            } else if (primary.type == QLatin1String("Episode") && !primary.seriesId.isEmpty()) {
                QCoro::connect(guard->resolvePlaybackPluginSeriesAnimation(primary.seriesId), guard.data(), []() {});
            }
        }

        guard->m_playbackParts = parts;
        guard->m_partsOwnerId = parts.isEmpty() ? QString() : primary.id;
        guard->m_partsServerId = profile.id;
        guard->m_partsUserId = profile.userId;
        guard->m_isSeriesMode = primary.type == QStringLiteral("Episode") && !primary.seriesId.isEmpty();
        guard->m_seriesId = guard->m_isSeriesMode ? primary.seriesId : QString();
        guard->m_seriesName = guard->m_isSeriesMode ? primary.seriesName : QString();
        if (!parts.isEmpty()) {
            guard->m_fullTitle = MediaPartUtils::displayTitle(parts, MediaPartUtils::indexOf(parts, currentMediaId));
            Q_EMIT guard->playbackTitleChanged(guard->m_fullTitle);
            guard->updateTitleElision();
        }
        guard->updateMediaSwitcherButton();
        if (guard->m_isSeriesMode) guard->requestIntroDBSegments();

        loadStage = QStringLiteral("resume");
        auto resumeTask = service->getResumeItems(30);
        QList<MediaItem> seasons;
        QHash<QString, QList<MediaItem>> episodesBySeason;
        if (guard->m_isSeriesMode) {
            try {
                loadStage = QStringLiteral("episodes");
                const QString seriesId = guard->m_seriesId;
                seasons = co_await service->getSeasons(seriesId);
                if (!isCurrent()) co_return;
                for (qsizetype first = 0; first < seasons.size(); first += kSeasonRequestBatchSize) {
                    const qsizetype end = qMin(seasons.size(), first + kSeasonRequestBatchSize);
                    std::vector<QCoro::Task<QList<MediaItem>>> requests;
                    requests.reserve(end - first);
                    
                    for (qsizetype i = first; i < end; ++i) {
                        requests.push_back(service->getEpisodes(seriesId, seasons.at(i).id));
                    }
                    for (qsizetype i = first; i < end; ++i) {
                        auto episodes = co_await requests.at(i - first);
                        if (!isCurrent()) co_return;
                        episodesBySeason.insert(seasons.at(i).id, std::move(episodes));
                    }
                }
            } catch (const std::exception &) {
                if (!isCurrent()) co_return;
                qWarning() << "[PlayerView] Episode list lookup failed"
                           << "| mediaId=" << currentMediaId;
                throw;
            }
        }

        QList<MediaItem> resumeItems;
        try {
            loadStage = QStringLiteral("resume");
            resumeItems = co_await resumeTask;
            if (!isCurrent()) co_return;
        } catch (const std::exception &) {
            if (!isCurrent()) co_return;
            qWarning() << "[PlayerView] Continue watching lookup failed"
                       << "| mediaId=" << currentMediaId;
            throw;
        }

        guard->m_switcherSeriesSeasons = seasons;
        guard->m_switcherSeasonEpisodes = episodesBySeason;
        guard->m_switcherResumeItems = resumeItems;
        guard->m_switcherCacheMediaId = currentMediaId;
        guard->m_switcherCacheReady = true;
        qInfo() << "[PlayerView] Media switcher data ready"
                << "| mediaId=" << currentMediaId << "| parts=" << parts.size()
                << "| currentPart=" << MediaPartUtils::indexOf(parts, currentMediaId) + 1
                << "| seasons=" << seasons.size() << "| resumeItems=" << resumeItems.size()
                << "| elapsedMs=" << loadTimer.elapsed();
        if (guard->m_mediaSwitchDrawer && guard->useHudMediaSwitcher()) {
            guard->syncHudMediaSwitcherContent();
            guard->m_mediaSwitchDrawer->prefetchInitialArtwork(currentMediaId);
        }
        if (guard->m_isRightSidebarVisible) guard->populateRightSidebarFromCache();
    } catch (const std::exception &) {
        if (!isCurrent()) co_return;
        qWarning() << "[PlayerView] Media switcher lookup failed" << "| mediaId=" << currentMediaId
                   << "| request=" << loadGeneration << "| stage=" << loadStage;
        guard->setMediaSwitcherError(tr("Unable to load media. Please check your connection and try again."));
    }
}

QCoro::Task<void> PlayerView::switchFromMediaSwitcher(QString mediaId, QString title,
                                                     long long startPositionTicks, bool automatic)
{
    QPointer<PlayerView> guard(this);
    if (mediaId.isEmpty() || m_isViewTearingDown || m_hasReportedStop)
    {
        co_return;
    }

    const quint64 request = ++m_switcherRequestGeneration;
    const quint64 generation = m_playbackGeneration;
    QPointer<MediaService> service(m_core->mediaService());
    const ServerProfile profile = m_core->serverManager()->activeProfile();
    const auto clearPending = qScopeGuard([guard, request]() {
        if (guard && guard->m_switcherRequestGeneration == request)
            guard->m_switcherPendingItemId.clear();
    });
    const auto isCurrent = [guard, service, request, generation, profile, automatic]() {
        return guard && service && !guard->m_isViewTearingDown && !guard->m_hasReportedStop &&
               guard->m_playbackGeneration == generation && guard->m_switcherRequestGeneration == request &&
               (!automatic || guard->m_isPlaybackFinished) &&
               guard->m_core->serverManager()->activeProfile().id == profile.id &&
               guard->m_core->serverManager()->activeProfile().userId == profile.userId;
    };
    if (mediaId == m_currentMediaId)
    {
        m_switcherPendingItemId.clear();
        hideRightSidebar();
        hideHudMediaSwitcher();
        closePlayerMenu();
        co_return;
    }

    m_switcherPendingItemId = mediaId;

    try
    {
        MediaItem detail = co_await service->getItemDetail(mediaId);

        if (!isCurrent())
        {
            co_return;
        }
        if (detail.id != mediaId)
        {
            m_switcherPendingItemId.clear();
            co_return;
        }

        if (detail.mediaSources.isEmpty())
        {
            PlaybackInfo playbackInfo = co_await service->getPlaybackInfo(detail.id);

            if (!isCurrent())
            {
                co_return;
            }
            if (m_switcherPendingItemId.isEmpty() || detail.id != m_switcherPendingItemId)
            {
                co_return;
            }

            detail.mediaSources = playbackInfo.mediaSources;
        }

        MediaSourceInfo selectedSource;
        QString mediaSourceId = detail.id;
        if (!detail.mediaSources.isEmpty())
        {
            int sourceIdx = MediaSourcePreferenceUtils::resolvePreferredMediaSourceIndex(
                detail.mediaSources,
                ConfigStore::instance()->get<QString>(ConfigKeys::PlayerPreferredVersion).trimmed(),
                MediaSourcePreferenceUtils::rememberedMediaSourceId(
                    m_core->serverManager() ? m_core->serverManager()->activeProfile().id : QString(),
                    detail.id));
            if (sourceIdx < 0 || sourceIdx >= detail.mediaSources.size())
            {
                sourceIdx = 0;
            }

            selectedSource = detail.mediaSources.at(sourceIdx);
            PlayerPreferenceUtils::applyRememberedOrPreferredStreamRules(
                selectedSource,
                m_core->serverManager() ? m_core->serverManager()->activeProfile().id : QString(),
                detail.id,
                ConfigStore::instance()->get<QString>(ConfigKeys::PlayerAudioLang, "auto"),
                ConfigStore::instance()->get<QString>(ConfigKeys::PlayerSubLang, "auto"));
            mediaSourceId = selectedSource.id;
        }

        QString streamUrl = selectedSource.id.isEmpty()
                                ? m_core->mediaService()->getStreamUrl(detail.id, mediaSourceId)
                                : m_core->mediaService()->getStreamUrl(detail.id, selectedSource);
        QString resolvedTitle = formatMediaSwitcherPlaybackTitle(detail);
        if (resolvedTitle.isEmpty())
        {
            resolvedTitle = title.trimmed();
        }

        qDebug().noquote() << "[PlayerView] Switching playback item"
                           << "| mediaId:" << detail.id << "| sourceId:" << mediaSourceId << "| title:" << resolvedTitle
                           << "| startTicks:" << startPositionTicks;

        hideRightSidebar();
        hideHudMediaSwitcher();
        closePlayerMenu();

        stopAndReport();
        m_toastLabel->setFullText(QString());
        m_toastLabel->hide();

        PlayerLaunchContext launchContext;
        launchContext.mediaItem = detail;
        launchContext.selectedSource = selectedSource;
        const QVariant sourceInfoVar = QVariant::fromValue(launchContext);

        const quint64 stoppedGeneration = m_playbackGeneration;
        QTimer::singleShot(250, this,
                           [this, id = detail.id, resolvedTitle, streamUrl, startTicks = startPositionTicks,
                            sourceInfoVar, stoppedGeneration, profile]() {
            if (m_isViewTearingDown || m_playbackGeneration != stoppedGeneration ||
                m_core->serverManager()->activeProfile().id != profile.id ||
                m_core->serverManager()->activeProfile().userId != profile.userId) return;
            playMedia(id, resolvedTitle, streamUrl, startTicks, sourceInfoVar);
        });

        m_switcherPendingItemId.clear();
    }
    catch (const std::exception &)
    {
        if (!isCurrent())
        {
            co_return;
        }
        qWarning() << "[PlayerView] Media switch failed" << "| mediaId=" << mediaId;
        showToast(tr("Unable to play this media."));
        m_switcherPendingItemId.clear();
    }
}

void PlayerView::setupRightSidebar()
{
    m_rightSidebar = new QWidget(this);
    m_rightSidebar->setObjectName("playerRightSidebar"); 
    m_glassBackdrop->attach(m_rightSidebar, 16);

    m_rightSidebar->setFixedWidth(220);
    m_rightSidebar->setGeometry(20000, 0, 220, 100);

    auto *shadow = new QGraphicsDropShadowEffect(this);
    shadow->setBlurRadius(35);
    shadow->setColor(QColor(0, 0, 0, 150));
    shadow->setOffset(-5, 0);
    m_rightSidebar->setGraphicsEffect(shadow);

    auto *layout = new QVBoxLayout(m_rightSidebar);
    layout->setContentsMargins(0, 15, 0, 15);
    layout->setSpacing(10);

    m_sidebarTitleLabel = new QLabel(tr("Continue Watching"), m_rightSidebar);
    m_sidebarTitleLabel->setObjectName("playerSidebarTitle"); 
    layout->addWidget(m_sidebarTitleLabel);

    m_resumeList = new QListWidget(m_rightSidebar);
    m_resumeList->setObjectName("playerResumeList"); 
    m_resumeList->setFocusPolicy(Qt::NoFocus);
    m_resumeList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_resumeList->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_resumeList->setTextElideMode(Qt::ElideRight);
    layout->addWidget(m_resumeList);

    connect(m_resumeList, &QListWidget::itemDoubleClicked, this,
            [this](QListWidgetItem *item) -> QCoro::Task<void>
            {
                if (!item || item->flags() == Qt::NoItemFlags)
                {
                    co_return;
                }

                if (item->data(Qt::UserRole + 3).toBool()) {
                    retryMediaSwitcherLoad();
                    co_return;
                }

                co_await switchFromMediaSwitcher(item->data(Qt::UserRole).toString(),
                                                 item->data(Qt::UserRole + 2).toString(),
                                                 item->data(Qt::UserRole + 1).toLongLong());
            });

    m_rightSidebarAnim = new QPropertyAnimation(m_rightSidebar, "pos", this);
    m_rightSidebarAnim->setDuration(350);
    m_rightSidebarAnim->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_rightSidebarAnim, &QPropertyAnimation::finished, this,
            [this]()
            {
                if (!m_rightSidebar || m_isRightSidebarVisible)
                {
                    return;
                }
                m_rightSidebar->hide();
            });

    m_rightSidebar->installEventFilter(this);
    m_rightSidebar->hide();
}

QCoro::Task<void> PlayerView::showRightSidebar()
{
    if (m_isViewTearingDown || useHudMediaSwitcher() || m_hasReportedStop)
    {
        co_return;
    }

    m_isRightSidebarVisible = true;
    const int sidebarY = m_topHUD->height();
    const QPoint hiddenPos(width() + 30, sidebarY);

    if (!m_rightSidebar || !m_rightSidebarAnim || !m_rightSidebarAnim->targetObject())
    {
        if (m_rightSidebar)
        {
            m_rightSidebar->move(width() - m_rightSidebar->width(), sidebarY);
            m_rightSidebar->show();
        }
    }
    else
    {
        if (m_rightSidebarAnim->state() == QAbstractAnimation::Running)
        {
            stopPropertyAnimationSafely(m_rightSidebarAnim);
        }
        if (!m_rightSidebar->isVisible())
        {
            m_rightSidebar->move(hiddenPos);
        }
        m_rightSidebar->show();
        m_rightSidebarAnim->setStartValue(m_rightSidebar->pos());
        m_rightSidebarAnim->setEndValue(QPoint(width() - m_rightSidebar->width(), sidebarY));
        m_rightSidebarAnim->start();
    }

    showControls();

    if (m_switcherCacheReady && m_switcherCacheMediaId == m_currentMediaId)
    {
        populateRightSidebarFromCache();
        co_return;
    }

    m_sidebarTitleLabel->setText(m_isSeriesMode ? (m_seriesName.isEmpty() ? tr("Episodes") : m_seriesName)
                                                : tr("Continue Watching"));
    if (!m_switcherLoadError.isEmpty()) {
        setMediaSwitcherError(m_switcherLoadError);
        co_return;
    }
    m_resumeList->clear();
    auto *loadingItem = new QListWidgetItem(tr("Loading..."));
    loadingItem->setFlags(Qt::NoItemFlags);
    m_resumeList->addItem(loadingItem);

    QPointer<PlayerView> guard(this);
    const quint64 generation = m_playbackGeneration;
    co_await ensureMediaSwitcherDataLoaded();
    if (!guard || guard->m_playbackGeneration != generation || guard->m_hasReportedStop ||
        !guard->m_switcherCacheReady || guard->m_switcherCacheMediaId != guard->m_currentMediaId)
    {
        co_return;
    }

    guard->populateRightSidebarFromCache();
}

void PlayerView::hideRightSidebar(bool immediate)
{
    immediate = immediate || m_isViewTearingDown;
    m_isRightSidebarVisible = false;
    if (!m_rightSidebar)
    {
        return;
    }

    const int sidebarY = m_topHUD ? m_topHUD->height() : 0;
    const QPoint hiddenPos(width() + 30, sidebarY);

    if (immediate || m_hasReportedStop || !m_rightSidebarAnim || !m_rightSidebarAnim->targetObject())
    {
        if (m_rightSidebarAnim)
        {
            stopPropertyAnimationSafely(m_rightSidebarAnim);
        }
        m_rightSidebar->move(hiddenPos);
        m_rightSidebar->hide();
        return;
    }

    if (!m_rightSidebar->isVisible())
    {
        m_rightSidebar->move(hiddenPos);
        return;
    }

    if (m_rightSidebarAnim->state() == QAbstractAnimation::Running)
    {
        stopPropertyAnimationSafely(m_rightSidebarAnim);
    }
    m_rightSidebarAnim->setStartValue(m_rightSidebar->pos());
    m_rightSidebarAnim->setEndValue(hiddenPos);
    m_rightSidebarAnim->start();
}



void PlayerView::stopAndReport()
{
    const auto profile = m_core ? m_core->serverManager()->activeProfile() : ServerProfile{};
    if (!m_currentMediaSourceInfo.liveStreamId.isEmpty() &&
        m_currentMediaSourceInfo.requiresClosing && profile.id == m_playbackProfileId &&
        profile.userId == m_playbackUserId) {
        const QString liveId = m_currentMediaSourceInfo.liveStreamId;
        m_currentMediaSourceInfo.liveStreamId.clear();
        auto closeLive = [](QPointer<MediaService> service, QString id) -> QCoro::Task<void> {
            try { if (service) co_await service->closeLiveStream(id); }
            catch (...) { qWarning() << "[PlayerView] Live stream close failed"; }
        };
        QCoro::connect(closeLive(m_core->mediaService(), liveId), m_core, []() {});
    }
    ++m_playbackGeneration;
    ++m_switcherRequestGeneration;
    m_switcherPendingItemId.clear();
    clearMediaSwitcherCache();
    
    if (m_hasReportedStop)
    {
        return;
    }
    const int partIndex = MediaPartUtils::indexOf(m_playbackParts, m_currentMediaId);
    if (partIndex >= 0) {
        auto &data = m_playbackParts[partIndex].userData;
        data.playbackPositionTicks = m_isPlaybackFinished ? 0 : static_cast<long long>(m_currentPosition * 10000000.0);
        data.played = m_isPlaybackFinished;
    }
    if (m_fileLoaded && !m_openingStream && playbackSourceKind() == MpvWidget::SourceKind::VideoOnDemand &&
        profile.id == m_playbackProfileId && profile.userId == m_playbackUserId &&
        m_currentMediaItem.id == m_currentMediaId && m_currentMediaItem.mediaSources.size() == 1 &&
        m_currentMediaItem.mediaSources.first().id == m_currentMediaSourceId)
        PlaybackManager::instance()->rememberPlayedSource(m_currentMediaItem);
    m_hasReportedStop = true;
    m_videoResize.setVideoSize({});
    m_openingStream = false;
    m_isBuffering = false;
    m_isSeeking = false;
    updatePowerInhibition();
    m_longPressHandler->setTeardown(true);
    stopTransientUiAnimations(m_isViewTearingDown);

    
    if (m_reportTimer)
        m_reportTimer->stop();
    if (m_mousePollTimer)
        m_mousePollTimer->stop();
    m_longPressHandler->stopKeyLongPress(false);
    m_longPressHandler->stopMouseEdgeLongPress();
    if (m_bufferTimer)
        m_bufferTimer->stop();
    if (m_hideTimer)
        m_hideTimer->stop();
    if (m_osdLayer)
        m_osdLayer->forceHide();
    if (m_toastTimer)
        m_toastTimer->stop();
    if (m_toastLabel)
    {
        m_toastLabel->setFullText(QString());
        m_toastLabel->hide();
    }
    if (m_singleClickTimer)
        m_singleClickTimer->stop();

    hideRightSidebar(true);
    hideHudMediaSwitcher();
    closePlayerMenu();
    closeActivePlayerDialog();

    if (m_deferredMappedStartTicks < 0 && !m_currentMediaId.isEmpty() && m_core && m_core->mediaService())
    {
        long long currentTicks = static_cast<long long>(m_currentPosition * 10000000.0);

        auto *service = m_core->mediaService();
        QString mediaId = m_currentMediaId;
        QString sourceId = m_currentMediaSourceId;
        
        QString sessionId = m_currentPlaySessionId;
        m_currentPlaySessionId.clear(); 

        
        
        auto taskRoutine = [](QPointer<MediaService> s, QString mId, QString sId, long long ticks,
                              QString sessId) -> QCoro::Task<void>
        {
            try
            {
                if (s) co_await s->reportPlaybackProgress(mId, sId, ticks, true, sessId);
            }
            catch (const std::exception &e)
            {
                qDebug() << "Progress sync failed (ignored):" << e.what();
            }
            try
            {
                if (s) co_await s->reportPlaybackStopped(mId, sId, ticks, sessId);
            }
            catch (const std::exception &e)
            {
                qDebug() << "Stop sync failed:" << e.what();
            }
        };

        
        
        QCoro::connect(taskRoutine(QPointer<MediaService>(service), mediaId,
                                  sourceId, currentTicks, sessionId), m_core, []() {});
    }

    if (m_mpvWidget)
    {
        if (m_danmakuController)
        {
            m_danmakuController->clearPlaybackContext();
        }
        
        disconnect(m_mpvWidget, &MpvWidget::positionChanged, this, &PlayerView::onPositionChanged);
        m_mpvWidget->stop();
    }
}

void PlayerView::beginViewTeardown()
{
    if (m_isViewTearingDown)
    {
        return;
    }

    m_isViewTearingDown = true;
    m_videoResize.setVideoSize({});
    if (m_cardIntent) PlaybackManager::instance()->abandonEmbeddedCard(m_cardIntent);
    cancelPlaybackEffect();
    for (const auto &session : std::as_const(m_playbackPlugins)) {
        if (session) session->setSource({});
    }
    updatePowerInhibition();
    setPlayerChromeVisible(false);
    qDebug() << "[PlayerView] Begin teardown: stop timers, disconnect late signals, detach animations";

    if (m_reportTimer)
        m_reportTimer->stop();
    if (m_mousePollTimer)
        m_mousePollTimer->stop();
    if (m_bufferTimer)
        m_bufferTimer->stop();
    if (m_hideTimer)
        m_hideTimer->stop();
    if (m_toastTimer)
        m_toastTimer->stop();
    if (m_singleClickTimer)
        m_singleClickTimer->stop();

    if (m_longPressHandler)
    {
        m_longPressHandler->setTeardown(true);
        m_longPressHandler->stopKeyLongPress(false);
        m_longPressHandler->stopMouseEdgeLongPress();
    }

    disconnect(ConfigStore::instance(), nullptr, this, nullptr);
    if (m_danmakuController)
    {
        disconnect(m_danmakuController, nullptr, this, nullptr);
    }
    if (m_mpvWidget)
    {
        disconnect(m_mpvWidget, nullptr, this, nullptr);
        if (m_mpvWidget->controller())
        {
            disconnect(m_mpvWidget->controller(), nullptr, this, nullptr);
        }
    }

    stopTransientUiAnimations(true);
    detachFadeGroupTargets(m_fadeGroup);
    detachPropertyAnimationTarget(m_rightSidebarAnim);

    m_isRightSidebarVisible = false;
    if (m_mediaSwitchDrawer)
    {
        m_mediaSwitchDrawer->hide();
    }
    if (m_topHUD)
    {
        m_topHUD->hide();
    }
    if (m_bottomHUD)
    {
        m_bottomHUD->hide();
    }
    if (m_rightTrigger)
    {
        m_rightTrigger->hide();
    }
    if (m_rightSidebar)
    {
        m_rightSidebar->hide();
    }
    if (m_logoLabel)
    {
        m_logoLabel->hide();
    }
    if (m_networkSpeedLabel)
    {
        m_networkSpeedLabel->hide();
    }
    if (m_statisticsOverlay)
    {
        m_statisticsOverlay->hide();
    }
    if (m_toastLabel)
    {
        m_toastLabel->setFullText(QString());
        m_toastLabel->hide();
    }
    closePlayerMenu();
    closeActivePlayerDialog();

    setCursorHidden(false);
}

void PlayerView::keyPressEvent(QKeyEvent *event)
{
    if (m_isViewTearingDown)
    {
        event->ignore();
        return;
    }

    bool isHudVisible = (m_topOpacity->opacity() > 0.0);

    if (event->key() == Qt::Key_Escape)
    {
        if (m_activePopup) {
            closePlayerMenu();
            event->accept();
            return;
        }
        if (window()->isFullScreen())
        {
            window()->showNormal();
        }
        showControls();
        event->accept();
    }
    else if (event->key() == Qt::Key_Space)
    {
        if (!event->isAutoRepeat())
        {
            togglePlayPause();
        }
        showControls();
        event->accept();
    }
    else if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter || event->key() == Qt::Key_F11)
    {
        if (!event->isAutoRepeat())
        {
            toggleFullscreenWindow();
        }
        showControls();
        event->accept();
    }
    else if (event->key() == Qt::Key_Left)
    {
        if (!event->isAutoRepeat())
        {
            m_longPressHandler->startKeyLongPress(-1, !isHudVisible);
        }
        event->accept();
    }
    else if (event->key() == Qt::Key_Right)
    {
        if (!event->isAutoRepeat())
        {
            m_longPressHandler->startKeyLongPress(1, !isHudVisible);
        }
        event->accept();
    }
    else if (event->key() == Qt::Key_Up)
    {
        changeVolume(5, !isHudVisible);
        event->accept();
    }
    else if (event->key() == Qt::Key_Down)
    {
        changeVolume(-5, !isHudVisible);
        event->accept();
    }
    else if (event->key() == Qt::Key_PageUp)
    {
        if (!event->isAutoRepeat() && m_prevMediaBtn)
        {
            m_prevMediaBtn->click();
        }
        event->accept();
    }
    else if (event->key() == Qt::Key_PageDown)
    {
        if (!event->isAutoRepeat() && m_nextMediaBtn)
        {
            m_nextMediaBtn->click();
        }
        event->accept();
    }
    else
    {
        showControls();
        BaseView::keyPressEvent(event);
    }
}

void PlayerView::keyReleaseEvent(QKeyEvent *event)
{
    if (m_isViewTearingDown)
    {
        event->ignore();
        return;
    }

    if (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right)
    {
        if (!event->isAutoRepeat())
        {
            m_longPressHandler->stopKeyLongPress();
        }
        event->accept();
    }
    else
    {
        BaseView::keyReleaseEvent(event);
    }
}


void PlayerView::setEffectivePlaybackSpeed(double speed)
{
    if (!m_mpvWidget || !m_mpvWidget->controller())
    {
        return;
    }

    m_currentSpeed = speed;
    m_mpvWidget->controller()->setProperty("speed", speed);
    if (m_speedBtn)
    {
        m_speedBtn->setText(PlayerLongPressHandler::formatSpeedText(speed));
    }
}

void PlayerView::stopTransientUiAnimations(bool immediate)
{
    if (m_previewController) m_previewController->setSource(QString(), QVariantMap());
    if (m_seekHoverIndicator)
    {
        m_seekHoverIndicator->hide();
    }
    if (m_longPressHandler)
    {
        m_longPressHandler->stopAllAnimations();
    }

    if (m_loadingOverlay)
    {
        if (immediate || m_hasReportedStop)
        {
            m_loadingOverlay->forceStop();
        }
        else
        {
            m_loadingOverlay->stop();
        }
    }
    if (m_rightSidebarAnim)
    {
        stopPropertyAnimationSafely(m_rightSidebarAnim);
    }
    if (m_osdLayer)
    {
        m_osdLayer->stopAnimations();
    }
    if (m_fadeGroup)
    {
        stopFadeGroupSafely(m_fadeGroup);
    }
}

void PlayerView::updateHudDensity()
{
    const bool compact = width() < 1040;
    if (m_compactHud != compact) {
        m_compactHud = compact;
        qDebug() << "[PlayerView] Compact controls" << compact << "viewport" << size();
        m_bottomHUD->layout()->setContentsMargins(compact ? QMargins(12, 4, 12, 8) : QMargins(32, 10, 32, 16));
        m_speedBtn->setFixedSize(48, compact ? 32 : 40);
        m_qualityBtn->setFixedHeight(compact ? 32 : 40);
        m_volumeSlider->setFixedWidth(compact ? 56 : 80);
    }
    const bool narrow = width() < 780;
    const int spacing = narrow ? 1 : compact ? 2 : 8;
    if (m_transportLayout->spacing() != spacing) {
        m_transportLayout->setSpacing(spacing);
        m_actionLayout->setSpacing(spacing);
    }
    m_volumeSlider->setVisible(!narrow);
    for (auto *button : m_hudIconButtons) {
        const int icon = (compact ? 20 : 24) + (button == m_playPauseBtn ? 4 : 0);
        const int side = icon + (narrow ? 8 : compact ? 12 : 16);
        if (button->minimumWidth() == side && button->maximumWidth() == side &&
            button->minimumHeight() == side && button->maximumHeight() == side &&
            button->iconSize().width() == icon)
            continue;
        button->setIconSize(QSize(icon, icon));
        button->setFixedSize(side, side);
    }
}

void PlayerView::updateToastPlacement(bool aboveProgress)
{
    if (!m_toastLabel || !m_toastSlotLayout || !m_bottomControlsLayout)
        return;
    if (m_toastAboveProgress == aboveProgress)
        return;

    const bool wasVisible = !m_toastLabel->isHidden();
    m_toastAboveProgress = aboveProgress;


    if (aboveProgress) {
        m_toastSlotLayout->removeWidget(m_toastLabel);
        m_bottomControlsLayout->insertWidget(0, m_toastLabel);
    } else {
        m_bottomControlsLayout->removeWidget(m_toastLabel);
        m_toastSlotLayout->addWidget(m_toastLabel);
    }
    if (wasVisible)
        m_toastLabel->show();
    qDebug() << "[PlayerView] Toast placement changed"
             << "| aboveProgress=" << aboveProgress
             << "| compact=" << m_compactHud
             << "| viewport=" << size();
}

void PlayerView::updateTimeLabelWidths()
{
    if (!m_currentTimeLabel || !m_totalTimeLabel)
        return;

    m_currentTimeLabel->ensurePolished();
    const bool hasHours = m_totalDuration >= 3600.0;
    const QString sample = hasHours ? QStringLiteral("88:88:88") : QStringLiteral("88:88");
    const QFontMetrics fm(m_currentTimeLabel->font());
    const int labelWidth = qMax(fm.horizontalAdvance(sample),
                                qMax(fm.horizontalAdvance(m_currentTimeLabel->text()),
                                     fm.horizontalAdvance(m_totalTimeLabel->text()))) + 4;
    if (m_currentTimeLabel->minimumWidth() != labelWidth || m_currentTimeLabel->maximumWidth() != labelWidth)
        m_currentTimeLabel->setFixedWidth(labelWidth);
    if (m_totalTimeLabel->minimumWidth() != labelWidth || m_totalTimeLabel->maximumWidth() != labelWidth)
        m_totalTimeLabel->setFixedWidth(labelWidth);
}

void PlayerView::updateDanmakuInsets()
{
    if (!m_nativeDanmakuOverlay || !m_topHUD || !m_bottomHUD || !m_mediaSwitchScroll) return;
    const bool drawer = !m_mediaSwitchScroll->isHidden();
    const bool reserve = m_playerChromeVisible && (m_compactHud || drawer);
    int top = m_topHUD->height();
    if (!m_logoLabel->isHidden()) top = qMax(top, m_logoLabel->geometry().bottom() + 1);
    if (!m_networkSpeedLabel->isHidden()) top = qMax(top, m_networkSpeedLabel->geometry().bottom() + 1);
    m_nativeDanmakuOverlay->setHudInsets(reserve ? top : 0, reserve ? m_bottomHUD->height() : 0);
}

void PlayerView::updateOverlayLayout()
{
    if (m_isViewTearingDown)
    {
        return;
    }

    if (!m_mpvWidget || !m_topHUD || !m_bottomHUD || !m_mediaSwitchScroll || !m_controlGroups)
    {
        return;
    }

    
    
    
    m_bottomHUD->ensurePolished();
    if (m_progressSlider) m_progressSlider->ensurePolished();
    updateHudDensity();
    updateTimeLabelWidths();
    QLayout *bottomLayout = m_bottomHUD->layout();
    const QMargins margins = bottomLayout->contentsMargins() + m_bottomHUD->contentsMargins();
    const bool drawerVisible = m_mediaSwitchDrawer && !m_mediaSwitchDrawer->isHidden() && useHudMediaSwitcher();
    const int drawerWidth = qMax(1, width() - margins.left() - margins.right());
    
    const int required = m_transportLayout->minimumSize().width() + m_actionLayout->minimumSize().width()
                         + m_controlGroups->spacing() * 2;
    const auto direction = drawerWidth < required ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight;
    if (m_controlGroups->direction() != direction) {
        m_controlGroups->setDirection(direction);
        qDebug() << "[PlayerView] Control groups direction changed"
                 << "| wrapped=" << (direction == QBoxLayout::TopToBottom)
                 << "| drawerWidth=" << drawerWidth
                 << "| required=" << required
                 << "| viewport=" << size();
    }
    const bool showToastSlot = (direction == QBoxLayout::LeftToRight);
    if (m_toastSlot && m_toastSlot->isHidden() == showToastSlot)
        m_toastSlot->setVisible(showToastSlot);
    updateToastPlacement(m_compactHud || !showToastSlot);
    const int drawerHeight = drawerVisible ? m_mediaSwitchDrawer->preferredDrawerHeight(drawerWidth) : 0;
    const bool drawerHeightChanged = drawerVisible && m_mediaSwitchDrawer->minimumHeight() != drawerHeight;
    if (drawerHeightChanged) m_mediaSwitchDrawer->setFixedHeight(drawerHeight);
    if (m_mediaSwitchDrawer && !drawerVisible) m_mediaSwitchDrawer->hide();
    const int controlsHeight = m_bottomControlsLayout
                                   ? qMax(m_bottomControlsLayout->minimumSize().height(),
                                          m_bottomControlsLayout->sizeHint().height())
                                   : 0;
    const int baseHeight = qMax(m_compactHud ? 84 : m_bottomHudBaseHeight,
                                controlsHeight + margins.top() + margins.bottom());
    
    const int drawerSpace = qMax(0, height() - m_topHUD->height() - baseHeight - bottomLayout->spacing());
    const int visibleHeight = qMin(drawerHeight, qMin(drawerSpace, height() / 2));
    if (drawerVisible && m_mediaSwitchScroll->minimumHeight() != visibleHeight)
        m_mediaSwitchScroll->setFixedHeight(visibleHeight);
    m_mediaSwitchScroll->setVisible(drawerVisible);
    const int targetBottomHudHeight = baseHeight +
                                     (visibleHeight > 0 ? visibleHeight + bottomLayout->spacing() : 0);

    m_mpvWidget->setGeometry(0, 0, width(), height());
    if (m_playbackEffectTransition) m_playbackEffectTransition->setGeometry(m_mpvWidget->geometry());
    m_loadingOverlay->setGeometry(0, 0, width(), height());
    m_topHUD->setGeometry(0, 0, width(), m_topHUD->height());
    m_bottomHUD->setFixedHeight(targetBottomHudHeight);
    m_bottomHUD->setGeometry(0, height() - m_bottomHUD->height(), width(), m_bottomHUD->height());
    bottomLayout->activate();

    if (drawerVisible)
    {
        m_mediaSwitchDrawer->layout()->activate();
        if (drawerHeightChanged)
        {
            qDebug() << "[PlayerView] Media switcher layout"
                     << "| viewport=" << size() << "| compact=" << m_compactHud
                     << "| wrapped=" << (direction == QBoxLayout::TopToBottom)
                     << "| drawerSize=" << m_mediaSwitchDrawer->size()
                     << "| visibleHeight=" << visibleHeight << "| hudHeight=" << m_bottomHUD->height();
        }
    }

    const bool showDetails = !drawerVisible || (!m_compactHud && m_bottomHUD->y() >= m_topHUD->height() + 80);
    if (m_logoLabel)
    {
        m_logoLabel->setVisible(showDetails && !m_logoLabel->pixmap().isNull());
        m_logoLabel->move(24, m_topHUD->height());
    }

    if (m_networkSpeedLabel)
    {
        m_networkSpeedLabel->setVisible(showDetails && m_showNetworkSpeed);
        m_networkSpeedLabel->setGeometry(width() - 210, m_topHUD->height(), 200, 30);
    }
    updateDanmakuInsets();

    if (m_statisticsOverlay)
    {
        int statisticsY = m_topHUD->height() + 10;
        if (m_logoLabel && m_logoLabel->isVisible())
        {
            statisticsY = qMax(statisticsY, m_logoLabel->y() + m_logoLabel->height() + 8);
        }

        const int statisticsWidth = qMax(280, qMin(width() - 24, 620));
        m_statisticsOverlay->setFixedWidth(statisticsWidth);
        m_statisticsOverlay->setFixedHeight(m_statisticsOverlay->sizeHint().height());
        m_statisticsOverlay->move(12, statisticsY);
    }

    const int sidebarY = m_topHUD->height();
    const int sidebarH = qMax(0, height() - m_topHUD->height() - m_bottomHUD->height());

    m_rightTrigger->setGeometry(width() - 15, sidebarY, 15, sidebarH);

    if (!m_isRightSidebarVisible)
    {
        m_rightSidebar->setGeometry(width() + 30, sidebarY, m_rightSidebar->width(), sidebarH);
    }
    else
    {
        m_rightSidebar->setGeometry(width() - m_rightSidebar->width(), sidebarY, m_rightSidebar->width(), sidebarH);
    }

    if (m_osdLayer)
    {
        m_osdLayer->updateGeometry(width(), height());
    }

    if (m_longPressHandler)
    {
        m_longPressHandler->updateGeometry(width(), height(), m_topHUD ? m_topHUD->height() : 0);
    }

    if (m_seekHoverIndicator && m_seekHoverIndicator->isVisible())
    {
        m_progressSlider->refreshHoverPosition();
    }

    if (m_activePopup && m_menuAnchor) {
        m_bottomHUD->layout()->activate();
        m_activePopup->placeAbove(m_menuAnchor, m_topHUD ? m_topHUD->height() : 0);
        m_activePopup->raise();
    }

    updateTitleElision();
}

void PlayerView::resizeEvent(QResizeEvent *event)
{
    BaseView::resizeEvent(event);

    if (m_isViewTearingDown)
    {
        return;
    }

    
    
    
    
    QTimer::singleShot(0, this, &PlayerView::syncWindowControlIcons);
    updateOverlayLayout();
}

void PlayerView::syncWindowControlIcons()
{
    if (m_isViewTearingDown)
    {
        return;
    }

    QWidget *hostWindow = window();
    if (m_observedPlayerWindow != hostWindow)
    {
        if (m_observedPlayerWindow && m_observedPlayerWindow != this)
        {
            m_observedPlayerWindow->removeEventFilter(this);
        }
        m_observedPlayerWindow = hostWindow;
        if (hostWindow && hostWindow != this)
        {
            hostWindow->installEventFilter(this);
        }
    }
    if (!hostWindow)
    {
        return;
    }

    if (!m_windowPrefs.mode.isEmpty() && !m_hasReportedStop && hostWindow->isVisible() && !hostWindow->isMinimized()) {
        if (m_pendingPlacement.geometry.isValid()) {
            const auto placement = m_pendingPlacement;
            m_pendingPlacement = {};
            WindowUtils::applyPlacement(hostWindow, placement);
        }
        syncFullscreenScale();
        if (!m_pendingVideoSize.isEmpty())
            adjustWindowToVideo(m_pendingVideoSize);
    }
    m_videoResize.syncWindow();
    const bool isMaximized = hostWindow->isMaximized();
    const bool isFullscreen = hostWindow->isFullScreen();
    if (m_maxBtn && (!m_maxBtn->property("isMax").isValid() ||
                     m_maxBtn->property("isMax").toBool() != isMaximized))
    {
        m_maxBtn->setIcon(QIcon(isMaximized ? ":/svg/player/restore.svg" : ":/svg/player/max.svg"));
        m_maxBtn->setToolTip(isMaximized ? tr("Restore") : tr("Maximize"));
        m_maxBtn->setProperty("isMax", isMaximized);
        qDebug() << "[PlayerView] Maximize control updated | maximized:" << isMaximized;
    }
    if (m_fullscreenBtn && (!m_fullscreenBtn->property("isFullscreen").isValid() ||
                            m_fullscreenBtn->property("isFullscreen").toBool() != isFullscreen))
    {
        m_fullscreenBtn->setIcon(QIcon(isFullscreen ? ":/svg/player/fullscreen-exit.svg"
                                                  : ":/svg/player/fullscreen.svg"));
        m_fullscreenBtn->setToolTip(isFullscreen ? tr("Exit Fullscreen") : tr("Fullscreen"));
        m_fullscreenBtn->setProperty("isFullscreen", isFullscreen);
        qDebug() << "[PlayerView] Fullscreen control updated | fullscreen:" << isFullscreen;
    }
}


void PlayerView::updateTitleElision()
{
    if (m_fullTitle.isEmpty() || !m_titleLabel)
    {
        return;
    }

    int safeWidth = m_titleLabel->contentsRect().width();
    if (safeWidth <= 0)
    {
        safeWidth = this->width() - 320;
    }
    if (safeWidth < 50)
    {
        safeWidth = 50;
    }

    
    QFontMetrics fm(m_titleLabel->font());
    QString elided = fm.elidedText(m_fullTitle, Qt::ElideRight, safeWidth);

    m_titleLabel->setText(elided);
    m_titleLabel->setToolTip(m_fullTitle); 
}

bool PlayerView::eventFilter(QObject *watched, QEvent *event)
{
    if (m_isViewTearingDown)
    {
        return BaseView::eventFilter(watched, event);
    }

    if (watched == m_progressSlider && (event->type() == QEvent::Move || event->type() == QEvent::Resize)) {
        if (m_bottomHUD && m_bottomHUD->isVisible() && m_progressSlider) {
            const int bottomOffset = height() - (m_bottomHUD->y() + m_progressSlider->y() + m_progressSlider->height());
            const int sliderHeight = m_progressSlider->height();
            if (m_lastSliderCheckViewport == size() &&
                (m_lastSliderBottomOffset != bottomOffset || m_lastSliderHeight != sliderHeight)) {
                qDebug() << "[PlayerView] Progress slider vertical geometry changed"
                         << "| viewport=" << size()
                         << "| sliderGeo=" << m_progressSlider->geometry()
                         << "| bottomHudGeo=" << m_bottomHUD->geometry()
                         << "| bottomOffset=" << m_lastSliderBottomOffset << "->" << bottomOffset
                         << "| sliderHeight=" << m_lastSliderHeight << "->" << sliderHeight
                         << "| sliderDown=" << m_progressSlider->isSliderDown()
                         << "| compact=" << m_compactHud
                         << "| toastVisible=" << (m_toastLabel && m_toastLabel->isVisible())
                         << "| recognitionVisible=" << (m_recognitionStatus && m_recognitionStatus->isVisible())
                         << "| drawerVisible=" << (m_mediaSwitchScroll && m_mediaSwitchScroll->isVisible());
            }
            m_lastSliderCheckViewport = size();
            m_lastSliderBottomOffset = bottomOffset;
            m_lastSliderHeight = sliderHeight;
        }
    }

    if (watched == m_aiSubtitles && m_recognitionStatus && event->type() == QEvent::DynamicPropertyChange) {
        const auto name = static_cast<QDynamicPropertyChangeEvent *>(event)->propertyName();
        if (name == QEmbyAiSubtitles::RecognitionStatus || name == QEmbyAiSubtitles::RecognitionSpectrum) {
            if (name == QEmbyAiSubtitles::RecognitionStatus) {
                const QString status = watched->property(QEmbyAiSubtitles::RecognitionStatus).toString();
                m_recognitionStatus->setText(status);
                m_recognitionStatus->setToolTip(status);
                m_recognitionStatus->setAccessibleName(status);
                const bool visible = !status.isEmpty();
                const bool changed = (m_recognitionStatus->isHidden() == visible);
                m_recognitionStatus->setVisible(visible);
                if (changed) updateOverlayLayout();
            } else {
                m_recognitionStatus->setSpectrum(watched->property(QEmbyAiSubtitles::RecognitionSpectrum).toString());
            }
        }
    }
    if (watched == m_aiSubtitles && m_progressSlider && event->type() == QEvent::DynamicPropertyChange &&
        static_cast<QDynamicPropertyChangeEvent *>(event)->propertyName() == QEmbyAiSubtitles::RecognitionRanges) {
        m_progressSlider->setRecognitionRanges(watched->property(QEmbyAiSubtitles::RecognitionRanges).value<QList<QPointF>>());
    }

    
    
    if (watched == this && event->type() == QEvent::Hide)
        m_videoResize.syncWindow();
    if ((watched == m_observedPlayerWindow && event->type() == QEvent::WindowStateChange) ||
        (watched == this && (event->type() == QEvent::Show || event->type() == QEvent::ParentChange)))
    {
        if (watched == this && event->type() == QEvent::Show && testAttribute(Qt::WA_NativeWindow))
        {
            const auto *host = window()->windowHandle();
            const auto *child = windowHandle();
            qInfo() << "[PlayerView] Native player shown | hostSurface:"
                    << (host ? static_cast<int>(host->surfaceType()) : -1)
                    << "| playerSurface:" << (child ? static_cast<int>(child->surfaceType()) : -1);
        }
        QTimer::singleShot(0, this, &PlayerView::syncWindowControlIcons);
    }

    if (watched == m_mpvWidget || watched == this || watched == m_topHUD || watched == m_titleLabel ||
        watched == m_bottomHUD)
    {
        
        
        if (m_activePlayerDialog && m_activePlayerDialog->isVisible())
        {
            const auto type = event->type();
            if (type == QEvent::MouseButtonPress || type == QEvent::MouseButtonRelease ||
                type == QEvent::MouseButtonDblClick || type == QEvent::MouseMove || type == QEvent::Wheel)
            {
                return true;
            }
        }

        if (event->type() == QEvent::MouseButtonPress)
        {
            auto *me = static_cast<QMouseEvent *>(event);
            const QPoint clickPos = this->mapFromGlobal(me->globalPosition().toPoint());
            const bool isOnHud = m_topHUD->geometry().contains(clickPos) || m_bottomHUD->geometry().contains(clickPos);

            
            
            
            if (me->button() == Qt::BackButton || me->button() == Qt::XButton1)
            {
                onBackClicked();
                return true; 
            }

            
            if (m_activePopup)
            {
                if (!m_activePopup->geometry().contains(clickPos))
                {
                    if (me->button() == Qt::LeftButton) {
                        m_didDrag = true; 
                        m_singleClickTimer->stop();
                    }
                    closePlayerMenu();
                    return true;
                }
            }

            showControls();
            if (me->button() == Qt::LeftButton && watched != m_bottomHUD)
            {
                m_singleClickTimer->stop();

                if (!isOnHud)
                {
                    m_longPressHandler->startMouseEdgeLongPress(clickPos.x() < width() / 2 ? -1 : 1);
                }

                
                m_dragPos = me->globalPosition().toPoint();
                m_didDrag = false; 
            }
        }
        else if (event->type() == QEvent::MouseMove)
        {
            auto *me = static_cast<QMouseEvent *>(event);
            m_lastMousePos = me->globalPosition().toPoint();
            handlePointerActivity(m_lastMousePos);
            const QPoint localPos = this->mapFromGlobal(me->globalPosition().toPoint());
            const bool isOnHud = m_topHUD->geometry().contains(localPos) || m_bottomHUD->geometry().contains(localPos);
            const bool movedEnough =
                (me->globalPosition().toPoint() - m_dragPos).manhattanLength() > QApplication::startDragDistance();

            if (m_longPressHandler->mouseEdgeLongPressDirection() != 0 && (movedEnough || isOnHud))
            {
                m_longPressHandler->stopMouseEdgeLongPress();
            }

            if ((me->buttons() & Qt::LeftButton) && watched != m_bottomHUD)
            {

                
                if (!window()->isFullScreen())
                {
                    
                    if (movedEnough && !m_didDrag)
                    {
                        m_didDrag = true; 
                        if (window() && window()->windowHandle())
                        {
                            
                            window()->windowHandle()->startSystemMove();
                        }
                    }
                }
                return true;
            }
        }
        else if (event->type() == QEvent::MouseButtonRelease)
        {
            auto *me = static_cast<QMouseEvent *>(event);
            const bool consumedByMouseEdge =
                me->button() == Qt::LeftButton && m_longPressHandler->stopMouseEdgeLongPress();
            if (consumedByMouseEdge)
            {
                m_singleClickTimer->stop();
                m_didDrag = true;
                return true;
            }

            
            QPoint clickPos = this->mapFromGlobal(me->globalPosition().toPoint());
            bool isOnHud = m_topHUD->geometry().contains(clickPos) || m_bottomHUD->geometry().contains(clickPos);
            if (me->button() == Qt::LeftButton && !isOnHud && !m_didDrag &&
                ConfigStore::instance()->get<bool>(ConfigKeys::PlayerClickToPause, true))
            {
                m_singleClickTimer->start(); 
            }
        }
        else if (event->type() == QEvent::MouseButtonDblClick)
        {
            auto *me = static_cast<QMouseEvent *>(event);
            if (me->button() == Qt::LeftButton)
            {
                m_longPressHandler->stopMouseEdgeLongPress();
            }
            QPoint clickPos = this->mapFromGlobal(me->globalPosition().toPoint());
            bool isOnHud = m_topHUD->geometry().contains(clickPos) || m_bottomHUD->geometry().contains(clickPos);
            if (me->button() == Qt::LeftButton && !isOnHud)
            {
                m_singleClickTimer->stop(); 
                m_didDrag = true;           
                toggleFullscreenWindow();
                return true;
            }
        }
    }

    
    if (watched == m_rightTrigger && event->type() == QEvent::Enter)
    {
        showRightSidebar();
        return true;
    }
    
    if (watched == m_rightSidebar && event->type() == QEvent::Leave)
    {
        QPoint globalPos = QCursor::pos();
        QPoint localPos = m_rightSidebar->mapFromGlobal(globalPos);
        if (!m_rightSidebar->rect().contains(localPos))
        {
            hideRightSidebar();
        }
        return false;
    }

    if (event->type() == QEvent::Wheel)
    {
        
        if (m_activePlayerDialog && m_activePlayerDialog->isVisible())
        {
            return true;
        }
        if (watched == m_volumeBtn || watched == m_volumeSlider || watched == m_bottomHUD || watched == m_mpvWidget ||
            watched == this)
        {
            showControls();
            auto *we = static_cast<QWheelEvent *>(event);
            changeVolume(we->angleDelta().y() > 0 ? 5 : -5);
            return true;
        }
    }

    return BaseView::eventFilter(watched, event);
}

void PlayerView::handlePointerActivity(const QPoint &globalPos)
{
    if (m_isViewTearingDown || m_hasReportedStop)
    {
        return;
    }

    const QPoint localPos = mapFromGlobal(globalPos);
    if (!rect().contains(localPos))
    {
        return;
    }

    setCursorHidden(false);

    if (m_osdLayer && m_osdLayer->isVisible())
    {
        m_osdLayer->forceHide();
    }

    m_hideTimer->start(kHudAutoHideDelayMs);

    if (areControlsFullyVisible())
    {
        return;
    }

    showControls();
}

void PlayerView::setCursorHidden(bool hidden)
{
    const auto targetShape = hidden ? Qt::BlankCursor : Qt::ArrowCursor;

    if (cursor().shape() != targetShape)
    {
        setCursor(targetShape);
    }

    if (m_mpvWidget && m_mpvWidget->cursor().shape() != targetShape)
    {
        m_mpvWidget->setCursor(targetShape);
    }
}

void PlayerView::setPlayerChromeVisible(bool visible)
{
    if (!visible && m_previewController) m_previewController->cancel();
    if (!visible && m_seekHoverIndicator) m_seekHoverIndicator->hide();
    if (m_playerChromeVisible == visible)
    {
        return;
    }

    m_playerChromeVisible = visible;
    updateDanmakuInsets();
    if (visible) requestPlaybackMetrics();
    Q_EMIT playerChromeVisibilityChanged(visible);
}

bool PlayerView::areControlsFullyVisible() const
{
    return m_topOpacity && m_topOpacity->opacity() >= 1.0 &&
           (!m_fadeGroup || m_fadeGroup->state() != QAbstractAnimation::Running);
}


void PlayerView::showControls()
{
    if (m_isViewTearingDown || m_hasReportedStop)
    {
        return;
    }

    setPlayerChromeVisible(true);
    setCursorHidden(false);

    
    if (m_osdLayer && m_osdLayer->isVisible())
    {
        m_osdLayer->forceHide();
    }

    m_hideTimer->start(kHudAutoHideDelayMs);

    if (m_topOpacity->opacity() >= 1.0 && m_fadeGroup->state() != QAbstractAnimation::Running)
    {
        return;
    }

    if (m_fadeGroup->state() == QAbstractAnimation::Running)
    {
        stopFadeGroupSafely(m_fadeGroup);
    }

    bool canAnimate = true;
    for (int i = 0; i < m_fadeGroup->animationCount(); ++i)
    {
        auto *anim = qobject_cast<QPropertyAnimation *>(m_fadeGroup->animationAt(i));
        if (!anim || !anim->targetObject())
        {
            canAnimate = false;
            break;
        }
        anim->setStartValue(anim->targetObject()->property("opacity")); 
        anim->setEndValue(1.0);
    }
    if (!canAnimate)
    {
        if (m_topOpacity)
            m_topOpacity->setOpacity(1.0);
        if (m_bottomOpacity)
            m_bottomOpacity->setOpacity(1.0);
        if (m_logoOpacity)
            m_logoOpacity->setOpacity(1.0);
        if (m_speedOpacity)
            m_speedOpacity->setOpacity(1.0);
        return;
    }
    m_fadeGroup->setDirection(QAbstractAnimation::Forward);
    m_fadeGroup->start();
}


void PlayerView::hideControls()
{
    if (m_isViewTearingDown || m_hasReportedStop)
    {
        return;
    }

    QPoint localPos = this->mapFromGlobal(QCursor::pos());
    bool isAppActive = this->window()->isActiveWindow();
    bool isMouseInside = this->rect().contains(localPos);
    const bool hasActivePlayerDialog = m_activePlayerDialog && m_activePlayerDialog->isVisible();

    if (m_pendingEffectButton.widget || (m_playbackEffectTransition && m_playbackEffectTransition->isRunning())) {
        m_hideTimer->start(kHudAutoHideDelayMs);
        return;
    }

    if (m_progressSlider && m_progressSlider->isSliderDown())
    {
        m_hideTimer->start(1000);
        return;
    }

    if (hasActivePlayerDialog || (isAppActive && m_activePopup))
    {
        m_hideTimer->start(1000);
        return;
    }

    if (isAppActive && isMouseInside &&
        (m_topHUD->geometry().contains(localPos) || m_bottomHUD->geometry().contains(localPos) ||
         (m_isRightSidebarVisible && m_rightSidebar->geometry().contains(localPos))))
    {
        m_hideTimer->start(1000);
        return;
    }

    hideRightSidebar();
    hideHudMediaSwitcher();
    setPlayerChromeVisible(false);

    closePlayerMenu();

    if (m_topOpacity->opacity() <= 0.0)
    {
        return;
    }

    if (m_fadeGroup->state() == QAbstractAnimation::Running)
    {
        stopFadeGroupSafely(m_fadeGroup);
    }

    bool canAnimate = true;
    for (int i = 0; i < m_fadeGroup->animationCount(); ++i)
    {
        auto *anim = qobject_cast<QPropertyAnimation *>(m_fadeGroup->animationAt(i));
        if (!anim || !anim->targetObject())
        {
            canAnimate = false;
            break;
        }
        anim->setStartValue(anim->targetObject()->property("opacity")); 
        anim->setEndValue(0.0);
    }
    if (!canAnimate)
    {
        if (m_topOpacity)
            m_topOpacity->setOpacity(0.0);
        if (m_bottomOpacity)
            m_bottomOpacity->setOpacity(0.0);
        if (m_logoOpacity)
            m_logoOpacity->setOpacity(0.0);
        if (m_speedOpacity)
            m_speedOpacity->setOpacity(0.0);
        return;
    }
    m_fadeGroup->setDirection(QAbstractAnimation::Forward);
    m_fadeGroup->start();

    setCursorHidden(true);
}

void PlayerView::onMpvPropertyChanged(const QString &property, const QVariant &value)
{
    if (m_isViewTearingDown)
    {
        return;
    }

    if (property == "cache-speed")
    {
        qint64 speedBytes = value.toLongLong();
        if (!m_useRelayNetworkSpeed)
        {
            m_effectiveNetworkSpeed = speedBytes;
            m_networkSpeedLabel->setText(formatDataRateValue(speedBytes));
        }
    }
    else if (property == "mute")
    {
        m_isMuted = value.toBool();
        m_volumeBtn->setIcon(QIcon(m_isMuted ? ":/svg/player/volume-mute.svg" : ":/svg/player/volume.svg"));

        m_volumeSlider->blockSignals(true);
        if (m_isMuted)
        {
            m_volumeSlider->setValue(0);
        }
        else
        {
            m_volumeSlider->setValue(static_cast<int>(m_currentVolume));
        }
        m_volumeSlider->blockSignals(false);
    }
    else if (property == "volume")
    {
        m_currentVolume = value.toDouble();
        if (!m_isMuted)
        { 
            m_volumeSlider->blockSignals(true);
            m_volumeSlider->setValue(static_cast<int>(m_currentVolume));
            m_volumeSlider->blockSignals(false);
        }
    }
    else if (property == "speed")
    {
        m_currentSpeed = value.toDouble();
        if (m_speedBtn)
        {
            m_speedBtn->setText(PlayerLongPressHandler::formatSpeedText(m_currentSpeed));
        }
    }
    else if (property == "paused-for-cache")
    {
        
        m_isBuffering = value.toBool();
        updateLoadingState();
    }
    else if (property == "seeking")
    {
        
        m_isSeeking = value.toBool();
        updateLoadingState();
    }
    else if (property == "eof-reached")
    {
        if (m_waitingForInitialStream) return;
        m_isPlaybackFinished = value.toBool();
        if (m_isPlaybackFinished)
        {
            qDebug() << "[PlayerView] MPV reached EOF"
                     << "| position=" << m_currentPosition
                     << "| duration=" << m_totalDuration;
            m_isPlaying = false;
            m_openingStream = false;
            m_isBuffering = false;
            m_isSeeking = false;
            updatePowerInhibition();
            updateLoadingState();
            if (m_playPauseBtn)
            {
                m_playPauseBtn->setIcon(QIcon(":/svg/player/play.svg"));
            }
            autoPlayNextMediaIfEnabled();
        }
    }

}

void PlayerView::toggleMute()
{
    m_isMuted = !m_isMuted;
    m_mpvWidget->controller()->setProperty("mute", m_isMuted);
    showToast(m_isMuted ? tr("Muted") : tr("Volume: %1%").arg(static_cast<int>(m_currentVolume)));
    showControls();

    
    ConfigStore::instance()->set(ConfigKeys::PlayerVolumeMuted, m_isMuted);
}


void PlayerView::changeVolume(int delta, bool silent)
{
    if (m_isMuted)
    {
        return;
    }

    m_currentVolume += delta;
    if (m_currentVolume < 0)
    {
        m_currentVolume = 0;
    }
    if (m_currentVolume > 100)
    {
        m_currentVolume = 100;
    }

    m_mpvWidget->controller()->setProperty("volume", m_currentVolume);

    if (!silent)
    {
        showToast(tr("Volume: %1%").arg(static_cast<int>(m_currentVolume)));
        showControls();
    }
    else
    {
        if (m_osdLayer && m_topOpacity->opacity() <= 0.0)
        {
            const int volumePercent = static_cast<int>(m_currentVolume);
            m_osdLayer->showVolume(volumePercent, tr("%1%").arg(volumePercent), m_isMuted);
        }
    }

    
    ConfigStore::instance()->set(ConfigKeys::PlayerVolumeLevel, m_currentVolume);
}

void PlayerView::onVolumeSliderMoved(int value)
{
    m_currentVolume = value;
    if (m_isMuted && m_currentVolume > 0)
    {
        m_isMuted = false;
        m_mpvWidget->controller()->setProperty("mute", false);
    }
    m_mpvWidget->controller()->setProperty("volume", m_currentVolume);
    showToast(tr("Volume: %1%").arg(static_cast<int>(m_currentVolume)));
    showControls();

    
    ConfigStore::instance()->set(ConfigKeys::PlayerVolumeLevel, m_currentVolume);
    ConfigStore::instance()->set(ConfigKeys::PlayerVolumeMuted, m_isMuted);
}

void PlayerView::showSettingsMenu()
{
    auto *panel = new ModernScrollPanel(tr("Settings"), this);
    const bool showDanmakuControls = shouldShowDanmakuHudControls();

    panel->addToggle(tr("Network Speed"), "network_speed", m_showNetworkSpeed);
    panel->addToggle(tr("Statistics"), "statistics", m_showStatisticsOverlay,
                     {tr("mpv Information"), QStringLiteral("mpv_info"), QStringLiteral(":/svg/player/info.svg")});
    auto pluginIds = m_playbackHudToggles.keys();
    pluginIds.sort();
    for (const auto &id : pluginIds) {
        const auto &toggle = m_playbackHudToggles.constFind(id).value();
        if (toggle.session) {
            panel->addToggle(QCoreApplication::translate("PlaybackPlugin", toggle.provider->toggleLabel),
                             QStringLiteral("plugin/") + id, PluginHost::isEnabled(id));
            if (toggle.options && toggle.options->choicesLabel && toggle.options->choices && toggle.options->select)
                panel->addItem(QCoreApplication::translate("PlaybackPlugin", toggle.options->choicesLabel),
                               QStringLiteral("plugin-preset/") + id, false);
            if (toggle.options && toggle.options->settingsLabel)
                panel->addAction(QCoreApplication::translate("PlaybackPlugin", toggle.options->settingsLabel),
                                 QStringLiteral("plugin-settings/") + id, QStringLiteral(":/svg/player/settings.svg"));
        }
    }
    
    ServerProfile profile = m_core->serverManager()->activeProfile();
    bool defaultStrmDirect = (profile.type == ServerProfile::Jellyfin);
    QSettings settings("qEmby", "Player");
    bool strmDirect = settings.value("EnableStrmDirectPlay", defaultStrmDirect).toBool();

    if (m_videoQuality.maxHeight == 0) panel->addToggle(tr("STRM Direct Play"), "strm_direct", strmDirect);
    panel->addSeparator();
    panel->addAction(tr("Subtitle Settings"), "subtitle_settings", ":/svg/player/subtitle.svg");
    if (showDanmakuControls)
        panel->addAction(tr("Danmaku Settings"), "danmaku_settings", ":/svg/player/danmaku.svg");

    
    connect(panel, &ModernScrollPanel::itemTriggered, this,
            [this](const QVariant &data, const QString &text)
            {
                Q_UNUSED(text);
                QString action = data.toString();

                const auto pluginPrefix = QStringLiteral("plugin/");
                const auto pluginSettingsPrefix = QStringLiteral("plugin-settings/");
                const auto pluginPresetPrefix = QStringLiteral("plugin-preset/");
                if (action.startsWith(pluginSettingsPrefix)) {
                    showPlaybackPluginOptions(action.mid(pluginSettingsPrefix.size()), true);
                    return;
                }
                if (action.startsWith(pluginPresetPrefix)) {
                    showPlaybackPluginOptions(action.mid(pluginPresetPrefix.size()), false);
                    return;
                }
                if (action.startsWith(pluginPrefix)) {
                    const auto id = action.mid(pluginPrefix.size());
                    const auto toggle = m_playbackHudToggles.constFind(id);
                    if (toggle != m_playbackHudToggles.cend() && toggle->session)
                        PluginHost::setEnabled(id, !PluginHost::isEnabled(id));
                    return;
                }

                if (action == "network_speed")
                {
                    m_showNetworkSpeed = !m_showNetworkSpeed;
                    updateOverlayLayout();
                    showToast(m_showNetworkSpeed ? tr("Network Speed Enabled") : tr("Network Speed Disabled"));
                }
                else if (action == "statistics")
                {
                    m_showStatisticsOverlay = !m_showStatisticsOverlay;
                    discardPlaybackMetrics();
                    if (m_showStatisticsOverlay)
                    {
                        requestPlaybackMetrics();
                        m_statisticsOverlay->show();
                        updateOverlayLayout();
                    }
                    else
                    {
                        m_statisticsOverlay->hide();
                    }
                }
                else if (action == QLatin1String("mpv_info"))
                {
                    openMpvInfoDialog();
                    return;
                }
                else if (action == "strm_direct")
                {
                    ServerProfile profile = m_core->serverManager()->activeProfile();
                    bool defaultStrmDirect = (profile.type == ServerProfile::Jellyfin);
                    QSettings settings("qEmby", "Player");
                    bool currentStrm = settings.value("EnableStrmDirectPlay", defaultStrmDirect).toBool();
                    bool newStrm = !currentStrm;

                    settings.setValue("EnableStrmDirectPlay", newStrm);

                    
                    QString mediaId = m_currentMediaId;
                    QString title = m_fullTitle;
                    QString origUrl = m_originalStreamUrl;
                    QVariant sourceInfo = m_currentSourceInfoVar;
                    long long currentTicks = static_cast<long long>(m_currentPosition * 10000000.0);

                    
                    stopAndReport();
                    showToast(newStrm ? tr("STRM Direct Play: ON (Reloading...)")
                                      : tr("STRM Direct Play: OFF (Reloading...)"));

                    
                    QTimer::singleShot(150, this, [this, mediaId, title, origUrl, currentTicks, sourceInfo]()
                                       { playMedia(mediaId, title, origUrl, currentTicks, sourceInfo); });
                }
                else if (action == "subtitle_settings")
                {
                    openSubtitleSettingsDialog();
                    return;
                }
                else if (action == "danmaku_settings")
                {
                    openDanmakuSettingsDialog();
                    return;
                }

            });

    showPlayerMenu(panel, m_settingsBtn);
}

void PlayerView::showPlaybackPluginOptions(const QString &id, bool settings)
{
    const auto toggle = m_playbackHudToggles.constFind(id);
    if (toggle == m_playbackHudToggles.cend() || !toggle->session || !toggle->options) return;
    const auto *options = toggle->options;
    closePlayerMenu();
    if (settings) {
        auto *dialog = new PlayerOverlayDialog(this, true);
        dialog->setTitle(QCoreApplication::translate("PlaybackPlugin", options->settingsLabel));
        dialog->setSurfacePreferredSize(QSize(620, -1));
        dialog->showAutoSaveHint();
        const auto view = toggle->session->createSettings(dialog->surfaceWidget());
        if (!view.content) {
            dialog->deleteLater();
            return;
        }
        if (view.titleActions) dialog->addTitleBarWidget(view.titleActions);
        dialog->contentLayout()->addWidget(view.content);
        trackPlayerDialog(dialog);
        return;
    }
    auto *panel = new ModernScrollPanel(QCoreApplication::translate("PlaybackPlugin", options->choicesLabel), this);
    const auto choices = options->choices(toggle->session);
    for (const auto &choice : choices) panel->addItem(choice.label, choice.value, choice.selected);
    connect(panel, &ModernScrollPanel::itemTriggered, this, [session = toggle->session, options](const QVariant &value) {
        if (session) options->select(session, value);
    });
    showPlayerMenu(panel, m_settingsBtn);
}

bool PlayerView::supportsVideoQuality() const
{
    return !m_isLiveTv && m_currentMediaSourceInfo.playbackKind == PlaybackKind::VideoOnDemand &&
           m_currentMediaItem.mediaType != QLatin1String("Audio") && m_currentMediaItem.type != QLatin1String("Audio");
}

MpvWidget::SourceKind PlayerView::playbackSourceKind() const
{
    if (m_isLiveTv) return MpvWidget::SourceKind::Live;
    if (m_videoQuality.maxHeight > 0 ||
        (m_currentMediaSourceInfo.directStreamUrl.isEmpty() && !m_currentMediaSourceInfo.transcodingUrl.isEmpty()))
        return MpvWidget::SourceKind::Transcode;
    if (supportsVideoQuality() &&
        (!m_currentMediaSourceInfo.id.isEmpty() || m_currentMediaItem.mediaType == QLatin1String("Video")))
        return MpvWidget::SourceKind::VideoOnDemand;
    return MpvWidget::SourceKind::Unknown;
}

bool PlayerView::loadPlaybackStream(const QString &url, double startSeconds, qint64 initialTicks)
{
    const auto kind = playbackSourceKind();
    const auto &source = m_currentMediaSourceInfo;
    QString mappedFile;
    if (!m_mappingFailed && kind == MpvWidget::SourceKind::VideoOnDemand &&
        ConfigStore::instance()->get<bool>(ConfigKeys::PlayerPreferMappedFiles, false)) {
        static const MediaItem emptyItem;
        const MediaItem &itemForMapping =
            m_currentMediaItem.id == m_currentMediaId ? m_currentMediaItem : emptyItem;
        mappedFile = MediaSourcePreferenceUtils::mappedDirectPlayVideoFile(
            itemForMapping, source,
            ConfigStore::instance()->get<QString>(ConfigKeys::ExtPlayerUrlReplace));
        qInfo() << "[PlayerView] Mapped video | matched:" << !mappedFile.isEmpty();
    }


    const bool deferStart = initialTicks >= 0 && !mappedFile.isEmpty();
    if (deferStart) m_deferredMappedStartTicks = initialTicks;
    m_mpvWidget->loadMedia(url, m_playbackProfileId, kind, startSeconds, mappedFile);
    return deferStart;
}

QCoro::Task<void> PlayerView::retryMappedStream(QString originalUrl, double startSeconds)
{
    const auto generation = m_playbackGeneration;
    if (!isCurrentPlayback(generation)) co_return;
    const bool negotiate = m_deferredMappedStartTicks >= 0;
    qInfo() << "[PlayerView] Mapped fallback | negotiate:" << negotiate
            << "| generation:" << generation << "| startSec:" << startSeconds;
    QPointer<PlayerView> view(this);
    if (negotiate && m_core && m_core->mediaService()) {
        QPointer<QEmbyCore> core(m_core);
        QPointer<MediaService> service(m_core->mediaService());
        const auto itemId = m_currentMediaId;
        const auto sourceId = m_currentMediaSourceId;
        m_waitingForInitialStream = true;
        PlaybackInfo info;
        try {
            info = co_await service->getPlaybackInfo(itemId, false, this);
        } catch (...) {
            qWarning() << "[PlayerView] Mapped fallback negotiation failed, retaining original URL";
        }
        if (!view || !core || !service || !view->isCurrentPlayback(generation) ||
            view->m_currentMediaId != itemId || view->m_currentMediaSourceId != sourceId)
            co_return;
        view->m_waitingForInitialStream = false;
        MediaSourcePreferenceUtils::completeAudioTracks(info.mediaSources, view->m_currentMediaItem.mediaSources);
        bool matched = false;
        for (auto source : std::as_const(info.mediaSources)) {
            if (source.id.compare(sourceId, Qt::CaseInsensitive) != 0) continue;
            const auto url = service->getStreamUrl(itemId, source);
            if (url.isEmpty()) continue;
            PlayerPreferenceUtils::applyRememberedOrPreferredStreamRules(
                source, view->m_playbackProfileId, itemId,
                ConfigStore::instance()->get<QString>(ConfigKeys::PlayerAudioLang, "auto"),
                ConfigStore::instance()->get<QString>(ConfigKeys::PlayerSubLang, "auto"));
            view->m_currentMediaItem.mediaSources = info.mediaSources;
            view->m_currentMediaSourceInfo = source;
            view->m_currentSourceInfoVar = QVariant::fromValue(PlayerLaunchContext{view->m_currentMediaItem, source});
            view->m_originalStreamUrl = url;
            originalUrl = url;
            view->m_mpvWidget->setHttpHeaders(source.requiredHttpHeaders);
            view->resolveInitialTrackTargets();
            matched = true;
            break;
        }
        qInfo() << "[PlayerView] Mapped fallback resolved | sameSource:" << matched
                << "| sources:" << info.mediaSources.size();
    }
    if (view && view->isCurrentPlayback(generation))
        view->loadPlaybackStream(originalUrl, startSeconds);
}

bool PlayerView::isCurrentPlayback(quint64 generation) const
{
    if (m_isViewTearingDown || m_hasReportedStop || m_playbackGeneration != generation ||
        !m_core || !m_core->serverManager())
        return false;
    const auto profile = m_core->serverManager()->activeProfile();
    return profile.id == m_playbackProfileId && profile.userId == m_playbackUserId;
}

void PlayerView::updateQualityButton()
{
    const QString label = PlayerPreferenceUtils::videoQualityLabel(m_videoQuality);
    m_qualityBtn->setToolTip(tr("Video Quality: %1").arg(label));
    m_qualityBtn->setText(m_videoQuality.maxHeight > 0 ? tr("%1p").arg(m_videoQuality.maxHeight) : label);
    m_qualityBtn->setFixedWidth(qMax(48, m_qualityBtn->fontMetrics().horizontalAdvance(m_qualityBtn->text()) + 16));
    m_qualityBtn->setAccessibleName(m_qualityBtn->toolTip());
    m_qualityBtn->setVisible(supportsVideoQuality());
    m_qualityBtn->setEnabled(!m_currentPlaySessionId.isEmpty() && !m_qualityChanging && !m_hasReportedStop);
}

void PlayerView::showQualityMenu()
{
    auto *panel = new ModernScrollPanel(tr("Video Quality"), this);
    const auto &options = PlayerPreferenceUtils::videoQualityOptions();
    for (int i = 0; i < options.size(); ++i) {
        const auto quality = options.at(i);
        panel->addItem(PlayerPreferenceUtils::videoQualityLabel(quality), i, quality.maxBitrate == m_videoQuality.maxBitrate);
    }
    connect(panel, &ModernScrollPanel::itemTriggered, this, [this](const QVariant &data) {
        const auto quality = PlayerPreferenceUtils::videoQualityOptions().at(data.toInt());
        if (quality.maxBitrate != m_videoQuality.maxBitrate)
            QCoro::connect(switchVideoQuality(quality), this, []() {});
    });
    showPlayerMenu(panel, m_qualityBtn);
}

QCoro::Task<MediaSourceInfo> PlayerView::negotiateVideoQuality(VideoQuality quality, int audioIndex)
{
    const VideoTranscodeRequest request{quality, m_currentMediaSourceId, audioIndex};
    try {
        const auto info = co_await m_core->mediaService()->getPlaybackInfo(m_currentMediaId, false, this, request);
        for (const auto &source : info.mediaSources) {
            if (source.id.compare(request.mediaSourceId, Qt::CaseInsensitive) == 0 && source.supportsTranscoding &&
                !source.transcodingUrl.isEmpty() && !source.playSessionId.isEmpty()) co_return source;
        }
    } catch (const std::exception &) {
        qWarning() << "[PlayerView] Video quality negotiation failed | maxHeight=" << quality.maxHeight;
    }
    co_return MediaSourceInfo{};
}

void PlayerView::applyVideoQuality(VideoQuality quality, const MediaSourceInfo &source, int audioIndex)
{
    m_videoQuality = quality;
    m_transcodeSource = source;
    m_targetAudioStreamIndex = audioIndex == -2 && source.defaultAudioStreamIndex >= 0
        ? source.defaultAudioStreamIndex : audioIndex;
    m_mpvWidget->setHttpHeaders(quality.maxHeight ? source.requiredHttpHeaders : m_currentMediaSourceInfo.requiredHttpHeaders);
    updateQualityButton();
}

QCoro::Task<void> PlayerView::openInitialStream(QString url, QString session, long long startTicks)
{
    const VideoQuality quality = supportsVideoQuality() ? PlayerPreferenceUtils::defaultVideoQuality() : VideoQuality{};
    if (quality.maxBitrate > 0) {
        QPointer<PlayerView> view(this);
        QPointer<QEmbyCore> core(m_core);
        const auto generation = m_playbackGeneration;
        m_waitingForInitialStream = true;
        const auto source = co_await negotiateVideoQuality(quality, m_targetAudioStreamIndex);
        if (!view || view->m_playbackGeneration != generation) co_return;
        m_waitingForInitialStream = false;
        if (!core || !view->isCurrentPlayback(generation)) co_return;
        if (source.id.isEmpty()) {
            showToast(tr("Default quality unavailable. Playing original quality."));
        } else {
            applyVideoQuality(quality, source, m_targetAudioStreamIndex);
            url = source.transcodingUrl;
            session = source.playSessionId;
        }
        qInfo() << "[PlayerView] Initial video quality | requestedBitrate=" << quality.maxBitrate
                << "| selectedBitrate=" << m_videoQuality.maxBitrate;
        
        m_pendingSeekSeconds = startTicks / 10000000.0;
        m_reloadSeekAccuracy = MpvWidget::SeekAccuracy::Configured;
        m_reloadPending = true;
        m_reloadShouldPlay = !m_mpvWidget->controller()->getProperty("pause").toBool();
    }
    
    if (loadPlaybackStream(url, m_reloadPending ? 0.0 : m_pendingSeekSeconds,
                           session.isEmpty() ? qMax(0LL, startTicks) : -1))
        co_return;
    co_await startPlaybackSession(session, startTicks);
}

QCoro::Task<void> PlayerView::switchVideoQuality(VideoQuality quality, int audioIndex)
{
    if (m_qualityChanging || m_isLiveTv || m_isViewTearingDown || m_hasReportedStop ||
        m_currentPlaySessionId.isEmpty()) co_return;
    QPointer<PlayerView> view(this);
    QPointer<MediaService> service(m_core->mediaService());
    const auto generation = m_playbackGeneration;
    const auto isCurrent = [view, service, generation]() {
        return view && service && view->isCurrentPlayback(generation);
    };
    if (!isCurrent()) co_return;
    m_qualityChanging = true;
    updateQualityButton();
    const auto finish = qScopeGuard([view, generation]() {
        if (view && view->m_playbackGeneration == generation) {
            view->m_qualityChanging = false;
            view->updateQualityButton();
        }
    });

    if (!m_reloadPending) capturePlaybackTracks();
    const int requestedAudio = audioIndex == -2 ? m_targetAudioStreamIndex : audioIndex;
    const auto item = m_currentMediaId;
    const auto sourceId = m_currentMediaSourceId;
    MediaSourceInfo negotiated;
    if (quality.maxHeight > 0) {
        negotiated = co_await negotiateVideoQuality(quality, requestedAudio);
        if (!isCurrent()) co_return;
        if (negotiated.id.isEmpty()) {
            qWarning() << "[PlayerView] No transcoded stream for selected source | maxHeight=" << quality.maxHeight;
            showToast(tr("The server could not provide this quality."));
            co_return;
        }
    }

    
    const QString oldSession = std::exchange(m_currentPlaySessionId, QString());
    if (!m_reloadPending) {
        m_pendingSeekSeconds = m_currentPosition;
        m_reloadShouldPlay = !m_mpvWidget->controller()->getProperty("pause").toBool();
    }
    m_reloadPending = true;
    m_openingStream = true;
    updateLoadingState();
    const auto ticks = static_cast<long long>(m_pendingSeekSeconds * 10000000.0);
    m_mpvWidget->stop();
    co_await service->reportPlaybackStopped(item, sourceId, ticks, oldSession);
    if (!isCurrent()) co_return;
    applyVideoQuality(quality, negotiated, requestedAudio);
    qInfo() << "[PlayerView] Switch video quality | height=" << quality.maxHeight
            << "| bitrate=" << quality.maxBitrate << "| position=" << m_currentPosition;
    reloadCurrentStream(m_reloadShouldPlay);
    co_await startPlaybackSession(negotiated.playSessionId, ticks);
}

QCoro::Task<void> PlayerView::startPlaybackSession(QString negotiatedSession, long long ticks)
{
    QPointer<PlayerView> view(this);
    QPointer<MediaService> service(m_core->mediaService());
    const auto generation = m_playbackGeneration;
    const auto item = m_currentMediaId;
    const auto source = m_currentMediaSourceId;
    try {
        const QString session = co_await service->reportPlaybackStart(item, source, ticks, negotiatedSession,
            false, !m_isLiveTv, m_currentMediaSourceInfo.liveStreamId,
            playbackSourceKind() == MpvWidget::SourceKind::Transcode);
        if (view && view->m_playbackGeneration == generation && !view->m_hasReportedStop) {
            view->m_currentPlaySessionId = session;
            view->updateQualityButton();
            if (!view->m_isPlaying) view->reportProgressToServer();
        } else if (service) {
            co_await service->reportPlaybackStopped(item, source, ticks, session);
        }
    } catch (...) { qWarning() << "[PlayerView] Session start reporting failed"; }
}

void PlayerView::showSpeedMenu()
{
    auto *panel = new ModernScrollPanel(tr("Playback Speed"), this);

    for (double s : PlayerPreferenceUtils::playbackSpeedOptions())
    {
        bool isSelected = qFuzzyCompare(m_currentSpeed, s);
        panel->addItem(tr("%1X").arg(s), s, isSelected);
    }

    connect(panel, &ModernScrollPanel::itemTriggered, this,
            [this](const QVariant &data, const QString &text)
            {
                Q_UNUSED(text);
                double s = data.toDouble();
                m_currentSpeed = s;
                setEffectivePlaybackSpeed(s);
                showToast(tr("Speed: %1X").arg(PlayerLongPressHandler::formatSpeedText(s).chopped(1)));
            });

    showPlayerMenu(panel, m_speedBtn);
}

void PlayerView::showAudioMenu()
{
    auto *panel = new ModernScrollPanel(tr("Audio Track"), this);

    bool anyAudioSelected = false;

    
    
    if (m_videoQuality.maxHeight > 0) {
        for (const auto &stream : m_transcodeSource.mediaStreams) {
            if (stream.type != "Audio") continue;
            const bool selected = stream.index == m_targetAudioStreamIndex;
            const QString label = stream.displayTitle.isEmpty() ? tr("Track %1").arg(stream.index) : stream.displayTitle;
            panel->addItem(label, stream.index, selected);
            anyAudioSelected |= selected;
        }
    } else {
        const auto tracks = m_mpvWidget->controller()->getProperty("track-list").toList();
        for (const auto &value : tracks) {
            const auto track = value.toMap();
            if (track.value("type") != "audio") continue;
            const int id = track.value("id").toInt();
            const bool selected = track.value("selected").toBool();
            QString label = track.value("title").toString();
            if (label.isEmpty()) label = track.value("lang").toString();
            if (label.isEmpty()) label = tr("Track %1").arg(id);
            panel->addItem(label, id, selected);
            anyAudioSelected |= selected;
        }
    }

    panel->addItem(tr("Disable Audio"), "no", !anyAudioSelected);

    connect(panel, &ModernScrollPanel::itemTriggered, this,
            [this](const QVariant &data, const QString &text)
            {
                QString valStr = data.toString();
                if (valStr == "no")
                {
                    m_mpvWidget->controller()->setProperty("aid", "no");
                    m_targetAudioStreamIndex = -1;
                    showToast(tr("Audio Disabled"));
                }
                else if (m_videoQuality.maxHeight > 0)
                {
                    if (data.toInt() != m_targetAudioStreamIndex)
                        QCoro::connect(switchVideoQuality(m_videoQuality, data.toInt()), this, []() {});
                }
                else
                {
                    int id = data.toInt();
                    m_mpvWidget->controller()->setProperty("aid", id);
                    showToast(tr("Audio: %1").arg(text));
                }
            });

    showPlayerMenu(panel, m_audioBtn);
}

void PlayerView::showSubtitleMenu()
{
    auto *panel = new ModernScrollPanel(tr("Subtitles"), this);
    const QList<QVariantMap> tracks =
        m_danmakuController ? m_danmakuController->contentSubtitleTracks() : QList<QVariantMap>{};
    bool anySubSelected = false;

    for (const QVariantMap &map : tracks)
    {
        int id = map["id"].toInt();
        QString title = map["title"].toString();
        QString lang = map["lang"].toString();
        bool selected = map["selected"].toBool();
        if (selected)
        {
            anySubSelected = true;
        }

        QString text = title.isEmpty() ? (lang.isEmpty() ? tr("Subtitle %1").arg(id) : lang) : title;
        panel->addItem(text, id, selected);
    }

    const bool hideSubtitles = ConfigStore::instance()->get<bool>(
        ConfigKeys::PlayerHideSubtitles, false);
    panel->addItem(tr("No subtitle track"), "no", !anySubSelected && !hideSubtitles);
    panel->addSeparator();
    panel->addToggle(tr("Hide Subtitles"), QStringLiteral("hide_subtitles"), hideSubtitles);
    if (m_aiSubtitles) {
        panel->addToggle(tr("AI subtitles"), QStringLiteral("ai_subtitles"),
                         m_aiSubtitles->enabled());
        using namespace QEmbyAiSubtitles;
        const auto mode = ConfigStore::instance()->get<QString>(DisplayMode, TranslationOnly);
        panel->addItem(tr("Translation only"), TranslationOnly, mode != Bilingual && mode != SourceOnly);
        panel->addItem(tr("Bilingual"), Bilingual, mode == Bilingual);
        panel->addItem(tr("Original speech only"), SourceOnly, mode == SourceOnly);
        panel->addAction(tr("AI Subtitle Settings"), QStringLiteral("ai_subtitle_settings"), ":/svg/player/settings.svg");
    }
    panel->addSeparator();
    panel->addAction(tr("Load Local Subtitle File"), QStringLiteral("load_local"), ":/svg/dark/folder.svg");
    panel->addAction(tr("Subtitle Settings"), QStringLiteral("settings"), ":/svg/player/settings.svg");

    connect(panel, &ModernScrollPanel::itemTriggered, this,
            [this](const QVariant &data, const QString &text)
            {
                const QString action = data.toString();
                if (action == QLatin1String("ai_subtitles"))
                {
                    if (!m_aiSubtitles) return;
                    m_aiSubtitles->setEnabled(!m_aiSubtitles->enabled());
                    return;
                }
                if (action == QEmbyAiSubtitles::TranslationOnly || action == QEmbyAiSubtitles::Bilingual ||
                    action == QEmbyAiSubtitles::SourceOnly)
                {
                    ConfigStore::instance()->set(QEmbyAiSubtitles::DisplayMode, action);
                    return;
                }
                if (action == QLatin1String("ai_subtitle_settings") && m_aiSubtitles)
                {
                    closePlayerMenu();
                    auto *dialog = new PlayerOverlayDialog(this, true);
                    dialog->setTitle(tr("AI Subtitle Settings"));
                    dialog->setSurfaceObjectName(QStringLiteral("playerSubtitleSettingsDialog"));
                    dialog->setSurfacePreferredSize(QSize(570, -1));
                    dialog->showAutoSaveHint();
                    dialog->contentLayout()->setContentsMargins(20, 12, 20, 8);
                    const auto settings = m_aiSubtitles->createSettings(dialog->surfaceWidget());
                    if (settings.content) {
                        if (settings.titleActions) {
                            dialog->addTitleBarWidget(settings.titleActions);
                        }
                        dialog->contentLayout()->addWidget(settings.content);
                        trackPlayerDialog(dialog);
                    } else {
                        dialog->deleteLater();
                    }
                    return;
                }
                if (action == QLatin1String("settings"))
                {
                    openSubtitleSettingsDialog();
                    return;
                }
                if (action == QLatin1String("hide_subtitles"))
                {
                    auto *store = ConfigStore::instance();
                    store->set(ConfigKeys::PlayerHideSubtitles,
                               !store->get<bool>(ConfigKeys::PlayerHideSubtitles, false));
                    return;
                }
                if (ConfigStore::instance()->get<bool>(ConfigKeys::PlayerHideSubtitles, false))
                {
                    showToast(tr("Turn off Hide Subtitles to select a subtitle"));
                    return;
                }
                if (action == QLatin1String("load_local"))
                {
                    loadExternalSubtitleFile();
                    return;
                }

                
                
                clearPersistedExternalSubtitle();

                if (m_danmakuController)
                {
                    m_danmakuController->selectSubtitleTrack(data);
                }

                showToast(action == "no" ? tr("Subtitles Disabled") : tr("Subtitle: %1").arg(text));
            });

    showPlayerMenu(panel, m_subtitleBtn);
}

void PlayerView::showDanmakuMenu()
{
    if (!shouldShowDanmakuHudControls())
    {
        return;
    }

    auto *panel = new ModernScrollPanel(tr("Danmaku"), this);
    panel->setMaxWidth(260);

    const bool visible = m_danmakuController && m_danmakuController->isDanmakuVisible();
    panel->addAction(buildDanmakuMenuLabelText(), QStringLiteral("info"), ":/svg/player/info.svg",
                     buildDanmakuTooltipText());
    panel->addToggle(tr("Show Danmaku"), QStringLiteral("toggle"), visible);
    panel->addSeparator();
    panel->addAction(tr("Reload Danmaku"), QStringLiteral("reload"), ":/svg/dark/refresh.svg");
    panel->addAction(tr("Load Local Danmaku File"), QStringLiteral("load_local"), ":/svg/dark/folder.svg");
    panel->addAction(tr("Search Danmaku"), QStringLiteral("search"), ":/svg/dark/search.svg");
    panel->addAction(tr("Danmaku Settings"), QStringLiteral("quick_settings"), ":/svg/player/settings.svg");

    connect(panel, &ModernScrollPanel::itemTriggered, this,
            [this](const QVariant &data, const QString &text)
            {
                Q_UNUSED(text);
                if (!m_danmakuController)
                {
                    return;
                }

                const QString action = data.toString();
                if (action == QLatin1String("info"))
                {
                    openDanmakuInfoDialog();
                    return;
                }
                else if (action == QLatin1String("toggle"))
                {
                    m_danmakuController->setDanmakuVisible(!m_danmakuController->isDanmakuVisible());
                }
                else if (action == QLatin1String("reload"))
                {
                    m_danmakuController->reload();
                }
                else if (action == QLatin1String("load_local"))
                {
                    loadLocalDanmakuFile();
                    return;
                }
                else if (action == QLatin1String("search"))
                {
                    showDanmakuIdentifyDialog();
                    return;
                }
                else if (action == QLatin1String("quick_settings"))
                {
                    openDanmakuSettingsDialog();
                    return;
                }
            });

    showPlayerMenu(panel, m_danmakuBtn);
}

void PlayerView::showDanmakuIdentifyDialog()
{
    if (!m_danmakuController || !m_danmakuController->hasPlaybackContext())
    {
        showToast(tr("Danmaku is unavailable for the current media"));
        return;
    }

    closePlayerMenu();

    auto *dialog = new PlayerDanmakuIdentifyDialog(m_core, m_danmakuController->mediaContext(), QString(), this);
    const auto syncDanmakuState = [this, dialog]() {
        dialog->setDanmakuLoading(m_danmakuController->isLoading());
        if (m_danmakuController->hasPreparedDanmaku()) {
            dialog->setActiveSource(m_danmakuController->activeTargetId(),
                                    m_danmakuController->activeEndpointId(),
                                    m_danmakuController->sourceProvider(),
                                    m_danmakuController->commentCount());
        } else {
            dialog->setActiveSource({}, {}, {}, 0);
        }
    };
    syncDanmakuState();
    connect(m_danmakuController, &PlayerDanmakuController::stateChanged, dialog, syncDanmakuState);
    connect(dialog, &PlayerDanmakuIdentifyDialog::loadRequested, this,
            [this, dialog, generation = m_playbackGeneration](DanmakuMatchCandidate candidate, bool saveAsManualMatch)
            {
                if (m_activePlayerDialog.data() != dialog || !isCurrentPlayback(generation) ||
                    !m_danmakuController || !m_danmakuController->hasPlaybackContext() ||
                    m_danmakuController->isLoading())
                {
                    return;
                }

                m_danmakuController->loadFromCandidate(std::move(candidate), saveAsManualMatch);
            });
    trackPlayerDialog(dialog);
}

void PlayerView::loadLocalDanmakuFile()
{
    if (!m_danmakuController || !m_danmakuController->hasPlaybackContext())
    {
        showToast(tr("Danmaku is unavailable for the current media"));
        return;
    }

    closePlayerMenu();
    closeActivePlayerDialog();

    const QString serverId = m_danmakuController->mediaContext().serverId;
    const QString startDir = DanmakuService::ensureLocalDanmakuDirectory(serverId)
                                 ? DanmakuService::localDanmakuDirectoryPath(serverId)
                                 : QDir::homePath();
    const QString filePath = openPlayerFileDialog(
        tr("Load Local Danmaku File"), startDir,
        tr("Danmaku Files (*.ass *.json *.xml);;ASS Files (*.ass);;JSON Files (*.json);;XML Files (*.xml)"));
    if (filePath.trimmed().isEmpty())
    {
        return;
    }

    qDebug().noquote() << "[Danmaku][PlayerView] Load local danmaku file"
                       << "| mediaId:" << m_danmakuController->mediaContext().mediaId << "| path:" << filePath;
    m_danmakuController->loadLocalFile(filePath);
}

void PlayerView::loadExternalSubtitleFile()
{
    if (ConfigStore::instance()->get<bool>(ConfigKeys::PlayerHideSubtitles, false))
    {
        showToast(tr("Turn off Hide Subtitles to select a subtitle"));
        return;
    }

    if (!m_mpvWidget || !m_mpvWidget->controller())
    {
        showToast(tr("Player is not ready"));
        return;
    }

    closePlayerMenu();
    closeActivePlayerDialog();

    const QString lastDir = ConfigStore::instance()->get<QString>(ConfigKeys::PlayerLastSubtitleDir, QString());
    const QString startDir = (!lastDir.isEmpty() && QDir(lastDir).exists()) ? lastDir : QDir::homePath();

    const QString filter = tr("Subtitle Files (*.srt *.ass *.ssa *.sub *.idx *.vtt *.smi *.sup *.txt);;"
                              "SubRip (*.srt);;"
                              "Advanced SubStation Alpha (*.ass *.ssa);;"
                              "WebVTT (*.vtt);;"
                              "MicroDVD / SubViewer (*.sub);;"
                              "VobSub (*.idx);;"
                              "SAMI (*.smi);;"
                              "PGS / HDMV (*.sup);;"
                              "All Files (*)");

    const QString filePath = openPlayerFileDialog(tr("Load Local Subtitle File"), startDir, filter);
    if (filePath.trimmed().isEmpty())
    {
        return;
    }

    const QFileInfo info(filePath);
    ConfigStore::instance()->set(ConfigKeys::PlayerLastSubtitleDir, info.absolutePath());

    qDebug().noquote() << "[Subtitle][PlayerView] Load external subtitle file"
                       << "| path:" << filePath;

    
    
    
    m_mpvWidget->controller()->command(QVariantList{QStringLiteral("sub-add"), QDir::toNativeSeparators(filePath),
                                                    QStringLiteral("auto"), info.fileName(), QString()});

    
    const int newTrackId = findSubtitleTrackIdByPath(info.absoluteFilePath());
    if (newTrackId > 0 && m_danmakuController)
    {
        m_danmakuController->selectSubtitleTrack(newTrackId);
    }
    else
    {
        qWarning().noquote() << "[Subtitle][PlayerView] Failed to locate newly added subtitle track"
                             << "| path:" << filePath;
    }

    persistExternalSubtitle(info.absoluteFilePath());

    showToast(tr("Subtitle Loaded: %1").arg(info.fileName()));
}

QString PlayerView::externalSubtitleConfigKey() const
{
    if (!m_core)
    {
        return QString();
    }
    const QString serverId = m_core->serverManager()->activeProfile().id;
    if (serverId.isEmpty() || m_currentMediaId.isEmpty())
    {
        return QString();
    }
    return ConfigKeys::forServerMedia(serverId, m_currentMediaId, ConfigKeys::PlayerExternalSubtitle);
}

QString PlayerView::readPersistedExternalSubtitle() const
{
    const QString key = externalSubtitleConfigKey();
    if (key.isEmpty())
    {
        return QString();
    }
    return ConfigStore::instance()->get<QString>(key, QString()).trimmed();
}

void PlayerView::persistExternalSubtitle(const QString &absPath)
{
    const QString key = externalSubtitleConfigKey();
    if (key.isEmpty())
    {
        return;
    }
    ConfigStore::instance()->set(key, absPath);
    qDebug().noquote() << "[Subtitle][PlayerView] Persist external subtitle"
                       << "| key:" << key << "| path:" << absPath;
}

void PlayerView::clearPersistedExternalSubtitle()
{
    const QString key = externalSubtitleConfigKey();
    if (key.isEmpty())
    {
        return;
    }
    const QString existing = ConfigStore::instance()->get<QString>(key, QString()).trimmed();
    if (existing.isEmpty())
    {
        return;
    }
    ConfigStore::instance()->set(key, QString());
    qDebug().noquote() << "[Subtitle][PlayerView] Clear external subtitle record"
                       << "| key:" << key << "| previousPath:" << existing;
}

void PlayerView::applyPersistedExternalSubtitleIfAny()
{
    if (ConfigStore::instance()->get<bool>(ConfigKeys::PlayerHideSubtitles, false))
    {
        return;
    }

    if (!m_mpvWidget || !m_mpvWidget->controller())
    {
        return;
    }

    const QString persistedPath = readPersistedExternalSubtitle();
    if (persistedPath.isEmpty())
    {
        return;
    }

    const QFileInfo info(persistedPath);
    if (!info.exists() || !info.isFile() || !info.isReadable())
    {
        qDebug().noquote() << "[Subtitle][PlayerView] Persisted external subtitle missing, "
                              "fallback to default selection"
                           << "| path:" << persistedPath;
        clearPersistedExternalSubtitle();
        return;
    }

    qDebug().noquote() << "[Subtitle][PlayerView] Restore persisted external subtitle"
                       << "| path:" << persistedPath;

    
    
    m_mpvWidget->controller()->command(QVariantList{QStringLiteral("sub-add"),
                                                    QDir::toNativeSeparators(info.absoluteFilePath()),
                                                    QStringLiteral("auto"), info.fileName(), QString()});

    const int newTrackId = findSubtitleTrackIdByPath(info.absoluteFilePath());
    if (newTrackId > 0 && m_danmakuController)
    {
        m_danmakuController->selectSubtitleTrack(newTrackId);
    }
    else
    {
        qWarning().noquote() << "[Subtitle][PlayerView] Failed to locate restored subtitle track"
                             << "| path:" << persistedPath;
    }
}

QString PlayerView::openPlayerFileDialog(const QString &title, const QString &startDir, const QString &filter)
{
    QElapsedTimer timer;
    timer.start();
    qDebug().noquote() << "[PlayerView] Open local file dialog"
                       << "| title:" << title << "| startDir:" << startDir;

    const auto selectedFiles = PlayerFileDialogUtils::selectFiles(
        this, PlayerFileDialogUtils::Action::Open, title, startDir, filter);
    if (selectedFiles.isEmpty())
    {
        qDebug().noquote() << "[PlayerView] Local file dialog canceled"
                           << "| title:" << title << "| elapsedMs:" << timer.elapsed();
        return QString();
    }

    const QString filePath = selectedFiles.first();
    qDebug().noquote() << "[PlayerView] Local file dialog accepted"
                       << "| title:" << title << "| elapsedMs:" << timer.elapsed() << "| path:" << filePath;
    return filePath;
}

int PlayerView::findSubtitleTrackIdByPath(const QString &absPath) const
{
    if (!m_mpvWidget || !m_mpvWidget->controller() || absPath.isEmpty())
    {
        return -1;
    }
    const QString normalizedTarget = QDir::fromNativeSeparators(absPath);
    const QVariantList tracks = m_mpvWidget->controller()->getProperty(QStringLiteral("track-list")).toList();
    for (const QVariant &v : tracks)
    {
        const QVariantMap m = v.toMap();
        if (m.value(QStringLiteral("type")).toString() != QLatin1String("sub"))
        {
            continue;
        }
        const QString external = m.value(QStringLiteral("external-filename")).toString();
        if (!external.isEmpty() && QDir::fromNativeSeparators(external) == normalizedTarget)
        {
            return m.value(QStringLiteral("id")).toInt();
        }
    }
    return -1;
}

void PlayerView::openSubtitleSettingsDialog()
{
    closePlayerMenu();

    auto *dialog = new PlayerSubtitleSettingsDialog(this);
    trackPlayerDialog(dialog);
}

void PlayerView::openDanmakuSettingsDialog()
{
    if (!shouldShowDanmakuHudControls())
    {
        return;
    }

    closePlayerMenu();

    auto *dialog = new PlayerDanmakuSettingsDialog(this);
    connect(dialog, &PlayerDanmakuSettingsDialog::liveReloadRequested, this,
            [this]()
            {
                if (!m_danmakuController || !m_danmakuController->hasPlaybackContext() ||
                    !m_danmakuController->isDanmakuEnabled())
                {
                    return;
                }
                m_danmakuController->applyRenderSettings();
            });
    connect(dialog, &PlayerDanmakuSettingsDialog::finished, this,
            [this, dialog](int)
            {
                if (!m_danmakuController)
                {
                    return;
                }

                if (dialog->requiresReload() && m_danmakuController->hasPlaybackContext() &&
                    m_danmakuController->isDanmakuEnabled())
                {
                    m_danmakuController->applyRenderSettings();
                }
            });
    trackPlayerDialog(dialog);
}

void PlayerView::openDanmakuInfoDialog()
{
    closePlayerMenu();

    auto *dialog = new PlayerInfoDialog(tr("Danmaku Information"), this, QSize(520, -1));
    dialog->setEmptyMessage(tr("No danmaku loaded"));
    dialog->setCopyToolTip(tr("Copy all danmaku information"));

    auto refreshSections = [this, safeDialog = QPointer<PlayerInfoDialog>(dialog)]()
    {
        if (!safeDialog)
        {
            return;
        }

        QList<PlayerInfoDialog::Section> sections;
        if (!m_danmakuController)
        {
            safeDialog->setSections(sections);
            return;
        }

        const bool loading = m_danmakuController->isLoading();
        const bool loaded = m_danmakuController->hasPreparedDanmaku();
        const bool visible = m_danmakuController->isDanmakuVisible();
        const int commentCount = m_danmakuController->commentCount();

        PlayerInfoDialog::Section statusSection{tr("Status"), {}};
        QString stateText;
        if (loading)
        {
            stateText = tr("Loading danmaku...");
        }
        else if (loaded)
        {
            stateText = tr("Loaded");
        }
        else
        {
            stateText = tr("No danmaku loaded");
        }
        statusSection.fields.append({tr("Status"), stateText});
        statusSection.fields.append({tr("Display"), visible ? tr("Visible") : tr("Hidden")});
        if (loaded)
        {
            statusSection.fields.append({
                tr("Comment Count"),
                commentCount > 0 ? tr("%1 comments").arg(commentCount) : tr("Comment count unavailable")
            });
        }
        sections.append(std::move(statusSection));

        if (loaded)
        {
            PlayerInfoDialog::Section sourceSection{tr("Source"), {}};
            const QString sourceTitle = m_danmakuController->sourceTitle().trimmed();
            sourceSection.fields.append({
                tr("Source Title"),
                sourceTitle.isEmpty() ? tr("Unknown Danmaku") : sourceTitle
            });
            const QString serverName = m_danmakuController->sourceServerName().trimmed();
            if (!serverName.isEmpty())
            {
                sourceSection.fields.append({tr("Danmaku Server"), serverName});
            }
            sourceSection.fields.append({
                tr("Provider"),
                formatDanmakuProviderLabel(m_danmakuController->sourceProvider())
            });
            const QString targetId = m_danmakuController->activeTargetId().trimmed();
            if (!targetId.isEmpty())
            {
                sourceSection.fields.append({tr("Source ID"), targetId});
            }
            sections.append(std::move(sourceSection));
        }

        safeDialog->setSections(sections);
    };

    refreshSections();
    if (m_danmakuController)
    {
        connect(m_danmakuController, &PlayerDanmakuController::stateChanged, dialog, refreshSections);
    }

    qInfo().noquote() << "[PlayerView] Opening danmaku info overlay"
                      << "| mediaId=" << m_currentMediaId
                      << "| loaded=" << (m_danmakuController && m_danmakuController->hasPreparedDanmaku())
                      << "| comments=" << (m_danmakuController ? m_danmakuController->commentCount() : 0);
    trackPlayerDialog(dialog);
}

void PlayerView::openMpvInfoDialog()
{
    closePlayerMenu();

    auto *dialog = new MpvInfoDialog(this);
    qInfo().noquote() << "[PlayerView] Opening mpv info overlay"
                      << "| mediaId=" << m_currentMediaId
                      << "| fileLoaded=" << m_fileLoaded;
    trackPlayerDialog(dialog);
    discardPlaybackMetrics();
    requestPlaybackMetrics();
}

void PlayerView::resolveInitialTrackTargets()
{
    m_targetAudioStreamIndex = -2;
    m_targetSubStreamIndex = -2;

    for (const auto &stream : m_currentMediaSourceInfo.mediaStreams) {
        if (!stream.isDefault) continue;
        if (stream.type == "Audio") m_targetAudioStreamIndex = stream.index;
        if (stream.type == "Subtitle") m_targetSubStreamIndex = stream.index;
    }
    const auto remembered = PlayerPreferenceUtils::validatedRememberedStreamSelection(
        m_playbackProfileId, m_currentMediaId, m_currentMediaSourceInfo);
    m_targetAudioStreamIndex = remembered.audioIndex.value_or(m_targetAudioStreamIndex);
    m_targetSubStreamIndex = remembered.subtitleIndex.value_or(m_targetSubStreamIndex);
}

void PlayerView::capturePlaybackTracks()
{
    const auto tracks = m_mpvWidget->controller()->getProperty("track-list").toList();
    if (tracks.isEmpty()) return;
    if (m_videoQuality.maxHeight == 0) {
        const auto selected = findSelectedTrackByType(tracks, QStringLiteral("audio"));
        m_targetAudioStreamIndex = selected.isEmpty() ? -1 : selected.value("ff-index", -2).toInt();
    }
    m_targetSubStreamIndex = -1;
    for (const auto &track : m_danmakuController->contentSubtitleTracks()) {
        if (!track.value("selected").toBool()) continue;
        m_targetSubStreamIndex = track.value("external").toBool()
            ? m_externalSubtitleIndices.value(QUrl(track.value("external-filename").toString()), -1)
            : track.value("ff-index", -1).toInt();
        break;
    }
}

void PlayerView::applyPlaybackTracks(const QVariantList &tracks)
{
    auto *controller = m_mpvWidget->controller();
    const bool transcoding = m_videoQuality.maxHeight > 0;
    const bool hideSubs = ConfigStore::instance()->get<bool>(ConfigKeys::PlayerHideSubtitles, false);
    if (m_targetAudioStreamIndex == -1 &&
        !findSelectedTrackByType(tracks, QStringLiteral("audio")).isEmpty())
        controller->setProperty("aid", "no");
    int subtitleTrackId = -1;
    for (const auto &value : tracks) {
        const auto track = value.toMap();
        const int index = track.value("ff-index", -1).toInt();
        if (track.value("type") == "audio" && m_targetAudioStreamIndex >= 0 &&
            (transcoding || index == m_targetAudioStreamIndex)) {
            const int trackId = track.value("id").toInt();
            if (!track.value("selected").toBool()) {
                qDebug() << "[PlayerView] Switching initial audio track | id:" << trackId
                         << "| ffIndex:" << index;
                controller->setProperty("aid", trackId);
            } else {
                qDebug() << "[PlayerView] Initial audio track already selected | id:" << trackId
                         << "| ffIndex:" << index;
            }
        }
        if (track.value("type") == "sub") {
            if (!hideSubs && !transcoding &&
                m_targetSubStreamIndex >= 0 && index == m_targetSubStreamIndex) {
                subtitleTrackId = track.value("id").toInt();
            }
        }
    }

    m_externalSubtitleIndices.clear();
    const auto &source = transcoding ? m_transcodeSource : m_currentMediaSourceInfo;
    bool addedExternalSub = false;
    for (const auto &stream : source.mediaStreams) {
        if (stream.type != "Subtitle") continue;
        
        if (!stream.isExternal && !(transcoding && stream.deliveryMethod == "External")) continue;
        QString resource = stream.deliveryUrl;
        if (resource.isEmpty()) {
            QString codec = stream.codec.toLower();
            if (codec.isEmpty() || codec == "subrip") codec = QStringLiteral("srt");
            resource = QStringLiteral("/Videos/%1/%2/Subtitles/%3/Stream.%4")
                           .arg(m_currentMediaId, source.id).arg(stream.index).arg(codec);
        }
        const QString url = m_core->mediaService()->playbackResourceUrl(resource);
        if (url.isEmpty()) continue;
        m_externalSubtitleIndices.insert(QUrl(url), stream.index);
        QString title = stream.displayTitle.isEmpty() ? stream.language : stream.displayTitle;
        if (title.isEmpty()) title = tr("External Sub %1").arg(stream.index);
        controller->command(QVariantList{"sub-add", url, "auto", title, stream.language});
        addedExternalSub = true;
        if (!hideSubs && stream.index == m_targetSubStreamIndex) {
            subtitleTrackId = findSubtitleTrackIdByPath(url);
        }
    }
    const bool hasDanmakuTrack = m_danmakuController->hasDanmakuTrack();
    if (hideSubs || m_targetSubStreamIndex == -1) {
        if (addedExternalSub || hasDanmakuTrack || !SubtitleStyleUtils::matchesSelection(tracks, 0))
            m_danmakuController->selectSubtitleTrack(QStringLiteral("no"));
    } else if (subtitleTrackId > 0) {
        const bool alreadySelected = !addedExternalSub && !hasDanmakuTrack &&
            SubtitleStyleUtils::matchesSelection(tracks, subtitleTrackId);
        if (!alreadySelected)
            m_danmakuController->selectSubtitleTrack(subtitleTrackId);
    }
    applyPersistedExternalSubtitleIfAny();
}

void PlayerView::resumePlaybackAfterFinishedSeek()
{
    if (!m_isPlaybackFinished || !m_mpvWidget)
    {
        return;
    }

    qDebug() << "[PlayerView] Resume playback after finished seek"
             << "| position=" << m_currentPosition
             << "| duration=" << m_totalDuration;

    m_isPlaybackFinished = false;
    m_isPlaying = true;
    m_isBuffering = false;
    m_isSeeking = false;
    m_mpvWidget->play();
    updatePowerInhibition();
    updateLoadingState();
    if (m_playPauseBtn)
    {
        m_playPauseBtn->setIcon(QIcon(":/svg/player/pause.svg"));
    }
}



void PlayerView::seekRelative(double delta, bool silent)
{
    if (m_isLiveTv) return;
    const bool shouldResumeFinishedPlayback = m_isPlaybackFinished && delta < 0.0;
    m_mpvWidget->seekRelative(delta);
    if (shouldResumeFinishedPlayback)
    {
        resumePlaybackAfterFinishedSeek();
    }

    if (!silent)
    {
        m_osdSeekPreviewPosition = -1.0;
        showToast(delta > 0 ? tr("Forward %1s").arg(std::abs(delta)) : tr("Rewind %1s").arg(std::abs(delta)));
        showControls();
    }
    else
    {
        if (m_osdLayer && m_topOpacity && m_topOpacity->opacity() <= 0.0)
        {
            const bool continuePreview = m_osdLayer->isSeekLineVisible() && m_osdSeekPreviewPosition >= 0.0;
            const double basePosition = continuePreview ? m_osdSeekPreviewPosition : m_currentPosition;
            double previewPosition = basePosition + delta;
            if (m_totalDuration > 0.0)
            {
                previewPosition = qBound(0.0, previewPosition, m_totalDuration);
            }
            else
            {
                previewPosition = qMax(0.0, previewPosition);
            }

            m_osdSeekPreviewPosition = previewPosition;
            m_osdLayer->showSeek(previewPosition, m_totalDuration, formatTime(previewPosition, m_totalDuration));
        }
    }
}

void PlayerView::applyVideoScale(int mode)
{
    m_videoScaleMode = qBound(0, mode, 3);
    auto *ctrl = m_mpvWidget->controller();
    ctrl->setProperty("keepaspect", m_videoScaleMode != 2);
    ctrl->setProperty("panscan", m_videoScaleMode == 1 ? 1.0 : 0.0);
    ctrl->setProperty("video-unscaled", m_videoScaleMode == 3);
    setScaleIcon();
}

void PlayerView::syncFullscreenScale()
{
    const bool fit = m_windowPrefs.fullscreenScale == "fit";
    const bool active = m_windowPrefs.mode == "fullscreen" && window()->isFullScreen() &&
                        (fit || m_windowPrefs.fullscreenScale == "stretch");
    if (active == m_fullscreenScaleActive) return;
    m_fullscreenScaleActive = active;
    applyVideoScale(active ? (fit ? 0 : 2) : ConfigStore::instance()->get<int>(ConfigKeys::PlayerDefaultScale, 1));
    qDebug() << "[PlayerView] Fullscreen scale override" << active << "scale" << m_videoScaleMode;
}

void PlayerView::cycleVideoScale()
{
    applyVideoScale((m_videoScaleMode + 1) % 4);
    switch (m_videoScaleMode) {
    case 0: showToast(tr("Scale: Fit")); break;
    case 1: showToast(tr("Scale: Crop")); break;
    case 2: showToast(tr("Scale: Stretch")); break;
    case 3: showToast(tr("Scale: Original")); break;
    }
    if (!m_fullscreenScaleActive)
        ConfigStore::instance()->set(ConfigKeys::PlayerDefaultScale, m_videoScaleMode);
}

void PlayerView::setScaleIcon()
{
    switch (m_videoScaleMode)
    {
    case 0:
        m_scaleBtn->setIcon(QIcon(":/svg/player/scale-fit.svg"));
        break;
    case 1:
        m_scaleBtn->setIcon(QIcon(":/svg/player/scale-crop.svg"));
        break;
    case 2:
        m_scaleBtn->setIcon(QIcon(":/svg/player/scale-stretch.svg"));
        break;
    case 3:
        m_scaleBtn->setIcon(QIcon(":/svg/player/scale-original.svg"));
        break;
    }
}

void PlayerView::showToast(const QString &msg)
{
    if (m_isViewTearingDown)
    {
        return;
    }

    QString normalized = msg;
    normalized.replace(QLatin1Char('\r'), QLatin1Char(' '));
    normalized.replace(QLatin1Char('\n'), QLatin1Char(' '));
    normalized = normalized.simplified();

    m_toastLabel->setFullText(normalized);
    m_toastLabel->show();
    if (m_toastAboveProgress) {
        updateOverlayLayout();
    } else if (m_toastSlotLayout) {
        m_toastSlotLayout->activate();
    }
    m_toastTimer->start(2500);
}

void PlayerView::requestPlaybackMetrics()
{
    const auto *mpvInfoDialog = activeMpvInfoDialog();
    const bool showMpvInfo = mpvInfoDialog && mpvInfoDialog->isVisible();
    const bool collectStatistics = m_showStatisticsOverlay || showMpvInfo;
    if (!m_fileLoaded || m_isSeeking || m_hasReportedStop || m_isViewTearingDown ||
        m_metricsScope || (!collectStatistics && !m_previewController->needsBufferSample() &&
                           (!m_playerChromeVisible || m_totalDuration <= 0.0)))
        return;

    
    
    static const QStringList statisticsProperties{
        QStringLiteral("demuxer-cache-state"), QStringLiteral("track-list"),
        QStringLiteral("chapter-list"), QStringLiteral("chapter"),
        QStringLiteral("current-vo"), QStringLiteral("hwdec-current"),
        QStringLiteral("avsync"), QStringLiteral("display-fps"),
        QStringLiteral("estimated-display-fps"), QStringLiteral("container-fps"),
        QStringLiteral("frame-drop-count"), QStringLiteral("decoder-frame-drop-count"),
        QStringLiteral("video-codec"), QStringLiteral("video-format"),
        QStringLiteral("width"), QStringLiteral("height"),
        QStringLiteral("video-params"), QStringLiteral("video-bitrate"),
        QStringLiteral("audio-codec"), QStringLiteral("current-ao"),
        QStringLiteral("audio-device"), QStringLiteral("audio-params"),
        QStringLiteral("audio-bitrate"),
    };
    QStringList properties = collectStatistics ? statisticsProperties
        : QStringList{QStringLiteral("demuxer-cache-state")};
    if (showMpvInfo) {
        properties << QStringLiteral("options/glsl-shaders") << QStringLiteral("options/hwdec")
                   << QStringLiteral("options/video-sync") << QStringLiteral("mpv-version");
    }
    auto *controller = m_mpvWidget->controller();
    m_metricsScope = controller->reserveRequestId();
    m_metricsPending = properties.size();
    m_playbackMetrics.clear();
    for (const auto &name : properties) controller->requestProperty(name, m_metricsScope);
}

void PlayerView::discardPlaybackMetrics()
{
    if (m_metricsScope) m_mpvWidget->controller()->discardPropertyRequests(m_metricsScope);
    m_metricsScope = 0;
    m_metricsPending = 0;
    m_playbackMetrics.clear();
}

void PlayerView::updateStatisticsDisplay(const QVariantMap &metrics)
{
    const QVariantMap videoParams = metrics.value(QStringLiteral("video-params")).toMap();
    const QVariantMap audioParams = metrics.value(QStringLiteral("audio-params")).toMap();
    const QVariantList tracks = metrics.value(QStringLiteral("track-list")).toList();
    const QVariantMap selectedVideoTrack = findSelectedTrackByType(tracks, QStringLiteral("video"));
    const QVariantMap selectedAudioTrack = findSelectedTrackByType(tracks, QStringLiteral("audio"));
    const QVariantMap selectedSubtitleTrack = findSelectedTrackByType(tracks, QStringLiteral("sub"));

    const MediaSourceInfo &source = m_currentMediaSourceInfo;
    const MediaStreamInfo *videoStream = findFirstStreamByType(source, QStringLiteral("Video"));
    const MediaStreamInfo *audioStream = findFirstStreamByType(source, QStringLiteral("Audio"));

    auto addField = [](MpvInfoDialog::Section &section, const QString &label, const QString &value)
    { section.fields.append({label, trimOrDash(value)}); };

    MpvInfoDialog::Section generalSection{tr("General"), {}};

    QString sourcePath = firstNonEmpty({source.path, m_currentMediaItem.path});
    sourcePath = QUrl::fromPercentEncoding(sourcePath.toUtf8()).trimmed();

    QString fileDisplay = sourcePath;
    if (!fileDisplay.isEmpty())
    {
        const QFileInfo fileInfo(fileDisplay);
        if (!fileInfo.fileName().isEmpty())
        {
            fileDisplay = fileInfo.fileName();
        }
    }
    if (fileDisplay.isEmpty())
    {
        fileDisplay = firstNonEmpty({source.name, m_currentMediaItem.name, m_fullTitle});
    }
    addField(generalSection, tr("File"), fileDisplay);

    QStringList sessionParts;
    if (!m_currentMediaId.isEmpty())
    {
        sessionParts << tr("Item ID") + QStringLiteral("=") + m_currentMediaId;
    }
    if (!m_currentMediaSourceId.isEmpty())
    {
        sessionParts << tr("Media Source ID") + QStringLiteral("=") + m_currentMediaSourceId;
    }
    if (!m_currentPlaySessionId.isEmpty())
    {
        sessionParts << tr("Play Session ID") + QStringLiteral("=") + m_currentPlaySessionId;
    }
    if (!sessionParts.isEmpty())
    {
        addField(generalSection, tr("Session"), sessionParts.join(QStringLiteral("  ")));
    }

    const QVariantList chapterList = metrics.value(QStringLiteral("chapter-list")).toList();
    const int chapterIndex = metrics.value(QStringLiteral("chapter")).toInt();
    if (!chapterList.isEmpty() && chapterIndex >= 0 && chapterIndex < chapterList.size())
    {
        const QVariantMap chapterInfo = chapterList.at(chapterIndex).toMap();
        QString chapterTitle = chapterInfo.value(QStringLiteral("title")).toString().trimmed();
        if (chapterTitle.isEmpty())
        {
            chapterTitle = tr("Chapter") + QStringLiteral(" ") + QString::number(chapterIndex + 1);
        }
        chapterTitle += QStringLiteral(" (%1 / %2)").arg(chapterIndex + 1).arg(chapterList.size());
        addField(generalSection, tr("Chapter"), chapterTitle);
    }

    const qint64 fileSize = source.size > 0 ? source.size : m_currentMediaItem.size;
    const QString container = firstNonEmpty({source.container.toUpper(), m_currentMediaItem.container.toUpper()});
    addField(
        generalSection, tr("Size"),
        joinNonEmpty({fileSize > 0 ? FileUtils::formatSize(fileSize) : QString(), container}, QStringLiteral("  ")));

    const QVariantMap cacheState = metrics.value(QStringLiteral("demuxer-cache-state")).toMap();
    const qint64 cacheBytes = qMax(qMax(variantToLongLong(cacheState.value(QStringLiteral("fw-bytes"))),
                                        variantToLongLong(cacheState.value(QStringLiteral("file-cache-bytes")))),
                                   variantToLongLong(cacheState.value(QStringLiteral("total-bytes"))));
    double cacheDuration = metrics.value(QStringLiteral("demuxer-cache-duration")).toDouble();
    if (cacheDuration <= 0.0)
    {
        cacheDuration = variantToDouble(cacheState.value(QStringLiteral("cache-duration")));
    }
    const qint64 cacheSpeed = m_effectiveNetworkSpeed;
    addField(generalSection, tr("Cache"),
             joinNonEmpty({cacheBytes > 0 ? FileUtils::formatSize(cacheBytes) : QString(),
                           formatDurationValue(cacheDuration), formatDataRateValue(cacheSpeed)},
                          QStringLiteral("  ")));

    const QString voName = metrics.value(QStringLiteral("current-vo")).toString().trimmed();
    QString decoderName = metrics.value(QStringLiteral("hwdec-current")).toString().trimmed();
    if (decoderName.isEmpty() || decoderName.compare(QStringLiteral("no"), Qt::CaseInsensitive) == 0)
    {
        decoderName = tr("Software (CPU)");
    }
    else
    {
        decoderName = decoderName.toUpper();
    }

    QStringList playbackParts;
    if (m_videoQuality.maxHeight > 0) playbackParts << PlayerPreferenceUtils::videoQualityLabel(m_videoQuality);
    if (!voName.isEmpty())
    {
        playbackParts << voName;
    }
    if (!decoderName.isEmpty())
    {
        playbackParts << decoderName;
    }
    playbackParts << tr("Speed") + QStringLiteral(" ") + stripTrailingZeros(QString::number(m_currentSpeed, 'f', 2)) +
                         QStringLiteral("X");

    const double avsync = metrics.value(QStringLiteral("avsync")).toDouble();
    const QString avsyncText = formatAvSyncValue(avsync);
    if (!avsyncText.isEmpty())
    {
        playbackParts << tr("A-V") + QStringLiteral(" ") + avsyncText;
    }
    addField(generalSection, tr("Playback"), playbackParts.join(QStringLiteral("  ")));

    double displayFps = metrics.value(QStringLiteral("display-fps")).toDouble();
    if (displayFps <= 0.0)
    {
        displayFps = metrics.value(QStringLiteral("estimated-display-fps")).toDouble();
    }
    double videoFps = metrics.value(QStringLiteral("container-fps")).toDouble();
    if (videoFps <= 0.0)
    {
        videoFps = selectedVideoTrack.value(QStringLiteral("demux-fps")).toDouble();
    }
    if (videoFps <= 0.0 && videoStream)
    {
        videoFps = videoStream->realFrameRate;
    }

    QStringList refreshParts;
    if (displayFps > 0.0)
    {
        refreshParts << QStringLiteral("%1 Hz").arg(stripTrailingZeros(QString::number(displayFps, 'f', 2)));
    }
    const QString frameRateText = formatFrameRateValue(videoFps);
    if (!frameRateText.isEmpty())
    {
        refreshParts << frameRateText;
    }
    addField(generalSection, tr("Refresh Rate"), refreshParts.join(QStringLiteral("  ")));

    const QString outputDrops = metrics.value(QStringLiteral("frame-drop-count")).toString().trimmed();
    const QString decoderDrops = metrics.value(QStringLiteral("decoder-frame-drop-count")).toString().trimmed();
    QStringList dropParts;
    if (!outputDrops.isEmpty())
    {
        dropParts << tr("Output") + QStringLiteral(" ") + outputDrops;
    }
    if (!decoderDrops.isEmpty())
    {
        dropParts << tr("Decoder") + QStringLiteral(" ") + decoderDrops;
    }
    addField(generalSection, tr("Dropped Frames"), dropParts.join(QStringLiteral("  ")));

    MpvInfoDialog::Section videoSection{tr("Video"), {}};

    const QString videoCodec = firstNonEmpty({metrics.value(QStringLiteral("video-codec")).toString().toUpper(),
                                              selectedVideoTrack.value(QStringLiteral("codec")).toString().toUpper(),
                                              videoStream ? videoStream->codec.toUpper() : QString()});
    const QString videoFormat = metrics.value(QStringLiteral("video-format")).toString().toUpper().trimmed();
    const QString videoProfile = videoStream ? videoStream->profile.trimmed() : QString();
    const QString videoLevel = videoStream ? formatLevelValue(videoStream->level) : QString();

    QStringList videoCodecParts;
    if (!videoCodec.isEmpty())
    {
        videoCodecParts << videoCodec;
    }
    if (!videoFormat.isEmpty())
    {
        videoCodecParts << videoFormat;
    }
    if (!videoProfile.isEmpty())
    {
        videoCodecParts << videoProfile;
    }
    if (!videoLevel.isEmpty())
    {
        videoCodecParts << QStringLiteral("L%1").arg(videoLevel);
    }
    addField(videoSection, tr("Video"), videoCodecParts.join(QStringLiteral(" / ")));

    addField(videoSection, tr("Frame Rate"), frameRateText);

    int sourceWidth = metrics.value(QStringLiteral("width")).toInt();
    int sourceHeight = metrics.value(QStringLiteral("height")).toInt();
    if ((sourceWidth <= 0 || sourceHeight <= 0) && videoStream)
    {
        sourceWidth = videoStream->width;
        sourceHeight = videoStream->height;
    }
    const double displayWidthRaw = videoParams.value(QStringLiteral("dw")).toDouble();
    const double displayHeightRaw = videoParams.value(QStringLiteral("dh")).toDouble();
    const int displayWidth = displayWidthRaw > 0.0 ? qRound(displayWidthRaw) : sourceWidth;
    const int displayHeight = displayHeightRaw > 0.0 ? qRound(displayHeightRaw) : sourceHeight;

    QString resolutionText = formatDimensionValue(sourceWidth, sourceHeight);
    const QString displayDimensions = formatDimensionValue(displayWidth, displayHeight);
    if (resolutionText.isEmpty())
    {
        resolutionText = displayDimensions;
    }
    else if (!displayDimensions.isEmpty() && displayDimensions != resolutionText)
    {
        resolutionText += QStringLiteral(" -> ") + displayDimensions;
    }
    const QString aspectText =
        formatAspectValue(displayWidth, displayHeight, videoStream ? videoStream->aspectRatio : QString());
    if (!aspectText.isEmpty())
    {
        resolutionText += QStringLiteral(" (%1)").arg(aspectText);
    }
    addField(videoSection, tr("Resolution"), resolutionText);

    const QString pixelFormat = firstNonEmpty(
        {videoParams.value(QStringLiteral("pixelformat")).toString(), videoStream ? videoStream->pixelFormat : QString()});
    const QString colorLevels = videoParams.value(QStringLiteral("colorlevels")).toString().trimmed();
    const int bitDepth = videoStream ? videoStream->bitDepth : 0;
    addField(videoSection, tr("Format"),
             joinNonEmpty({pixelFormat, colorLevels, bitDepth > 0 ? tr("%1-bit").arg(bitDepth) : QString()},
                          QStringLiteral("  ")));

    const QString colorMatrix = videoParams.value(QStringLiteral("colormatrix")).toString().trimmed();
    const QString colorPrimaries = videoParams.value(QStringLiteral("primaries")).toString().trimmed();
    const QString colorTransfer = videoParams.value(QStringLiteral("gamma")).toString().trimmed();
    addField(videoSection, tr("Color"), joinNonEmpty({colorMatrix, colorPrimaries, colorTransfer}, QStringLiteral("  ")));

    qint64 videoBitrate = metrics.value(QStringLiteral("video-bitrate")).toLongLong();
    if (videoBitrate <= 0 && videoStream)
    {
        videoBitrate = videoStream->bitRate;
    }
    if (videoBitrate <= 0)
    {
        videoBitrate = m_currentMediaItem.bitrate;
    }
    addField(videoSection, tr("Bitrate"), formatBitrateValue(videoBitrate));

    MpvInfoDialog::Section audioSection{tr("Audio"), {}};

    const QString audioCodec = firstNonEmpty({metrics.value(QStringLiteral("audio-codec")).toString().toUpper(),
                                              selectedAudioTrack.value(QStringLiteral("codec")).toString().toUpper(),
                                              audioStream ? audioStream->codec.toUpper() : QString()});
    const QString currentAo = metrics.value(QStringLiteral("current-ao")).toString().trimmed();
    addField(audioSection, tr("Audio"),
             joinNonEmpty({audioCodec, !currentAo.isEmpty() ? tr("AO %1").arg(currentAo) : QString()},
                          QStringLiteral("  ")));

    addField(audioSection, tr("Device"), metrics.value(QStringLiteral("audio-device")).toString());

    const int channelCount =
        qMax(audioParams.value(QStringLiteral("channel-count")).toInt(), audioStream ? audioStream->channels : 0);
    const QString channelLayout = firstNonEmpty({audioParams.value(QStringLiteral("channels")).toString(),
                                                 selectedAudioTrack.value(QStringLiteral("demux-channels")).toString(),
                                                 audioStream ? audioStream->channelLayout : QString()});
    addField(audioSection, tr("Channels"),
             joinNonEmpty({channelCount > 0 ? tr("%1 ch").arg(channelCount) : QString(), channelLayout},
                          QStringLiteral("  ")));

    int sampleRate = audioParams.value(QStringLiteral("samplerate")).toInt();
    if (sampleRate <= 0)
    {
        sampleRate = selectedAudioTrack.value(QStringLiteral("demux-samplerate")).toInt();
    }
    if (sampleRate <= 0 && audioStream)
    {
        sampleRate = audioStream->sampleRate;
    }
    addField(audioSection, tr("Sample Rate"), sampleRate > 0 ? QStringLiteral("%1 Hz").arg(sampleRate) : QString());

    qint64 audioBitrate = metrics.value(QStringLiteral("audio-bitrate")).toLongLong();
    if (audioBitrate <= 0 && audioStream)
    {
        audioBitrate = audioStream->bitRate;
    }
    addField(audioSection, tr("Bitrate"), formatBitrateValue(audioBitrate));

    if (!selectedSubtitleTrack.isEmpty())
    {
        const QString subtitleLabel = firstNonEmpty({selectedSubtitleTrack.value(QStringLiteral("title")).toString(),
                                                     selectedSubtitleTrack.value(QStringLiteral("lang")).toString()});
        if (!subtitleLabel.isEmpty())
        {
            addField(audioSection, tr("Subtitle"), subtitleLabel);
        }
    }

    QList<MpvInfoDialog::Section> sections{generalSection, videoSection, audioSection};

    if (m_showStatisticsOverlay) {
        QStringList lines;
        for (int i = 0; i < sections.size(); ++i) {
            if (i > 0) lines << QString();
            for (const MpvInfoDialog::Field &field : sections.at(i).fields) {
                lines << (field.label + QStringLiteral(": ") + field.value);
            }
        }
        m_statisticsOverlay->setLines(lines);
        m_statisticsOverlay->setFixedHeight(m_statisticsOverlay->sizeHint().height());
    }
    if (auto *mpvInfoDialog = activeMpvInfoDialog(); mpvInfoDialog && mpvInfoDialog->isVisible()) {
        QStringList shaders;
        const auto shaderPaths = metrics.value(QStringLiteral("options/glsl-shaders")).toList();
        for (const auto &path : shaderPaths) shaders.append(QFileInfo(path.toString()).fileName());
        MpvInfoDialog::Section mpvSection{tr("mpv"), {}};
        addField(mpvSection, tr("Render Backend"),
                 m_mpvWidget->isD3D11Renderer() ? QStringLiteral("D3D11") : QStringLiteral("OpenGL"));
        addField(mpvSection, tr("mpv Version"), metrics.value(QStringLiteral("mpv-version")).toString());
        addField(mpvSection, tr("Decoder Priority"), metrics.value(QStringLiteral("options/hwdec")).toString());
        addField(mpvSection, tr("Video Sync Mode"), metrics.value(QStringLiteral("options/video-sync")).toString());
        addField(mpvSection, tr("Active Shaders"), shaders.join(QStringLiteral(", ")));
        sections.append(std::move(mpvSection));
        mpvInfoDialog->setSections(sections);
    }
}

void PlayerView::toggleFullscreenWindow()
{
    if (window()->isFullScreen())
    {
        window()->showNormal();
    }
    else
    {
        window()->showFullScreen();
    }
}

QCoro::Task<void> PlayerView::fetchPlaybackLogo(QString mediaId, QString logoTag)
{
    QPointer<PlayerView> view(this);
    QPointer<MediaService> service(m_core->mediaService());
    const auto generation = m_playbackGeneration;
    try {
        const QPixmap pix = co_await service->fetchImage(mediaId, "Logo", logoTag, 400);
        if (!view || !service || !view->isCurrentPlayback(generation) || pix.isNull())
            co_return;
        view->m_logoLabel->setPixmap(pix.scaled(140, 55, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        view->m_logoLabel->adjustSize();
        view->m_logoOpacity->setOpacity(view->m_topOpacity->opacity());
        view->updateOverlayLayout();
    } catch (...) {
        qDebug() << "[PlayerView] Optional playback logo unavailable";
    }
}

QCoro::Task<void> PlayerView::resolveDanmakuPlaybackContext(
    QPointer<PlayerView> safeThis,
    QPointer<QEmbyCore> core,
    QString mediaId,
    QString fallbackTitle,
    MediaSourceInfo sourceInfo)
{
    if (!safeThis || !core || !core->mediaService() || mediaId.isEmpty()) {
        co_return;
    }

    const auto generation = safeThis->m_playbackGeneration;
    try {
        MediaItem detail = co_await core->mediaService()->getItemDetail(mediaId);
        if (!safeThis || !core || !safeThis->isCurrentPlayback(generation) ||
            safeThis->m_currentMediaId != mediaId || !safeThis->m_danmakuController) {
            co_return;
        }
        if (detail.id != mediaId && safeThis->m_currentMediaItem.id == mediaId)
            detail = safeThis->m_currentMediaItem;
        if (detail.id.isEmpty()) detail.id = mediaId;
        if (detail.id != mediaId) co_return;
        if (detail.name.isEmpty()) {
            detail.name = fallbackTitle;
        }
        if (sourceInfo.id.isEmpty() && !detail.mediaSources.isEmpty()) {
            const auto selectedIt = std::find_if(
                detail.mediaSources.cbegin(), detail.mediaSources.cend(),
                [safeThis](const MediaSourceInfo &candidate) {
                    return safeThis &&
                           candidate.id == safeThis->m_currentMediaSourceId;
                });
            sourceInfo = selectedIt == detail.mediaSources.cend()
                             ? detail.mediaSources.first()
                             : *selectedIt;
        }

        if (safeThis->m_currentMediaItem.id.isEmpty())
            safeThis->m_currentMediaItem = detail;
        PlayerLaunchContext context;
        context.mediaItem = detail;
        context.selectedSource = sourceInfo;
        qDebug().noquote()
            << "[Danmaku][PlayerView] Resolved complete playback context"
            << "| mediaId:" << detail.id
            << "| sourceId:" << sourceInfo.id
            << "| itemType:" << detail.type
            << "| title:" << detail.name
            << "| providerIds:" << detail.providerIds.keys().join(QStringLiteral(","));
        safeThis->m_danmakuController->setPlaybackContext(context, safeThis->m_fileLoaded);
    } catch (const std::exception &) {
        if (safeThis && core && safeThis->isCurrentPlayback(generation) &&
            safeThis->m_currentMediaId == mediaId && safeThis->m_danmakuController) {
            qWarning() << "[Danmaku][PlayerView] Failed to resolve playback context";
            if (safeThis->m_currentMediaItem.id == mediaId)
                safeThis->m_danmakuController->setPlaybackContext(
                    PlayerLaunchContext{safeThis->m_currentMediaItem, sourceInfo}, safeThis->m_fileLoaded);
        }
    }
}

void PlayerView::finishPlaybackReveal()
{
    if (m_revealId.isEmpty()) return;
    const auto entry = m_playbackHudToggles.value(m_revealId);
    m_revealId.clear();
    if (!entry.session) return;
    if (m_playbackEffectEnabled)
        entry.reveal->setCoverage(entry.session, 1.0);
    else
        entry.session->setEnabled(false);
}

void PlayerView::cancelPlaybackEffect()
{
    finishPlaybackReveal();
    for (auto &entry : m_playbackHudToggles) entry.pendingTransition.reset();
    m_pendingEffectButton.setLight(m_playbackEffectEnabled ? 1 : 0);
    m_pendingEffectButton = {};
    if (m_mpvWidget) m_mpvWidget->controller()->cancelVideoSnapshot();
    if (m_playbackEffectTransition) m_playbackEffectTransition->stop();
    if (!m_isViewTearingDown && m_glassBackdrop) m_glassBackdrop->resumePendingRefresh();
}

void PlayerView::addPlaybackQuickToggles(QHBoxLayout *layout)
{
    auto ids = m_playbackHudToggles.keys();
    ids.sort();
    for (const auto &id : ids) {
        auto &toggle = m_playbackHudToggles[id];
        const auto *quick = toggle.quickToggle;
        if (!quick || !toggle.session) continue;

        if (!m_playbackEffectTransition) {
            m_playbackEffectTransition = new PlayerEffectTransition(this);
            m_playbackEffectTransition->setGeometry(m_mpvWidget->geometry());
            m_playbackEffectTransition->stackUnder(m_loadingOverlay);
            m_mpvWidget->setEffectTransition(m_playbackEffectTransition);
            connect(m_playbackEffectTransition, &PlayerEffectTransition::backdropRequested,
                    m_mpvWidget->controller(), &MpvController::requestVideoSnapshot);
            connect(m_mpvWidget, &MpvWidget::videoRedrawPresented, this, [this] {
                if (!m_pendingEffectButton.widget || m_isViewTearingDown || !m_mpvWidget->hasPresentedVideo()) return;
                const auto button = m_pendingEffectButton;
                m_pendingEffectButton = {};
                showControls();
                m_playbackEffectTransition->play(m_playbackEffectEnabled, button, m_revealCoverage);
            });
            connect(m_playbackEffectTransition, &PlayerEffectTransition::coverageChanged, this, [this](double fraction) {
                const auto entry = m_playbackHudToggles.constFind(m_revealId);
                if (entry == m_playbackHudToggles.cend() || !entry->session) return;
                m_revealCoverage = fraction;
                const auto video = m_nativeDanmakuOverlay->videoRect();
                if (video.isEmpty()) return;
                const double edge = fraction * m_mpvWidget->width();
                entry->reveal->setCoverage(entry->session, qBound(0.0, (edge - video.left()) / video.width(), 1.0));
            });
            connect(m_playbackEffectTransition, &PlayerEffectTransition::finished, this, [this] {
                finishPlaybackReveal();
                m_hideTimer->start(kHudAutoHideDelayMs);
            });
            connect(m_playbackEffectTransition, &PlayerEffectTransition::finished,
                    m_glassBackdrop, &PlayerGlassBackdrop::resumePendingRefresh);
            connect(m_mpvWidget->controller(), &MpvController::videoSnapshotReady,
                    m_playbackEffectTransition, &PlayerEffectTransition::setBackdrop);
            connect(m_mpvWidget, &MpvWidget::videoPresentationChanged, this, [this](bool presented) {
                if (!presented) cancelPlaybackEffect();
            });
        }

        const auto label = QCoreApplication::translate("PlaybackPlugin", toggle.provider->toggleLabel);
        const bool useTextButton = id == QLatin1String("org.qemby.anime4k");
        QPushButton *button;
        if (useTextButton) {
            button = new PlayerEffectTextButton(label, m_bottomHUD);
            layout->insertWidget(layout->indexOf(m_mediaSwitchBtn), button);
        } else {
            button = createHudButton(QString::fromUtf8(quick->icon));
            layout->addWidget(button);
        }
        button->setObjectName(QStringLiteral("playerEffectToggle"));
        button->setCheckable(true);
        button->setFocusPolicy(Qt::TabFocus);
        if (quick->observeState) m_playbackEffectTransition->prepareTitle(label);
        button->setToolTip(label);
        button->setAccessibleName(label);
        button->setVisible(PluginHost::isEnabled(id));

        const PlayerEffectTransition::HudButton effectButton{
            button, button->icon(), useTextButton ? QIcon() : QIcon(QString::fromUtf8(quick->activeIcon))};
        if (auto *plate = qobject_cast<PlayerEffectTextButton *>(button)) {
            const auto *availability = static_cast<const QEmbyPluginPlaybackHud::Availability *>(
                PluginHost::findInterface(QEmbyPluginPlaybackHud::AvailabilityInterfaceId,
                                          QEmbyPluginPlaybackHud::AvailabilityInterfaceVersion,
                                          id.toUtf8().constData(), PluginHost::InterfaceScope::Installed));
            const auto refreshPlate = [this, id, plate] {
                const auto entry = m_playbackHudToggles.constFind(id);
                if (m_isViewTearingDown || entry == m_playbackHudToggles.cend()) return;
                QString reason = entry->unavailableReason;
                if (reason.isEmpty() && !m_mpvWidget->hasPresentedVideo())
                    reason = tr("Player is not ready");
                const bool wasUnavailable = !plate->unavailableReason().isEmpty();
                plate->setUnavailableReason(reason);
                if (reason.isEmpty()) {
                    if (wasUnavailable && !entry->pendingTransition && !m_playbackEffectTransition->targets(plate))
                        plate->setLightProgress(entry->applied ? 1 : 0);
                    return;
                }
                if (m_revealId == id || m_pendingEffectButton.widget == plate ||
                    m_playbackEffectTransition->targets(plate))
                    cancelPlaybackEffect();
                plate->setLightProgress(0);
            };
            connect(m_mpvWidget, &MpvWidget::videoPresentationChanged, plate, refreshPlate);
            if (availability && availability->observe) {
                availability->observe(toggle.session, plate, [this, id, refreshPlate](const QString &reason) {
                    auto entry = m_playbackHudToggles.find(id);
                    if (m_isViewTearingDown || entry == m_playbackHudToggles.end()) return;
                    entry->unavailableReason = reason;
                    refreshPlate();
                });
            } else {
                refreshPlate();
            }
        }
        if (!quick->observeState)
            connect(button, &QPushButton::toggled, button, [effectButton](bool on) { effectButton.setLight(on); });
        connect(button, &QPushButton::clicked, this, [this, id, effectButton](bool checked) {
            auto entry = m_playbackHudToggles.find(id);
            if (m_isViewTearingDown || entry == m_playbackHudToggles.end() || !entry->session) return;
            const auto *plate = qobject_cast<PlayerEffectTextButton *>(effectButton.widget.data());
            if (plate && !plate->unavailableReason().isEmpty()) {
                showControls();
                showToast(plate->unavailableReason());
                return;
            }

            const bool reversing = m_pendingEffectButton.widget == effectButton.widget ||
                                   m_playbackEffectTransition->targets(effectButton.widget.data());
            const qreal currentLight = effectButton.lightProgress();
            const bool resume = m_revealId == id && entry->applied && m_mpvWidget->hasPresentedVideo();
            if (resume) m_revealId.clear();
            cancelPlaybackEffect();
            if (reversing) effectButton.setLight(currentLight);
            if (!resume) m_revealCoverage = checked ? 0.0 : 1.0;
            if (entry->reveal && entry->quickToggle->observeState && m_mpvWidget->hasPresentedVideo() &&
                (resume || (checked ? !entry->session->enabled() : entry->applied))) {
                m_revealId = id;
                m_playbackEffectEnabled = checked;
                if (resume || !checked) {
                    
                    showControls();
                    m_playbackEffectTransition->play(checked, effectButton, m_revealCoverage);
                    return;
                }
                entry->reveal->setCoverage(entry->session, 0.0);
            }
            if (entry->quickToggle->observeState && m_mpvWidget->hasPresentedVideo())
                entry->pendingTransition = checked;
            entry->session->setEnabled(checked);
            showControls();
        });
        PluginHost::observeEnabled(id, button, [this, id, button, effectButton](bool enabled) {
            if (m_isViewTearingDown || enabled == !button->isHidden()) return;
            button->setVisible(enabled);
            if (!enabled) {
                if (m_revealId == id || m_pendingEffectButton.widget == button || m_playbackEffectTransition->targets(button))
                    cancelPlaybackEffect();
                auto entry = m_playbackHudToggles.find(id);
                if (entry != m_playbackHudToggles.end()) {
                    entry->pendingTransition.reset();
                    if (entry->session) entry->session->setEnabled(false);
                }
                button->setChecked(false);
                effectButton.setLight(0);
            }
            updateOverlayLayout();
        });
        if (quick->observeState) {
            using QEmbyPluginPlaybackHud::QuickToggleState;
            quick->observeState(toggle.session, button, [this, id, button, effectButton](QuickToggleState state) {
                auto entry = m_playbackHudToggles.find(id);
                if (m_isViewTearingDown || entry == m_playbackHudToggles.end()) return;
                const bool applied = state == QuickToggleState::Applied;
                entry->applied = applied;
                const bool ownsEffect = m_revealId == id || m_pendingEffectButton.widget == button || m_playbackEffectTransition->targets(button);
                if (state == QuickToggleState::Rejected) {
                    if (ownsEffect) cancelPlaybackEffect();
                    button->setChecked(false);
                    entry->pendingTransition.reset();
                    effectButton.setLight(0);
                    return;
                }
                
                if (entry->pendingTransition && *entry->pendingTransition != applied) return;
                if (!entry->pendingTransition || !m_mpvWidget->hasPresentedVideo()) {
                    if (ownsEffect && applied == m_playbackEffectEnabled) return;
                    if (ownsEffect) cancelPlaybackEffect();
                    effectButton.setLight(applied);
                    if (entry->pendingTransition == applied) entry->pendingTransition.reset();
                    return;
                }
                entry->pendingTransition.reset();
                m_playbackEffectEnabled = applied;
                m_pendingEffectButton = effectButton;
                m_mpvWidget->requestPresentedVideoRedraw();
            });
        }
    }
}

void PlayerView::setPlaybackPluginAnimation(bool animation)
{
    if (m_playbackPluginAnimation == animation) return;
    m_playbackPluginAnimation = animation;
    for (const auto &toggle : std::as_const(m_playbackHudToggles)) {
        if (toggle.session && toggle.provider->setAnimation)
            toggle.provider->setAnimation(toggle.session, animation);
    }
}

QCoro::Task<void> PlayerView::resolvePlaybackPluginSeriesAnimation(QString seriesId)
{
    const QPointer<PlayerView> guard(this);
    const auto generation = m_playbackGeneration;
    const auto profile = m_core->serverManager()->activeProfile();
    try {
        const QStringList itemIds{seriesId};
        const auto items = co_await m_core->mediaService()->getItemsByIds(itemIds, QStringLiteral("Genres,Tags"));
        if (!guard || guard->m_isViewTearingDown || guard->m_hasReportedStop ||
            guard->m_playbackGeneration != generation) co_return;
        const auto currentProfile = guard->m_core->serverManager()->activeProfile();
        if (currentProfile.id != profile.id || currentProfile.userId != profile.userId) co_return;
        if (!items.isEmpty() && items.first().id == seriesId && items.first().hasAnimationMetadata())
            guard->setPlaybackPluginAnimation(true);
    } catch (const std::exception &) {
        qDebug() << "[Plugins] Series categories unavailable";
    }
}

void PlayerView::playMedia(const QString &mediaId, const QString &title, const QString &streamUrl,
                           long long startPositionTicks, const QVariant &sourceInfoVar)
{
    if (m_isViewTearingDown) return;
    const bool newItem = mediaId != m_currentMediaId;
    
    
    if (!m_currentMediaId.isEmpty())
    {
        stopAndReport();
    }
    ++m_playbackGeneration;
    const ServerProfile partsProfile = m_core->serverManager()->activeProfile();
    if (m_partsServerId != partsProfile.id || m_partsUserId != partsProfile.userId ||
        MediaPartUtils::indexOf(m_playbackParts, mediaId) < 0) {
        m_playbackParts.clear();
        m_partsOwnerId.clear();
    }
    m_longPressHandler->setTeardown(false);

    PlayerLaunchContext launchContext;
    MediaSourceInfo resolvedSourceInfo;
    MediaItem resolvedItem;
    if (sourceInfoVar.isValid() && sourceInfoVar.canConvert<PlayerLaunchContext>())
    {
        launchContext = sourceInfoVar.value<PlayerLaunchContext>();
        resolvedItem = launchContext.mediaItem;
        resolvedSourceInfo = launchContext.selectedSource;
    }
    else if (sourceInfoVar.isValid() && sourceInfoVar.canConvert<MediaSourceInfo>())
    {
        resolvedSourceInfo = sourceInfoVar.value<MediaSourceInfo>();
    }

    connect(m_mpvWidget, &MpvWidget::positionChanged, this, &PlayerView::onPositionChanged, Qt::UniqueConnection);

    m_hasReportedStop = false;
    m_isPlaybackFinished = false;
    m_autoPlayAdvanceInProgress = false;
    m_currentMediaId = mediaId;
    m_currentMediaSourceId = mediaId;
    m_currentPlaySessionId.clear();
    m_currentMediaItem = resolvedItem;
    if (!m_playbackHudToggles.isEmpty()) setPlaybackPluginAnimation(resolvedItem.hasAnimationMetadata());
    m_currentMediaSourceInfo = resolvedSourceInfo;
    m_mappingFailed = false;
    m_deferredMappedStartTicks = -1;
    m_reloadSeekAccuracy = MpvWidget::SeekAccuracy::Exact;
    m_videoQuality = {};
    m_transcodeSource = {};
    m_reloadPending = false;
    m_qualityChanging = false;
    m_waitingForInitialStream = false;
    m_externalSubtitleIndices.clear();
    m_playbackProfileId = partsProfile.url.isEmpty() ? QString() : partsProfile.id;
    m_playbackUserId = partsProfile.userId;
    m_mpvWidget->setTlsPolicy(QUrl(partsProfile.url), partsProfile.ignoreSslVerification);
    hideRightSidebar(true);
    hideHudMediaSwitcher();
    closePlayerMenu();
    closeActivePlayerDialog();

    
    m_logoLabel->clear();
    m_logoLabel->hide();

    
    m_originalStreamUrl = streamUrl;
    m_currentSourceInfoVar = sourceInfoVar;

    QString actualStreamUrl = streamUrl;
    if (!resolvedSourceInfo.id.isEmpty())
    {
        QString directUrl = m_core->mediaService()->getStreamUrl(mediaId, resolvedSourceInfo);
        if (!directUrl.isEmpty())
        {
            actualStreamUrl = directUrl; 
        }
    }

    QUrl streamQUrl(actualStreamUrl);
    QUrl origQUrl(streamUrl); 

    QUrlQuery query(streamQUrl);
    if (!query.hasQueryItem("mediaSourceId") && QUrlQuery(origQUrl).hasQueryItem("mediaSourceId"))
    {
        query = QUrlQuery(origQUrl); 
    }

    if (query.hasQueryItem("mediaSourceId"))
    {
        m_currentMediaSourceId = query.queryItemValue("mediaSourceId");
    }
    else if (query.hasQueryItem("MediaSourceId"))
    {
        m_currentMediaSourceId = query.queryItemValue("MediaSourceId");
    }

    if (m_currentMediaSourceInfo.id.isEmpty() && !m_currentMediaItem.mediaSources.isEmpty())
    {
        for (const MediaSourceInfo &candidate : m_currentMediaItem.mediaSources)
        {
            if (!m_currentMediaSourceId.isEmpty() &&
                candidate.id.compare(m_currentMediaSourceId, Qt::CaseInsensitive) == 0)
            {
                m_currentMediaSourceInfo = candidate;
                break;
            }
        }

        if (m_currentMediaSourceInfo.id.isEmpty())
        {
            m_currentMediaSourceInfo = m_currentMediaItem.mediaSources.first();
        }
    }

    if (!m_currentMediaSourceInfo.id.isEmpty())
        m_currentMediaSourceId = m_currentMediaSourceInfo.id;
    m_isLiveTv = resolvedItem.type == QLatin1String("TvChannel") ||
                 m_currentMediaSourceInfo.playbackKind == PlaybackKind::LiveTv ||
                 m_currentMediaSourceInfo.isInfiniteStream || !m_currentMediaSourceInfo.liveStreamId.isEmpty();
    m_mpvWidget->setHttpHeaders(m_currentMediaSourceInfo.requiredHttpHeaders);
    m_progressSlider->setEnabled(!m_isLiveTv);
    if (m_isLiveTv) startPositionTicks = 0;
    updateQualityButton();
    m_pendingSeekSeconds = startPositionTicks / 10000000.0;

    QString displayTitle = title.trimmed();
    if (!m_currentMediaItem.id.isEmpty())
    {
        const int partIndex = MediaPartUtils::indexOf(m_playbackParts, mediaId);
        const QString resolvedTitle = partIndex >= 0
            ? MediaPartUtils::displayTitle(m_playbackParts, partIndex)
            : MediaItemUtils::playbackTitle(m_currentMediaItem, displayTitle).trimmed();
        if (!resolvedTitle.isEmpty())
        {
            displayTitle = resolvedTitle;
        }
    }
    if (displayTitle.isEmpty())
    {
        displayTitle = title;
    }

    m_fullTitle = displayTitle;
    Q_EMIT playbackTitleChanged(m_fullTitle);
    updateTitleElision();

    m_currentPosition = m_pendingSeekSeconds;
    m_totalDuration = 0.0;

    if (m_statisticsOverlay)
    {
        if (m_showStatisticsOverlay)
        {
            m_statisticsOverlay->setLines({});
            m_statisticsOverlay->show();
        }
        else
        {
            m_statisticsOverlay->hide();
        }
    }

    preparePlaybackWindow(newItem);

    
    
    
    m_isSeriesMode = false;
    m_seriesId.clear();
    m_seriesName.clear();
    m_episodeSegments = {};
    m_danmakuPrefetchAttempted = false;
    m_introSkipped = false;
    m_outroSkipped = false;
    m_segmentsRequested = false;
    clearMediaSwitcherCache();
    updateMediaSwitcherButton();

    const double defaultSpeed = PlayerPreferenceUtils::defaultPlaybackSpeed();
    setEffectivePlaybackSpeed(defaultSpeed);
    qDebug() << "[PlayerView] Applying default playback speed"
             << "| speed:" << defaultSpeed;

    const bool hasCompleteDanmakuContext =
        !resolvedItem.id.isEmpty() && !resolvedItem.name.trimmed().isEmpty() &&
        !resolvedItem.type.trimmed().isEmpty() &&
        (resolvedItem.type != QLatin1String("Episode") ||
         (!resolvedItem.seriesId.isEmpty() && !resolvedItem.seriesName.trimmed().isEmpty() &&
          resolvedItem.parentIndexNumber >= 0 && resolvedItem.indexNumber > 0));
    if (hasCompleteDanmakuContext)
    {
        PlayerLaunchContext danmakuContext;
        danmakuContext.mediaItem = resolvedItem;
        danmakuContext.selectedSource = m_currentMediaSourceInfo;
        qDebug().noquote() << "[Danmaku][PlayerView] Prepared playback context"
                           << "| mediaId:" << danmakuContext.mediaItem.id
                           << "| sourceId:" << danmakuContext.selectedSource.id
                           << "| title:" << danmakuContext.mediaItem.name;
        m_danmakuController->setPlaybackContext(danmakuContext);
    }
    else if (!mediaId.isEmpty())
    {
        m_danmakuController->clearPlaybackContext();
        qDebug().noquote()
            << "[Danmaku][PlayerView] Playback metadata incomplete, resolving before danmaku search"
            << "| mediaId:" << mediaId
            << "| sourceId:" << resolvedSourceInfo.id
            << "| sourceInfoValid:" << sourceInfoVar.isValid();
        QCoro::connect(resolveDanmakuPlaybackContext(
                           QPointer<PlayerView>(this), QPointer<QEmbyCore>(m_core),
                           mediaId, title, m_currentMediaSourceInfo),
                       this, []() {});
    }
    else
    {
        m_danmakuController->clearPlaybackContext();
    }

    
    
    
    m_openingStream = true;
    m_isBuffering = false;
    m_isSeeking = false;
    updateLoadingState();

    
    
    
    resolveInitialTrackTargets();

    m_mpvWidget->play();

    m_isPlaying = true;
    updatePowerInhibition();
    m_playPauseBtn->setIcon(QIcon(":/svg/player/pause.svg"));

    
    m_currentVolume = ConfigStore::instance()->get<double>(ConfigKeys::PlayerVolumeLevel, 100.0);
    m_isMuted = ConfigStore::instance()->get<bool>(ConfigKeys::PlayerVolumeMuted, false);

    m_mpvWidget->controller()->setProperty("volume", m_currentVolume);
    m_mpvWidget->controller()->setProperty("mute", m_isMuted);

    
    
    m_volumeSlider->blockSignals(true);
    m_volumeSlider->setValue(m_isMuted ? 0 : static_cast<int>(m_currentVolume));
    m_volumeSlider->blockSignals(false);
    m_volumeBtn->setIcon(QIcon(m_isMuted ? ":/svg/player/volume-mute.svg" : ":/svg/player/volume.svg"));

    
    m_fullscreenScaleActive = false;
    syncFullscreenScale();
    if (!m_fullscreenScaleActive)
        applyVideoScale(ConfigStore::instance()->get<int>(ConfigKeys::PlayerDefaultScale, 1));

    QCoro::connect(openInitialStream(actualStreamUrl, resolvedSourceInfo.playSessionId, startPositionTicks),
                   m_core, []() {});

    m_reportTimer->start();
    m_mousePollTimer->start();
    m_bufferTimer->start();
    showControls();
}

void PlayerView::reportProgressToServer()
{
    if (m_isViewTearingDown || m_currentMediaId.isEmpty() || m_hasReportedStop || m_currentPlaySessionId.isEmpty())
    {
        return;
    }
    long long currentTicks = static_cast<long long>(m_currentPosition * 10000000.0);
    
    m_core->mediaService()->reportPlaybackProgress(m_currentMediaId, m_currentMediaSourceId, currentTicks, !m_isPlaying,
                                                   m_currentPlaySessionId);

}

void PlayerView::onBackClicked()
{
    if (m_isViewTearingDown)
    {
        return;
    }

    
    
    prepareForStackLeave();
    Q_EMIT navigateBack();
}

void PlayerView::onPositionChanged(double position)
{
    if (m_isViewTearingDown)
    {
        return;
    }

    if (m_waitingForInitialStream || m_reloadPending) return;
    if (std::isnan(position) || std::isinf(position) || position < 0)
    {
        position = 0.0;
    }
    m_currentPosition = position;

    checkAndSkipSegment(position);

    if (!m_danmakuPrefetchAttempted && m_isSeriesMode && m_switcherCacheReady &&
        m_totalDuration > 0 && position >= m_totalDuration * 0.80 && position < m_totalDuration &&
        m_totalDuration - position <= 180.0 && m_danmakuController &&
        m_danmakuController->hasPreparedDanmaku() && !m_hasReportedStop) {
        m_danmakuPrefetchAttempted = true;
        QString nextId, title;
        long long ticks = 0;
        if (ConfigStore::instance()->get<bool>(ConfigKeys::PlayerContinuousPlay, true) &&
            !findAdjacentPart(1, nextId, title, ticks) &&
            findAdjacentMediaFromCache(1, nextId, title, ticks))
            m_danmakuController->prefetchNextEpisode(nextId);
    }

    if (!m_progressSlider->isSliderDown())
    {
        m_progressSlider->blockSignals(true);
        m_progressSlider->setValue(static_cast<int>(position));
        m_progressSlider->blockSignals(false);
        m_currentTimeLabel->setText(formatTime(position, m_totalDuration));
    }

    
    if (m_osdLayer && m_osdLayer->isSeekLineVisible())
    {
        if (m_osdSeekPreviewPosition < 0.0 || std::abs(position - m_osdSeekPreviewPosition) <= 1.0)
        {
            m_osdSeekPreviewPosition = position;
            m_osdLayer->updateSeekPosition(static_cast<int>(position), formatTime(position, m_totalDuration));
        }
    }
}

void PlayerView::onDurationChanged(double duration)
{
    if (m_isViewTearingDown || m_waitingForInitialStream)
    {
        return;
    }

    if (std::isnan(duration) || std::isinf(duration) || duration < 0)
    {
        duration = 0.0;
    }
    m_totalDuration = duration;
    m_progressSlider->setMediaDuration(duration);
    m_progressSlider->setMaximum(static_cast<int>(duration));
    m_totalTimeLabel->setText(formatTime(duration, duration));
    updateTimeLabelWidths();

    
    
    if (!m_isLiveTv && !m_reloadPending && m_pendingSeekSeconds > 0 && duration > 0)
    {
        if (!m_mpvWidget->startPositionInLoadCommand())
            m_mpvWidget->seek(m_pendingSeekSeconds);
        m_pendingSeekSeconds = 0.0;
    }
}

void PlayerView::preparePlaybackWindow(bool newItem)
{
    const bool first = m_windowPrefs.mode.isEmpty();
    m_pendingVideoSize = {};
    if (!first && !newItem) return; 
    auto *host = qobject_cast<MainWindow *>(window());
    const auto role = host ? WindowUtils::WindowRole::Embedded : WindowUtils::WindowRole::Independent;
    const auto prefs = WindowUtils::windowPreferences(role);
    if (!first && prefs.resizeOnce) return;
    m_windowPrefs = prefs;
    m_pendingPlacement = {};
    m_hasSetVideoSize = false;
    if (first && host) host->beginEmbeddedPlayback();

    
    
    const bool keepCurrent = (host && prefs.mode == "keep") ||
        (!first && prefs.mode == "remember");
    if ((host || !first) && !keepCurrent && prefs.videoScale() == 0) {
        const auto placement = WindowUtils::initialPlacement(window(), role);
        if (window()->isMinimized() || !window()->isVisible()) m_pendingPlacement = placement;
        else WindowUtils::applyPlacement(window(), placement);
    }
    qDebug() << "[PlayerView] Window preferences" << int(role) << prefs.mode
             << "scale" << prefs.videoScale() << "first" << first << "once" << prefs.resizeOnce;
}

void PlayerView::adjustWindowToVideo(QSize displaySize)
{
    if (!m_fileLoaded || m_waitingForInitialStream || m_isViewTearingDown || m_hasReportedStop) return;

    
    m_videoResize.setVideoSize(displaySize);
    if (displaySize.isEmpty()) {
        m_pendingVideoSize = {};
        return;
    }
    if (m_windowPrefs.videoScale() <= 0 || m_hasSetVideoSize) return;
    auto *win = window();
    if (win->isMinimized() || !win->isVisible()) {
        m_pendingVideoSize = displaySize;
        return;
    }
    m_pendingVideoSize = {};
    const QSize chrome = (win->size() - size()).expandedTo(QSize(0, 0));
    const QRect target = WindowUtils::videoGeometry(win, chrome, displaySize, m_windowPrefs);
    if (!target.isValid()) return;
    m_hasSetVideoSize = true;
    qDebug() << "[PlayerView] Video size" << displaySize << "scale" << m_windowPrefs.videoScale()
             << "window" << target.size();
    WindowUtils::applyPlacement(win, {target});
}

void PlayerView::onPlaybackStateChanged(bool isPaused)
{
    if (m_isViewTearingDown)
    {
        return;
    }

    m_isPlaying = !isPaused;
    updatePowerInhibition();
    m_playPauseBtn->setIcon(QIcon(m_isPlaying ? ":/svg/player/pause.svg" : ":/svg/player/play.svg"));

    
    showControls();

    if (!m_hasReportedStop && !m_currentMediaId.isEmpty() && !m_currentPlaySessionId.isEmpty())
    {
        long long currentTicks = static_cast<long long>(m_currentPosition * 10000000.0);
        m_core->mediaService()->reportPlaybackProgress(m_currentMediaId, m_currentMediaSourceId, currentTicks, isPaused,
                                                       m_currentPlaySessionId);
    }
}

void PlayerView::togglePlayPause()
{
    if (m_isPlaying)
    {
        m_mpvWidget->pause();
    }
    else if (m_isPlaybackFinished)
    {
        if (m_isLiveTv) {
            showToast(tr("The live stream ended. Open the channel again."));
            showControls();
            return;
        }
        m_currentPosition = 0.0;
        m_mpvWidget->seek(0.0);
        if (m_progressSlider)
        {
            m_progressSlider->blockSignals(true);
            m_progressSlider->setValue(0);
            m_progressSlider->blockSignals(false);
        }
        m_currentTimeLabel->setText(formatTime(m_currentPosition, m_totalDuration));
        resumePlaybackAfterFinishedSeek();
    }
    else
    {
        m_mpvWidget->play();
    }

    showControls();
}

void PlayerView::commitSliderSeek()
{
    if (m_isLiveTv || m_isViewTearingDown || m_hasReportedStop || m_totalDuration <= 0.0)
        return;
    const int value = m_progressSlider->sliderPosition();
    if (value == static_cast<int>(m_currentPosition) && !m_isPlaybackFinished)
        return;
    const bool shouldResumeFinishedPlayback =
        m_isPlaybackFinished && value < m_progressSlider->maximum();

    if (m_previewController)
        m_previewController->cancel();
    m_mpvWidget->seek(static_cast<double>(value));
    m_currentPosition = static_cast<double>(value);
    m_currentTimeLabel->setText(formatTime(m_currentPosition, m_totalDuration));

    if (shouldResumeFinishedPlayback)
    {
        resumePlaybackAfterFinishedSeek();
    }

    if (!m_hasReportedStop && !m_currentMediaId.isEmpty() && !m_currentPlaySessionId.isEmpty())
    {
        long long currentTicks = static_cast<long long>(value * 10000000.0);
        m_core->mediaService()->reportPlaybackProgress(m_currentMediaId, m_currentMediaSourceId, currentTicks,
                                                       !m_isPlaying, m_currentPlaySessionId);
    }

    showControls();
}

QString PlayerView::formatTime(double seconds, double totalSeconds) const
{
    QTime t(0, 0, 0);
    t = t.addSecs(static_cast<int>(seconds));
    QTime totalT(0, 0, 0);
    totalT = totalT.addSecs(static_cast<int>(totalSeconds));

    if (totalT.hour() > 0)
    {
        return t.toString("hh:mm:ss");
    }
    else
    {
        return t.toString("mm:ss");
    }
}
