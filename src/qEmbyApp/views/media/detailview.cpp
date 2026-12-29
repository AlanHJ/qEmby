#include "detailview.h"
#include <QScopeGuard>
#include "../../components/musictracklistwidget.h"
#include "../../managers/musicplaybackmanager.h"
#include "../../managers/libraryartworkmanager.h"
#include "../../utils/imageutils.h"
#include "../../components/detailactionwidget.h"
#include "../../components/detailbottominfowidget.h"
#include "../../components/detailcontentwidget.h"
#include "../../components/detailtagbutton.h"
#include "../../components/flowlayout.h"
#include "../../components/horizontallistviewgallery.h"
#include "../../components/mediaactionmenu.h"
#include "../../components/mediasectionwidget.h"
#include "../../components/modernmenubutton.h"
#include "../../components/moderntoast.h"
#include "../../managers/playbackmanager.h"
#include "../../managers/thememanager.h"
#include "../../utils/detailcacheutils.h"
#include "../../utils/layoututils.h"
#include "../../utils/mediaitemutils.h"
#include "../../utils/mediapathutils.h"
#include "../../utils/mediasourcepreferenceutils.h"
#include "../../utils/numberextractor.h"
#include "../../utils/playerpreferenceutils.h"
#include "../../utils/smoothscrollcontroller.h"
#include "overviewdialog.h"
#include <config/config_keys.h>
#include <config/configstore.h>
#include <models/media/playerlaunchcontext.h>
#include <qembycore.h>
#include <services/manager/servermanager.h>
#include <services/media/mediaservice.h>

#include <QClipboard>
#include <QDebug>
#include <QDir>
#include <QEvent>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFuture>
#include <QGraphicsDropShadowEffect>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHash>
#include <QIcon>
#include <QImage>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMargins>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QTextDocument>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QtConcurrent/QtConcurrentRun>

#include <qcorofuture.h>

#include <algorithm>
#include <exception>
#include <utility>

namespace
{

QString activeServerId(QEmbyCore *core)
{
    return core && core->serverManager() ? core->serverManager()->activeProfile().id : QString();
}

int preferredSourceIndex(QEmbyCore *core, const MediaItem &item)
{
    return MediaSourcePreferenceUtils::resolvePreferredMediaSourceIndex(
        item.mediaSources,
        ConfigStore::instance()->get<QString>(ConfigKeys::PlayerPreferredVersion).trimmed(),
        MediaSourcePreferenceUtils::rememberedMediaSourceId(activeServerId(core), item.id));
}

QWidget *createTransparentReserveWidget(QWidget *parent, const char *objectName, int height)
{
    auto *widget = new QWidget(parent);
    widget->setObjectName(QString::fromLatin1(objectName));
    widget->setFixedHeight(height);
    widget->hide();
    return widget;
}

int reserveHeightFor(QWidget *widget, int fallbackHeight)
{
    if (!widget)
        return fallbackHeight;

    const int hintHeight = widget->sizeHint().height();
    return qMax(fallbackHeight, hintHeight);
}

void showReserveWidget(QWidget *reserve, int height = -1)
{
    if (!reserve)
        return;
    if (height > 0 && reserve->height() != height)
        reserve->setFixedHeight(height);
    reserve->show();
}

void hideReserveWidget(QWidget *reserve)
{
    if (reserve)
        reserve->hide();
}

void prepareReservedSection(QWidget *reserve, MediaSectionWidget *section, int height = -1)
{
    showReserveWidget(reserve, height);
    if (section)
        section->clear();
}

void applyReservedSectionItems(QWidget *reserve, MediaSectionWidget *section, const QList<MediaItem> &items)
{
    if (!section)
    {
        hideReserveWidget(reserve);
        return;
    }

    if (items.isEmpty())
    {
        section->clear();
        hideReserveWidget(reserve);
        return;
    }

    hideReserveWidget(reserve);
    section->setItems(items);
}





QString computeSourcesFingerprint(const QList<MediaSourceInfo> &sources)
{
    if (sources.isEmpty())
        return QStringLiteral("<empty>");
    QStringList parts;
    parts.reserve(sources.size());
    for (const auto &src : sources)
    {
        QStringList streamParts;
        streamParts.reserve(src.mediaStreams.size());
        for (const auto &s : src.mediaStreams)
        {
            streamParts << QStringLiteral("%1:%2:%3:%4:%5:%6:%7:%8:%9:%10:%11")
                               .arg(s.type)
                               .arg(s.index)
                               .arg(s.codec)
                               .arg(s.language)
                               .arg(s.title)
                               .arg(s.displayTitle)
                               .arg(s.profile)
                               .arg(s.width)
                               .arg(s.height)
                               .arg(s.bitRate)
                               .arg(s.realFrameRate)
                           + QStringLiteral(":%1:%2:%3:%4:%5:%6")
                                 .arg(s.channels).arg(s.sampleRate).arg(s.isDefault)
                                 .arg(s.isForced).arg(s.isExternal).arg(s.isHearingImpaired);
        }
        parts << QStringLiteral("%1#%2#%3#%4#%5#%6#%7#%8#%9")
                     .arg(src.id)
                     .arg(src.name)
                     .arg(src.path)
                     .arg(src.container)
                     .arg(src.size)
                     .arg(src.dateCreated.toString(Qt::ISODateWithMs))
                     .arg(src.dateModified.toString(Qt::ISODateWithMs))
                     .arg(src.mediaStreams.size())
                     .arg(streamParts.join(QLatin1Char('|')));
    }
    return parts.join(QLatin1Char(';'));
}




QString computeBottomInfoFingerprint(const MediaItem &item, const QList<MediaSourceInfo> &sources)
{
    QStringList studioParts;
    studioParts.reserve(item.studios.size());
    for (const auto &s : item.studios)
        studioParts << s.name;

    QStringList urlParts;
    urlParts.reserve(item.externalUrls.size());
    for (const auto &u : item.externalUrls)
        urlParts << (u.name + QLatin1Char('=') + u.url);

    return QStringLiteral("%1|tags=%2|studios=%3|urls=%4|src=%5|file=%6|%7|%8|%9")
        .arg(item.id, item.tags.join(QLatin1Char(',')), studioParts.join(QLatin1Char(',')),
             urlParts.join(QLatin1Char(',')), computeSourcesFingerprint(sources),
             item.path, item.container, QString::number(item.size), item.dateCreated);
}

QString formatEpisodeTag(const MediaItem &item)
{
    QString tag;
    if (item.parentIndexNumber >= 0)
    {
        tag += QStringLiteral("S%1").arg(item.parentIndexNumber, 2, 10, QLatin1Char('0'));
    }
    if (item.indexNumber >= 0)
    {
        tag += QStringLiteral("E%1").arg(item.indexNumber, 2, 10, QLatin1Char('0'));
    }
    return tag;
}

MediaItem resolveSeasonPlaybackEpisode(const QList<MediaItem> &episodes)
{
    for (const MediaItem &episode : episodes)
    {
        if (episode.userData.playbackPositionTicks > 0 && !episode.userData.played &&
            episode.userData.playedPercentage < 99.0)
        {
            return episode;
        }
    }

    for (const MediaItem &episode : episodes)
    {
        if (!episode.userData.played)
            return episode;
    }

    return episodes.isEmpty() ? MediaItem{} : episodes.first();
}

MediaItem withSeedContext(MediaItem cachedItem, const MediaItem &seedItem)
{
    if (seedItem.id.isEmpty() || seedItem.id != cachedItem.id)
        return cachedItem;

    if (cachedItem.name.trimmed().isEmpty())
        cachedItem.name = seedItem.name;
    if (cachedItem.type.trimmed().isEmpty())
        cachedItem.type = seedItem.type;
    if (cachedItem.mediaType.trimmed().isEmpty())
        cachedItem.mediaType = seedItem.mediaType;
    if (cachedItem.overview.trimmed().isEmpty())
        cachedItem.overview = seedItem.overview;
    if (cachedItem.genres.isEmpty())
        cachedItem.genres = seedItem.genres;
    if (cachedItem.taglines.isEmpty())
        cachedItem.taglines = seedItem.taglines;
    if (cachedItem.officialRating.isEmpty())
        cachedItem.officialRating = seedItem.officialRating;
    if (cachedItem.premiereDate.isEmpty() && cachedItem.productionYear <= 0)
    {
        cachedItem.premiereDate = seedItem.premiereDate;
        cachedItem.productionYear = seedItem.productionYear;
    }
    if (cachedItem.runTimeTicks <= 0)
        cachedItem.runTimeTicks = seedItem.runTimeTicks;
    if (cachedItem.mediaSources.isEmpty())
        cachedItem.mediaSources = seedItem.mediaSources;
    if (cachedItem.images.primaryTag.isEmpty() && cachedItem.images.thumbTag.isEmpty() &&
        cachedItem.images.backdropTag.isEmpty() && cachedItem.images.logoTag.isEmpty())
    {
        cachedItem.images = seedItem.images;
    }

    cachedItem.playlistId = seedItem.playlistId;
    cachedItem.playlistItemId = seedItem.playlistItemId;
    cachedItem.hasResumeContext = seedItem.hasResumeContext;
    cachedItem.resumeItemId = seedItem.resumeItemId;
    cachedItem.resumeUserData = seedItem.resumeUserData;
    return cachedItem;
}

bool mediaItemListsEqual(const QList<MediaItem> &left, const QList<MediaItem> &right)
{
    if (left.size() != right.size())
        return false;

    for (int i = 0; i < left.size(); ++i)
    {
        if (DetailCacheUtils::fingerprint(left[i]) != DetailCacheUtils::fingerprint(right[i]))
        {
            return false;
        }
    }
    return true;
}

QCoro::Task<bool> mediaItemListsEqualAsync(QList<MediaItem> left, QList<MediaItem> right)
{
    auto future = QtConcurrent::run(
        [left = std::move(left), right = std::move(right)]() mutable
        { return mediaItemListsEqual(left, right); });
    co_return co_await future;
}

QStringList castFingerprint(const MediaItem &item)
{
    QStringList parts;
    parts.reserve(item.people.size() * 5);
    for (const auto &person : item.people)
    {
        parts << person.id << person.name << person.type << person.role << person.primaryImageTag;
    }
    return parts;
}

bool episodesBelongToSeason(const QList<MediaItem> &episodes, const MediaItem &season)
{
    if (episodes.isEmpty() || season.indexNumber < 0)
        return true;

    for (const MediaItem &episode : episodes)
    {
        if (episode.parentIndexNumber < 0)
            continue;
        if (episode.parentIndexNumber != season.indexNumber)
            return false;
    }
    return true;
}

bool cacheEntryHasAnySecondaryData(const DetailCacheUtils::DetailCacheEntry &entry)
{
    return entry.hasPlayableItem || entry.hasSeasons || entry.hasSeasonEpisodes || entry.hasSimilarItems ||
           entry.hasCollections || entry.hasAdditionalParts || !entry.item.people.isEmpty();
}

void saveDetailImageAsync(QString serverId, QString userId, QString ownerItemId, QString role, QString imageItemId,
                          QString imageType, QString imageTag, int maxWidth, QImage image)
{
    if (serverId.isEmpty() || userId.isEmpty() || ownerItemId.isEmpty() || imageTag.isEmpty() || image.isNull())
        return;

    (void)QtConcurrent::run(
        [serverId = std::move(serverId), userId = std::move(userId), ownerItemId = std::move(ownerItemId),
         role = std::move(role), imageItemId = std::move(imageItemId), imageType = std::move(imageType),
         imageTag = std::move(imageTag), maxWidth, image = std::move(image)]() mutable
        {
            QString errorString;
            const bool saved = DetailCacheUtils::saveImage(serverId, userId, ownerItemId, role, imageItemId, imageType,
                                                           imageTag, maxWidth, image, &errorString);
            if (!saved)
            {
                qWarning() << "[DetailView] Detail image cache save failed"
                           << "itemId=" << ownerItemId << "role=" << role << "error=" << errorString;
            }
        });
}

} 

DetailView::DetailView(QEmbyCore *core, QWidget *parent) : BaseView(core, parent)
{
    setAttribute(Qt::WA_StyledBackground, true);
    setObjectName("detail-view");
    setProperty("showGlobalSearch", true);
    setupUi();
}

void DetailView::scrollToTop()
{
    if (m_mainScrollArea && m_mainScrollArea->verticalScrollBar())
    {
        if (m_vScrollController)
        {
            m_vScrollController->scrollTo(0, false);
        }
        else
        {
            m_mainScrollArea->verticalScrollBar()->setValue(0);
        }
    }
}

