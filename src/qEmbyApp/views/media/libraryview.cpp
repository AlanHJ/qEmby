#include "libraryview.h"
#include "../../managers/libraryartworkmanager.h"
#include "overviewdialog.h"
#include "../../utils/mediaitemutils.h"
#include <QTextDocument>
#include "../../components/elidedlabel.h"
#include "../../components/mediagridwidget.h"
#include "../../components/modernsortbutton.h"
#include "../../components/artworkviewbutton.h"
#include <QButtonGroup>
#include <QDebug>
#include <QElapsedTimer>
#include <QFontMetrics>
#include <QHash>
#include <QHBoxLayout>
#include <QIcon>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointer> 
#include <QPushButton>
#include <QScrollArea>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>
#include <config/config_keys.h>
#include <config/configstore.h>
#include <services/admin/adminservice.h>
#include <services/manager/servermanager.h>
#include <services/media/mediaservice.h>
#include <utility>

namespace {
constexpr int kInitialPageSize = 60;
constexpr int kPageSizeProbeLimit = 1000;
constexpr int kBackgroundPageSize = 300;
}

LibraryView::LibraryView(QEmbyCore *core, QWidget *parent)
    : BaseView(core, parent), m_currentMode(LibraryMode) 
{
    setProperty("showGlobalSearch", true);
    setAttribute(Qt::WA_StyledBackground, true);
    setObjectName("library-view");

    auto *mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setSpacing(0);

    
    QScrollArea *headerScrollArea = new QScrollArea(this);
    headerScrollArea->setFrameShape(QFrame::NoFrame);
    headerScrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    headerScrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    headerScrollArea->setWidgetResizable(true);

    headerScrollArea->setStyleSheet("QScrollArea { background: transparent; border: none; } "
                                    "QWidget#library-header-container { background: transparent; }");

    headerScrollArea->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    headerScrollArea->setFixedHeight(65);

    QWidget *headerContainer = new QWidget(headerScrollArea);
    headerContainer->setObjectName("library-header-container");

    auto *headerLayout = new QHBoxLayout(headerContainer);
    headerLayout->setContentsMargins(20, 15, 20, 10);
    headerLayout->setSpacing(20);
    headerLayout->setAlignment(Qt::AlignVCenter);

    setupTopBar(headerLayout);
    headerScrollArea->setWidget(headerContainer);

    mainLayout->addWidget(headerScrollArea);
    

    
    m_mediaGrid = new MediaGridWidget(m_core, this);
    mainLayout->addWidget(m_mediaGrid);
    enablePageFind(m_mediaGrid);

    

    connect(m_mediaGrid, &MediaGridWidget::itemClicked, this,
            [this](const MediaItem &item)
            {
                
                if (item.type == "BoxSet" || item.type == "Playlist" || item.type == "Folder")
                {
                    Q_EMIT navigateToFolder(item.id, item.name);
                }
                else if (item.type == "Person")
                {
                    
                    Q_EMIT navigateToPerson(item.id, item.name);
                }
                else
                {
                    Q_EMIT navigateToDetail(item.id, item.name, item);
                }
            });

    
    
    
    connect(m_mediaGrid, &MediaGridWidget::playRequested, this, &BaseView::handlePlayRequested);
    connect(m_mediaGrid, &MediaGridWidget::favoriteRequested, this, &BaseView::handleFavoriteRequested);
    connect(m_mediaGrid, &MediaGridWidget::moreMenuRequested, this, &BaseView::handleMoreMenuRequested);
    connect(m_mediaGrid, &MediaGridWidget::loadMoreRequested, this, [this]() {
        if (m_pagination.mode == PaginationMode::OnScroll &&
            m_hasMoreItems && !m_isLoadingPage)
            QCoro::connect(loadItemsPage(m_requestGeneration), this, []() {});
    });
    connect(m_core->serverManager(), &ServerManager::activeServerChanged, this, [this]() {
        ++m_requestGeneration;
        m_isResolvingTarget = false;
        resetPaginationState();
        m_mediaGrid->setItems({});
        m_mediaGrid->setLoading(false);
        updateStatsLabel();
    });
    connect(LibraryArtworkManager::instance(), &LibraryArtworkManager::policyChanged, this,
            [this](const QString& id) {
        if (id != currentPreferenceTargetId()) return;
        const auto anchor = m_mediaGrid->captureViewAnchor();
        restoreViewPreference();
        m_mediaGrid->restoreViewAnchor(anchor);
    });
    connect(LibraryArtworkManager::instance(), &LibraryArtworkManager::configurationChanged, this, [this]() {
        const auto anchor = m_mediaGrid->captureViewAnchor();
        restoreViewPreference();
        m_mediaGrid->restoreViewAnchor(anchor);
    });
    
}