void DetailView::setupUi()
{
    using Metrics = LayoutUtils::DetailSectionMetrics;
    auto *mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(0, 0, 0, 0);

    m_mainScrollArea = new QScrollArea(this);
    m_mainScrollArea->setWidgetResizable(true);
    m_mainScrollArea->setFrameShape(QFrame::NoFrame);
    m_mainScrollArea->setObjectName("detail-scrollarea");
    m_mainScrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_mainScrollArea->setStyleSheet("QScrollArea { background: transparent; }");

    m_vScrollController = new SmoothScrollController(m_mainScrollArea->verticalScrollBar(), this);
    m_vScrollController->setDuration(170);

    m_contentWidget = new DetailContentWidget(m_mainScrollArea);
    m_contentWidget->setObjectName("detail-content-container");

    auto *contentLayout = new QVBoxLayout(m_contentWidget);
    contentLayout->setContentsMargins(0, 0, 0, Metrics::SectionSpacing);
    contentLayout->setSpacing(0);

    QWidget *infoContainer = new QWidget(m_contentWidget);
    infoContainer->setObjectName("detail-info-container");
    infoContainer->setStyleSheet("QWidget#detail-info-container { background: transparent; }");

    m_infoLayout = new QGridLayout(infoContainer);
    m_infoLayout->setContentsMargins(Metrics::HorizontalMargin, 40, Metrics::HorizontalMargin, 0);
    m_infoLayout->setHorizontalSpacing(Metrics::HorizontalMargin);
    m_infoLayout->setVerticalSpacing(0);
    m_infoLayout->setRowMinimumHeight(0, 110);

    m_logoLabel = new QLabel(infoContainer);
    m_logoLabel->setObjectName("detail-logo-label");
    m_logoLabel->setAlignment(Qt::AlignRight | Qt::AlignTop);
    m_infoLayout->addWidget(m_logoLabel, 0, 1, 1, 2, Qt::AlignRight | Qt::AlignTop);

    m_posterLabel = new QLabel(infoContainer);
    m_posterLabel->setFixedSize(250, 375);
    m_posterLabel->setObjectName("detail-poster-label");
    m_posterLabel->setAlignment(Qt::AlignCenter);
    connect(LibraryArtworkManager::instance(), &LibraryArtworkManager::policyChanged, this,
            [this](const QString& id) { if (id == m_owningLibraryId) applyPosterPresentation(); });
    connect(LibraryArtworkManager::instance(), &LibraryArtworkManager::configurationChanged,
            this, &DetailView::applyPosterPresentation);

    
    
    
    m_posterShadow = new QGraphicsDropShadowEffect(this);
    m_posterShadow->setBlurRadius(20);
    m_posterShadow->setColor(QColor(0, 0, 0, 80));
    m_posterShadow->setOffset(0, 8);
    m_posterShadow->setEnabled(false);
    m_posterLabel->setGraphicsEffect(m_posterShadow);
    m_infoLayout->addWidget(m_posterLabel, 1, 0, 1, 1, Qt::AlignTop);

    m_textContainer = new QWidget(infoContainer);
    m_textContainer->setMaximumWidth(Metrics::TextMaxWidth);
    m_textContainer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    auto *textLayout = new QVBoxLayout(m_textContainer);
    textLayout->setContentsMargins(0, 0, 0, 0);
    textLayout->setSpacing(Metrics::ContentSpacing);
    textLayout->setAlignment(Qt::AlignTop);

    m_titleLabel = new QLabel(m_textContainer);
    m_titleLabel->setObjectName("detail-title");
    m_titleLabel->setTextFormat(Qt::PlainText);
    m_titleLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_titleLabel->setWordWrap(true);

    m_metaRowWidget = new QWidget(m_textContainer);
    m_metaRowWidget->setObjectName("detail-meta-row");
    auto *metaLayout = new QHBoxLayout(m_metaRowWidget);
    metaLayout->setContentsMargins(0, 0, 0, 0);
    metaLayout->setSpacing(Metrics::InlineSpacing);

    m_ratingStarLabel = new QLabel(m_metaRowWidget);
    m_ratingStarLabel->setFixedWidth(16);
    m_ratingStarLabel->setAlignment(Qt::AlignCenter);
    m_ratingStarLabel->setPixmap(QIcon(":/svg/dark/star-filled.svg").pixmap(16, 16));
    m_ratingStarLabel->setContentsMargins(0, 2, 0, 0);
    m_ratingStarLabel->hide();

    m_metaLabel = new QLabel(m_metaRowWidget);
    m_metaLabel->setObjectName("detail-meta");
    m_metaLabel->setTextFormat(Qt::PlainText);
    m_metaLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_metaLabel->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);

    m_numberButton = new QPushButton(m_metaRowWidget);
    m_numberButton->setObjectName("detail-number-chip");
    m_numberButton->setCursor(Qt::PointingHandCursor);
    m_numberButton->setFocusPolicy(Qt::NoFocus);
    m_numberButton->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    m_numberButton->hide();
    connect(m_numberButton, &QPushButton::clicked, this, &DetailView::copyDisplayedNumber);

    m_localPathButton = new QPushButton(m_metaRowWidget);
    m_localPathButton->setObjectName("detail-local-path-btn");
    m_localPathButton->setCursor(Qt::PointingHandCursor);
    m_localPathButton->setFocusPolicy(Qt::NoFocus);
    m_localPathButton->setFixedSize(24, 24);
    m_localPathButton->setAccessibleName(tr("Open Local Path"));
    m_localPathButton->hide();
    connect(m_localPathButton, &QPushButton::clicked, this,
            [this]() { openLocalPath(QStringLiteral("meta-row")); });

    metaLayout->addWidget(m_ratingStarLabel);
    metaLayout->addWidget(m_metaLabel, 0, Qt::AlignLeft);
    metaLayout->addWidget(m_numberButton, 0, Qt::AlignLeft);
    metaLayout->addWidget(m_localPathButton, 0, Qt::AlignLeft | Qt::AlignVCenter);
    metaLayout->addStretch(1);
    m_metaRowWidget->hide();

    m_tagsWidget = new QWidget(m_textContainer);
    m_tagsWidget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    m_tagsLayout = new FlowLayout(m_tagsWidget, 0, Metrics::TagSpacing, Metrics::TagSpacing);

    m_actionWidget = new DetailActionWidget(m_textContainer);
    connect(m_actionWidget, &DetailActionWidget::playRequested, this,
            [this]() -> QCoro::Task<void> { co_await executePlay(m_currentPlayableItem, 0); });
    connect(m_actionWidget, &DetailActionWidget::resumeRequested, this, [this]() -> QCoro::Task<void>
            { co_await executePlay(m_currentPlayableItem, m_currentPlayableItem.userData.playbackPositionTicks); });
    connect(m_actionWidget, &DetailActionWidget::favoriteRequested, this,
            [this]()
            {
                if (!m_currentMediaItem.id.isEmpty())
                    handleFavoriteRequested(m_currentMediaItem);
            });
    connect(m_actionWidget, &DetailActionWidget::moreMenuRequested, this,
            [this](const QPoint &globalPos)
            {
                
                MediaItem item = m_currentMediaItem;
                if (item.id.isEmpty() || item.id != m_currentItemId)
                    return;
                if (item.type == "Series" && m_currentPlayableItem.type == "Episode" &&
                    !m_currentPlayableItem.id.isEmpty())
                {
                    item = MediaItemUtils::withResumeContext(item, m_currentPlayableItem);
                }

                QPointer<DetailView> safeThis(this);
                
                
                MediaActionMenu menu(item, m_core, nullptr,
                                     {CardContextMenuAction::Download,
                                      CardContextMenuAction::AddToPlaylist,
                                      CardContextMenuAction::RemoveFromPlaylist,
                                      CardContextMenuAction::DeletePlaylist,
                                      CardContextMenuAction::RemoveFromResume,
                                      CardContextMenuAction::EditMetadata,
                                      CardContextMenuAction::EditImages,
                                      CardContextMenuAction::RefreshMetadata,
                                      CardContextMenuAction::Identify,
                                      CardContextMenuAction::RemoveMedia});
                const CardContextMenuRequest request = menu.execRequest(globalPos);
                if (!safeThis || safeThis->m_currentItemId != item.id || !request.isValid())
                    return;

                qDebug() << "[DetailView] More menu action"
                         << "itemId=" << item.id << "type=" << item.type
                         << "action=" << static_cast<int>(request.action);
                safeThis->dispatchCardContextMenuRequest(item, request);
            });
    connect(m_actionWidget, &DetailActionWidget::playedToggleRequested, this,
            [this]()
            {
                const MediaItem &target =
                    m_currentPlayableItem.type == "Episode" ? m_currentPlayableItem : m_currentMediaItem;
                if (target.id.isEmpty())
                    return;
                if (target.userData.played)
                    handleMarkUnplayedRequested(target);
                else
                    handleMarkPlayedRequested(target);
            });
    connect(ThemeManager::instance(), &ThemeManager::themeChanged, this,
            [this]()
            {
                const MediaItem &target =
                    m_currentPlayableItem.type == "Episode" ? m_currentPlayableItem : m_currentMediaItem;
                if (!target.id.isEmpty())
                    m_actionWidget->setPlayedState(target.userData.played);
            });
    connect(m_actionWidget, &DetailActionWidget::sourceVersionChanged, this, &DetailView::onVersionChanged);
    connect(m_actionWidget, &DetailActionWidget::audioStreamChanged, this,
            [this](int streamIndex)
            {
                const MediaItem &item =
                    m_currentMediaItem.type == "Series" && !m_currentPlayableItem.id.isEmpty()
                        ? m_currentPlayableItem
                        : m_currentMediaItem;
                const int sourceIndex = m_actionWidget->currentSourceIndex();
                if (sourceIndex < 0 || sourceIndex >= item.mediaSources.size())
                    return;
                PlayerPreferenceUtils::rememberAudioStreamIndex(
                    activeServerId(m_core), item.id,
                    item.mediaSources[sourceIndex].id, streamIndex);
            });
    connect(m_actionWidget, &DetailActionWidget::subtitleStreamChanged, this,
            [this](int streamIndex)
            {
                const MediaItem &item =
                    m_currentMediaItem.type == "Series" && !m_currentPlayableItem.id.isEmpty()
                        ? m_currentPlayableItem
                        : m_currentMediaItem;
                const int sourceIndex = m_actionWidget->currentSourceIndex();
                if (sourceIndex < 0 || sourceIndex >= item.mediaSources.size())
                    return;
                PlayerPreferenceUtils::rememberSubtitleStreamIndex(
                    activeServerId(m_core), item.id,
                    item.mediaSources[sourceIndex].id, streamIndex);
            });
    connect(m_actionWidget, &DetailActionWidget::externalPlayRequested, this,
            [this](const QString &playerPath) -> QCoro::Task<void>
            { co_await executeExternalPlay(m_currentPlayableItem, playerPath); });

    m_taglineLabel = new QLabel(m_textContainer);
    m_taglineLabel->setObjectName("detail-tagline");
    m_taglineLabel->setTextFormat(Qt::PlainText);
    m_taglineLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);

    m_overviewLabel = new QLabel(m_textContainer);
    m_overviewLabel->setObjectName("detail-overview");
    m_overviewLabel->setWordWrap(true);
    m_overviewLabel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    m_overviewLabel->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    m_overviewLabel->setTextFormat(Qt::RichText);
    m_overviewLabel->setTextInteractionFlags(Qt::TextBrowserInteraction);
    connect(m_overviewLabel, &QLabel::linkActivated, this, &DetailView::onOverviewMoreClicked);

    textLayout->addWidget(m_titleLabel);
    textLayout->addWidget(m_metaRowWidget);
    textLayout->addWidget(m_tagsWidget);
    textLayout->addWidget(m_actionWidget);
    textLayout->addWidget(m_taglineLabel);
    textLayout->addWidget(m_overviewLabel);

    m_infoLayout->addWidget(m_textContainer, 1, 1, 1, 1, Qt::AlignTop);
    m_infoLayout->setColumnStretch(0, 0);
    m_infoLayout->setColumnStretch(1, 10);
    m_infoLayout->setColumnStretch(2, 1);
    contentLayout->addWidget(infoContainer);
    m_musicTracks = new MusicTrackListWidget(m_core, m_contentWidget);
    contentLayout->addWidget(m_musicTracks);
    m_musicTracks->hide();

    
    
    
    m_seasonWidget = new MediaSectionWidget(tr("Seasons"), m_core, m_contentWidget);
    m_seasonWidget->setCardStyle(MediaCardDelegate::Poster);
    m_seasonWidget->fitGalleryHeightToCards();

    
    m_episodeWidget = new MediaSectionWidget(tr("Episodes"), m_core, m_contentWidget);
    m_episodeWidget->setCardStyle(MediaCardDelegate::LibraryTile);
    m_episodeWidget->gallery()->setHoverControls(MediaCardDelegate::HoverControlPlay |
                                                 MediaCardDelegate::HoverControlMore);
    
    {
        int imgH = 100;
        int imgW = qRound(imgH * 16.0 / 9.0);                      
        const QSize episodeTileSize(imgW + 16, 8 + imgH + 6 + 20); 
        m_episodeTileWidth = episodeTileSize.width();
        m_episodeWidget->setTileSize(episodeTileSize);
    }
    m_episodeWidget->fitGalleryHeightToCards();

    
    m_episodeHeaderControls = new QWidget(m_episodeWidget);
    m_episodeHeaderControls->setObjectName("detail-episode-header-controls");
    m_episodeHeaderControls->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    auto *episodeHeaderLayout = new QHBoxLayout(m_episodeHeaderControls);
    episodeHeaderLayout->setContentsMargins(0, 0, 0, 0);
    episodeHeaderLayout->setSpacing(Metrics::InlineSpacing);
    episodeHeaderLayout->setSizeConstraint(QLayout::SetFixedSize);

    m_seasonSwitcher = new ModernMenuButton(m_episodeHeaderControls);
    m_seasonSwitcher->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_seasonSwitcher->hide(); 

    m_episodeJumpEdit = new QLineEdit(m_episodeHeaderControls);
    m_episodeJumpEdit->setObjectName("detail-episode-jump-edit");
    m_episodeJumpEdit->setPlaceholderText(tr("Ep #"));
    m_episodeJumpEdit->setToolTip(tr("Jump to episode number"));
    m_episodeJumpEdit->setAlignment(Qt::AlignCenter);
    m_episodeJumpEdit->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_episodeJumpEdit->setFixedWidth(64);
    m_episodeJumpEdit->setFixedHeight(m_seasonSwitcher->sizeHint().height());
    m_episodeJumpEdit->setMaxLength(4);
    m_episodeJumpValidator = new QIntValidator(1, 9999, m_episodeJumpEdit);
    m_episodeJumpEdit->setValidator(m_episodeJumpValidator);
    m_episodeJumpEdit->hide(); 

    episodeHeaderLayout->addWidget(m_seasonSwitcher, 0, Qt::AlignVCenter);
    episodeHeaderLayout->addWidget(m_episodeJumpEdit, 0, Qt::AlignVCenter);
    m_episodeHeaderControls->hide();
    m_episodeWidget->setHeaderWidget(m_episodeHeaderControls);
    m_episodeHeaderControls->hide();

    connect(m_seasonSwitcher, &ModernMenuButton::currentIndexChanged, this,
            [this](int idx)
            {
                if (idx >= 0 && idx < m_seriesSeasons.size() && idx != m_currentSeasonIndex)
                {
                    markManualSeriesSelection(QStringLiteral("season-switcher"));
                    m_manualSelectedSeasonIndex = idx;
                    m_manualSelectedSeasonId = m_seriesSeasons.at(idx).id;
                    m_manualSelectedEpisodeId.clear();
                    QCoro::connect(loadEpisodesForSeason(idx), this, []() {});
                }
            });
    connect(m_episodeJumpEdit, &QLineEdit::editingFinished, this, &DetailView::submitEpisodeJump);

    m_castWidget = new MediaSectionWidget(tr("Cast & Crew"), m_core, m_contentWidget);
    m_castWidget->setCardStyle(MediaCardDelegate::Cast);
    m_castWidget->fitGalleryHeightToCards();

    m_additionalPartsWidget = new MediaSectionWidget(tr("Chapters"), m_core, m_contentWidget);
    m_additionalPartsWidget->setCardStyle(MediaCardDelegate::Poster);
    m_additionalPartsWidget->fitGalleryHeightToCards();

    m_collectionWidget = new MediaSectionWidget(tr("Collection"), m_core, m_contentWidget);
    m_collectionWidget->setCardStyle(MediaCardDelegate::Poster);
    m_collectionWidget->fitGalleryHeightToCards();

    m_similarWidget = new MediaSectionWidget(tr("More Like This"), m_core, m_contentWidget);

    
    
    for (MediaSectionWidget *section : {m_episodeWidget, m_seasonWidget, m_castWidget,
                                       m_additionalPartsWidget, m_collectionWidget, m_similarWidget})
    {
        section->setSectionLayout(Metrics::HorizontalMargin, Metrics::SectionSpacing, Metrics::ContentSpacing);
    }

    m_episodeSectionReserveWidget = createTransparentReserveWidget(m_contentWidget, "detail-episode-section-reserve",
                                                                   reserveHeightFor(m_episodeWidget, 190));
    m_seasonSectionReserveWidget = createTransparentReserveWidget(m_contentWidget, "detail-season-section-reserve",
                                                                  reserveHeightFor(m_seasonWidget, 320));
    m_castSectionReserveWidget = createTransparentReserveWidget(m_contentWidget, "detail-cast-section-reserve",
                                                                reserveHeightFor(m_castWidget, 320));

    m_seasonWidget->gallery()->listView()->viewport()->installEventFilter(this);
    m_episodeWidget->gallery()->listView()->viewport()->installEventFilter(this);
    m_castWidget->gallery()->listView()->viewport()->installEventFilter(this);
    m_additionalPartsWidget->gallery()->listView()->viewport()->installEventFilter(this);
    m_collectionWidget->gallery()->listView()->viewport()->installEventFilter(this);
    m_similarWidget->gallery()->listView()->viewport()->installEventFilter(this);

    auto connectGallerySignals = [this](MediaSectionWidget *widget)
    {
        connect(widget, &MediaSectionWidget::playRequested, this, &BaseView::handlePlayRequested);
        connect(widget, &MediaSectionWidget::favoriteRequested, this, &BaseView::handleFavoriteRequested);
        connect(widget, &MediaSectionWidget::moreMenuRequested, this, &BaseView::handleMoreMenuRequested);
    };

    connectGallerySignals(m_castWidget);
    connectGallerySignals(m_additionalPartsWidget);
    connectGallerySignals(m_collectionWidget);
    connectGallerySignals(m_similarWidget);

    connect(m_seasonWidget, &MediaSectionWidget::playRequested, this,
            [this](MediaItem item) -> QCoro::Task<void>
            {
                if (item.type == "Season")
                {
                    markManualSeriesSelection(QStringLiteral("season-play"));
                    co_await executePlaySeason(item);
                }
                else
                {
                    handlePlayRequested(item);
                }
            });
    connect(m_seasonWidget, &MediaSectionWidget::favoriteRequested, this, &BaseView::handleFavoriteRequested);
    connect(m_seasonWidget, &MediaSectionWidget::moreMenuRequested, this, &BaseView::handleMoreMenuRequested);

    connect(m_episodeWidget, &MediaSectionWidget::playRequested, this,
            [this](MediaItem item) -> QCoro::Task<void>
            {
                if (item.type == "Episode")
                {
                    markManualSeriesSelection(QStringLiteral("episode-play"));
                    QPointer<DetailView> guard(this);
                    const quint64 selection = m_manualSelectionGeneration;
                    co_await applySeriesPlayableItem(item, false);
                    if (guard && guard->m_manualSelectionGeneration == selection &&
                        guard->m_currentPlayableItem.id == item.id)
                    {
                        co_await guard->executePlay(guard->m_currentPlayableItem,
                                                    guard->m_currentPlayableItem.userData.playbackPositionTicks);
                    }
                }
                else
                {
                    handlePlayRequested(item);
                }
            });
    connect(m_episodeWidget, &MediaSectionWidget::favoriteRequested, this, &BaseView::handleFavoriteRequested);
    connect(m_episodeWidget, &MediaSectionWidget::moreMenuRequested, this,
            [this](const MediaItem &item, const QPoint &globalPos)
            {
                MediaActionMenu menu(item, m_core, this,
                                     {CardContextMenuAction::MarkPlayed, CardContextMenuAction::MarkUnplayed});
                CardContextMenuRequest request = menu.execRequest(globalPos);
                dispatchCardContextMenuRequest(item, request);
            });

    auto commonClicked = [this](const MediaItem &item)
    {
        if (item.type == "BoxSet" || item.type == "Playlist" || item.type == "Folder")
            Q_EMIT navigateToFolder(item.id, item.name);
        else if (item.type == "Person")
            Q_EMIT navigateToPerson(item.id, item.name);
        else
            Q_EMIT navigateToDetail(item.id, item.name, item);
    };

    
    connect(m_seasonWidget, &MediaSectionWidget::itemClicked, this,
            [this](const MediaItem &item)
            {
                if (item.type == "Season")
                    Q_EMIT navigateToSeason(m_currentItemId, item.id, item.name);
                else
                    Q_EMIT navigateToDetail(item.id, item.name, item);
            });

    
    connect(m_episodeWidget, &MediaSectionWidget::itemClicked, this,
            [this, commonClicked](const MediaItem &item)
            {
                if (item.type == "Episode")
                {
                    markManualSeriesSelection(QStringLiteral("episode-click"));
                    QCoro::connect(applySeriesPlayableItem(item, true), this, []() {});
                }
                else
                {
                    commonClicked(item);
                }
            });

    connect(m_castWidget, &MediaSectionWidget::itemClicked, this,
            [this](const MediaItem &item) { Q_EMIT navigateToPerson(item.id, item.name); });
    connect(m_additionalPartsWidget, &MediaSectionWidget::itemClicked, this, commonClicked);
    connect(m_collectionWidget, &MediaSectionWidget::itemClicked, this,
            [this, commonClicked](const MediaItem &item)
            {
                if (!item.id.isEmpty())
                {
                    qDebug() << "[DetailView] Navigate collection membership"
                             << "itemId=" << item.id << "name=" << item.name << "type=" << item.type
                             << "collectionType=" << item.collectionType;
                    Q_EMIT navigateToFolder(item.id, item.name);
                    return;
                }
                commonClicked(item);
            });
    connect(m_similarWidget, &MediaSectionWidget::itemClicked, this, commonClicked);

    contentLayout->addWidget(m_episodeSectionReserveWidget);
    contentLayout->addWidget(m_episodeWidget);
    contentLayout->addWidget(m_seasonSectionReserveWidget);
    contentLayout->addWidget(m_seasonWidget);
    contentLayout->addWidget(m_castSectionReserveWidget);
    contentLayout->addWidget(m_castWidget);
    contentLayout->addWidget(m_additionalPartsWidget);
    contentLayout->addWidget(m_collectionWidget);
    contentLayout->addWidget(m_similarWidget);

    m_bottomInfoWidget = new DetailBottomInfoWidget(m_contentWidget);
    connect(ConfigStore::instance(), &ConfigStore::valueChanged, this,
            [this](const QString &key, const QVariant &) {
                if (key == ConfigKeys::ExtPlayerUrlReplace)
                    updateLocalPath();
            });
    connect(m_bottomInfoWidget, &DetailBottomInfoWidget::filterClicked, this,
            [this](const QString &type, const QString &value) { Q_EMIT navigateToFilteredView(type, value); });
    connect(m_bottomInfoWidget, &DetailBottomInfoWidget::openLocalPathRequested, this,
            [this]() { openLocalPath(QStringLiteral("external-links")); });
    contentLayout->addWidget(m_bottomInfoWidget);

    contentLayout->addStretch();
    m_mainScrollArea->setWidget(m_contentWidget);
    mainLayout->addWidget(m_mainScrollArea);
    m_mainScrollArea->viewport()->installEventFilter(this);
    infoContainer->installEventFilter(this);
    m_tagsWidget->installEventFilter(this);
    m_overviewLabel->installEventFilter(this);
    m_contentWidget->installEventFilter(this);
}

void DetailView::updateSectionSpacing()
{
    if (!m_contentWidget || !m_contentWidget->layout())
        return;

    int previousContentInset = 0;
    QLayout *contentLayout = m_contentWidget->layout();
    for (int i = 0; i < contentLayout->count(); ++i)
    {
        QWidget *widget = contentLayout->itemAt(i)->widget();
        
        if (!widget || widget->isHidden())
            continue;

        if (auto *section = qobject_cast<MediaSectionWidget *>(widget))
        {
            const int topSpacing = LayoutUtils::DetailSectionMetrics::sectionTopSpacing(previousContentInset);
            QLayout *sectionLayout = section->layout();
            QMargins margins = sectionLayout->contentsMargins();
            if (margins.top() != topSpacing)
            {
                margins.setTop(topSpacing);
                sectionLayout->setContentsMargins(margins);
                qDebug() << "[DetailView] Section spacing adjusted"
                         << "sectionIndex=" << i << "previousContentInset=" << previousContentInset
                         << "topSpacing=" << topSpacing;
            }
            previousContentInset = section->galleryBottomInset();
        }
        else
        {
            if (widget == m_bottomInfoWidget)
                m_bottomInfoWidget->setLeadingContentInset(previousContentInset);
            
            previousContentInset = 0;
        }
    }
}

void DetailView::loadItem(QString itemId, MediaItem seedItem)
{
    m_owningLibraryId = seedItem.owningLibraryId;
    setProperty("owningLibraryId", m_owningLibraryId);
    QPointer<DetailView> safeThis(this);
    m_currentItemId = itemId;
    
    
    m_skipNextSilentRefresh = true;
    m_silentRefreshPending = false;
    m_silentRefreshRunning = false;
    ++m_loadGeneration;
    ++m_detailRequestGeneration;
    ++m_seriesRequestGeneration;
    ++m_episodeRequestGeneration;
    m_pendingDeferredFetchId = itemId;
    m_pendingFetchedItem = MediaItem{};
    m_pendingFetchReady = false;
    m_pendingAnimationGuardDone = false;
    m_detailLoadFailed = false;
    m_pendingFetchedItemFromCache = false;
    
    m_mainScrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    m_bottomInfoWidget->hide();
    if (m_currentPlayableItem.type == "Episode")
        m_episodeWidget->gallery()->setHighlightedItemId({});
    m_currentPlayableItem = MediaItem{};
    m_currentSeasonEpisodes.clear();
    m_episodeWidget->gallery()->setLoading(false);
    m_episodeWidget->gallery()->show();
    updateEpisodeJumpControl(0);
    
    m_headerImages.clear();
    m_presentedPosterKey = 0;
    m_currentPosterPix = QPixmap();
    m_currentBackdropPix = QPixmap();
    m_posterLabel->clear();
    m_logoLabel->clear();
    m_logoLabel->hide();
    updateBackdrop();
    m_actionWidget->clear();
    m_pendingPlaybackInfo.clear();
    ++m_playbackInfoGeneration;
    m_appliedSourcesFingerprint.clear();
    m_appliedStreamsFingerprint.clear();
    m_appliedBottomInfoFingerprint.clear();
    ++m_localPathGeneration;
    m_mappedLocalPath.clear();
    setLocalPathOpening(false);
    if (m_localPathButton)
    {
        m_localPathButton->setToolTip(QString());
        m_localPathButton->hide();
    }
    m_detailCacheServerId.clear();
    m_detailCacheUserId.clear();
    m_cachedSectionsFingerprint.clear();
    m_cachedSeriesPlayableItem = MediaItem{};
    m_cachedSeriesSeasons.clear();
    m_cachedSeasonEpisodes.clear();
    m_additionalParts = {};
    m_collections = {};
    m_similarItems = {};
    m_cachedSeasonId.clear();
    m_manualSelectedSeasonId.clear();
    m_manualSelectedEpisodeId.clear();
    m_cachedSeasonIndex = -1;
    m_manualSelectedSeasonIndex = -1;
    m_hasManualSeriesSelection = false;
    ++m_manualSelectionGeneration;
    m_hasCachedSeriesPlayableItem = false;
    m_hasCachedSeriesSeasons = false;
    m_hasCachedSeasonEpisodes = false;
    m_seasonsDisplayed = false;
    m_displayedSeasonId.clear();
    m_seriesSeasons.clear();
    m_currentSeasonIndex = 0;
    updateSeasonSwitcher(0);
    m_appliedCastFingerprint.clear();
    m_castItems.clear();
    ++m_castGeneration;
    m_appliedSeriesPlayableFingerprint.clear();

    if (m_core && m_core->serverManager())
    {
        const ServerProfile profile = m_core->serverManager()->activeProfile();
        m_detailCacheServerId = profile.id;
        m_detailCacheUserId = profile.userId;
    }

    
    const bool hasSeed = !seedItem.id.isEmpty();

    if (hasSeed)
    {
        m_currentPlayableItem = seedItem;
        applySeedToUi(seedItem);
        if (seedItem.type == "Series")
        {
            prepareReservedSection(m_episodeSectionReserveWidget, m_episodeWidget,
                                   reserveHeightFor(m_episodeWidget, 190));
            prepareReservedSection(m_seasonSectionReserveWidget, m_seasonWidget, reserveHeightFor(m_seasonWidget, 320));
        }
        else
        {
            hideReserveWidget(m_episodeSectionReserveWidget);
            hideReserveWidget(m_seasonSectionReserveWidget);
            m_seasonWidget->clear();
            m_episodeWidget->clear();
        }
    }
    else
    {
        
        m_currentMediaItem = MediaItem{};
        m_rawOverview.clear();
        m_cleanOverviewText.clear();
        m_lastOverviewWidth = -1;
        m_titleLabel->setText(tr("Loading..."));
        m_titleLabel->show();
        m_metaLabel->clear();
        updateDisplayNumber(QString());
        m_metaRowWidget->hide();
        m_overviewLabel->clear();
        m_overviewLabel->hide();
        m_taglineLabel->hide();

        m_bottomInfoWidget->clear();
        m_tagsWidget->hide();
        clearLayout(m_tagsLayout);
        m_tagsWidget->setMinimumHeight(0);

        m_seasonWidget->clear();
        m_episodeWidget->clear();
        hideReserveWidget(m_episodeSectionReserveWidget);
        hideReserveWidget(m_seasonSectionReserveWidget);

        updateEpisodeHeaderControlsVisibility();
    }

    
    prepareReservedSection(m_castSectionReserveWidget, m_castWidget, reserveHeightFor(m_castWidget, 320));
    m_additionalPartsWidget->clear();
    m_collectionWidget->clear();
    m_similarWidget->clear();

    scrollToTop();

    
    
    if (!itemId.isEmpty())
    {
        QCoro::connect(loadDetailCacheAndStartPrefetch(itemId, seedItem, m_detailCacheServerId, m_detailCacheUserId),
                       this, []() {});
    }
    else
    {
        finishFailedDetailLoad();
        return;
    }

    
    
    QTimer::singleShot(380, this,
                       [safeThis, itemId, load = m_loadGeneration]()
                       {
                           if (!safeThis || safeThis->m_loadGeneration != load ||
                               safeThis->m_pendingDeferredFetchId != itemId)
                               return;
                           if (safeThis->m_posterShadow)
                               safeThis->m_posterShadow->setEnabled(true);
                           safeThis->m_pendingAnimationGuardDone = true;
                           safeThis->maybeFlushDeferredUpdate(itemId);
                       });

    return;
}

QCoro::Task<void> DetailView::loadDetailCacheAndStartPrefetch(QString itemId, MediaItem seedItem, QString cacheServerId,
                                                              QString cacheUserId)
{
    QPointer<DetailView> safeThis(this);
    const quint64 load = m_loadGeneration;
    QString targetId = std::move(itemId);
    MediaItem seed = std::move(seedItem);
    QString serverId = std::move(cacheServerId);
    QString userId = std::move(cacheUserId);
    QString cachedFingerprint;

    if (!serverId.isEmpty() && !userId.isEmpty() && !targetId.isEmpty())
    {
        auto cacheFuture = QtConcurrent::run(
            [serverId, userId, targetId]() mutable
            { return DetailCacheUtils::load(serverId, userId, targetId); });
        const auto cachedEntry = co_await cacheFuture;
        if (!safeThis || safeThis->m_loadGeneration != load || safeThis->m_currentItemId != targetId)
            co_return;

        if (cachedEntry.has_value())
        {
            MediaItem cachedItem = withSeedContext(cachedEntry->item, seed);
            cachedFingerprint = cachedEntry->fingerprint;

            safeThis->m_cachedSectionsFingerprint = cachedEntry->sectionsFingerprint;
            safeThis->m_cachedSeriesPlayableItem = withSeedContext(cachedEntry->playableItem, MediaItem{});
            safeThis->m_cachedSeriesSeasons = cachedEntry->seasons;
            safeThis->m_cachedSeasonEpisodes = cachedEntry->seasonEpisodes;
            safeThis->m_additionalParts = {cachedEntry->additionalParts, cachedEntry->hasAdditionalParts};
            safeThis->m_collections = {cachedEntry->collections, cachedEntry->hasCollections};
            safeThis->m_similarItems = {cachedEntry->similarItems, cachedEntry->hasSimilarItems};
            safeThis->m_cachedSeasonId = cachedEntry->seasonId;
            safeThis->m_cachedSeasonIndex = cachedEntry->seasonIndex;
            safeThis->m_manualSelectedSeasonId.clear();
            safeThis->m_manualSelectedSeasonIndex = -1;
            safeThis->m_manualSelectedEpisodeId.clear();
            safeThis->m_hasCachedSeriesPlayableItem =
                cachedEntry->hasPlayableItem && cachedEntry->playableItemFromServer;
            if (!safeThis->m_hasCachedSeriesPlayableItem)
                safeThis->m_cachedSeriesPlayableItem = MediaItem{};
            safeThis->m_hasCachedSeriesSeasons = cachedEntry->hasSeasons;
            safeThis->m_hasCachedSeasonEpisodes = cachedEntry->hasSeasonEpisodes;
            const bool hasCachedSecondaryData = cacheEntryHasAnySecondaryData(*cachedEntry);

            if (cachedItem.id == targetId && !cachedItem.name.trimmed().isEmpty())
            {
                safeThis->m_pendingFetchedItem = cachedItem;
                safeThis->m_pendingFetchReady = true;
                safeThis->m_pendingFetchedItemFromCache = true;

                
                
                const bool hasSeedUi = safeThis->m_currentMediaItem.id == targetId &&
                                       !safeThis->m_currentMediaItem.name.trimmed().isEmpty();
                if (!hasSeedUi)
                {
                    safeThis->applySeedToUi(cachedItem);
                }
                safeThis->maybeFlushDeferredUpdate(targetId);

                qDebug() << "[DetailView] Detail cache hit"
                         << "itemId=" << targetId << "fingerprint=" << cachedFingerprint.left(12)
                         << "hasSecondaryCache=" << hasCachedSecondaryData << "deferredSeedApply=" << hasSeedUi;
            }
            else
            {
                cachedFingerprint.clear();
                safeThis->m_cachedSectionsFingerprint.clear();
                safeThis->m_cachedSeriesPlayableItem = MediaItem{};
                safeThis->m_cachedSeriesSeasons.clear();
                safeThis->m_cachedSeasonEpisodes.clear();
                safeThis->m_additionalParts = {};
                safeThis->m_collections = {};
                safeThis->m_similarItems = {};
                safeThis->m_cachedSeasonId.clear();
                safeThis->m_manualSelectedSeasonId.clear();
                safeThis->m_manualSelectedEpisodeId.clear();
                safeThis->m_cachedSeasonIndex = -1;
                safeThis->m_manualSelectedSeasonIndex = -1;
                safeThis->m_hasCachedSeriesPlayableItem = false;
                safeThis->m_hasCachedSeriesSeasons = false;
                safeThis->m_hasCachedSeasonEpisodes = false;
                qWarning() << "[DetailView] Ignore incomplete detail cache"
                           << "itemId=" << targetId << "file=" << cachedEntry->filePath;
            }
        }
        else
        {
            qDebug() << "[DetailView] Detail cache miss"
                     << "itemId=" << targetId;
        }
    }

    if (!safeThis || safeThis->m_loadGeneration != load || safeThis->m_currentItemId != targetId)
        co_return;

    if (safeThis->m_core && safeThis->m_core->mediaService())
    {
        QCoro::connect(safeThis->prefetchItemDetail(targetId, cachedFingerprint), safeThis.data(),
                       []() {});
    }
    else if (!safeThis->m_pendingFetchReady && safeThis->m_pendingDeferredFetchId == targetId)
    {
        safeThis->finishFailedDetailLoad();
    }
}

QCoro::Task<void> DetailView::prefetchItemDetail(QString itemId, QString cachedFingerprint)
{
    QPointer<DetailView> safeThis(this);
    QPointer<MediaService> mediaService(
        m_core ? m_core->mediaService() : nullptr);
    QString targetId = std::move(itemId);
    const quint64 generation = ++m_detailRequestGeneration;
    QString previousFingerprint = std::move(cachedFingerprint);

    try
    {
        if (!mediaService)
            co_return;
        MediaItem item = co_await mediaService->getItemDetail(targetId);
        if (!safeThis || safeThis->m_detailRequestGeneration != generation)
            co_return;
        if (item.id != targetId)
        {
            if (safeThis && safeThis->m_pendingDeferredFetchId == targetId && !safeThis->m_pendingFetchReady)
                safeThis->finishFailedDetailLoad();
            co_return;
        }
        bool differsFromCache = true;
        if (!previousFingerprint.isEmpty())
        {
            auto fingerprintFuture = QtConcurrent::run(
                [item]() { return DetailCacheUtils::fingerprint(item); });
            const QString fetchedFingerprint = co_await fingerprintFuture;
            differsFromCache = fetchedFingerprint != previousFingerprint;
            if (!differsFromCache)
                qDebug() << "[DetailView] Detail cache unchanged" << "fingerprint=" << fetchedFingerprint.left(12);
        }

        if (!safeThis || safeThis->m_detailRequestGeneration != generation || safeThis->m_currentItemId != targetId)
        {
            
            co_return;
        }

        if (safeThis->m_pendingDeferredFetchId == targetId)
        {
            if (!differsFromCache && safeThis->m_pendingFetchReady && safeThis->m_pendingFetchedItemFromCache)
            {
                safeThis->maybeFlushDeferredUpdate(targetId);
                co_return;
            }

            
            
            safeThis->m_pendingFetchedItem = std::move(item);
            safeThis->m_pendingFetchReady = true;
            safeThis->m_pendingFetchedItemFromCache = false;
            safeThis->maybeFlushDeferredUpdate(targetId);
            co_return;
        }

        
        if (safeThis->m_currentItemId == targetId && differsFromCache)
        {
            qDebug() << "[DetailView] Applying refreshed detail after cache"
                     << "itemId=" << targetId;
            safeThis->executeDeferredUpdate(std::move(item), DetailUpdate::Revalidated);
        }
    }
    catch (...)
    {
        if (safeThis && safeThis->m_detailRequestGeneration == generation && safeThis->m_pendingDeferredFetchId == targetId)
        {
            if (!safeThis->m_pendingFetchReady)
                safeThis->finishFailedDetailLoad();
            else
                qDebug() << "[DetailView] Detail refresh failed; using cached detail";
        }
    }
}

void DetailView::finishFailedDetailLoad()
{
    m_detailLoadFailed = true;
    m_pendingDeferredFetchId.clear();
    if (m_silentRefreshPending)
        requestSilentRefresh();
    const bool hasSeed = !m_currentItemId.isEmpty() && m_currentMediaItem.id == m_currentItemId;
    qWarning() << "[DetailView] Detail unavailable, releasing placeholders" << "hasSeed=" << hasSeed;
    hideReserveWidget(m_episodeSectionReserveWidget);
    hideReserveWidget(m_seasonSectionReserveWidget);
    if (hasSeed)
        applyCastSection(m_currentMediaItem);
    else
    {
        m_titleLabel->setText(tr("Error Loading Item"));
        m_titleLabel->show();
        hideReserveWidget(m_castSectionReserveWidget);
        m_mainScrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        return;
    }
    applyRelatedSections(true);
}

void DetailView::maybeFlushDeferredUpdate(const QString &itemId)
{
    if (m_pendingDeferredFetchId != itemId)
        return;
    if (!m_pendingFetchReady || !m_pendingAnimationGuardDone)
        return;

    
    m_pendingDeferredFetchId.clear();

    MediaItem item = m_pendingFetchedItem;
    const bool fromCache = m_pendingFetchedItemFromCache;
    m_pendingFetchedItem = MediaItem{};
    m_pendingFetchReady = false;
    m_pendingAnimationGuardDone = false;
    m_pendingFetchedItemFromCache = false;

    if (item.type != "Series" || m_currentPlayableItem.type != "Episode" || m_currentPlayableItem.id.isEmpty())
    {
        m_currentPlayableItem = item;
    }
    qDebug() << "[DetailView] Deferred detail update"
             << "itemId=" << itemId << "fromCache=" << fromCache;
    executeDeferredUpdate(std::move(item), fromCache ? DetailUpdate::Cached : DetailUpdate::Initial);
    if (m_silentRefreshPending)
        requestSilentRefresh();
}

void DetailView::executeDeferredUpdate(MediaItem item, DetailUpdate update)
{
    const QString targetId = item.id;
    const QString detectedType = item.type;
    if (m_currentItemId != targetId)
        return;

    
    
    
    updateUi(std::move(item));
    if (update != DetailUpdate::Cached)
        persistDetailCacheSnapshot(QStringLiteral("detail-ui"));
    if (update != DetailUpdate::Revalidated)
        startSecondaryFetches(targetId, detectedType);
    else if (detectedType != "Series" || m_castSectionReserveWidget->isHidden())
        applyCastSection(m_currentMediaItem);
    updateSectionSpacing();
}