void LibraryView::setupTopBar(QHBoxLayout *headerLayout)
{
    
    
    
    auto *titleLayout = new QHBoxLayout();
    titleLayout->setContentsMargins(0, 0, 0, 0);
    titleLayout->setSpacing(8);
    

    m_titleLabel = new ElidedLabel(this);
    m_titleLabel->setObjectName("library-title");
    m_titleLabel->setStyleSheet("padding: 0px;");
    
    m_titleLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    
    m_favBtn = new QPushButton(this);
    m_favBtn->setObjectName("detail-fav-btn"); 
    m_favBtn->setIcon(QIcon(":/svg/light/heart-outline.svg"));
    m_favBtn->setIconSize(QSize(20, 20));
    m_favBtn->setFixedSize(36, 36);
    m_favBtn->setCursor(Qt::PointingHandCursor);
    m_favBtn->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_favBtn->setFocusPolicy(Qt::NoFocus);
    m_favBtn->hide(); 

    
    connect(m_favBtn, &QPushButton::clicked, this,
            [this]()
            {
                if (!m_currentMediaItem.id.isEmpty())
                {
                    handleFavoriteRequested(m_currentMediaItem);
                }
            });

    titleLayout->addWidget(m_titleLabel);
    titleLayout->addWidget(m_favBtn);
    headerLayout->addLayout(titleLayout, 1);

    m_personOverviewWidget = new QWidget(this);
    auto* overviewLayout = new QHBoxLayout(m_personOverviewWidget);
    overviewLayout->setContentsMargins(0, 0, 0, 0);
    overviewLayout->setSpacing(8);
    m_personOverviewLabel = new ElidedLabel(m_personOverviewWidget);
    m_personOverviewLabel->setObjectName("detail-overview");
    m_personOverviewLabel->setTextFormat(Qt::PlainText);
    m_personOverviewMoreBtn = new QPushButton(tr("More"), m_personOverviewWidget);
    m_personOverviewMoreBtn->setObjectName("library-tab-btn");
    m_personOverviewMoreBtn->setCursor(Qt::PointingHandCursor);
    auto morePolicy = m_personOverviewMoreBtn->sizePolicy();
    
    morePolicy.setRetainSizeWhenHidden(true);
    m_personOverviewMoreBtn->setSizePolicy(morePolicy);
    m_personOverviewMoreBtn->hide();
    overviewLayout->addWidget(m_personOverviewLabel, 1);
    overviewLayout->addWidget(m_personOverviewMoreBtn);
    connect(m_personOverviewLabel, &ElidedLabel::elisionChanged,
            m_personOverviewMoreBtn, &QWidget::setVisible);
    connect(m_personOverviewMoreBtn, &QPushButton::clicked,
            this, &LibraryView::openPersonOverview);
    headerLayout->addWidget(m_personOverviewWidget, 1);
    m_personOverviewWidget->hide();

    
    m_tabBarWidget = new QWidget(this); 
    auto *tabLayout = new QHBoxLayout(m_tabBarWidget);
    tabLayout->setContentsMargins(0, 0, 0, 0);
    tabLayout->setSpacing(8);

    m_tabGroup = new QButtonGroup(this);
    m_tabGroup->setExclusive(true);

    
    QStringList tabs = {tr("All"), tr("Recent"), tr("Playlists"), tr("Collections"), tr("Favorites"), tr("Folders")};
    for (int i = 0; i < tabs.size(); ++i)
    {
        auto *btn = new QPushButton(tabs[i], m_tabBarWidget);
        btn->setObjectName("library-tab-btn");
        btn->setCheckable(true);
        m_tabGroup->addButton(btn, i);
        tabLayout->addWidget(btn);
    }
    m_tabGroup->button(0)->setChecked(true);
    connect(m_tabGroup, &QButtonGroup::idClicked, this, &LibraryView::saveTabPreference);
    connect(m_tabGroup, &QButtonGroup::idClicked, this, &LibraryView::onFilterChanged);

    headerLayout->addWidget(m_tabBarWidget);
    headerLayout->addStretch();

    
    QWidget *filterBarWidget = new QWidget(this);
    auto *filterLayout = new QHBoxLayout(filterBarWidget);
    filterLayout->setContentsMargins(0, 0, 0, 0);
    filterLayout->setSpacing(10);

    
    m_sortButton = new ModernSortButton(filterBarWidget);
    m_sortButton->setSortItems({tr("Date Added"), tr("Date Played"), tr("Title"), tr("Runtime"), tr("Premiere Date")});
    connect(m_sortButton, &ModernSortButton::sortChanged, this, &LibraryView::onFilterChanged);

    m_viewSwitchBtn = new ArtworkViewButton(filterBarWidget);
    connect(m_viewSwitchBtn, &ArtworkViewButton::modeSelected, this,
            [this](ArtworkViewButton::Mode mode) {
        const auto anchor = m_mediaGrid->captureViewAnchor();
        if (mode == ArtworkViewButton::FollowDefault) {
            LibraryArtworkManager::instance()->followDefault(currentPreferenceTargetId());
            restoreViewPreference();
        } else {
            const bool isTile = mode == ArtworkViewButton::Landscape;
            saveViewPreference(isTile);
            applyViewMode(isTile);
        }
        m_mediaGrid->restoreViewAnchor(anchor);
    });

    m_statsLabel = new QLabel(tr("0 Items"), filterBarWidget);
    m_statsLabel->setObjectName("library-stats-label");
    m_statsLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

    filterLayout->addWidget(m_sortButton);
    filterLayout->addWidget(m_viewSwitchBtn);
    filterLayout->addWidget(m_statsLabel);

    headerLayout->addWidget(filterBarWidget);
}


void LibraryView::updateFavBtnState()
{
    m_favBtn->setProperty("isFavorite", m_isFavorite);
    m_favBtn->setIcon(QIcon(m_isFavorite ? ":/svg/light/heart-fill.svg" : ":/svg/light/heart-outline.svg"));
    m_favBtn->style()->unpolish(m_favBtn);
    m_favBtn->style()->polish(m_favBtn);
}