void DetailView::startSecondaryFetches(const QString &targetId, const QString &detectedType)
{
    if (targetId.isEmpty() || !m_core || !m_core->mediaService())
    {
        finishFailedDetailLoad();
        return;
    }

    if (detectedType == "Series")
        applyCachedSecondaryData(targetId, detectedType);
    qDebug() << "[DetailView][network] Start secondary fetches" << "type=" << detectedType;
    QCoro::connect(executeFetchSecondaries(QPointer<DetailView>(this), m_core, targetId, detectedType),
                   this, []() {});
}

void DetailView::applyCachedSecondaryData(const QString &targetId, const QString &detectedType)
{
    if (targetId != m_currentItemId)
        return;

    qDebug() << "[DetailView][cache-ui] Applying cached secondary data"
             << "itemId=" << targetId << "type=" << detectedType << "sections=" << m_cachedSectionsFingerprint.left(12);

    if (detectedType == "Series")
    {
        if (!m_hasManualSeriesSelection && m_hasCachedSeriesPlayableItem &&
            m_cachedSeriesPlayableItem.type == "Episode" && !m_cachedSeriesPlayableItem.id.isEmpty())
        {
            if (m_currentPlayableItem.id != m_cachedSeriesPlayableItem.id)
                applySeriesPlayableItemToUi(m_cachedSeriesPlayableItem);
        }

        if (m_hasCachedSeriesSeasons && !m_seasonsDisplayed)
        {
            m_seriesSeasons = m_cachedSeriesSeasons;
            m_currentSeasonIndex = selectedSeasonIndex();
            updateSeasonSwitcher(m_currentSeasonIndex);

            if (!m_seriesSeasons.isEmpty() && m_hasCachedSeasonEpisodes &&
                m_cachedSeasonId == m_seriesSeasons.at(m_currentSeasonIndex).id &&
                episodesBelongToSeason(m_cachedSeasonEpisodes, m_seriesSeasons.at(m_currentSeasonIndex)))
            {
                m_displayedSeasonId = m_cachedSeasonId;
                m_currentSeasonEpisodes = m_cachedSeasonEpisodes;
                displaySeasonEpisodes();
                if (m_currentPlayableItem.type == "Episode")
                    m_episodeWidget->gallery()->scrollToItemId(m_currentPlayableItem.id);
            }

            applyReservedSectionItems(m_seasonSectionReserveWidget, m_seasonWidget, m_seriesSeasons);
            m_seasonsDisplayed = true;
        }
    }

    
    if (detectedType == "Series" && m_seasonsDisplayed &&
        (m_seriesSeasons.isEmpty() || !m_displayedSeasonId.isEmpty()))
    {
        hideReserveWidget(m_episodeSectionReserveWidget);
        applyCastSection(m_currentMediaItem);
        applyRelatedSections(false);
    }
}

void DetailView::applyRelatedSections(bool requestsFinished)
{
    if (m_additionalParts.displayed && m_collections.displayed && m_similarItems.displayed)
        return;

    
    
    if (!requestsFinished && !m_additionalParts.available)
        return;
    if (!m_additionalParts.displayed)
    {
        if (!requestsFinished && m_core && m_core->mediaService() && m_core->serverManager() &&
            m_core->serverManager()->activeProfile().id == m_detailCacheServerId &&
            m_core->serverManager()->activeProfile().userId == m_detailCacheUserId)
        {
            m_core->mediaService()->rememberAdditionalParts(m_currentItemId, m_additionalParts.items);
        }
        m_additionalPartsWidget->setItems(m_additionalParts.items);
        m_additionalParts.displayed = true;
    }

    if (!requestsFinished && !m_collections.available)
        return;
    if (!m_collections.displayed)
    {
        if (!m_collections.items.isEmpty())
            applyCollectionGalleryLayout(m_collections.items);
        m_collectionWidget->setItems(m_collections.items);
        m_collections.displayed = true;
    }

    if (!requestsFinished && !m_similarItems.available)
        return;
    if (!m_similarItems.displayed)
    {
        const auto &items = m_similarItems.items;
        if (!items.isEmpty())
        {
            
            const bool albumsOnly = std::all_of(items.cbegin(), items.cend(), [](const MediaItem &entry) {
                return entry.type == QLatin1String("MusicAlbum");
            });
            m_similarWidget->setCardStyle(albumsOnly ? MediaCardDelegate::AlbumCover : MediaCardDelegate::Poster);
            m_similarWidget->fitGalleryHeightToCards();
        }
        m_similarWidget->setItems(items);
        m_similarItems.displayed = true;
    }

    m_bottomInfoWidget->show();
    updateSectionSpacing();
    m_mainScrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    qDebug() << "[DetailView] Related sections applied" << "networkFinished=" << requestsFinished
             << "additionalParts=" << m_additionalParts.items.size() << "collections=" << m_collections.items.size()
             << "similar=" << m_similarItems.items.size();
}

void DetailView::persistDetailCacheSnapshot(const QString &reason)
{
    if (m_detailCacheServerId.isEmpty() || m_detailCacheUserId.isEmpty() || m_currentMediaItem.id.isEmpty())
        return;

    DetailCacheUtils::DetailCacheEntry entry;
    entry.item = m_currentMediaItem;
    const bool isSeries = m_currentMediaItem.type == "Series";

    entry.hasPlayableItem = isSeries && m_hasCachedSeriesPlayableItem &&
                            m_cachedSeriesPlayableItem.type == "Episode" && !m_cachedSeriesPlayableItem.id.isEmpty();
    if (entry.hasPlayableItem)
        entry.playableItem = m_cachedSeriesPlayableItem;
    entry.hasSeasons = isSeries && m_hasCachedSeriesSeasons;
    entry.seasons = m_cachedSeriesSeasons;
    entry.hasSeasonEpisodes = isSeries && m_hasCachedSeasonEpisodes;
    entry.seasonEpisodes = m_cachedSeasonEpisodes;
    entry.seasonIndex = isSeries ? m_cachedSeasonIndex : -1;
    entry.seasonId = isSeries ? m_cachedSeasonId : QString();
    entry.playableItemFromServer = entry.hasPlayableItem;
    entry.hasSimilarItems = m_similarItems.available;
    entry.similarItems = m_similarItems.items;
    entry.hasCollections = m_collections.available;
    entry.collections = m_collections.items;
    entry.hasAdditionalParts = m_additionalParts.available;
    entry.additionalParts = m_additionalParts.items;

    DetailCacheUtils::saveSnapshotAsync(m_detailCacheServerId, m_detailCacheUserId, std::move(entry), reason);
}

void DetailView::updateMetaRow(const MediaItem &item, const QString &leadingMeta)
{
    QStringList metas;
    if (item.communityRating > 0)
    {
        m_ratingStarLabel->show();
        metas << QString::number(item.communityRating, 'f', 1);
    }
    else
    {
        m_ratingStarLabel->hide();
    }
    if (!leadingMeta.isEmpty())
        metas << leadingMeta;
    const QString releaseDate = MediaItemUtils::releaseDateText(item);
    if (!releaseDate.isEmpty())
        metas << releaseDate;
    if (item.runTimeTicks > 0)
        metas << formatRunTime(item.runTimeTicks);
    if (!item.officialRating.isEmpty())
        metas << item.officialRating;

    const QString text = metas.join("  \u2022  ");
    if (m_metaLabel->text() != text)
        m_metaLabel->setText(text);
    m_metaLabel->setVisible(!text.isEmpty());
    updateMetaRowVisibility();
}

void DetailView::updateMetaRowVisibility()
{
    if (!m_metaRowWidget)
        return;

    const bool hasMeta = m_metaLabel && !m_metaLabel->text().isEmpty();
    const bool hasNumber = m_numberButton && !m_numberButton->isHidden();
    const bool hasLocalPath = m_localPathButton && !m_localPathButton->isHidden();
    m_metaRowWidget->setVisible(hasMeta || hasNumber || hasLocalPath);
}

void DetailView::applyTagline(const MediaItem &item)
{
    const QString tagline = MediaItemUtils::recoveredPathText(item.taglines.value(0), item.mediaSources);
    if (m_taglineLabel->text() != tagline)
        m_taglineLabel->setText(tagline);
    m_taglineLabel->setVisible(!tagline.trimmed().isEmpty());
}

void DetailView::applyHeader(const MediaItem &item, const QString &episodeTag)
{
    if (m_titleLabel->text() != item.name)
        m_titleLabel->setText(item.name);
    m_titleLabel->setVisible(!item.name.trimmed().isEmpty());
    updateMetaRow(item, episodeTag);
    updateDisplayNumber(shouldShowDisplayNumber(item) ? extractDisplayNumber(item) : QString());

    applyTagline(item);

    if (m_rawOverview != item.overview)
    {
        m_rawOverview = item.overview;
        QString text = item.overview;
        text.replace(QRegularExpression("<br\\s*/?>", QRegularExpression::CaseInsensitiveOption), "\n");
        text.replace("</p>", "\n\n");
        text.remove(QRegularExpression("<[^>]*>"));
        QTextDocument doc;
        doc.setHtml(text);
        QString cleanText = doc.toPlainText();
        cleanText.replace(QChar::LineSeparator, '\n');
        cleanText.remove(QRegularExpression("<[^>]*>"));
        m_cleanOverviewText = cleanText.trimmed();
        m_lastOverviewWidth = -1;
        if (m_cleanOverviewText.isEmpty())
            m_overviewLabel->clear();
        else
            updateOverviewElidedText();
    }
    m_overviewLabel->setVisible(!m_cleanOverviewText.isEmpty());
    QStringList genres = item.genres;
    genres.removeIf([](const QString &genre) { return genre.trimmed().isEmpty(); });
    buildTagButtons(genres);
    m_tagsWidget->setVisible(!genres.isEmpty());
}

void DetailView::applySeedToUi(const MediaItem &seed)
{
    m_currentMediaItem = seed;
    applyHeader(seed, formatEpisodeTag(seed));

    
    m_isFavorite = seed.isFavorite();
    m_actionWidget->setFavoriteState(m_isFavorite);
    m_actionWidget->setPlayedState(seed.userData.played);

    
    
    
    
    if (seed.type == "Series")
    {
        m_actionWidget->setSeriesLoadingMode();
    }
    else
    {
        m_actionWidget->setupNormalMode(seed);
    }

    applySourceControls(seed, preferredSourceIndex(m_core, seed));
    m_actionWidget->refreshExtPlayerButton();

    
    loadImages(seed, false);
}





void DetailView::buildTagButtons(const QStringList &genres)
{
    if (!m_tagsWidget || !m_tagsLayout)
        return;

    
    bool changed = false;
    while (m_tagsLayout->count() > genres.size())
    {
        auto *entry = m_tagsLayout->takeAt(m_tagsLayout->count() - 1);
        entry->widget()->hide();
        entry->widget()->deleteLater();
        delete entry;
        changed = true;
    }
    for (int i = 0; i < genres.size(); ++i)
    {
        if (i < m_tagsLayout->count())
        {
            auto *button = static_cast<DetailTagButton *>(m_tagsLayout->itemAt(i)->widget());
            if (button->text() != genres[i])
            {
                button->setText(genres[i]);
                changed = true;
            }
            continue;
        }

        auto *button = new DetailTagButton(genres[i], m_tagsWidget);
        connect(button, &QPushButton::clicked, this,
                [this, button]() { Q_EMIT navigateToFilteredView("Genre", button->text()); });
        m_tagsLayout->addWidget(button);
        button->show();
        changed = true;
    }
    if (changed)
        updateTagLayoutHeight();
}

void DetailView::applyCastSection(const MediaItem &item)
{
    if (!m_castWidget)
        return;

    const QStringList fp = castFingerprint(item);
    if (fp == m_appliedCastFingerprint && m_castSectionReserveWidget->isHidden())
    {
        qDebug() << "[DetailView] Reused cast section | credits=" << item.people.size();
        return;
    }

    const int generation = ++m_castGeneration;
    if (item.people.isEmpty())
    {
        m_castItems.clear();
        applyReservedSectionItems(m_castSectionReserveWidget, m_castWidget, {});
        m_appliedCastFingerprint = fp;
        return;
    }


    QHash<QString, QString> creditImageTags;
    for (const auto &person : item.people)
    {
        if (!person.id.isEmpty() && !person.primaryImageTag.isEmpty())
            creditImageTags.insert(person.id, person.primaryImageTag);
    }
    QList<MediaItem> castItems;
    QStringList missingPersonIds;
    castItems.reserve(item.people.size());
    for (const auto &person : item.people)
    {
        auto &entry = m_castItems[person.id];

        const QString creditImageTag = creditImageTags.value(person.id);
        if (entry.creditImageTag != creditImageTag)
        {
            entry.creditImageTag = creditImageTag;
            if (!entry.creditImageTag.isEmpty())
                entry.item.images.primaryTag = entry.creditImageTag;
            else
                entry.hydrated = false;
        }
        if (!entry.hydrated)
        {
            entry.item.id = person.id;
            entry.item.name = person.name;
            entry.item.type = QStringLiteral("Person");
            if (!person.id.isEmpty())
                missingPersonIds.append(person.id);
        }
        
        QStringList personParts;
        if (!person.type.isEmpty())
        {
            
            static const QHash<QString, const char *> typeMap = {
                {"Actor", QT_TR_NOOP("Actor")},         {"Director", QT_TR_NOOP("Director")},
                {"Writer", QT_TR_NOOP("Writer")},       {"Producer", QT_TR_NOOP("Producer")},
                {"Composer", QT_TR_NOOP("Composer")},   {"Conductor", QT_TR_NOOP("Conductor")},
                {"GuestStar", QT_TR_NOOP("GuestStar")}, {"Editor", QT_TR_NOOP("Editor")},
                {"Lyricist", QT_TR_NOOP("Lyricist")},
            };
            auto it = typeMap.constFind(person.type);
            personParts << (it != typeMap.constEnd() ? tr(it.value()) : person.type);
        }
        if (!person.role.isEmpty())
            personParts << person.role;
        castItems.append(entry.item);
        castItems.last().overview = personParts.join(" · ");
    }

    applyReservedSectionItems(m_castSectionReserveWidget, m_castWidget, castItems);
    m_appliedCastFingerprint = fp;
    if (!missingPersonIds.isEmpty())
        QCoro::connect(refreshCastItems(missingPersonIds, generation), this, []() {});
}

void DetailView::updateCastItems(const QList<MediaItem> &people, bool fromLookup)
{
    bool changed = false;
    for (const MediaItem &person : people)
    {
        auto entry = m_castItems.find(person.id);
        if (entry == m_castItems.end() || person.type != "Person" || (fromLookup && entry->hydrated))
            continue;

        entry->item = person;

        if (fromLookup && person.images.primaryTag.isEmpty())
            entry->item.images.primaryTag = entry->creditImageTag;
        entry->hydrated = true;
        changed = true;
    }
    if (!changed)
        return;


    auto credits = m_castWidget->gallery()->items();
    for (MediaItem &credit : credits)
    {
        const auto entry = m_castItems.constFind(credit.id);
        if (entry == m_castItems.cend() || !entry->hydrated)
            continue;
        const QString role = credit.overview;
        credit = entry->item;
        credit.overview = role;
    }
    m_castWidget->gallery()->setItems(credits);
}

QCoro::Task<void> DetailView::refreshCastItems(QStringList personIds, int generation)
{
    if (!m_core || !m_core->mediaService())
        co_return;
    QPointer<DetailView> safeThis(this);
    try
    {
        const QList<MediaItem> people = co_await m_core->mediaService()->getItemsByIds(personIds);
        if (!safeThis || safeThis->m_castGeneration != generation)
            co_return;
        safeThis->updateCastItems(people, true);
        qDebug() << "[DetailView] Cast data hydrated"
                 << "| requested=" << personIds.size() << "| returned=" << people.size();
    }
    catch (const std::exception &)
    {
        qWarning() << "[DetailView] Cast data hydration failed"
                   << "| requested=" << personIds.size();
    }
}

void DetailView::applyCollectionGalleryLayout(const QList<MediaItem> &collections)
{
    int landscapeSignals = 0;
    int portraitSignals = 0;

    const auto hasLandscapeArtwork = [](const MediaItem &item)
    {
        const double primaryAspectRatio = item.images.primaryImageAspectRatio;
        if (primaryAspectRatio > 1.05)
            return true;
        if (primaryAspectRatio > 0.0)
            return false;

        if (!item.images.primaryTag.isEmpty())
            return false;

        return !item.images.thumbTag.isEmpty() || !item.images.backdropTag.isEmpty() ||
               !item.images.parentThumbTag.isEmpty() || !item.images.parentBackdropTag.isEmpty();
    };

    for (const MediaItem &collection : collections)
    {
        if (hasLandscapeArtwork(collection))
        {
            ++landscapeSignals;
        }
        else if (!collection.images.primaryTag.isEmpty() || collection.images.primaryImageAspectRatio > 0.0)
        {
            ++portraitSignals;
        }
    }

    const bool useLandscapeCards = landscapeSignals > 0 && landscapeSignals > portraitSignals;

    if (useLandscapeCards)
    {
        m_collectionWidget->setCardStyle(MediaCardDelegate::LibraryTile);
        m_collectionWidget->fitGalleryHeightToCards();
    }
    else
    {
        m_collectionWidget->setCardStyle(MediaCardDelegate::Poster);
        m_collectionWidget->fitGalleryHeightToCards();
    }

    qDebug() << "[DetailView] Collection gallery layout"
             << "itemCount=" << collections.size() << "landscapeSignals=" << landscapeSignals
             << "portraitSignals=" << portraitSignals << "style=" << (useLandscapeCards ? "LibraryTile" : "Poster");
}


QCoro::Task<void> DetailView::executeFetchSecondaries(QPointer<DetailView> safeThis, QPointer<QEmbyCore> core,
                                                      QString targetId, QString itemType)
{
    if (!safeThis || !core || !core->mediaService())
        co_return;

    
    const quint64 load = safeThis->m_loadGeneration;
    if (itemType == "Series")
        co_await safeThis->refreshSeriesSections(targetId);
    if (!safeThis || safeThis->m_loadGeneration != load || safeThis->m_currentItemId != targetId)
        co_return;

    
    qDebug() << "[DetailView][ui] Apply cast section"
             << "itemId=" << targetId << "afterSeriesSections=" << (itemType == "Series");
    safeThis->applyCastSection(safeThis->m_currentMediaItem);
    safeThis->applyRelatedSections(false);
    if (!core || !core->mediaService())
    {
        safeThis->applyRelatedSections(true);
        co_return;
    }

    
    const auto refresh = [](QCoro::Task<QList<MediaItem>> request, RelatedSection section,
                            QString name) -> QCoro::Task<RelatedSection>
    {
        try
        {
            auto items = co_await request;
            bool unchanged = false;
            if (section.displayed)
                unchanged = co_await mediaItemListsEqualAsync(section.items, items);
            section = {std::move(items), true, unchanged};
        }
        catch (...)
        {
            qWarning() << "[DetailView] Related section request failed" << "section=" << name
                       << "keptCache=" << section.available;
        }
        co_return section;
    };

    QPointer<MediaService> service(core->mediaService());
    qDebug() << "[DetailView][network] Fetch additional parts, collections and similar items";
    auto partsTask = refresh(service->getAdditionalParts(targetId), safeThis->m_additionalParts,
                             QStringLiteral("additionalParts"));
    auto collectionsTask = refresh(service->getItemCollections(targetId), safeThis->m_collections,
                                   QStringLiteral("collections"));
    auto similarTask = refresh(service->getSimilarItems(targetId, 15), safeThis->m_similarItems,
                               QStringLiteral("similar"));
    auto parts = co_await partsTask;
    auto collections = co_await collectionsTask;
    auto similar = co_await similarTask;
    if (!safeThis || safeThis->m_loadGeneration != load || safeThis->m_currentItemId != targetId)
        co_return;
    safeThis->m_additionalParts = std::move(parts);
    safeThis->m_collections = std::move(collections);
    safeThis->m_similarItems = std::move(similar);
    safeThis->applyRelatedSections(true);
    safeThis->persistDetailCacheSnapshot(QStringLiteral("secondaries"));
}

int DetailView::selectedSeasonIndex() const
{
    if (m_seriesSeasons.isEmpty())
        return 0;
    for (int i = 0; i < m_seriesSeasons.size(); ++i)
    {
        const auto &season = m_seriesSeasons.at(i);
        if (m_hasManualSeriesSelection)
        {
            if (!m_manualSelectedSeasonId.isEmpty() && season.id == m_manualSelectedSeasonId)
                return i;
        }
        else if (m_currentPlayableItem.parentIndexNumber >= 0 &&
                 season.indexNumber == m_currentPlayableItem.parentIndexNumber)
        {
            return i;
        }
    }
    if (m_hasManualSeriesSelection && m_manualSelectedSeasonIndex >= 0 &&
        m_manualSelectedSeasonIndex < m_seriesSeasons.size())
        return m_manualSelectedSeasonIndex;
    return m_currentSeasonIndex >= 0 && m_currentSeasonIndex < m_seriesSeasons.size()
               ? m_currentSeasonIndex : 0;
}

void DetailView::applyServerEpisode(const MediaItem &episode)
{
    if (episode.id.isEmpty())
        return;
    m_cachedSeriesPlayableItem = episode;
    m_hasCachedSeriesPlayableItem = true;
    if (m_hasManualSeriesSelection)
    {
        qDebug() << "[DetailView] Server next-up updated, keeping manual selection";
        return;
    }

    QCoro::connect(applySeriesPlayableItem(episode), this, []() {});
}

QCoro::Task<void> DetailView::refreshSeriesSections(QString targetId)
{
    QPointer<DetailView> safeThis(this);
    QPointer<MediaService> service(m_core ? m_core->mediaService() : nullptr);
    if (!service || targetId != m_currentItemId)
        co_return;

    const quint64 generation = ++m_seriesRequestGeneration;
    const auto isCurrent = [safeThis, targetId, generation]() {
        return safeThis && safeThis->m_currentItemId == targetId &&
               safeThis->m_seriesRequestGeneration == generation;
    };

    const QString previousEpisodeId = m_currentPlayableItem.id;
    qDebug() << "[DetailView] Refresh series seasons and next-up" << "generation=" << generation;
    auto seasonsTask = service->getSeasons(targetId);
    bool needsFirstEpisode = false;
    try
    {
        const auto nextUp = co_await service->getNextUp(targetId);
        if (!isCurrent())
            co_return;
        needsFirstEpisode = nextUp.isEmpty();
        if (!needsFirstEpisode)
            safeThis->applyServerEpisode(nextUp.first());
    }
    catch (...)
    {
        qWarning() << "[DetailView] Next-up unavailable, keeping current episode";
    }

    try
    {
        const auto seasons = co_await seasonsTask;
        if (!isCurrent() || !service)
            co_return;

        std::optional<QList<MediaItem>> firstSeasonEpisodes;
        if (needsFirstEpisode && !seasons.isEmpty() && !seasons.first().id.isEmpty())
        {

            const QString firstSeasonId = seasons.first().id;
            try
            {
                firstSeasonEpisodes = co_await service->getEpisodes(targetId, firstSeasonId);
                if (!isCurrent())
                    co_return;
                if (!firstSeasonEpisodes->isEmpty())
                    safeThis->applyServerEpisode(firstSeasonEpisodes->first());
            }
            catch (...)
            {
                if (!isCurrent())
                    co_return;
                qWarning() << "[DetailView] First season fallback failed";
            }
        }

        bool unchanged = false;
        if (safeThis->m_seasonsDisplayed)
        {
            unchanged = co_await mediaItemListsEqualAsync(safeThis->m_seasonWidget->gallery()->items(), seasons);
            if (!isCurrent())
                co_return;
        }
        safeThis->m_seriesSeasons = seasons;
        safeThis->m_cachedSeriesSeasons = seasons;
        safeThis->m_hasCachedSeriesSeasons = true;
        const int idx = safeThis->selectedSeasonIndex();
        if (!unchanged || safeThis->m_currentSeasonIndex != idx)
            safeThis->updateSeasonSwitcher(idx);
        safeThis->m_currentSeasonIndex = idx;

        if (seasons.isEmpty())
        {
            ++safeThis->m_episodeRequestGeneration;
            safeThis->m_displayedSeasonId.clear();
            safeThis->m_currentSeasonEpisodes.clear();
            safeThis->m_cachedSeasonEpisodes.clear();
            safeThis->m_cachedSeasonId.clear();
            safeThis->m_cachedSeasonIndex = -1;
            safeThis->m_hasCachedSeasonEpisodes = true;
            safeThis->displaySeasonEpisodes();
        }
        else
        {
            const bool manual = safeThis->m_hasManualSeriesSelection;
            const QString highlight = manual ? safeThis->m_manualSelectedEpisodeId
                                             : safeThis->m_currentPlayableItem.id;
            const bool scrollToHighlight = !highlight.isEmpty() &&
                (safeThis->m_displayedSeasonId != seasons.at(idx).id || highlight != previousEpisodeId);
            if (idx != 0)
                firstSeasonEpisodes.reset();
            qDebug() << "[DetailView] Season refresh" << "unchanged=" << unchanged
                     << "index=" << idx << "reuseEpisodes=" << firstSeasonEpisodes.has_value();
            co_await safeThis->loadEpisodesForSeason(idx, highlight, scrollToHighlight,
                                                     std::move(firstSeasonEpisodes));
            if (!isCurrent())
                co_return;
        }

        if (!unchanged)
            applyReservedSectionItems(safeThis->m_seasonSectionReserveWidget, safeThis->m_seasonWidget, seasons);
        safeThis->m_seasonsDisplayed = true;
    }
    catch (...)
    {
        if (!isCurrent())
            co_return;
        hideReserveWidget(safeThis->m_episodeSectionReserveWidget);
        hideReserveWidget(safeThis->m_seasonSectionReserveWidget);
        qWarning() << "[DetailView] Season refresh failed, retaining displayed sections";
    }
}

void DetailView::applySeriesPlayableItemToUi(MediaItem playableItem, bool scrollToEpisode)
{
    if (playableItem.id.isEmpty() || m_currentMediaItem.type != "Series")
        return;

    const bool episodeChanged = playableItem.id != m_currentPlayableItem.id;
    if (!episodeChanged)
    {
        if (playableItem.mediaSources.isEmpty())
            playableItem.mediaSources = m_currentPlayableItem.mediaSources;
        retainSelectedStreams(playableItem, preferredSourceIndex(m_core, playableItem));
    }
    else
    {
        ++m_playbackInfoGeneration;
    }
    const QString playableFingerprint = DetailCacheUtils::fingerprint(playableItem);
    const bool playableUnchanged =
        !m_appliedSeriesPlayableFingerprint.isEmpty() && playableFingerprint == m_appliedSeriesPlayableFingerprint;
    m_currentPlayableItem = playableItem;
    const QString episodeTag = formatEpisodeTag(playableItem);

    if (!playableUnchanged)
    {
        const QString actionTag = episodeTag.isEmpty() ? playableItem.name : episodeTag;
        m_actionWidget->setupSeriesMode(playableItem, actionTag);
        updateMetaRow(m_currentMediaItem, episodeTag);

        applySourceControls(playableItem, preferredSourceIndex(m_core, playableItem));
        m_appliedSeriesPlayableFingerprint = playableFingerprint;
    }

    m_actionWidget->refreshExtPlayerButton();
    m_actionWidget->setPlayedState(playableItem.userData.played);
    if (m_episodeWidget)
    {

        if (episodeChanged)
            m_episodeWidget->gallery()->setHighlightedItemId(playableItem.id);
        if (scrollToEpisode)
            m_episodeWidget->gallery()->scrollToItemId(playableItem.id);
    }

    qDebug() << "[DetailView] Apply series playable item"
             << "seriesId=" << m_currentItemId << "episodeId=" << playableItem.id << "episodeTag=" << episodeTag
             << "sourceCount=" << playableItem.mediaSources.size();
}

QCoro::Task<void> DetailView::applySeriesPlayableItem(MediaItem playableItem, bool scrollToEpisode)
{
    if (playableItem.id.isEmpty() || m_currentMediaItem.type != "Series")
        co_return;

    QPointer<DetailView> safeThis(this);
    const QString seriesId = m_currentItemId;
    const QString playableItemId = playableItem.id;

    applySeriesPlayableItemToUi(playableItem, scrollToEpisode);
    playableItem = m_currentPlayableItem;
    const bool serverSelection = !m_hasManualSeriesSelection;
    if (serverSelection)
        m_cachedSeriesPlayableItem = playableItem;
    else
        rememberManualEpisode(playableItem);

    const int selectedIndex = preferredSourceIndex(m_core, playableItem);
    const int generation = ++m_playbackInfoGeneration;
    const bool needsPlaybackInfo = selectedIndex < 0 || selectedIndex >= playableItem.mediaSources.size() ||
                                   playableItem.mediaSources[selectedIndex].mediaStreams.isEmpty();
    if (!needsPlaybackInfo || !m_core || !m_core->mediaService())
        co_return;

    try
    {
        PlaybackInfo info = co_await requestVodPlaybackInfo(playableItemId);
        if (!safeThis || safeThis->m_currentItemId != seriesId || safeThis->m_currentMediaItem.type != "Series" ||
            safeThis->m_currentPlayableItem.id != playableItemId || safeThis->m_playbackInfoGeneration != generation)
            co_return;
        if (!info.mediaSources.isEmpty())
        {
            playableItem = safeThis->m_currentPlayableItem;
            playableItem.mediaSources = std::move(info.mediaSources);
            safeThis->applySeriesPlayableItemToUi(playableItem, false);
            if (serverSelection && safeThis->m_cachedSeriesPlayableItem.id == playableItemId)
            {
                safeThis->m_cachedSeriesPlayableItem = playableItem;
                safeThis->persistDetailCacheSnapshot(QStringLiteral("series-playback-info"));
            }
        }
    }
    catch (...)
    {
        qWarning() << "[DetailView] Series playback info unavailable, retaining displayed controls";
    }
}

void DetailView::retainSelectedStreams(MediaItem &item, int index) const
{
    
    const MediaItem &current = item.id == m_currentMediaItem.id ? m_currentMediaItem : m_currentPlayableItem;
    if (item.id != current.id || index < 0 || index >= item.mediaSources.size())
        return;
    auto &selected = item.mediaSources[index];
    if (selected.id.isEmpty() || !selected.mediaStreams.isEmpty())
        return;
    for (const auto &previous : current.mediaSources)
    {
        if (selected.id == previous.id)
        {
            selected.mediaStreams = previous.mediaStreams;
            return;
        }
    }
}

void DetailView::applySourceControls(const MediaItem &item, int sourceIndex)
{
    
    const QString fingerprint = computeSourcesFingerprint(item.mediaSources);
    const bool versionsChanged = fingerprint != m_appliedSourcesFingerprint ||
                                 m_actionWidget->currentSourceIndex() != sourceIndex;
    if (versionsChanged)
    {
        m_actionWidget->setSources(item.mediaSources, sourceIndex);
        m_appliedSourcesFingerprint = fingerprint;
    }

    QList<MediaSourceInfo> selected;
    if (sourceIndex >= 0 && sourceIndex < item.mediaSources.size())
        selected.append(item.mediaSources[sourceIndex]);
    if (selected.isEmpty() || selected.first().mediaStreams.isEmpty())
    {
        if (!m_appliedStreamsFingerprint.isEmpty())
        {
            m_actionWidget->setStreams(MediaSourceInfo{});
            m_appliedStreamsFingerprint.clear();
        }
    }
    else
    {
        applyRememberedStreams(item, selected.first());
    }

    const QString bottomFingerprint = computeBottomInfoFingerprint(item, selected);
    if (bottomFingerprint != m_appliedBottomInfoFingerprint)
    {
        m_bottomInfoWidget->setInfo(item, selected);
        m_appliedBottomInfoFingerprint = bottomFingerprint;
    }
    updateLocalPath();
}

void DetailView::updateLocalPath()
{
    QString mappedPath;
    const QString rules = ConfigStore::instance()->get<QString>(ConfigKeys::ExtPlayerUrlReplace);
    if (!rules.trimmed().isEmpty())
    {

        const bool useEpisode = m_currentMediaItem.type == "Series" && m_currentPlayableItem.type == "Episode";
        const auto &item = useEpisode ? m_currentPlayableItem : m_currentMediaItem;
        const int index = m_actionWidget->currentSourceIndex();
        QStringList candidates;
        if (index >= 0 && index < item.mediaSources.size())
        {
            const auto &source = item.mediaSources.at(index);
            candidates << source.path;
            if (!source.directStreamUrl.isEmpty())
                candidates << source.directStreamUrl.section(u'?', 0, 0).section(u'#', 0, 0);
        }
        candidates << item.path;
        if (useEpisode)
            candidates << m_currentMediaItem.path;
        mappedPath = MediaPathUtils::mappedLocalPath(candidates, rules);
    }

    if (mappedPath != m_mappedLocalPath)
    {
        m_mappedLocalPath = mappedPath;
        ++m_localPathGeneration;
        setLocalPathOpening(false);
        const bool hasLocalPath = !mappedPath.isEmpty();
        qDebug() << "[DetailView] Local path updated" << "mapped=" << hasLocalPath;
        if (m_localPathButton)
        {
            m_localPathButton->setVisible(hasLocalPath);
            m_localPathButton->setToolTip(
                hasLocalPath ? tr("Open Local Path") + QLatin1Char('\n') + QDir::toNativeSeparators(mappedPath)
                             : QString());
        }
        updateMetaRowVisibility();
    }

    if (m_bottomInfoWidget)
    {
        m_bottomInfoWidget->setLocalPath(mappedPath);
        m_bottomInfoWidget->setLocalPathEnabled(!m_openingLocalPath);
    }
}

void DetailView::setLocalPathOpening(bool opening)
{
    m_openingLocalPath = opening;
    if (m_localPathButton)
        m_localPathButton->setEnabled(!opening);
    if (m_bottomInfoWidget)
        m_bottomInfoWidget->setLocalPathEnabled(!opening);
}

void DetailView::openLocalPath(const QString &triggerSource)
{
    if (m_mappedLocalPath.isEmpty() || m_openingLocalPath)
    {
        qDebug() << "[DetailView] Skip open local path"
                 << "source=" << triggerSource << "mapped=" << !m_mappedLocalPath.isEmpty()
                 << "opening=" << m_openingLocalPath;
        return;
    }

    const QString targetPath = m_mappedLocalPath;
    const quint64 generation = ++m_localPathGeneration;
    setLocalPathOpening(true);
    qDebug() << "[DetailView] Checking mapped local path"
             << "source=" << triggerSource << "generation=" << generation;
    QCoro::connect(openLocalPathAsync(targetPath, generation, triggerSource), this, []() {});
}

QCoro::Task<void> DetailView::openLocalPathAsync(QString targetPath, quint64 generation, QString triggerSource)
{
    QPointer<DetailView> safeThis(this);

    auto future = QtConcurrent::run([targetPath]() {
        const QFileInfo info(targetPath);
        return info.isDir() || info.isFile() ? info : QFileInfo{};
    });
    const QFileInfo info = co_await future;
    if (!safeThis || safeThis->m_localPathGeneration != generation)
        co_return;

    safeThis->setLocalPathOpening(false);
    if (!safeThis->isVisible() || safeThis->m_mappedLocalPath != targetPath)
    {
        qDebug() << "[DetailView] Skip opening mapped location after state change"
                 << "source=" << triggerSource << "visible=" << safeThis->isVisible();
        co_return;
    }

    const bool opened = MediaPathUtils::openContainingFolder(info);
    qDebug() << "[DetailView] Open mapped location"
             << "source=" << triggerSource << "isDir=" << info.isDir()
             << "isFile=" << info.isFile() << "opened=" << opened;
    if (!opened)
    {
        ModernToast::showMessage(
            tr("Cannot open the local path. Check the mapping and drive connection."), 3000);
    }
}

void DetailView::applyRememberedStreams(const MediaItem &item,
                                        const MediaSourceInfo &source)
{
    MediaSourceInfo streamMenu;
    streamMenu.id = source.id;
    streamMenu.mediaStreams = source.mediaStreams;
    const QString fingerprint = item.id + QLatin1Char('|') + computeSourcesFingerprint({streamMenu});
    if (fingerprint == m_appliedStreamsFingerprint)
        return;
    m_appliedStreamsFingerprint = fingerprint;
    const PlayerPreferenceUtils::RememberedStreamSelection remembered =
        PlayerPreferenceUtils::validatedRememberedStreamSelection(
            activeServerId(m_core), item.id, source);
    m_actionWidget->setStreams(source, remembered.audioIndex,
                               remembered.subtitleIndex);
}