void LibraryView::updatePersonOverview()
{
    if (m_currentMode != PersonMode) {
        m_personOverviewWidget->hide();
        return;
    }
    QString overview = m_currentMediaItem.overview;
    if (Qt::mightBeRichText(overview)) {
        QTextDocument document;
        document.setHtml(overview);
        overview = document.toPlainText();
    }
    QStringList details = MediaItemUtils::personBiographicalDetails(m_currentMediaItem);
    if (!overview.trimmed().isEmpty()) details.append(overview.trimmed());
    const QString fullDescription = details.join(QStringLiteral("\n\n"));
    overview = overview.simplified();
    if (overview.isEmpty()) overview = fullDescription.simplified();
    m_personOverviewLabel->setFullText(overview);
    
    QString tooltip = fullDescription.toHtmlEscaped();
    tooltip.replace(QLatin1Char('\n'), QStringLiteral("<br>"));
    m_personOverviewLabel->setToolTip(QStringLiteral("<qt>%1</qt>").arg(tooltip));
    m_personOverviewWidget->setVisible(!overview.isEmpty());
    qDebug() << "[LibraryView] person overview applied"
             << "| personId=" << m_currentPersonId
             << "| characters=" << overview.size();
    const QString personId = m_currentPersonId;
    QTimer::singleShot(100, this, [this, personId]() {
        if (m_currentMode != PersonMode || m_currentPersonId != personId) return;
        qDebug() << "[LibraryView] person overview layout"
                 << "| personId=" << personId
                 << "| viewVisible=" << isVisible()
                 << "| overviewHidden=" << m_personOverviewWidget->isHidden()
                 << "| overviewVisible=" << m_personOverviewWidget->isVisible()
                 << "| overviewSize=" << m_personOverviewWidget->size()
                 << "| labelVisible=" << m_personOverviewLabel->isVisible()
                 << "| labelSize=" << m_personOverviewLabel->size()
                 << "| displayedCharacters=" << m_personOverviewLabel->text().size()
                 << "| moreVisible=" << m_personOverviewMoreBtn->isVisible();
    });
}

QCoro::Task<void> LibraryView::openPersonOverview()
{
    if (m_currentMode != PersonMode || m_currentMediaItem.id.isEmpty()) co_return;
    const MediaItem item = m_currentMediaItem;
    auto* dialog = new OverviewDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setMediaItem(item, QPixmap());
    dialog->setTitle(tr("Biography"));
    const int imageWidth = qRound(220 * dialog->devicePixelRatioF());
    QPointer<OverviewDialog> safeDialog(dialog);
    auto* service = m_core->mediaService();
    dialog->open();
    try {
        const QPixmap portrait = co_await service->fetchImage(
            item.id, QStringLiteral("Primary"), item.primaryImageTag(), imageWidth,
            -1, ImageRequestPriority::Normal, dialog);
        if (!safeDialog) co_return;
        if (!portrait.isNull()) safeDialog->setMediaItem(item, portrait);
        qDebug() << "[LibraryView] person portrait loaded"
                 << "| personId=" << item.id << "| imageSize=" << portrait.size();
    } catch (const std::exception&) {
        qWarning() << "[LibraryView] person portrait load failed" << "| personId=" << item.id;
    }
}


QCoro::Task<void> LibraryView::loadLibrary(QString libraryId, QString libraryName)
{
    
    QPointer<LibraryView> guard(this);
    const int generation = ++m_requestGeneration;
    m_isResolvingTarget = true;
    resetPaginationState();

    QElapsedTimer perfTimer;
    perfTimer.start();
    qDebug() << "[LibraryView] loadLibrary START" << "| id=" << libraryId << "| name=" << libraryName;

    m_personOverviewWidget->hide();
    m_currentMode = LibraryMode;
    m_currentLibraryId = libraryId;
    m_currentMediaItem = MediaItem(); 

    m_titleLabel->setFullText(libraryName);
    m_titleLabel->ensurePolished(); 
    QFontMetrics fm(m_titleLabel->font());
    m_titleLabel->setMaximumWidth(fm.horizontalAdvance(libraryName) + 15); 

    
    
    
    m_favBtn->hide();
    m_tabBarWidget->hide();
    m_sortButton->show();

    
    m_tabGroup->button(0)->setText(tr("All"));

    m_tabGroup->blockSignals(true);
    m_tabGroup->button(0)->setChecked(true);
    m_tabGroup->blockSignals(false);

    m_sortButton->blockSignals(true);
    m_sortButton->setSortItems({tr("Date Added"), tr("Date Played"), tr("Title"), tr("Runtime"), tr("Premiere Date")});
    m_sortButton->blockSignals(false);

    
    restoreSortPreference();

    restoreViewPreference();
    restoreTabPreference();

    
    
    const bool shimmerEnabled =
        ConfigStore::instance()->get<bool>(ConfigKeys::ShimmerAnimation, false);
    if (shimmerEnabled && m_mediaGrid) {
        m_mediaGrid->setLoading(true);
    }

    if (!libraryId.isEmpty())
    {
        try
        {
            
            MediaItem detail = co_await m_core->mediaService()->getItemDetail(libraryId);
            qDebug() << "[LibraryView] getItemDetail completed" << "| elapsed=" << perfTimer.elapsed() << "ms";
            if (!guard || generation != m_requestGeneration)
                co_return; 

            
            if (detail.id == m_currentLibraryId)
            {
                m_currentMediaItem = detail; 
                restoreViewPreference();

                
                
                
                if (detail.collectionType == "movies")
                {
                    m_tabGroup->button(0)->setText(tr("Movies"));
                }
                else if (detail.collectionType == "tvshows")
                {
                    m_tabGroup->button(0)->setText(tr("Shows"));
                }
                else if (detail.collectionType == "music")
                {
                    m_tabGroup->button(0)->setText(tr("Music"));
                }
                else if (detail.collectionType == "homevideos" || detail.collectionType == "photos")
                {
                    m_tabGroup->button(0)->setText(tr("Videos"));
                }
                else
                {
                    m_tabGroup->button(0)->setText(tr("All"));
                }

                
                
                
                bool isItemFolder = (detail.type == "BoxSet" || detail.type == "Playlist" || detail.type == "Folder");
                bool isCollectionLib = (detail.collectionType == "playlists" || detail.collectionType == "boxsets");
                if (isItemFolder)
                {
                    m_isFavorite = detail.isFavorite();
                    updateFavBtnState();
                    m_favBtn->show();
                    m_tabBarWidget->hide();
                }
                else if (isCollectionLib)
                {
                    m_favBtn->hide();
                    m_tabBarWidget->hide();
                }
                else
                {
                    m_favBtn->hide();
                    if (m_currentMode == LibraryMode)
                    {
                        m_tabBarWidget->show();
                    }
                }
            }
        }
        catch (const std::exception &e)
        {
            if (!guard || generation != m_requestGeneration)
                co_return; 
            qDebug() << "Failed to detect library type details: " << e.what();
        }
    }

    m_isResolvingTarget = false;
    
    qDebug() << "[LibraryView] entering onFilterChanged" << "| elapsed=" << perfTimer.elapsed() << "ms";
    co_await onFilterChanged();
    qDebug() << "[LibraryView] loadLibrary END" << "| totalElapsed=" << perfTimer.elapsed() << "ms";
}