QCoro::Task<void> DetailView::onVersionChanged(int index)
{
    const bool usePlayableItem = m_currentMediaItem.type == "Series" && !m_currentPlayableItem.id.isEmpty();
    MediaItem actionItem = usePlayableItem ? m_currentPlayableItem : m_currentMediaItem;
    if (index < 0 || index >= actionItem.mediaSources.size())
        co_return;
    const int generation = ++m_playbackInfoGeneration;
    MediaSourceInfo source = actionItem.mediaSources[index];
    QPointer<DetailView> safeThis(this);
    const QString expectedPageId = m_currentItemId;
    const QString actionItemId = actionItem.id;

    MediaSourcePreferenceUtils::rememberMediaSourceId(
        activeServerId(m_core), actionItemId, source.id);

    if (source.mediaStreams.isEmpty())
    {
        
        applySourceControls(actionItem, index);
        try
        {
            PlaybackInfo info = co_await requestVodPlaybackInfo(actionItemId);
            if (!safeThis || safeThis->m_currentItemId != expectedPageId ||
                generation != safeThis->m_playbackInfoGeneration)
                co_return;
            if (!info.mediaSources.isEmpty())
            {
                if (usePlayableItem)
                {
                    if (safeThis->m_currentPlayableItem.id != actionItemId)
                        co_return;
                    safeThis->m_currentPlayableItem.mediaSources = info.mediaSources;
                    actionItem = safeThis->m_currentPlayableItem;
                }
                else
                {
                    safeThis->m_currentMediaItem.mediaSources = info.mediaSources;
                    safeThis->applyTagline(safeThis->m_currentMediaItem);

                    
                    
                    safeThis->m_currentPlayableItem.mediaSources = info.mediaSources;
                    actionItem = safeThis->m_currentMediaItem;
                }

                index = MediaSourcePreferenceUtils::resolvePreferredMediaSourceIndex(
                    actionItem.mediaSources, QString(), source.id);
            }
        }
        catch (...)
        {
            co_return;
        }
    }
    if (!safeThis || generation != safeThis->m_playbackInfoGeneration)
        co_return;
    safeThis->applySourceControls(actionItem, index);
}



QCoro::Task<PlaybackInfo> DetailView::requestVodPlaybackInfo(QString itemId)
{
    if (itemId == m_pendingPlaybackItemId && m_pendingPlaybackInfo) {
        auto pending = m_pendingPlaybackInfo->future();
        qDebug() << "[DetailView] Joining pending VOD playback info";
        co_return co_await pending;
    }

    auto promise = QSharedPointer<QPromise<PlaybackInfo>>::create();
    promise->start();
    m_pendingPlaybackItemId = itemId;
    m_pendingPlaybackInfo = promise;
    QPointer<DetailView> guard(this);
    const auto finish = qScopeGuard([guard, promise]() {
        if (guard && guard->m_pendingPlaybackInfo == promise)
            guard->m_pendingPlaybackInfo.clear();
        promise->finish();
    });
    try {
        auto info = co_await m_core->mediaService()->getPlaybackInfo(itemId);
        promise->addResult(info);
        co_return info;
    } catch (...) {
        promise->setException(std::current_exception());
        throw;
    }
}

QCoro::Task<void> DetailView::executePlay(MediaItem targetItem, long long startTicks)
{
    if (targetItem.type == QLatin1String("MusicAlbum") || targetItem.type == QLatin1String("Audio")) {
        BaseView::handlePlayRequested(targetItem);
        co_return;
    }
    if (targetItem.id.isEmpty())
        co_return;
    QElapsedTimer elapsed;
    elapsed.start();
    QPointer<DetailView> guard(this);
    QPointer<MediaService> service(m_core->mediaService());
    const auto load = m_loadGeneration;
    const quint64 intent = PlaybackManager::instance()->beginVideoIntent();
    const auto cancelIntent = qScopeGuard([intent]() { PlaybackManager::instance()->cancelVideoIntent(intent); });
    try
    {
        MediaItem actualItem = targetItem;
        const bool live = actualItem.type == QLatin1String("TvChannel");
        if (!live && actualItem.mediaSources.isEmpty())
            PlaybackManager::instance()->applyCachedSource(actualItem);
        const bool needsLookup = live || actualItem.mediaSources.isEmpty();
        if (needsLookup)
        {
            PlaybackInfo info;
            if (live)
                info = co_await service->getPlaybackInfo(actualItem.id, true);
            else
                info = co_await requestVodPlaybackInfo(actualItem.id);
            if (!guard || !service || guard->m_loadGeneration != load ||
                !PlaybackManager::instance()->isCurrentVideoIntent(intent)) {
                if (service) co_await service->discardPlaybackSources(info.mediaSources);
                co_return;
            }
            actualItem.mediaSources = info.mediaSources;
        }
        if (!guard || !PlaybackManager::instance()->isCurrentVideoIntent(intent) || actualItem.mediaSources.isEmpty())
            co_return;

        int sourceIdx = 0;
        int selectedAudioIdx = -1;
        int selectedSubIdx = -1;
        const bool useUiSelection = isCurrentActionItem(actualItem.id);

        if (useUiSelection)
        {
            
            sourceIdx = m_actionWidget->currentSourceIndex();
            selectedAudioIdx = m_actionWidget->currentAudioIndex();
            selectedSubIdx = m_actionWidget->currentSubtitleIndex();
        }
        else
        {
            sourceIdx = MediaSourcePreferenceUtils::resolvePreferredMediaSourceIndex(
                actualItem.mediaSources,
                ConfigStore::instance()->get<QString>(ConfigKeys::PlayerPreferredVersion).trimmed(),
                MediaSourcePreferenceUtils::rememberedMediaSourceId(
                    activeServerId(m_core), actualItem.id));
        }

        if (sourceIdx < 0 || sourceIdx >= actualItem.mediaSources.size())
            sourceIdx = 0;
        MediaSourceInfo modifiedSource = actualItem.mediaSources[sourceIdx];

        if (useUiSelection)
        {
            
            
            
            for (auto &stream : modifiedSource.mediaStreams)
            {
                if (stream.type == "Audio" && selectedAudioIdx >= 0)
                    stream.isDefault = (stream.index == selectedAudioIdx);
                else if (stream.type == "Subtitle" && selectedSubIdx >= 0)
                    stream.isDefault = (stream.index == selectedSubIdx);
            }
        }
        else
        {
            PlayerPreferenceUtils::applyRememberedOrPreferredStreamRules(
                modifiedSource, activeServerId(m_core), actualItem.id,
                ConfigStore::instance()->get<QString>(ConfigKeys::PlayerAudioLang, "auto"),
                ConfigStore::instance()->get<QString>(ConfigKeys::PlayerSubLang, "auto"));
        }

        if (actualItem.type == QLatin1String("TvChannel")) startTicks = 0;
        QString streamUrl = m_core->mediaService()->getStreamUrl(actualItem.id, modifiedSource);

        const QString playTitle = MediaItemUtils::playbackTitle(actualItem, m_currentMediaItem.name);

        
        qDebug() << "[DetailView] Playback resolved | lookup:" << needsLookup
                 << "| elapsedMs:" << elapsed.elapsed();
        const PlayerLaunchContext context{actualItem, modifiedSource};
        PlaybackManager::instance()->startInternalPlayback(actualItem.id, playTitle, streamUrl, startTicks,
                                                           QVariant::fromValue(context));
    }
    catch (...)
    {
        qWarning() << "[DetailView] Playback resolution failed | elapsedMs:" << elapsed.elapsed();
    }
}

QCoro::Task<void> DetailView::executePlaySeason(MediaItem seasonItem)
{
    if (seasonItem.id.isEmpty() || m_currentItemId.isEmpty() || !m_core || !m_core->mediaService())
        co_return;

    QPointer<DetailView> safeThis(this);
    const QString seriesId = m_currentItemId;
    const QString seasonId = seasonItem.id;
    const quint64 selection = m_manualSelectionGeneration;

    try
    {
        QList<MediaItem> episodes = co_await m_core->mediaService()->getEpisodes(seriesId, seasonId);
        if (!safeThis || safeThis->m_manualSelectionGeneration != selection)
            co_return;

        MediaItem targetEpisode = resolveSeasonPlaybackEpisode(episodes);
        if (targetEpisode.id.isEmpty())
            co_return;

        qDebug() << "[DetailView] Play season"
                 << "seriesId=" << seriesId << "seasonId=" << seasonId << "episodeId=" << targetEpisode.id
                 << "episodeTag=" << formatEpisodeTag(targetEpisode) << "episodeCount=" << episodes.size()
                 << "startTicks=" << targetEpisode.userData.playbackPositionTicks;

        co_await safeThis->applySeriesPlayableItem(targetEpisode, false);
        if (!safeThis || safeThis->m_manualSelectionGeneration != selection ||
            safeThis->m_currentPlayableItem.id != targetEpisode.id)
            co_return;

        const MediaItem playbackItem = safeThis->m_currentPlayableItem;
        co_await safeThis->executePlay(playbackItem, playbackItem.userData.playbackPositionTicks);
    }
    catch (...)
    {
    }
}

QCoro::Task<void> DetailView::executeExternalPlay(MediaItem targetItem, QString playerPath)
{
    if (targetItem.type == QLatin1String("MusicAlbum") || targetItem.type == QLatin1String("Audio")) {
        BaseView::handlePlayRequested(targetItem);
        co_return;
    }
    if (targetItem.id.isEmpty() || playerPath.isEmpty())
        co_return;
    QPointer<DetailView> guard(this);
    QPointer<MediaService> service(m_core->mediaService());
    const quint64 intent = PlaybackManager::instance()->beginVideoIntent();
    const auto cancelIntent = qScopeGuard([intent]() { PlaybackManager::instance()->cancelVideoIntent(intent); });
    try
    {
        MediaItem actualItem = targetItem;
        if (actualItem.mediaSources.isEmpty() || actualItem.type == QLatin1String("TvChannel"))
        {
            PlaybackInfo info = co_await m_core->mediaService()->getPlaybackInfo(actualItem.id, actualItem.type == QLatin1String("TvChannel"));
            if (!guard || !PlaybackManager::instance()->isCurrentVideoIntent(intent)) {
                if (service) co_await service->discardPlaybackSources(info.mediaSources);
                co_return;
            }
            actualItem.mediaSources = info.mediaSources;
        }
        if (!guard || !PlaybackManager::instance()->isCurrentVideoIntent(intent) || actualItem.mediaSources.isEmpty())
            co_return;

        
        int sourceIdx = 0;
        const bool useUiSelection = isCurrentActionItem(actualItem.id);
        if (useUiSelection)
        {
            sourceIdx = m_actionWidget->currentSourceIndex();
        }
        else
        {
            sourceIdx = preferredSourceIndex(m_core, actualItem);
        }
        if (sourceIdx < 0 || sourceIdx >= actualItem.mediaSources.size())
            sourceIdx = 0;
        MediaSourceInfo modifiedSource = actualItem.mediaSources[sourceIdx];

        if (useUiSelection)
        {
            int selectedAudioIdx = m_actionWidget->currentAudioIndex();
            int selectedSubIdx = m_actionWidget->currentSubtitleIndex();
            for (auto &stream : modifiedSource.mediaStreams)
            {
                if (stream.type == "Audio" && selectedAudioIdx >= 0)
                    stream.isDefault = (stream.index == selectedAudioIdx);
                else if (stream.type == "Subtitle" && selectedSubIdx >= 0)
                    stream.isDefault = (stream.index == selectedSubIdx);
            }
        }
        else
        {
            PlayerPreferenceUtils::applyRememberedOrPreferredStreamRules(
                modifiedSource, activeServerId(m_core), actualItem.id,
                ConfigStore::instance()->get<QString>(ConfigKeys::PlayerAudioLang, "auto"),
                ConfigStore::instance()->get<QString>(ConfigKeys::PlayerSubLang, "auto"));
        }

        QString streamUrl = m_core->mediaService()->getStreamUrl(actualItem.id, modifiedSource);

        const QString playTitle = MediaItemUtils::playbackTitle(actualItem, m_currentMediaItem.name);

        long long startTicks = actualItem.type == QLatin1String("TvChannel") ? 0 : actualItem.userData.playbackPositionTicks;
        PlaybackManager::instance()->startExternalPlayback(playerPath, actualItem.id, playTitle, streamUrl, startTicks,
                                                           QVariant::fromValue(modifiedSource));
    }
    catch (...)
    {
    }
}

void DetailView::updateBackdrop()
{
    if (m_contentWidget)
        static_cast<DetailContentWidget *>(m_contentWidget)->setBackdrop(m_currentBackdropPix);
}

void DetailView::updateTagLayoutHeight()
{
    if (!m_tagsWidget || !m_tagsLayout)
        return;

    const int width = m_tagsWidget->contentsRect().width();
    if (width <= 0)
        return;
    const int height = m_tagsLayout->heightForWidth(width);
    if (m_tagsWidget->minimumHeight() != height)
        m_tagsWidget->setMinimumHeight(height);
}

void DetailView::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    updateEpisodeJumpControl(m_currentSeasonEpisodes.size());
}

bool DetailView::eventFilter(QObject *obj, QEvent *event)
{
    if (event->type() == QEvent::Resize)
    {
        const auto *resize = static_cast<QResizeEvent *>(event);
        if (obj == m_infoLayout->parentWidget() && resize->oldSize().isValid() &&
            resize->oldSize().width() == resize->size().width() && isVisible())
        {
            qDebug() << "[DetailView] Header height changed" << "before=" << resize->oldSize().height()
                     << "after=" << resize->size().height() << "width=" << resize->size().width()
                     << "waitingForDetail=" << !m_pendingDeferredFetchId.isEmpty();
        }
        if (resize->size().width() != resize->oldSize().width())
        {
            if (obj == m_overviewLabel)
                updateOverviewElidedText();
            else if (obj == m_tagsWidget)
                updateTagLayoutHeight();
        }
    }
    if (obj == m_overviewLabel && event->type() == QEvent::FontChange)
    {
        m_lastOverviewWidth = -1;
        updateOverviewElidedText();
    }

    if (obj == m_contentWidget && event->type() == QEvent::LayoutRequest)
        updateSectionSpacing();

    if (m_mainScrollArea && obj == m_mainScrollArea->viewport() && event->type() == QEvent::Resize)
    {
        QResizeEvent *re = static_cast<QResizeEvent *>(event);
        int newWidth = re->size().width();
        if (m_contentWidget && newWidth > 100 && m_contentWidget->maximumWidth() != newWidth)
        {
            m_contentWidget->setMaximumWidth(newWidth);
            QTimer::singleShot(0, this,
                               [this]()
                               {
                                   updateEpisodeJumpControl(m_currentSeasonEpisodes.size());
                               });
        }
    }
    if (m_episodeWidget && m_episodeWidget->gallery() && obj == m_episodeWidget->gallery()->listView()->viewport() &&
        event->type() == QEvent::Resize)
    {
        QTimer::singleShot(0, this, [this]() { updateEpisodeJumpControl(m_currentSeasonEpisodes.size()); });
    }
    if (event->type() == QEvent::Wheel)
    {
        bool isHorizontalViewport = obj->parent() && obj->parent()->property("isHorizontalListView").toBool();
        bool isMainViewport = (m_mainScrollArea && obj == m_mainScrollArea->viewport());
        if (isHorizontalViewport || isMainViewport)
        {
            QWheelEvent *we = static_cast<QWheelEvent *>(event);
            if (m_vScrollController)
            {
                m_vScrollController->scrollByWheelEvent(we, Qt::Vertical);
            }
            return true;
        }
    }
    return QWidget::eventFilter(obj, event);
}

void DetailView::prepareForStackLeave()
{


    ++m_loadGeneration;
    ++m_manualSelectionGeneration;
    ++m_playbackInfoGeneration;
    ++m_localPathGeneration;
    setLocalPathOpening(false);
    m_pendingPlaybackInfo.clear();
}

void DetailView::showEvent(QShowEvent *event)
{
    BaseView::showEvent(event);

    
    
    if (m_skipNextSilentRefresh)
    {
        m_skipNextSilentRefresh = false;
        return;
    }

    
    requestSilentRefresh();
}

void DetailView::clearLayout(QLayout *layout)
{
    if (!layout)
        return;
    QLayoutItem *child;
    while ((child = layout->takeAt(0)) != nullptr)
    {
        if (child->widget())
        {
            child->widget()->hide();
            child->widget()->setParent(nullptr);
            child->widget()->deleteLater();
        }
        else if (child->layout())
        {
            clearLayout(child->layout());
        }
        delete child;
    }
}

QString DetailView::formatRunTime(long long ticks)
{
    long long totalSeconds = ticks / 10000000;
    long long hours = totalSeconds / 3600;
    long long minutes = (totalSeconds % 3600) / 60;
    if (hours > 0)
        return QString(tr("%1 hr %2 min")).arg(hours).arg(minutes);
    return QString(tr("%1 min")).arg(minutes);
}

bool DetailView::shouldShowDisplayNumber(const MediaItem &item) const
{
    if (item.type.compare("Movie", Qt::CaseInsensitive) != 0)
    {
        return false;
    }

    static const QList<QRegularExpression> adultMarkers = {
        QRegularExpression(R"((^|[^0-9])18\+?([^0-9]|$))", QRegularExpression::CaseInsensitiveOption),
        QRegularExpression(R"(\b(?:R[-\s]?18\+?|NC[-\s]?17|JAV|AV)\b)", QRegularExpression::CaseInsensitiveOption),
        QRegularExpression(QStringLiteral("(成人|无码|有码|無碼|有碼)"))};

    const auto containsAdultMarker = [](const QString &value) -> bool
    {
        const QString trimmedValue = value.trimmed();
        if (trimmedValue.isEmpty())
        {
            return false;
        }

        for (const QRegularExpression &pattern : adultMarkers)
        {
            if (pattern.match(trimmedValue).hasMatch())
            {
                return true;
            }
        }

        return false;
    };

    if (containsAdultMarker(item.officialRating))
    {
        return true;
    }

    for (const QString &genre : item.genres)
    {
        if (containsAdultMarker(genre))
        {
            return true;
        }
    }

    for (const QString &tag : item.tags)
    {
        if (containsAdultMarker(tag))
        {
            return true;
        }
    }

    return false;
}