QCoro::Task<void> LibraryView::loadPerson(QString personId, QString personName)
{
    
    QPointer<LibraryView> guard(this);
    const int generation = ++m_requestGeneration;
    m_isResolvingTarget = true;
    resetPaginationState();

    m_personOverviewWidget->hide();
    m_currentMode = PersonMode;
    m_currentPersonId = personId;
    qDebug() << "[LibraryView] loadPerson request" << "| personId=" << personId;
    m_currentMediaItem = MediaItem(); 

    m_titleLabel->setFullText(personName);
    m_titleLabel->ensurePolished();
    QFontMetrics fm(m_titleLabel->font());
    m_titleLabel->setMaximumWidth(fm.horizontalAdvance(personName) + 15);

    
    m_favBtn->hide();
    m_tabBarWidget->hide();
    m_sortButton->show();

    m_sortButton->blockSignals(true);
    
    
    m_sortButton->blockSignals(false);

    
    restoreSortPreference();

    restoreViewPreference();

    
    const bool shimmerEnabled =
        ConfigStore::instance()->get<bool>(ConfigKeys::ShimmerAnimation, false);
    if (shimmerEnabled && m_mediaGrid) {
        m_mediaGrid->setLoading(true);
    }

    
    if (!personId.isEmpty())
    {
        try
        {
            
            MediaItem detail = co_await m_core->mediaService()->getItemDetail(personId);
            if (!guard || generation != m_requestGeneration)
                co_return; 

            if (m_currentMode != PersonMode || personId != m_currentPersonId)
                co_return;

            qDebug() << "[LibraryView] person detail received"
                     << "| requestedId=" << personId << "| returnedId=" << detail.id
                     << "| type=" << detail.type
                     << "| overviewCharacters=" << detail.overview.size();
            if (detail.id == m_currentPersonId)
            {
                m_currentMediaItem = detail; 
                m_isFavorite = detail.isFavorite();
                updateFavBtnState();
                m_favBtn->show();
                if (!detail.name.isEmpty()) {
                    m_titleLabel->setFullText(detail.name);
                    m_titleLabel->setMaximumWidth(QFontMetrics(m_titleLabel->font()).horizontalAdvance(detail.name) + 15);
                }
                updatePersonOverview();
            }
        }
        catch (const std::exception &e)
        {
            if (!guard || generation != m_requestGeneration)
                co_return; 
            qDebug() << "Failed to fetch person details: " << e.what();
        }
    }

    if (m_currentMode != PersonMode || personId != m_currentPersonId)
        co_return;
    m_isResolvingTarget = false;
    co_await onFilterChanged();
}


QCoro::Task<void> LibraryView::loadFiltered(QString filterType, QString filterValue)
{
    m_isResolvingTarget = false;
    m_personOverviewWidget->hide();
    m_currentMode = FilteredMode;
    m_filterType = filterType;
    m_filterValue = filterValue;
    m_currentLibraryId.clear();
    m_currentPersonId.clear();
    m_currentMediaItem = MediaItem();

    m_titleLabel->setFullText(filterValue);
    m_titleLabel->ensurePolished();
    QFontMetrics fm(m_titleLabel->font());
    m_titleLabel->setMaximumWidth(fm.horizontalAdvance(filterValue) + 15);

    m_favBtn->hide();
    m_tabBarWidget->hide();
    m_sortButton->show();

    m_sortButton->blockSignals(true);
    m_sortButton->setSortItems({tr("Date Added"), tr("Date Played"), tr("Title"), tr("Runtime"), tr("Premiere Date")});
    m_sortButton->blockSignals(false);

    restoreViewPreference();

    
    const bool shimmerEnabled =
        ConfigStore::instance()->get<bool>(ConfigKeys::ShimmerAnimation, false);
    if (shimmerEnabled && m_mediaGrid) {
        m_mediaGrid->setLoading(true);
    }

    co_await onFilterChanged();
}


QCoro::Task<void> LibraryView::onFilterChanged()
{
    if (m_isResolvingTarget)
        co_return;

    
    saveSortPreference();
    ++m_requestGeneration;
    resetPaginationState();
    m_paginationServerId = m_core->serverManager()->activeProfile().id;
    m_pagination = m_paginationByServer.value(m_paginationServerId);

    m_mediaGrid->setItems(QList<MediaItem>());
    m_statsLabel->setText(tr("Loading..."));

    
    const bool shimmerEnabled =
        ConfigStore::instance()->get<bool>(ConfigKeys::ShimmerAnimation, false);
    if (shimmerEnabled && m_mediaGrid) {
        m_mediaGrid->setLoading(true);
    }

    
    QString sortBy = "SortName";
    switch (m_sortButton->currentIndex())
    {
    case 0:
        sortBy = "DateCreated";
        break;
    case 1:
        sortBy = "DatePlayed";
        break;
    case 2:
        sortBy = "SortName";
        break;
    case 3:
        sortBy = "Runtime";
        break;
    case 4:
        sortBy = "PremiereDate";
        break;
    }
    QString sortOrder = m_sortButton->isDescending() ? "Descending" : "Ascending";
    m_activeQuery = buildCurrentQueryState(sortBy, sortOrder);
    qDebug() << "[LibraryView] onFilterChanged"
             << "| generation=" << m_requestGeneration
             << "| mode=" << static_cast<int>(m_activeQuery.mode)
             << "| targetId=" << m_activeQuery.targetId
             << "| sortBy=" << m_activeQuery.sortBy
             << "| sortOrder=" << m_activeQuery.sortOrder
             << "| filters=" << m_activeQuery.filters
             << "| includeTypes=" << m_activeQuery.includeTypes
             << "| recursive=" << m_activeQuery.recursive;

    if (!isQueryValid(m_activeQuery))
    {
        if (m_mediaGrid) {
            m_mediaGrid->setLoading(false);
        }
        updateStatsLabel();
        co_return;
    }

    co_await loadItemsPage(m_requestGeneration);
}

LibraryView::QueryState LibraryView::buildCurrentQueryState(const QString &sortBy,
                                                            const QString &sortOrder) const
{
    QueryState query;
    query.mode = m_currentMode;
    query.sortBy = sortBy;
    query.sortOrder = sortOrder;

    if (m_currentMode == PersonMode)
    {
        query.targetId = m_currentPersonId;
        return query;
    }

    if (m_currentMode == FilteredMode)
    {
        if (m_filterType == "Genre")
            query.genreFilter = m_filterValue;
        else if (m_filterType == "Tag")
            query.tagFilter = m_filterValue;
        else if (m_filterType == "Studio")
            query.studioFilter = m_filterValue;
        return query;
    }

    query.targetId = m_currentLibraryId;
    query.includeTypes = "Movie,Series,Audio,Video";
    if (m_currentMediaItem.collectionType == QLatin1String("music")) query.includeTypes = "MusicAlbum";
    query.recursive = true;
    query.needsPlaylistEnrichment = (m_currentMediaItem.type == "Playlist");

    if (m_currentMediaItem.type == "Folder")
    {
        query.includeTypes.clear();
        query.sortBy = "IsFolder,SortName";
        query.sortOrder = "Ascending";
        query.recursive = false;
        return query;
    }

    if (m_currentMediaItem.type == "BoxSet" || m_currentMediaItem.type == "Playlist" ||
        m_currentMediaItem.collectionType == "playlists" || m_currentMediaItem.collectionType == "boxsets")
    {
        query.includeTypes.clear();
        query.recursive = false;
        return query;
    }

    const int tabIdx = m_tabGroup ? m_tabGroup->checkedId() : 0;
    if (tabIdx == 1)
    {
        query.sortBy = "DateCreated";
        query.sortOrder = "Descending";
    }
    if (tabIdx == 2)
    {
        query.includeTypes = "Playlist";
    }
    if (tabIdx == 3)
    {
        query.includeTypes = "BoxSet";
    }
    if (tabIdx == 4)
    {
        query.filters = "IsFavorite";
        query.includeTypes = "Movie,Series,Audio,Video,BoxSet,Playlist,MusicAlbum";
    }
    if (tabIdx == 5)
    {
        query.includeTypes.clear();
        query.sortBy = "IsFolder,SortName";
        query.sortOrder = "Ascending";
        query.recursive = false;
    }

    return query;
}

bool LibraryView::isQueryValid(const QueryState &query) const
{
    switch (query.mode)
    {
    case PersonMode:
    case LibraryMode:
        return !query.targetId.trimmed().isEmpty();
    case FilteredMode:
        return !query.genreFilter.trimmed().isEmpty() ||
               !query.tagFilter.trimmed().isEmpty() ||
               !query.studioFilter.trimmed().isEmpty();
    default:
        return false;
    }
}

void LibraryView::resetPaginationState()
{
    m_loadedItems.clear();
    m_loadedItemIds.clear();
    m_playlistEntryIds.clear();
    m_playlistEntryIdsFetched = false;
    m_totalItemCount = -1;
    m_nextStartIndex = 0;
    m_hasMoreItems = false;
    m_isLoadingPage = false;
}

void LibraryView::updateStatsLabel()
{
    const int loadedCount = m_loadedItems.size();
    if (m_hasMoreItems && m_totalItemCount > loadedCount)
    {
        m_statsLabel->setText(tr("%1 / %2 Items").arg(loadedCount).arg(m_totalItemCount));
        return;
    }

    m_statsLabel->setText(tr("%1 Items").arg(loadedCount));
}

QCoro::Task<MediaQueryPage> LibraryView::fetchPage(const QueryState &query,
                                                  int startIndex, int limit)
{
    switch (query.mode)
    {
    case PersonMode:
        return m_core->mediaService()->getItemsByPersonPage(
            query.targetId, query.sortBy, query.sortOrder, startIndex, limit);
    case FilteredMode:
        return m_core->mediaService()->getItemsByFilterPage(
            query.genreFilter, query.tagFilter, query.studioFilter,
            query.sortBy, query.sortOrder, startIndex, limit);
    case LibraryMode:
    default:
        return m_core->mediaService()->getLibraryItemsPage(
            query.targetId, query.sortBy, query.sortOrder, query.filters,
            query.includeTypes, startIndex, limit, query.recursive,
            query.includeChildCount, this, true);
    }
}