bool DetailView::isCurrentActionItem(const QString &itemId) const
{
    if (itemId.isEmpty())
        return false;
    if (itemId == m_currentMediaItem.id)
        return true;
    return m_currentMediaItem.type == "Series" && itemId == m_currentPlayableItem.id;
}

QStringList DetailView::buildNumberCandidates(const MediaItem &item) const
{
    QStringList candidates;
    const auto appendCandidate = [&candidates](const QString &value)
    {
        const QString trimmedValue = value.trimmed();
        if (!trimmedValue.isEmpty() && !candidates.contains(trimmedValue))
        {
            candidates.append(trimmedValue);
        }
    };

    for (const MediaSourceInfo &source : item.mediaSources)
    {
        appendCandidate(source.path);
    }

    appendCandidate(item.path);
    appendCandidate(item.name);
    appendCandidate(item.originalTitle);
    appendCandidate(item.sortName);

    for (const QString &tagline : item.taglines)
    {
        appendCandidate(tagline);
    }

    for (const QString &tag : item.tags)
    {
        appendCandidate(tag);
    }

    return candidates;
}

QString DetailView::extractDisplayNumber(const MediaItem &item) const
{
    static const NumberExtractor extractor(true);
    const QStringList candidates = buildNumberCandidates(item);
    const QString displayNumber = extractor.extractBestNumber(candidates);

    qDebug() << "[DetailView] adult number extraction itemId=" << item.id << "officialRating=" << item.officialRating
             << "candidateCount=" << candidates.size() << "selected=" << displayNumber;

    return displayNumber;
}

void DetailView::updateDisplayNumber(const QString &number)
{
    if (!m_numberButton || !m_metaRowWidget)
    {
        return;
    }

    const QString trimmedNumber = number.trimmed();
    const bool hasNumber = !trimmedNumber.isEmpty();
    m_numberButton->setVisible(hasNumber);
    if (m_numberButton->text() != trimmedNumber)
    {
        m_numberButton->setText(trimmedNumber);
        m_numberButton->setToolTip(hasNumber ? tr("Click to copy number") : QString());
    }
    updateMetaRowVisibility();
}

void DetailView::copyDisplayedNumber()
{
    if (!m_numberButton)
    {
        return;
    }

    const QString displayNumber = m_numberButton->text().trimmed();
    if (displayNumber.isEmpty())
    {
        return;
    }

    if (QClipboard *clipboard = QGuiApplication::clipboard())
    {
        clipboard->setText(displayNumber);
    }

    qDebug() << "[DetailView] copied display number" << displayNumber << "for itemId" << m_currentItemId;
    ModernToast::showMessage(tr("Number copied: %1").arg(displayNumber), 2000);
}

void DetailView::markManualSeriesSelection(const QString &reason)
{
    if (m_currentMediaItem.type != "Series")
        return;

    if (!m_hasManualSeriesSelection)
    {
        qDebug() << "[DetailView] Manual series selection locked server auto-sync"
                 << "seriesId=" << m_currentItemId << "reason=" << reason;
    }
    m_hasManualSeriesSelection = true;
    ++m_manualSelectionGeneration;
}

void DetailView::rememberManualEpisode(const MediaItem &episode)
{
    m_manualSelectedEpisodeId = episode.id;
    if (episode.parentIndexNumber < 0)
        return;
    for (int i = 0; i < m_seriesSeasons.size(); ++i)
    {
        if (m_seriesSeasons.at(i).indexNumber == episode.parentIndexNumber)
        {
            m_manualSelectedSeasonIndex = i;
            m_manualSelectedSeasonId = m_seriesSeasons.at(i).id;
            break;
        }
    }
}

void DetailView::refreshManualEpisodeProgress()
{
    if (m_manualSelectedEpisodeId.isEmpty() || m_currentPlayableItem.id != m_manualSelectedEpisodeId)
        return;


    for (const MediaItem &episode : std::as_const(m_currentSeasonEpisodes))
    {
        if (episode.id != m_manualSelectedEpisodeId)
            continue;
        const auto &current = m_currentPlayableItem.userData;
        const auto &latest = episode.userData;
        if (current.playbackPositionTicks != latest.playbackPositionTicks ||
            current.playedPercentage != latest.playedPercentage || current.played != latest.played)
        {
            MediaItem updated = m_currentPlayableItem;
            updated.userData = latest;
            applySeriesPlayableItemToUi(std::move(updated));
            qDebug() << "[DetailView] Refreshed manual episode progress" << "played=" << latest.played;
        }
        return;
    }
}

void DetailView::updateOverviewElidedText()
{
    if (m_cleanOverviewText.isEmpty() || !m_overviewLabel)
        return;

    
    const int labelWidth = m_overviewLabel->contentsRect().width();
    if (labelWidth <= 10 || labelWidth == m_lastOverviewWidth)
        return;
    m_lastOverviewWidth = labelWidth;
    QFontMetrics fm(m_overviewLabel->font());
    int maxHeight = fm.lineSpacing() * 5 + 10;
    QTextDocument doc;
    doc.setDefaultFont(m_overviewLabel->font());
    doc.setTextWidth(labelWidth);

    QString fullHtml = m_cleanOverviewText.toHtmlEscaped();
    fullHtml.replace("\n", "<br>");
    doc.setHtml(fullHtml);

    if (doc.size().height() <= maxHeight)
    {
        if (m_overviewLabel->text() != fullHtml)
            m_overviewLabel->setText(fullHtml);
        return;
    }

    int low = 0, high = m_cleanOverviewText.length(), best = 0;
    QString moreLink = tr("... <a href='more' style='color:#3B82F6; "
                          "text-decoration:none; font-weight:bold;'>More</a>");
    while (low <= high)
    {
        int mid = low + (high - low) / 2;
        QString testHtml = m_cleanOverviewText.left(mid).toHtmlEscaped();
        testHtml.replace("\n", "<br>");
        doc.setHtml(testHtml + moreLink);
        if (doc.size().height() <= maxHeight)
        {
            best = mid;
            low = mid + 1;
        }
        else
        {
            high = mid - 1;
        }
    }

    QString finalHtml = m_cleanOverviewText.left(best).toHtmlEscaped();
    finalHtml.replace("\n", "<br>");
    const QString overviewHtml = finalHtml + moreLink;
    if (m_overviewLabel->text() != overviewHtml)
        m_overviewLabel->setText(overviewHtml);
}

void DetailView::updateUi(MediaItem item, bool isSilentRefresh)
{
    if (item.owningLibraryId.isEmpty()) item.owningLibraryId = m_owningLibraryId;
    const bool sameItem = item.id == m_currentMediaItem.id && !item.id.isEmpty();
    const bool missingSources = item.mediaSources.isEmpty();
    
    if (sameItem && !isSilentRefresh)
        item = withSeedContext(std::move(item), m_currentMediaItem);
    const bool seriesEpisode = item.type == "Series" && m_currentPlayableItem.type == "Episode" &&
                               !m_currentPlayableItem.id.isEmpty();
    const bool seriesPathChanged = seriesEpisode && item.path != m_currentMediaItem.path;
    const bool canFetchStreams = item.type != "Series" &&
        (item.mediaType == "Video" || item.mediaType == "Audio" || item.type == "Movie" || item.type == "Episode");
    if (sameItem && canFetchStreams && missingSources)
        item.mediaSources = m_currentMediaItem.mediaSources;

    const int sourceIndex = seriesEpisode ? -1 : preferredSourceIndex(m_core, item);
    const bool hasSelection = sourceIndex >= 0 && sourceIndex < item.mediaSources.size();
    const bool needsPlaybackInfo = canFetchStreams &&
        (missingSources || !hasSelection || item.mediaSources[sourceIndex].mediaStreams.isEmpty());
    if (needsPlaybackInfo && !missingSources)
        retainSelectedStreams(item, sourceIndex);

    if (!seriesEpisode)
        ++m_playbackInfoGeneration;
    const bool modeChanged = !sameItem || item.type != m_currentMediaItem.type;
    const bool progressChanged = modeChanged || item.runTimeTicks != m_currentMediaItem.runTimeTicks ||
        item.userData.playedPercentage != m_currentMediaItem.userData.playedPercentage ||
        item.userData.playbackPositionTicks != m_currentMediaItem.userData.playbackPositionTicks;
    m_currentMediaItem = item;
    QCoro::connect(resolveArtworkContext(item), this, []() {});
    m_musicTracks->setVisible(item.type == QLatin1String("MusicAlbum"));
    if (item.type == QLatin1String("MusicAlbum")) m_musicTracks->loadAlbum(item.id);
    const QString metaEpisodeTag = seriesEpisode ? formatEpisodeTag(m_currentPlayableItem) : formatEpisodeTag(item);
    applyHeader(item, metaEpisodeTag);

    if (item.type == "Series")
    {
        if (modeChanged && !isSilentRefresh && !seriesEpisode)
            m_actionWidget->setSeriesLoadingMode();
    }
    else
    {
        
        
        m_currentPlayableItem = item;
        if (progressChanged)
            m_actionWidget->setupNormalMode(item);
    }

    m_actionWidget->refreshExtPlayerButton();
    m_isFavorite = item.isFavorite();
    m_actionWidget->setFavoriteState(m_isFavorite);
    m_actionWidget->setPlayedState(seriesEpisode ? m_currentPlayableItem.userData.played : item.userData.played);

    loadImages(item, true);
    if (seriesEpisode)
    {
        applySeriesPlayableItemToUi(m_currentPlayableItem);
        if (seriesPathChanged)
            updateLocalPath();
        return;
    }

    applySourceControls(item, sourceIndex);
    if (needsPlaybackInfo)
    {
        qDebug() << "[DetailView] Complete selected source" << "version=" << sourceIndex
                 << "retainedStreams=" << (hasSelection && !item.mediaSources[sourceIndex].mediaStreams.isEmpty());
        QCoro::connect(fetchAndApplyPlaybackInfo(item.id), this, []() {});
    }
}





QCoro::Task<void> DetailView::fetchAndApplyPlaybackInfo(QString itemId)
{
    const int generation = m_playbackInfoGeneration;
    QPointer<DetailView> safeThis(this);
    QPointer<MediaService> mediaService(
        m_core ? m_core->mediaService() : nullptr);
    try
    {
        if (!mediaService)
            co_return;
        PlaybackInfo info = co_await requestVodPlaybackInfo(itemId);
        if (!safeThis || safeThis->m_currentItemId != itemId ||
            safeThis->m_playbackInfoGeneration != generation || info.mediaSources.isEmpty())
            co_return;
        MediaItem updated = safeThis->m_currentMediaItem;
        updated.mediaSources = std::move(info.mediaSources);
        const int idx = preferredSourceIndex(safeThis->m_core, updated);
        if (idx < 0 || idx >= updated.mediaSources.size())
            co_return;
        safeThis->retainSelectedStreams(updated, idx);
        safeThis->m_currentMediaItem = updated;
        safeThis->applyTagline(updated);

        const QString refreshedNumber = safeThis->shouldShowDisplayNumber(safeThis->m_currentMediaItem)
                                            ? safeThis->extractDisplayNumber(safeThis->m_currentMediaItem)
                                            : QString();
        safeThis->updateDisplayNumber(refreshedNumber);

        
        if (safeThis->m_currentMediaItem.type != "Series")
        {
            safeThis->m_currentPlayableItem.mediaSources = updated.mediaSources;
        }

        safeThis->applySourceControls(updated, idx);
    }
    catch (...)
    {
        qWarning() << "[DetailView] Playback info unavailable, keeping displayed controls";
    }
}

void DetailView::onOverviewMoreClicked(const QString &link)
{
    if (link == "more")
    {
        OverviewDialog dialog(this);
        dialog.setMediaItem(m_currentMediaItem, m_currentPosterPix);
        dialog.exec();
    }
}

void DetailView::requestSilentRefresh()
{
    if (m_currentItemId.isEmpty() || !m_core || !m_core->mediaService())
        return;
    m_silentRefreshPending = true;
    if (m_silentRefreshRunning || !m_pendingDeferredFetchId.isEmpty())
        return;


    m_silentRefreshRunning = true;
    QTimer::singleShot(0, this, [this, load = m_loadGeneration]() {
        if (load != m_loadGeneration)
            return;
        if (!m_silentRefreshPending || !m_pendingDeferredFetchId.isEmpty())
        {
            m_silentRefreshRunning = false;
            return;
        }
        m_silentRefreshPending = false;
        QCoro::connect(executeSilentRefresh(QPointer<DetailView>(this), m_core, m_currentItemId), this,
                       [this, load]() {
                           if (load != m_loadGeneration)
                               return;
                           m_silentRefreshRunning = false;
                           if (m_silentRefreshPending)
                               requestSilentRefresh();
                       });
    });
}

QCoro::Task<void> DetailView::executeSilentRefresh(QPointer<DetailView> safeThis, QPointer<QEmbyCore> core,
                                                  QString itemId)
{
    if (!safeThis || !core || !core->mediaService())
        co_return;
    const quint64 generation = ++safeThis->m_detailRequestGeneration;
    const auto isCurrent = [safeThis, generation, itemId]() {
        return safeThis && safeThis->m_detailRequestGeneration == generation &&
               safeThis->m_currentItemId == itemId;
    };
    try
    {
        MediaItem item = co_await core->mediaService()->getItemDetail(itemId);
        if (!isCurrent() || !core || item.id != itemId)
            co_return;
        if (safeThis->m_detailLoadFailed)
        {

            safeThis->m_detailLoadFailed = false;
            safeThis->executeDeferredUpdate(std::move(item));
            co_return;
        }

        safeThis->updateUi(item, true);
        if (item.type == "Series")
        {
            co_await safeThis->refreshSeriesSections(itemId);
            if (!isCurrent())
                co_return;
        }
        safeThis->applyCastSection(safeThis->m_currentMediaItem);
        safeThis->persistDetailCacheSnapshot(QStringLiteral("silent-refresh"));
    }
    catch (...)
    {
        qWarning() << "[DetailView] Silent refresh failed, retaining displayed detail";
    }
}

QCoro::Task<void> DetailView::resolveArtworkContext(MediaItem item)
{
    QPointer<DetailView> guard(this);
    const QString target = item.id;
    const QString id = co_await LibraryArtworkManager::instance()->resolveLibrary(item);
    if (!guard || guard->m_currentItemId != target) co_return;
    guard->m_owningLibraryId = id;
    guard->m_currentMediaItem.owningLibraryId = id;
    guard->setProperty("owningLibraryId", id);
    guard->applyPosterPresentation();
}

void DetailView::applyPosterPresentation()
{
    if (m_currentPosterPix.isNull()) return;
    const bool album = m_currentMediaItem.type == QLatin1String("MusicAlbum");
    const bool landscapeLayout = LibraryArtworkManager::instance()->landscape(m_owningLibraryId);
    
    
    const bool horizontal = !album && landscapeLayout &&
        m_currentPosterPix.width() > m_currentPosterPix.height();
    const QSize size = album ? QSize(250, 250) : horizontal ? QSize(400, 260) : QSize(250, 375);
    if (m_presentedPosterKey == m_currentPosterPix.cacheKey() && m_posterLabel->size() == size)
        return;
    if (m_posterLabel->size() != size) {
        qDebug() << "[DetailView] Poster presentation changed"
                 << "| itemId=" << m_currentItemId << "| libraryId=" << m_owningLibraryId
                 << "| landscapeLayout=" << landscapeLayout
                 << "| sourceSize=" << m_currentPosterPix.size() << "| frameSize=" << size;
        m_posterLabel->setFixedSize(size);
    }
    m_posterLabel->setPixmap(horizontal || album
        ? ImageUtils::containRoundedPixmap(m_currentPosterPix, size, 12, true)
        : ImageUtils::coverRoundedPixmap(m_currentPosterPix, size, 12));
    m_presentedPosterKey = m_currentPosterPix.cacheKey();
}

void DetailView::loadImages(const MediaItem &item, bool allowPrimaryBackdropFallback)
{
    if (!m_core || m_currentItemId != item.id)
        return;
    const bool adaptive = ConfigStore::instance()->get<bool>(ConfigKeys::AdaptiveImages, true);

    QString posterType = QStringLiteral("Primary");
    QString posterTag = item.images.primaryTag;
    QString posterId = item.id;
    if (posterTag.isEmpty() && adaptive)
    {
        auto best = item.images.bestPoster();
        posterTag = best.first;
        posterType = best.second;
        if (item.images.isParentTag(posterTag))
        {
            posterId = item.images.parentImageItemId.isEmpty() ? item.seriesId : item.images.parentImageItemId;
        }
    }
    const int posterMaxWidth = posterType == QStringLiteral("Primary") ? 400 : 800;

    QString backdropType = QStringLiteral("Backdrop");
    QString backdropTag = item.images.backdropTag;
    QString backdropId = item.id;
    if (backdropTag.isEmpty() && adaptive)
    {
        if (allowPrimaryBackdropFallback)
        {
            auto best = item.images.bestBackdrop();
            backdropTag = best.first;
            backdropType = best.second;
        }
        else
        {
            if (!item.images.thumbTag.isEmpty())
            {
                backdropTag = item.images.thumbTag;
                backdropType = QStringLiteral("Thumb");
            }
            else if (!item.images.parentBackdropTag.isEmpty())
            {
                backdropTag = item.images.parentBackdropTag;
                backdropType = QStringLiteral("Backdrop");
            }
            else if (!item.images.parentThumbTag.isEmpty())
            {
                backdropTag = item.images.parentThumbTag;
                backdropType = QStringLiteral("Thumb");
            }
        }
        if (item.images.isParentTag(backdropTag))
        {
            backdropId = item.images.parentImageItemId.isEmpty() ? item.seriesId : item.images.parentImageItemId;
        }
    }

    
    QCoro::connect(loadHeaderImage(HeaderImage::Poster, posterId, posterType, posterTag, posterMaxWidth),
                   this, []() {});
    QCoro::connect(loadHeaderImage(HeaderImage::Backdrop, backdropId, backdropType, backdropTag, 1920),
                   this, []() {});
    QCoro::connect(loadHeaderImage(HeaderImage::Logo, item.id, QStringLiteral("Logo"), item.images.logoTag, 400),
                   this, []() {});
}