QCoro::Task<void> LibraryView::loadItemsPage(int generation)
{
    QPointer<LibraryView> guard(this);
    const QueryState query = m_activeQuery;
    const int startIndex = m_nextStartIndex;
    const bool firstPage = startIndex == 0;
    
    
    const bool probing = !firstPage && m_pagination.mode == PaginationMode::Detect;
    const int requestStartIndex = probing ? 0 : startIndex;
    const int automaticPageSize = firstPage ? kInitialPageSize : kBackgroundPageSize;
    const int pageSize = m_pagination.mode == PaginationMode::OnScroll
                             ? m_pagination.pageSize
                             : (probing ? kPageSizeProbeLimit : automaticPageSize);
    const int limit = m_totalItemCount < 0 ? pageSize
                                          : qMin(pageSize, m_totalItemCount - requestStartIndex);
    m_isLoadingPage = true;
    QElapsedTimer timer;
    timer.start();

    try
    {
        MediaQueryPage page = co_await fetchPage(query, requestStartIndex, limit);
        if (!guard || generation != m_requestGeneration)
            co_return;

        const int responseCount = page.items.size();
        const int returnedCount = probing ? qMax(0, responseCount - startIndex) : responseCount;
        const int nextStartIndex = startIndex + returnedCount;
        
        
        const bool hasUsableTotal = page.hasTotalRecordCount &&
                                    page.totalRecordCount >= nextStartIndex;
        if (returnedCount == 0 &&
            qMax(m_totalItemCount, page.totalRecordCount) > startIndex)
        {
            qWarning() << "[LibraryView] empty page before reported end"
                       << "| generation=" << generation << "| startIndex=" << startIndex
                       << "| previousTotal=" << m_totalItemCount
                       << "| reportedTotal=" << page.totalRecordCount;
        }

        QList<MediaItem> items = probing ? page.items.mid(startIndex) : std::move(page.items);
        if (query.needsPlaylistEnrichment && !items.isEmpty())
        {
            items = co_await enrichPlaylistItemsForRemoval(std::move(items), generation);
            if (!guard || generation != m_requestGeneration)
                co_return;
        }

        items.removeIf([this, playlist = query.needsPlaylistEnrichment](const MediaItem &item) {
            const QString &id = playlist ? item.playlistItemId : item.id;
            if (id.isEmpty())
                return false;
            if (m_loadedItemIds.contains(id))
                return true;
            m_loadedItemIds.insert(id);
            return false;
        });

        if (returnedCount > 0 && items.isEmpty())
        {
            m_hasMoreItems = false;
            m_isLoadingPage = false;
            m_mediaGrid->setLoading(false);
            m_statsLabel->setText(tr("Error Loading Items"));
            qWarning() << "[LibraryView] page contained only previously loaded items"
                       << "| generation=" << generation << "| startIndex=" << startIndex;
            co_return;
        }

        const bool moreItems = responseCount > 0 &&
                               (!hasUsableTotal || nextStartIndex < page.totalRecordCount);
        const bool shortenedPage = responseCount < limit && moreItems;
        if (shortenedPage && m_pagination.mode != PaginationMode::OnScroll)
        {
            m_pagination = {PaginationMode::OnScroll, responseCount};
            if (hasUsableTotal)
                m_paginationByServer.insert(m_paginationServerId, m_pagination);
        }
        else if (probing && responseCount >= kPageSizeProbeLimit)
        {
            m_pagination = {PaginationMode::Automatic, 0};
            m_paginationByServer.insert(m_paginationServerId, m_pagination);
        }

        m_nextStartIndex = nextStartIndex;
        m_totalItemCount = hasUsableTotal ? page.totalRecordCount : -1;
        m_hasMoreItems = moreItems;
        m_loadedItems.append(items);
        if (firstPage)
        {
            m_mediaGrid->setItems(items);
            m_mediaGrid->setLoading(false);
        }
        else if (!items.isEmpty())
        {
            m_mediaGrid->appendItems(items);
        }

        updateStatsLabel();
        qDebug() << "[LibraryView] items page applied"
                 << "| generation=" << generation << "| startIndex=" << startIndex
                 << "| requestStartIndex=" << requestStartIndex << "| limit=" << limit
                 << "| returned=" << responseCount
                 << "| appended=" << items.size() << "| loaded=" << m_loadedItems.size()
                 << "| total=" << m_totalItemCount << "| hasMore=" << m_hasMoreItems
                 << "| loadOnScroll=" << (m_pagination.mode == PaginationMode::OnScroll)
                 << "| elapsed=" << timer.elapsed() << "ms";

        m_isLoadingPage = false;
        queueAutomaticPage();
    }
    catch (const std::exception &e)
    {
        if (!guard || generation != m_requestGeneration)
            co_return;
        m_hasMoreItems = false;
        m_isLoadingPage = false;
        m_mediaGrid->setLoading(false);
        m_statsLabel->setText(tr("Error Loading Items"));
        qWarning() << "[LibraryView] items page failed"
                   << "| generation=" << generation << "| startIndex=" << startIndex
                   << "| limit=" << limit << "| error=" << e.what();
    }
}

void LibraryView::queueAutomaticPage()
{
    if (m_pagination.mode == PaginationMode::OnScroll || !m_hasMoreItems || m_isLoadingPage)
        return;

    QTimer::singleShot(0, this, [this, generation = m_requestGeneration]() {
        if (generation == m_requestGeneration && m_hasMoreItems && !m_isLoadingPage)
            QCoro::connect(loadItemsPage(generation), this, []() {});
    });
}