QCoro::Task<void> DetailView::loadHeaderImage(HeaderImage role, QString imageId, QString type,
                                             QString tag, int maxWidth)
{
    if (tag.isEmpty() || imageId.isEmpty())
    {
        m_headerImages.remove(role);
        co_return;
    }

    const QStringList key{imageId, type, tag, QString::number(maxWidth)};
    if (m_headerImages.value(role).key == key)
        co_return;

    const quint64 generation = ++m_headerImageGeneration;
    m_headerImages.insert(role, HeaderImageState{key, generation});
    QPointer<DetailView> safeThis(this);
    QPointer<MediaService> service(m_core->mediaService());
    const auto isCurrent = [safeThis, role, generation]()
    {
        return safeThis && safeThis->m_headerImages.value(role).generation == generation;
    };
    const QString cacheServerId = m_detailCacheServerId;
    const QString cacheUserId = m_detailCacheUserId;
    const QString ownerId = m_currentItemId;
    const QString cacheRole = role == HeaderImage::Poster ? QStringLiteral("poster-source-v2")
                            : role == HeaderImage::Backdrop ? QStringLiteral("backdrop")
                                                            : QStringLiteral("logo");
    try
    {
        auto cacheFuture = QtConcurrent::run(
            [cacheServerId, cacheUserId, ownerId, cacheRole, imageId, type, tag, maxWidth]()
            {
                return DetailCacheUtils::loadImage(cacheServerId, cacheUserId, ownerId, cacheRole,
                                                   imageId, type, tag, maxWidth);
            });
        const auto cached = co_await cacheFuture;
        if (!isCurrent())
            co_return;

        QPixmap pix = cached ? QPixmap::fromImage(*cached) : QPixmap();
        const bool cacheHit = !pix.isNull();
        if (!cacheHit && service)
        {
            pix = co_await service->fetchImage(imageId, type, tag, maxWidth);
            if (!isCurrent())
                co_return;

            if (!pix.isNull() && role == HeaderImage::Logo)
            {
                auto scaleFuture = QtConcurrent::run([src = pix.toImage()]()
                {
                    return src.scaled(250, 100, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                });
                const QImage scaled = co_await scaleFuture;
                if (!isCurrent())
                    co_return;
                pix = QPixmap::fromImage(scaled);
            }
            if (!pix.isNull())
                saveDetailImageAsync(cacheServerId, cacheUserId, ownerId, cacheRole, imageId,
                                     type, tag, maxWidth, pix.toImage());
        }

        if (!pix.isNull())
        {
            qDebug() << "[DetailView] Header image ready" << "role=" << cacheRole
                     << "type=" << type << "detailCacheHit=" << cacheHit << "size=" << pix.size();
            switch (role)
            {
            case HeaderImage::Poster:
                safeThis->m_currentPosterPix = pix;
                LibraryArtworkManager::instance()->observeImage(safeThis->m_currentMediaItem, type, tag, pix.size());
                safeThis->applyPosterPresentation();
                break;
            case HeaderImage::Backdrop:
                safeThis->m_currentBackdropPix = pix;
                safeThis->updateBackdrop();
                break;
            case HeaderImage::Logo:
                safeThis->m_logoLabel->setPixmap(pix);
                safeThis->m_logoLabel->show();
                break;
            }
            co_return;
        }
    }
    catch (...)
    {

    }
    if (isCurrent())
    {
        safeThis->m_headerImages.remove(role);
        qWarning() << "[DetailView] Header image unavailable, retry on refresh"
                   << "role=" << cacheRole << "type=" << type;
    }
}

void DetailView::onMediaItemRemoved(const QString &itemId)
{
    if (itemId == m_currentItemId)
        Q_EMIT navigateBack();
}

void DetailView::onMediaItemUpdated(const MediaItem &item)
{
    
    if (m_currentItemId == item.id && m_core && !m_skipSilentRefresh)
    {
        requestSilentRefresh();
    }

    
    if (item.type == "Season" && !item.id.isEmpty() && item.id == m_displayedSeasonId)
    {
        bool changed = false;
        for (MediaItem &episode : m_currentSeasonEpisodes)
        {
            if (episode.userData.played == item.userData.played)
                continue;
            episode.userData.played = item.userData.played;
            changed = true;
        }
        if (changed)
            m_episodeWidget->setItems(m_currentSeasonEpisodes);
    }
    else if (item.type == "Episode" && !item.id.isEmpty() && !m_displayedSeasonId.isEmpty() &&
             (item.seriesId.isEmpty() || item.seriesId == m_currentItemId) &&
             m_currentSeasonIndex >= 0 && m_currentSeasonIndex < m_seriesSeasons.size() &&
             m_seriesSeasons.at(m_currentSeasonIndex).id == m_displayedSeasonId)
    {
        for (MediaItem &episode : m_currentSeasonEpisodes)
        {
            if (episode.id != item.id)
                continue;
            episode.userData.played = item.userData.played;
            const bool allPlayed = std::all_of(m_currentSeasonEpisodes.cbegin(), m_currentSeasonEpisodes.cend(),
                                               [](const MediaItem &ep) { return ep.userData.played; });
            MediaItem &season = m_seriesSeasons[m_currentSeasonIndex];
            if (season.userData.played != allPlayed)
            {
                season.userData.played = allPlayed;
                m_seasonWidget->updateItem(season);
            }
            break;
        }
    }

    
    if (m_currentPlayableItem.id == item.id)
    {
        m_currentPlayableItem.userData.played = item.userData.played;
        m_actionWidget->setPlayedState(item.userData.played);
    }
    if (m_currentMediaItem.id == item.id)
    {
        m_currentMediaItem.userData.played = item.userData.played;
        if (m_currentPlayableItem.type != "Episode" && m_currentPlayableItem.id != item.id)
            m_actionWidget->setPlayedState(item.userData.played);
    }

    if (m_seasonWidget)
        m_seasonWidget->updateItem(item);
    if (m_episodeWidget)
        m_episodeWidget->updateItem(item);
    if (m_castWidget && item.type == "Person")
        updateCastItems({item}, false);
    if (m_additionalPartsWidget)
        m_additionalPartsWidget->updateItem(item);
    if (m_collectionWidget)
        m_collectionWidget->updateItem(item);
    if (m_similarWidget)
        m_similarWidget->updateItem(item);
}

void DetailView::beginOptimisticPlayedUpdate()
{
    m_skipSilentRefresh = true;
}

void DetailView::endOptimisticPlayedUpdate()
{
    m_skipSilentRefresh = false;
}

void DetailView::updateSeasonSwitcher(int currentIndex)
{
    if (!m_seasonSwitcher)
        return;

    QStringList titles;
    titles.reserve(m_seriesSeasons.size());
    for (const MediaItem &season : m_seriesSeasons)
        titles.append(season.name);

    QSignalBlocker blocker(m_seasonSwitcher);
    if (titles != m_seasonMenuTitles)
    {
        m_seasonMenuTitles = std::move(titles);
        m_seasonSwitcher->clear();
        for (const QString &title : m_seasonMenuTitles)
            m_seasonSwitcher->addItem(title, {});
    }
    else if (currentIndex == m_seasonSwitcher->currentIndex())
        return;

    if (!m_seriesSeasons.isEmpty())
    {
        const int idx = qBound(0, currentIndex, m_seriesSeasons.size() - 1);
        m_seasonSwitcher->setCurrentIndex(idx);
    }

    m_seasonSwitcher->setVisible(m_seriesSeasons.size() > 1);
    m_seasonSwitcher->adjustSize();
    if (m_episodeJumpEdit)
    {
        const int switcherHeight = qMax(m_seasonSwitcher->height(), m_seasonSwitcher->sizeHint().height());
        m_episodeJumpEdit->setFixedHeight(switcherHeight);
    }
    updateEpisodeHeaderControlsVisibility();
}

void DetailView::updateEpisodeHeaderControlsVisibility()
{
    if (!m_episodeHeaderControls)
        return;

    const bool showSeasonSwitcher = m_seasonSwitcher && !m_seasonSwitcher->isHidden();
    const bool showEpisodeJump = m_episodeJumpEdit && !m_episodeJumpEdit->isHidden();
    m_episodeHeaderControls->setVisible(showSeasonSwitcher || showEpisodeJump);
    m_episodeHeaderControls->adjustSize();
    m_episodeHeaderControls->updateGeometry();
}

void DetailView::updateEpisodeJumpControl(int episodeCount)
{
    if (!m_episodeJumpEdit)
    {
        return;
    }

    const int visibleCardCapacity = episodeGalleryVisibleCardCapacity();
    const bool showJump = episodeCount > 0 && visibleCardCapacity > 0 && episodeCount > visibleCardCapacity;
    if (showJump)
    {
        int explicitMaxEpisodeNumber = 0;
        for (const MediaItem &episode : m_currentSeasonEpisodes)
            explicitMaxEpisodeNumber = qMax(explicitMaxEpisodeNumber, episode.indexNumber);

        const int maxEpisodeNumber = explicitMaxEpisodeNumber > 0 ? explicitMaxEpisodeNumber : episodeCount;
        const QString rangeText = tr("1-%1").arg(maxEpisodeNumber);
        m_episodeJumpEdit->setPlaceholderText(rangeText);
        m_episodeJumpEdit->setToolTip(tr("Jump to episode number (1-%1)").arg(maxEpisodeNumber));
        if (m_episodeJumpValidator)
            m_episodeJumpValidator->setTop(maxEpisodeNumber);
        m_episodeJumpEdit->setMaxLength(qMax(1, QString::number(maxEpisodeNumber).length()));

        const int textWidth = m_episodeJumpEdit->fontMetrics().horizontalAdvance(rangeText);
        m_episodeJumpEdit->setFixedWidth(qBound(64, textWidth + 22, 92));
    }
    else
    {
        m_episodeJumpEdit->clear();
        m_episodeJumpEdit->setPlaceholderText(tr("Ep #"));
        m_episodeJumpEdit->setToolTip(tr("Jump to episode number"));
        if (m_episodeJumpValidator)
            m_episodeJumpValidator->setTop(9999);
        m_episodeJumpEdit->setMaxLength(4);
        m_episodeJumpEdit->setFixedWidth(64);
    }

    m_episodeJumpEdit->setVisible(showJump);
    updateEpisodeHeaderControlsVisibility();
}

int DetailView::episodeGalleryVisibleCardCapacity() const
{
    if (!m_episodeWidget || !m_episodeWidget->gallery())
        return 0;

    QListView *listView = m_episodeWidget->gallery()->listView();
    if (!listView || !listView->viewport())
        return 0;

    int cardWidth = m_episodeTileWidth;
    if (cardWidth <= 0 && listView->model() && listView->model()->rowCount() > 0)
    {
        const QSize itemSize = listView->sizeHintForIndex(listView->model()->index(0, 0));
        cardWidth = itemSize.width();
    }
    if (cardWidth <= 0)
        return 0;

    const int viewportWidth = listView->viewport()->width();
    if (viewportWidth <= 0)
        return 0;

    return qMax(1, viewportWidth / cardWidth);
}

MediaItem DetailView::episodeForJumpNumber(int episodeNumber) const
{
    if (episodeNumber <= 0)
        return MediaItem{};

    bool hasExplicitEpisodeNumbers = false;
    for (const MediaItem &episode : m_currentSeasonEpisodes)
    {
        if (episode.indexNumber > 0)
            hasExplicitEpisodeNumbers = true;
        if (episode.indexNumber == episodeNumber)
            return episode;
    }

    if (hasExplicitEpisodeNumbers)
        return MediaItem{};

    const int row = episodeNumber - 1;
    if (row >= 0 && row < m_currentSeasonEpisodes.size())
        return m_currentSeasonEpisodes.at(row);

    return MediaItem{};
}

void DetailView::submitEpisodeJump()
{
    if (!m_episodeJumpEdit || m_episodeJumpEdit->isHidden() || m_currentSeasonEpisodes.isEmpty())
    {
        return;
    }

    const QString text = m_episodeJumpEdit->text().trimmed();
    if (text.isEmpty())
        return;

    bool ok = false;
    const int episodeNumber = text.toInt(&ok);
    if (!ok)
        return;

    const MediaItem targetEpisode = episodeForJumpNumber(episodeNumber);
    if (targetEpisode.id.isEmpty())
    {
        qDebug() << "[DetailView] Episode jump target not found"
                 << "seriesId=" << m_currentItemId << "seasonIndex=" << m_currentSeasonIndex
                 << "episodeNumber=" << episodeNumber << "episodeCount=" << m_currentSeasonEpisodes.size();
        ModernToast::showMessage(tr("Episode %1 not found").arg(episodeNumber), 1600);
        m_episodeJumpEdit->selectAll();
        return;
    }

    qDebug() << "[DetailView] Episode jump"
             << "seriesId=" << m_currentItemId << "seasonIndex=" << m_currentSeasonIndex
             << "episodeNumber=" << episodeNumber << "episodeId=" << targetEpisode.id;

    m_episodeJumpEdit->clear();
    markManualSeriesSelection(QStringLiteral("episode-jump"));
    QCoro::connect(applySeriesPlayableItem(targetEpisode, true), this, []() {});
}

void DetailView::displaySeasonEpisodes(bool loading)
{

    hideReserveWidget(m_episodeSectionReserveWidget);
    auto *gallery = m_episodeWidget->gallery();
    gallery->setItems(m_currentSeasonEpisodes);
    gallery->setVisible(loading || !m_currentSeasonEpisodes.isEmpty());
    gallery->setLoading(loading);
    m_episodeWidget->setVisible(loading || !m_currentSeasonEpisodes.isEmpty() || m_seriesSeasons.size() > 1);
    updateEpisodeJumpControl(m_currentSeasonEpisodes.size());
}

QCoro::Task<void> DetailView::loadEpisodesForSeason(int idx, QString highlightEpisodeId, bool scrollToHighlight,
                                                    std::optional<QList<MediaItem>> prefetched)
{
    if (idx < 0 || idx >= m_seriesSeasons.size() || !m_episodeWidget)
        co_return;

    m_currentSeasonIndex = idx;
    const quint64 generation = ++m_episodeRequestGeneration;
    const QString seasonId = m_seriesSeasons.at(idx).id;
    const QString seriesId = m_currentItemId;
    if (seasonId.isEmpty())
    {
        m_displayedSeasonId.clear();
        m_currentSeasonEpisodes.clear();
        displaySeasonEpisodes();
        co_return;
    }


    if (m_displayedSeasonId != seasonId)
    {
        if (m_hasCachedSeasonEpisodes && m_cachedSeasonId == seasonId &&
            episodesBelongToSeason(m_cachedSeasonEpisodes, m_seriesSeasons.at(idx)))
        {
            m_currentSeasonEpisodes = m_cachedSeasonEpisodes;
            m_displayedSeasonId = seasonId;
            displaySeasonEpisodes();
            if (scrollToHighlight && std::any_of(m_currentSeasonEpisodes.cbegin(), m_currentSeasonEpisodes.cend(),
                    [highlightEpisodeId](const MediaItem &episode) { return episode.id == highlightEpisodeId; }))
            {
                m_episodeWidget->gallery()->scrollToItemId(highlightEpisodeId);
                scrollToHighlight = false;
            }
        }
        else
        {
            const bool switching = !m_displayedSeasonId.isEmpty();
            m_currentSeasonEpisodes.clear();
            m_displayedSeasonId.clear();
            if (switching && !prefetched)
                displaySeasonEpisodes(true);
        }
    }

    QPointer<DetailView> safeThis(this);
    QPointer<MediaService> service(m_core ? m_core->mediaService() : nullptr);
    const auto isCurrent = [safeThis, generation, seriesId, seasonId, idx]() {
        return safeThis && safeThis->m_episodeRequestGeneration == generation &&
               safeThis->m_currentItemId == seriesId && safeThis->m_currentSeasonIndex == idx &&
               idx < safeThis->m_seriesSeasons.size() && safeThis->m_seriesSeasons.at(idx).id == seasonId;
    };

    try
    {
        QList<MediaItem> episodes;
        if (prefetched)
            episodes = std::move(*prefetched);
        else
        {
            if (!service)
            {
                if (m_displayedSeasonId != seasonId)
                    displaySeasonEpisodes();
                co_return;
            }
            qDebug() << "[DetailView][network] Fetch season episodes" << "seasonIndex=" << idx
                     << "generation=" << generation;
            episodes = co_await service->getEpisodes(seriesId, seasonId);
            if (!isCurrent())
                co_return;
        }

        bool unchanged = false;
        if (safeThis->m_displayedSeasonId == seasonId)
        {
            unchanged = co_await mediaItemListsEqualAsync(safeThis->m_episodeWidget->gallery()->items(), episodes);
            if (!isCurrent())
                co_return;
        }

        safeThis->m_currentSeasonEpisodes = episodes;
        safeThis->m_displayedSeasonId = seasonId;
        if (!safeThis->m_hasManualSeriesSelection)
        {

            safeThis->m_cachedSeasonEpisodes = episodes;
            safeThis->m_cachedSeasonIndex = idx;
            safeThis->m_cachedSeasonId = seasonId;
            safeThis->m_hasCachedSeasonEpisodes = true;
        }
        else if (highlightEpisodeId != safeThis->m_manualSelectedEpisodeId)
        {

            highlightEpisodeId = safeThis->m_manualSelectedEpisodeId;
            scrollToHighlight = false;
        }
        else
            safeThis->refreshManualEpisodeProgress();

        if (!unchanged || episodes.isEmpty())
            safeThis->displaySeasonEpisodes();
        if (scrollToHighlight && !highlightEpisodeId.isEmpty())
            safeThis->m_episodeWidget->gallery()->scrollToItemId(highlightEpisodeId);
        qDebug() << "[DetailView] Season episodes ready" << "seasonIndex=" << idx
                 << "count=" << episodes.size() << "unchanged=" << unchanged
                 << "prefetched=" << prefetched.has_value();
    }
    catch (...)
    {
        if (!isCurrent())
            co_return;
        const bool keepDisplayed = safeThis->m_displayedSeasonId == seasonId;
        if (!keepDisplayed)
            safeThis->displaySeasonEpisodes();
        qWarning() << "[DetailView] Season episodes unavailable" << "seasonIndex=" << idx
                   << "keptDisplayed=" << keepDisplayed;
    }
}