void LibraryView::onMediaItemUpdated(const MediaItem &item)
{
    MediaItem mergedItem = item;

    
    QString currentId = (m_currentMode == PersonMode) ? m_currentPersonId : m_currentLibraryId;
    if (currentId == item.id)
    {
        m_currentMediaItem = item; 
        m_isFavorite = item.isFavorite();
        updateFavBtnState();
        updatePersonOverview();
    }

    for (MediaItem &loadedItem : m_loadedItems)
    {
        if (loadedItem.id == item.id)
        {
            if (mergedItem.playlistId.trimmed().isEmpty()) {
                mergedItem.playlistId = loadedItem.playlistId;
            }
            if (mergedItem.playlistItemId.trimmed().isEmpty()) {
                mergedItem.playlistItemId = loadedItem.playlistItemId;
            }
            loadedItem = mergedItem;
            break;
        }
    }

    
    
    if (m_mediaGrid)
    {
        m_mediaGrid->updateItem(mergedItem);
    }
}

void LibraryView::onMediaItemRemoved(const QString& itemId)
{
    LibraryArtworkManager::instance()->invalidate(itemId);
    if (!m_mediaGrid) {
        return;
    }

    for (int i = 0; i < m_loadedItems.size(); ++i) {
        if (m_loadedItems.at(i).id == itemId) {
            const auto& removedItem = m_loadedItems.at(i);
            m_loadedItemIds.remove(m_activeQuery.needsPlaylistEnrichment
                                       ? removedItem.playlistItemId : itemId);
            m_loadedItems.removeAt(i);
            --m_nextStartIndex;
            if (m_totalItemCount > 0)
                --m_totalItemCount;
            
            if (m_isLoadingPage) {
                ++m_requestGeneration;
                m_isLoadingPage = false;
            }
            break;
        }
    }

    m_mediaGrid->removeItem(itemId);
    updateStatsLabel();
    queueAutomaticPage();
}

QCoro::Task<QList<MediaItem>> LibraryView::enrichPlaylistItemsForRemoval(
    QList<MediaItem> items, int generation)
{
    if (m_currentMode != LibraryMode || m_currentMediaItem.type != "Playlist" ||
        m_currentLibraryId.trimmed().isEmpty()) {
        co_return items;
    }

    const QString playlistId = m_currentLibraryId;

    bool hasMissingPlaylistEntryIds = false;
    for (MediaItem& item : items) {
        item.playlistId = playlistId;
        if (item.playlistItemId.trimmed().isEmpty()) {
            hasMissingPlaylistEntryIds = true;
        }
    }

    if (!m_core || !m_core->adminService()) {
        co_return items;
    }

    QPointer<LibraryView> guard(this);
    if (hasMissingPlaylistEntryIds && !m_playlistEntryIdsFetched) {
        try {
            const QJsonObject response =
                co_await m_core->adminService()->getPlaylistItems(playlistId);
            if (!guard || generation != m_requestGeneration)
                co_return items;

            const QJsonArray playlistItems = response.value("Items").toArray();
            for (const QJsonValue& value : playlistItems) {
                const QJsonObject obj = value.toObject();
                const QString itemId = obj.value("Id").toString().trimmed();
                const QString entryId = obj.value("PlaylistItemId").toString().trimmed();
                if (!itemId.isEmpty() && !entryId.isEmpty())
                    m_playlistEntryIds[itemId].append(entryId);
            }
            for (const auto& item : std::as_const(m_loadedItems)) {
                auto entries = m_playlistEntryIds.find(item.id);
                if (entries != m_playlistEntryIds.end())
                    entries->removeOne(item.playlistItemId);
            }
        } catch (const std::exception& e) {
            if (!guard || generation != m_requestGeneration)
                co_return items;
            qWarning() << "[LibraryView] Failed to fetch playlist entry ids"
                       << "| playlistId=" << playlistId << "| error=" << e.what();
        }
        m_playlistEntryIdsFetched = true;
    }

    for (const MediaItem& item : std::as_const(items)) {
        auto entries = m_playlistEntryIds.find(item.id);
        if (entries != m_playlistEntryIds.end() && !item.playlistItemId.trimmed().isEmpty())
            entries->removeOne(item.playlistItemId);
    }

    int enrichedCount = 0;
    for (MediaItem& item : items) {
        if (!item.playlistItemId.trimmed().isEmpty())
            continue;
        auto entries = m_playlistEntryIds.find(item.id);
        if (entries != m_playlistEntryIds.end() && !entries->isEmpty()) {
            item.playlistItemId = entries->takeFirst();
            ++enrichedCount;
        }
    }
    qDebug() << "[LibraryView] Playlist entry ids enriched"
             << "| playlistId=" << playlistId << "| itemCount=" << items.size()
             << "| enrichedCount=" << enrichedCount;
    co_return items;
}




QString LibraryView::currentPreferenceTargetId() const
{
    if (m_currentMode == PersonMode)
    {
        return m_currentPersonId;
    }

    if (m_currentMode == LibraryMode)
    {
        return m_currentLibraryId;
    }

    return QString();
}

void LibraryView::applyViewMode(bool isTile)
{
    const bool music = m_currentMediaItem.collectionType == QLatin1String("music");
    const bool automatic = !currentPreferenceTargetId().isEmpty() &&
        !LibraryArtworkManager::instance()->hasManualOverride(currentPreferenceTargetId());
    m_viewSwitchBtn->setAlbumOnly(music);
    m_viewSwitchBtn->setFollowDefaultAvailable(!currentPreferenceTargetId().isEmpty());
    m_viewSwitchBtn->setMode(automatic ? ArtworkViewButton::FollowDefault :
        isTile ? ArtworkViewButton::Landscape : ArtworkViewButton::Portrait);
    if (music) {
        m_mediaGrid->setCardStyle(MediaCardDelegate::AlbumCover);
        return;
    }
    m_mediaGrid->setCardStyle(isTile ? MediaCardDelegate::LibraryTile : MediaCardDelegate::Poster);
}

void LibraryView::saveSortPreference()
{
    QString sid = m_core->serverManager()->activeProfile().id;
    QString targetId = currentPreferenceTargetId();
    if (sid.isEmpty() || targetId.isEmpty())
        return;

    auto *store = ConfigStore::instance();
    store->set(ConfigKeys::forLibrary(sid, targetId, ConfigKeys::LibrarySortIndex), m_sortButton->currentIndex());
    store->set(ConfigKeys::forLibrary(sid, targetId, ConfigKeys::LibrarySortDescending), m_sortButton->isDescending());
    qDebug() << "[LibraryView] Sort preference saved:"
             << "server=" << sid << "target=" << targetId << "index=" << m_sortButton->currentIndex()
             << "desc=" << m_sortButton->isDescending();
}

void LibraryView::restoreSortPreference()
{
    QString sid = m_core->serverManager()->activeProfile().id;
    QString targetId = currentPreferenceTargetId();
    if (sid.isEmpty() || targetId.isEmpty())
        return;

    auto *store = ConfigStore::instance();
    int savedIndex = store->get<int>(ConfigKeys::forLibrary(sid, targetId, ConfigKeys::LibrarySortIndex), 0);
    bool savedDesc = store->get<bool>(ConfigKeys::forLibrary(sid, targetId, ConfigKeys::LibrarySortDescending), true);

    m_sortButton->blockSignals(true);
    m_sortButton->setCurrentIndex(savedIndex);
    m_sortButton->setDescending(savedDesc);
    m_sortButton->blockSignals(false);

    qDebug() << "[LibraryView] Sort preference restored:"
             << "server=" << sid << "target=" << targetId << "index=" << savedIndex << "desc=" << savedDesc;
}

void LibraryView::saveViewPreference(bool isTile)
{
    QString sid = m_core->serverManager()->activeProfile().id;
    QString targetId = currentPreferenceTargetId();
    if (sid.isEmpty() || targetId.isEmpty())
        return;

    const QString viewMode =
        isTile ? QStringLiteral("tile") : QStringLiteral("poster");

    auto *store = ConfigStore::instance();
    store->set(ConfigKeys::forLibrary(sid, targetId, ConfigKeys::LibraryViewMode), viewMode);

    qDebug() << "[LibraryView] View preference saved:"
             << "server=" << sid << "target=" << targetId << "mode=" << viewMode;
}

void LibraryView::restoreViewPreference()
{
    auto *store = ConfigStore::instance();
    const QString defaultViewMode =
        LibraryArtworkManager::instance()->fallbackViewMode();

    QString sid = m_core->serverManager()->activeProfile().id;
    QString targetId = currentPreferenceTargetId();
    QString viewMode = defaultViewMode;

    if (!sid.isEmpty() && !targetId.isEmpty())
    {
        viewMode =
            store->get<QString>(ConfigKeys::forLibrary(sid, targetId, ConfigKeys::LibraryViewMode),
                                defaultViewMode);
        qDebug() << "[LibraryView] View preference restored:"
                 << "server=" << sid << "target=" << targetId << "mode=" << viewMode
                 << "default=" << defaultViewMode;
    }
    else
    {
        qDebug() << "[LibraryView] View preference fallback to default:"
                 << "mode=" << defaultViewMode;
    }

    if (viewMode.isEmpty()) viewMode = defaultViewMode;
    auto* artwork = LibraryArtworkManager::instance();
    if (!artwork->hasManualOverride(targetId) && artwork->enabled() && artwork->layout(targetId) != ArtworkPolicyUtils::Layout::Default)
        applyViewMode(artwork->layout(targetId) == ArtworkPolicyUtils::Layout::Landscape);
    else applyViewMode(viewMode == QLatin1String("tile"));
}

void LibraryView::saveTabPreference()
{
    if (m_currentMode != LibraryMode || !m_tabGroup)
        return;

    const QString sid = m_core->serverManager()->activeProfile().id;
    const QString targetId = currentPreferenceTargetId();
    const int tabIndex = m_tabGroup->checkedId();
    if (sid.isEmpty() || targetId.isEmpty() || tabIndex < 0)
        return;

    ConfigStore::instance()->set(
        ConfigKeys::forLibrary(sid, targetId, ConfigKeys::LibraryTabIndex), tabIndex);

    qDebug() << "[LibraryView] Tab preference saved:"
             << "server=" << sid << "target=" << targetId << "index=" << tabIndex;
}

void LibraryView::restoreTabPreference()
{
    if (m_currentMode != LibraryMode || !m_tabGroup)
        return;

    const QString sid = m_core->serverManager()->activeProfile().id;
    const QString targetId = currentPreferenceTargetId();
    if (sid.isEmpty() || targetId.isEmpty())
        return;

    const int savedIndex = ConfigStore::instance()->get<int>(
        ConfigKeys::forLibrary(sid, targetId, ConfigKeys::LibraryTabIndex), 0);
    QAbstractButton *savedButton = m_tabGroup->button(savedIndex);
    const int restoredIndex = savedButton ? savedIndex : 0;
    if (!savedButton)
        savedButton = m_tabGroup->button(0);

    m_tabGroup->blockSignals(true);
    if (savedButton)
        savedButton->setChecked(true);
    m_tabGroup->blockSignals(false);

    qDebug() << "[LibraryView] Tab preference restored:"
             << "server=" << sid << "target=" << targetId
             << "savedIndex=" << savedIndex << "restoredIndex=" << restoredIndex;
}
