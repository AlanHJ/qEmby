#include "dashboardview.h"

#include "../../components/horizontallistviewgallery.h"
#include "../../components/mediacarouselwidget.h"
#include "../../components/detailcontentwidget.h"
#include "../../components/libraryactionmenu.h"
#include "../../components/mediaimageeditdialog.h"
#include "../../components/moderntoast.h"
#include "../../components/mediasectionwidget.h"
#include "../../managers/libraryartworkmanager.h"
#include "../../utils/dashboardrequestlimitutils.h"
#include "../../utils/dashboardsectionorderutils.h"
#include "../../utils/featuredmediautils.h"
#include "../../utils/mediaitemutils.h"
#include "../../utils/resumeitemresolver.h"
#include "../../utils/smoothscrollcontroller.h"
#include "../../utils/textwraputils.h"
#include "../media/mediacarddelegate.h"
#include "../media/medialistmodel.h"
#include <QApplication>
#include <QDebug>
#include <QHBoxLayout>
#include <QLabel>
#include <QListView>
#include <QPointer>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QShowEvent>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <utility>
#include <config/config_keys.h>
#include <config/configstore.h>
#include <qembycore.h>
#include <services/admin/adminservice.h>
#include <services/manager/servermanager.h>
#include <services/media/mediaservice.h>

namespace {

bool isLibraryNavigationItem(const MediaItem& item)
{
    return item.type == "BoxSet" || item.type == "Playlist" ||
           item.type == "Folder";
}

MediaCardDelegate::CardStyle dashboardGalleryStyle()
{
    const bool isTile =
        LibraryArtworkManager::instance()->fallbackViewMode() == QLatin1String("tile");
    return isTile ? MediaCardDelegate::LibraryTile
                  : MediaCardDelegate::Poster;
}

int dashboardGalleryHeight(MediaCardDelegate::CardStyle style)
{
    return style == MediaCardDelegate::LibraryTile ? 230 : 300;
}

} 

DashboardView::DashboardView(QEmbyCore* core, QWidget* parent)
    : BaseView(core, parent)
{
    setObjectName("dashboard-view");

    m_libraryDelegate =
        new MediaCardDelegate(MediaCardDelegate::LibraryTile, this);
    m_libraryDelegate->setShowMoreButtonForNonPlayableTiles(true);

    connect(m_libraryDelegate, &MediaCardDelegate::playRequested, this,
            &BaseView::handlePlayRequested);
    connect(m_libraryDelegate, &MediaCardDelegate::favoriteRequested, this,
            &BaseView::handleFavoriteRequested);
    connect(m_libraryDelegate, &MediaCardDelegate::moreMenuRequested, this,
            &BaseView::handleMoreMenuRequested);

    setupUi();

    if (m_core && m_core->mediaService()) {
        connect(m_core->mediaService(), &MediaService::itemDetailFetched, this,
                [this](const MediaItem& item, const QString& serverId,
                       const QString& userId) {
                    if (currentDashboardContextKey() !=
                        serverId + QLatin1Char('|') + userId) {
                        return;
                    }
                    if (m_recommendGallery) {
                        m_recommendGallery->updateItem(item);
                    }
                    if (m_featuredCarousel) {
                        m_featuredCarousel->updateItem(item);
                    }
                });
    }

    connect(m_libraryListView, &QListView::clicked, this,
            [this](const QModelIndex& index) {
                const MediaItem item = m_libraryModel->getItem(index);
                Q_EMIT navigateToLibrary(item.id, item.name);
            });

    connect(ConfigStore::instance(), &ConfigStore::valueChanged, this,
            [this](const QString& key, const QVariant& value) {
                const QString sid = currentServerId();
                if (key == ConfigKeys::forServer(sid, ConfigKeys::ShowMediaCarousel)) {
                    applyCarouselPreference(isVisible());
                    return;
                }
                if (key == ConfigKeys::forServer(sid, ConfigKeys::MediaCarouselHeightPercent)) {
                    qDebug() << "[DashboardView] Carousel height preference changed"
                             << "| heightPercent=" << value.toInt();
                    updateCarouselHeight();
                    return;
                }
                if (key == ConfigKeys::forServer(sid, ConfigKeys::MediaCarouselCount)) {
                    
                    
                    ++m_featuredLoadGeneration;
                    m_featuredLoading = false;
                    m_featuredNeedsRefresh = true;
                    m_featuredCarousel->setSelectionLoading(false);
                    qDebug() << "[DashboardView] Carousel count changed; reusing daily selection"
                             << "| configuredCount=" << value.toInt()
                             << "| carouselGeneration=" << m_featuredLoadGeneration;
                    applyCarouselPreference(isVisible());
                    return;
                }
                if (key == ConfigKeys::forServer(sid, ConfigKeys::HiddenHomeLibraries)) {
                    applyLibraryVisibility();
                    return;
                }
                const QString customOrderEnabledKey = ConfigKeys::forServer(
                    sid, ConfigKeys::CustomHomeSectionOrderEnabled);
                const QString homeSectionOrderKey =
                    ConfigKeys::forServer(sid, ConfigKeys::HomeSectionOrder);

                if (key == customOrderEnabledKey || key == homeSectionOrderKey) {
                    applyDashboardSectionOrder();
                    if (isVisible()) {
                        launchDashboardTask(loadDashboardData(CarouselRefreshPolicy::Reuse));
                    }
                    return;
                }

                if (key == ConfigKeys::DefaultLibraryView ||
                    key == ConfigKeys::forServer(sid, ConfigKeys::ArtworkLayoutMode) ||
                    key == ConfigKeys::forServer(sid, ConfigKeys::ShowLiveTv) ||
                    key == ConfigKeys::forServer(sid, ConfigKeys::ShowMusic) ||
                    key == ConfigKeys::forServer(
                               sid, ConfigKeys::ShowContinueWatching) ||
                    key ==
                        ConfigKeys::forServer(sid, ConfigKeys::ShowLatestAdded) ||
                    key ==
                        ConfigKeys::forServer(sid, ConfigKeys::ShowRecommended) ||
                    key == ConfigKeys::forServer(
                               sid, ConfigKeys::ShowCompletedWatching) ||
                    key == ConfigKeys::forServer(
                               sid, ConfigKeys::ContinueWatchingRequestLimit) ||
                    key == ConfigKeys::forServer(
                               sid, ConfigKeys::LatestMediaRequestLimit) ||
                    key == ConfigKeys::forServer(
                               sid, ConfigKeys::RecommendedRequestLimit) ||
                    key == ConfigKeys::forServer(
                               sid, ConfigKeys::CompletedWatchingRequestLimit) ||
                    key == ConfigKeys::forServer(
                               sid, ConfigKeys::ShowMediaLibraries) ||
                    key ==
                        ConfigKeys::forServer(sid, ConfigKeys::ShowEachLibrary)) {
                    if (isVisible()) {
                        launchDashboardTask(loadDashboardData(CarouselRefreshPolicy::Reuse));
                    }
                }
            });

    applyDashboardSectionOrder();
    m_dashboardContextKey = currentDashboardContextKey();

    if (m_core && m_core->serverManager()) {
        connect(m_core->serverManager(), &ServerManager::activeServerChanged,
                this, [this](const ServerProfile&) {
                    const QString nextContextKey = currentDashboardContextKey();
                    if (nextContextKey == m_dashboardContextKey) {
                        return;
                    }

                    qDebug() << "[DashboardView] Dashboard context changed, "
                                "clearing stale home content"
                             << "| hasActiveSession=" << !nextContextKey.isEmpty()
                             << "| previousHadActiveSession="
                             << !m_dashboardContextKey.isEmpty();

                    m_dashboardContextKey = nextContextKey;
                    ++m_loadGeneration;
                    clearDashboardState(true);
                    applyDashboardSectionOrder();

                    if (!nextContextKey.isEmpty() && isVisible()) {
                        launchDashboardTask(loadDashboardData());
                    }
                });
    }
}

void DashboardView::launchDashboardTask(QCoro::Task<void>&& task)
{
    QCoro::connect(std::move(task), this, []() {});
}

void DashboardView::setupUi()
{
    auto* dashLayout = new QVBoxLayout(this);
    dashLayout->setContentsMargins(0, 0, 0, 0);

    m_mainScrollArea = new QScrollArea(this);
    m_mainScrollArea->setObjectName("dashboard-scroll");
    m_mainScrollArea->setWidgetResizable(true);
    m_mainScrollArea->setFrameShape(QFrame::NoFrame);
    m_mainScrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto* container = new DetailContentWidget(m_mainScrollArea);
    container->setObjectName("dashboard-container");

    m_containerLayout = new QVBoxLayout(container);
    m_containerLayout->setContentsMargins(20, 20, 20, 20);
    m_containerLayout->setSpacing(0);

    m_featuredCarousel = new MediaCarouselWidget(
        m_core ? m_core->mediaService() : nullptr, container);
    container->setBackdropFadeAnchor(m_featuredCarousel);
    m_featuredCarousel->setBackdropSource(container);
    connect(m_featuredCarousel, &MediaCarouselWidget::backdropChanged,
            container, &DetailContentWidget::setBackdropWithTransition);
    connect(m_featuredCarousel, &MediaCarouselWidget::itemClicked, this,
            [this](const MediaItem& item) {
                Q_EMIT navigateToDetail(item.id, item.name, item);
            });
    connect(m_featuredCarousel, &MediaCarouselWidget::changeSelectionRequested, this,
            [this]() { applyCarouselPreference(true, CarouselRefreshPolicy::NewSelection); });

    const MediaCardDelegate::CardStyle galleryStyle = dashboardGalleryStyle();

    auto connectGallerySignals = [this](HorizontalListViewGallery* gallery) {
        gallery->listView()->setProperty("isHorizontalListView", true);
        gallery->listView()->viewport()->installEventFilter(this);

        connect(gallery, &HorizontalListViewGallery::itemClicked, this,
                [this, gallery](const MediaItem& item) {
                    qDebug() << "[DashboardView] Gallery card clicked"
                             << "| section="
                             << (gallery == m_recommendGallery ? "recommended"
                                 : gallery == m_latestGallery ? "latest"
                                 : gallery == m_resumeGallery ? "resume"
                                                              : "completed")
                             << "| itemId=" << item.id
                             << "| title=" << item.name
                             << "| hasPrimaryImage="
                             << !item.images.primaryTag.isEmpty();
                    if (item.type == QLatin1String("TvChannel")) {
                        handlePlayRequested(item);
                    } else if (isLibraryNavigationItem(item)) {
                        Q_EMIT navigateToLibrary(item.id, item.name);
                    } else {
                        Q_EMIT navigateToDetail(item.id, item.name, item);
                    }
                });
        connect(gallery, &HorizontalListViewGallery::playRequested, this,
                &BaseView::handlePlayRequested);
        connect(gallery, &HorizontalListViewGallery::favoriteRequested, this,
                &BaseView::handleFavoriteRequested);
        connect(gallery, &HorizontalListViewGallery::moreMenuRequested, this,
                &BaseView::handleMoreMenuRequested);
    };

    auto createGallerySection =
        [this, container, &connectGallerySignals](
            QWidget* header, HorizontalListViewGallery** outGallery,
            MediaCardDelegate::CardStyle style) {
            auto* section = new QWidget(container);
            auto* layout = new QVBoxLayout(section);
            layout->setContentsMargins(0, 0, 0, 0);
            layout->setSpacing(0);
            layout->addWidget(header);

            *outGallery = new HorizontalListViewGallery(m_core, section);
            (*outGallery)->setFixedHeight(dashboardGalleryHeight(style));
            (*outGallery)->setCardStyle(style);
            connectGallerySignals(*outGallery);

            layout->addWidget(*outGallery);
            return section;
        };

    m_resumeHeader = createSectionHeader(tr("Continue Watching"), "resume");
    
    m_resumeSection =
        createGallerySection(m_resumeHeader, &m_resumeGallery,
                             MediaCardDelegate::LibraryTile);
    m_resumeGallery->setLibraryArtworkPolicyEnabled(false);

    m_latestHeader = createSectionHeader(tr("Latest Media"), "latest");
    m_latestSection =
        createGallerySection(m_latestHeader, &m_latestGallery, galleryStyle);

    m_recommendHeader = createSectionHeader(tr("Recommended"), "recommended");
    m_recommendSection = createGallerySection(m_recommendHeader,
                                               &m_recommendGallery, galleryStyle);

    m_completedHeader =
        createSectionHeader(tr("Completed Watching"), "played");
    m_completedSection = createGallerySection(m_completedHeader,
                                              &m_completedGallery, galleryStyle);

    auto resourceHeader = [this, container](QString title, bool music) {
        auto* header = new QWidget(container);
        auto* layout = new QHBoxLayout(header);
        layout->setContentsMargins(0, 0, 20, 0);
        auto* label = new QLabel(title, header);
        label->setObjectName("dashboard-section-title");
        layout->addWidget(label, 1);
        auto* refresh = new QPushButton(tr("Refresh"), header);
        layout->addWidget(refresh);
        connect(refresh, &QPushButton::clicked, this, [this, music]() {
            launchDashboardTask(loadResourceSection(music, m_loadGeneration));
        });
        return header;
    };
    auto* liveTitle = resourceHeader(tr("Live TV"), false);
    m_liveTvSection = createGallerySection(liveTitle, &m_liveTvGallery,
                                          MediaCardDelegate::LibraryTile);
    m_liveTvGallery->setLibraryArtworkPolicyEnabled(false);
    auto* musicTitle = resourceHeader(tr("Music"), true);
    m_musicSection = createGallerySection(musicTitle, &m_musicGallery, MediaCardDelegate::AlbumCover);
    m_musicGallery->setFixedHeight(240);

    m_libraryGridSection = new QWidget(container);
    auto* libraryGridLayout = new QVBoxLayout(m_libraryGridSection);
    libraryGridLayout->setContentsMargins(0, 0, 0, 0);
    libraryGridLayout->setSpacing(0);

    m_libraryTitle = new QLabel(tr("All Libraries"), m_libraryGridSection);
    m_libraryTitle->setObjectName("dashboard-section-title");
    m_libraryListView = createGridListView(&m_libraryModel);

    libraryGridLayout->addWidget(m_libraryTitle);
    libraryGridLayout->addWidget(m_libraryListView);

    m_librarySectionsContainer = new QWidget(container);
    m_librarySectionsLayout = new QVBoxLayout(m_librarySectionsContainer);
    m_librarySectionsLayout->setContentsMargins(0, 0, 0, 0);
    m_librarySectionsLayout->setSpacing(0);

    m_containerLayout->addWidget(m_featuredCarousel);
    m_containerLayout->addWidget(m_resumeSection);
    m_containerLayout->addWidget(m_latestSection);
    m_containerLayout->addWidget(m_recommendSection);
    m_containerLayout->addWidget(m_completedSection);
    m_containerLayout->addWidget(m_liveTvSection);
    m_containerLayout->addWidget(m_musicSection);
    m_containerLayout->addWidget(m_libraryGridSection);
    m_containerLayout->addWidget(m_librarySectionsContainer);
    m_containerLayout->addStretch();

    m_resumeSection->hide();
    m_latestSection->hide();
    m_recommendSection->hide();
    m_completedSection->hide();
    m_liveTvSection->hide();
    m_musicSection->hide();
    m_libraryGridSection->hide();
    m_librarySectionsContainer->hide();

    m_mainScrollArea->setWidget(container);
    dashLayout->addWidget(m_mainScrollArea);

    m_vScrollController =
        new SmoothScrollController(m_mainScrollArea->verticalScrollBar(), this);
    m_vScrollController->setDuration(160);

    m_mainScrollArea->viewport()->installEventFilter(this);
    updateCarouselHeight();
}

void DashboardView::updateCarouselHeight()
{
    if (!m_mainScrollArea || !m_featuredCarousel) return;
    
    
    const int viewportHeight = m_mainScrollArea->viewport()->height();
    if (viewportHeight <= 0) return;
    const int configuredPercent = ConfigStore::instance()->get<int>(
        ConfigKeys::forServer(currentServerId(), ConfigKeys::MediaCarouselHeightPercent), 50);
    
    
    const int heightPercent = configuredPercent == 35 || configuredPercent == 65
        ? configuredPercent : 50;
    
    
    m_featuredCarousel->setPreferredHeight(qRound(viewportHeight * (heightPercent / 100.0)));
}

void DashboardView::applyDashboardSectionOrder()
{
    if (!m_containerLayout) {
        return;
    }

    const QString sid = currentServerId();
    if (!sid.isEmpty()) {
        auto* store = ConfigStore::instance();
        const QString customOrderEnabledKey = ConfigKeys::forServer(
            sid, ConfigKeys::CustomHomeSectionOrderEnabled);
        const QString homeSectionOrderKey =
            ConfigKeys::forServer(sid, ConfigKeys::HomeSectionOrder);

        if (store->get<bool>(customOrderEnabledKey, false)) {
            const QStringList rawOrder =
                store->get<QStringList>(homeSectionOrderKey, {});
            if (!rawOrder.isEmpty()) {
                const QStringList normalizedOrder =
                    DashboardSectionOrderUtils::normalizeSectionOrder(rawOrder);
                if (normalizedOrder != rawOrder) {
                    store->set(homeSectionOrderKey, normalizedOrder);
                }
            }
        }
    }

    
    int insertIndex = m_featuredCarousel ? 1 : 0;
    for (const QString& sectionId : dashboardSectionOrder()) {
        QWidget* widget = sectionWidgetForId(sectionId);
        if (widget) {
            m_containerLayout->insertWidget(insertIndex++, widget);
        }
    }
}

QStringList DashboardView::dashboardSectionOrder() const
{
    const QString sid = currentServerId();
    if (sid.isEmpty()) {
        return DashboardSectionOrderUtils::defaultSectionOrder();
    }

    auto* store = ConfigStore::instance();
    const QString customOrderEnabledKey = ConfigKeys::forServer(
        sid, ConfigKeys::CustomHomeSectionOrderEnabled);
    if (!store->get<bool>(customOrderEnabledKey, false)) {
        return DashboardSectionOrderUtils::defaultSectionOrder();
    }

    const QString homeSectionOrderKey =
        ConfigKeys::forServer(sid, ConfigKeys::HomeSectionOrder);
    return DashboardSectionOrderUtils::normalizeSectionOrder(
        store->get<QStringList>(homeSectionOrderKey,
                                DashboardSectionOrderUtils::defaultSectionOrder()));
}

QString DashboardView::currentServerId() const
{
    if (!m_core || !m_core->serverManager()) {
        return {};
    }

    const ServerProfile profile = m_core->serverManager()->activeProfile();
    return profile.isValid() ? profile.id : QString();
}

QString DashboardView::currentDashboardContextKey() const
{
    if (!m_core || !m_core->serverManager()) {
        return {};
    }

    const ServerProfile profile = m_core->serverManager()->activeProfile();
    if (!profile.isValid() || profile.id.trimmed().isEmpty()) {
        return {};
    }

    return profile.id + QLatin1Char('|') + profile.userId;
}

QWidget* DashboardView::sectionWidgetForId(const QString& sectionId) const
{
    if (sectionId == QLatin1String(DashboardSectionOrderUtils::LiveTvSectionId))
        return m_liveTvSection;
    if (sectionId == QLatin1String(DashboardSectionOrderUtils::MusicSectionId))
        return m_musicSection;
    if (sectionId == QLatin1String(
                         DashboardSectionOrderUtils::ContinueWatchingSectionId)) {
        return m_resumeSection;
    }
    if (sectionId ==
        QLatin1String(DashboardSectionOrderUtils::LatestMediaSectionId)) {
        return m_latestSection;
    }
    if (sectionId ==
        QLatin1String(DashboardSectionOrderUtils::RecommendedSectionId)) {
        return m_recommendSection;
    }
    if (sectionId == QLatin1String(
                         DashboardSectionOrderUtils::CompletedWatchingSectionId)) {
        return m_completedSection;
    }
    if (sectionId ==
        QLatin1String(DashboardSectionOrderUtils::AllLibrariesSectionId)) {
        return m_libraryGridSection;
    }
    if (sectionId == QLatin1String(
                         DashboardSectionOrderUtils::
                             EachLibrarySectionsSectionId)) {
        return m_librarySectionsContainer;
    }

    return nullptr;
}

void DashboardView::clearLibraryGallerySections()
{
    if (!m_librarySectionsLayout) {
        return;
    }

    for (MediaSectionWidget* section : std::as_const(m_libraryGalleries)) {
        if (!section) {
            continue;
        }

        m_librarySectionsLayout->removeWidget(section);
        section->hide();
        section->deleteLater();
    }

    m_libraryGalleries.clear();
}

void DashboardView::clearDashboardState(bool resetScrollPositions)
{
    ++m_featuredLoadGeneration;
    m_featuredLoaded = false;
    m_featuredLoading = false;
    m_featuredNeedsRefresh = false;
    m_featuredSelection = {};
    m_featuredRequestDate = {};
    m_featuredUnavailableIds.clear();
    m_homeLibraries.clear();
    if (m_featuredCarousel) {
        m_featuredCarousel->setSelectionLoading(false);
        m_featuredCarousel->setItems({});
    }
    clearDashboardGallery(m_resumeGallery);
    clearDashboardGallery(m_latestGallery);
    clearDashboardGallery(m_recommendGallery);
    clearDashboardGallery(m_completedGallery);
    clearDashboardGallery(m_liveTvGallery);
    clearDashboardGallery(m_musicGallery);
    m_liveTvSection->hide();
    m_musicSection->hide();

    if (m_resumeSection) {
        m_resumeSection->setVisible(false);
    }
    if (m_latestSection) {
        m_latestSection->setVisible(false);
    }
    if (m_recommendSection) {
        m_recommendSection->setVisible(false);
    }
    if (m_completedSection) {
        m_completedSection->setVisible(false);
    }

    if (m_libraryModel) {
        m_libraryModel->setItems(QList<MediaItem> {});
        m_libraryModel->clearImageCache();
    }
    resetListViewScrollPosition(m_libraryListView);
    if (m_libraryGridSection) {
        m_libraryGridSection->setVisible(false);
    }

    clearLibraryGallerySections();
    if (m_librarySectionsContainer) {
        m_librarySectionsContainer->setVisible(false);
    }

    adjustLibraryGridHeight();

    if (resetScrollPositions) {
        resetDashboardScrollPositions();
    }
}

void DashboardView::resetDashboardScrollPositions()
{
    if (m_vScrollController) {
        m_vScrollController->scrollTo(0, false);
    } else if (m_mainScrollArea && m_mainScrollArea->verticalScrollBar()) {
        m_mainScrollArea->verticalScrollBar()->setValue(
            m_mainScrollArea->verticalScrollBar()->minimum());
    }

    resetDashboardGalleryScrollPosition(m_resumeGallery);
    resetDashboardGalleryScrollPosition(m_latestGallery);
    resetDashboardGalleryScrollPosition(m_recommendGallery);
    resetDashboardGalleryScrollPosition(m_completedGallery);
    resetListViewScrollPosition(m_libraryListView);

    for (MediaSectionWidget* section : std::as_const(m_libraryGalleries)) {
        if (section && section->gallery()) {
            resetDashboardGalleryScrollPosition(section->gallery());
        }
    }
}

void DashboardView::clearDashboardGallery(HorizontalListViewGallery* gallery)
{
    if (!gallery) {
        return;
    }

    gallery->setLoading(false);
    gallery->setItems(QList<MediaItem> {});
    gallery->clearImageCache();
    resetListViewScrollPosition(gallery->listView());
}

void DashboardView::resetDashboardGalleryScrollPosition(
    HorizontalListViewGallery* gallery) const
{
    if (!gallery) {
        return;
    }

    resetListViewScrollPosition(gallery->listView());
}

void DashboardView::resetListViewScrollPosition(QListView* listView) const
{
    if (!listView) {
        return;
    }

    if (QScrollBar* horizontalBar = listView->horizontalScrollBar()) {
        horizontalBar->setValue(horizontalBar->minimum());
    }
    if (QScrollBar* verticalBar = listView->verticalScrollBar()) {
        verticalBar->setValue(verticalBar->minimum());
    }
}

void DashboardView::scrollToTop()
{
    resetDashboardScrollPositions();
}

QWidget* DashboardView::createSectionHeader(const QString& title,
                                            const QString& type)
{
    auto* w = new QWidget(this);
    auto* l = new QHBoxLayout(w);
    l->setContentsMargins(0, 0, 0, 0);

    auto* label = new QLabel(title, w);
    label->setObjectName("dashboard-section-title");

    auto* btn = new QPushButton(tr("See All >"), w);
    btn->setObjectName("section-more-btn");
    btn->setCursor(Qt::PointingHandCursor);

    connect(btn, &QPushButton::clicked, this,
            [this, type, title]() { Q_EMIT navigateToCategory(type, title); });

    l->addWidget(label);
    l->addStretch();
    l->addWidget(btn);

    return w;
}

QListView* DashboardView::createGridListView(MediaListModel** outModel)
{
    auto* listView = new QListView(this);
    listView->setSelectionMode(QAbstractItemView::NoSelection);
    listView->setViewMode(QListView::IconMode);
    listView->setFlow(QListView::LeftToRight);
    listView->setWrapping(true);
    listView->setSpacing(0);
    listView->setMovement(QListView::Static);
    listView->setResizeMode(QListView::Adjust);
    listView->setUniformItemSizes(true);
    listView->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    listView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    listView->setFrameShape(QFrame::NoFrame);
    listView->setMouseTracking(true);
    listView->viewport()->setAttribute(Qt::WA_Hover);
    listView->viewport()->installEventFilter(this);
    listView->setStyleSheet(
        "QListView { background: transparent; outline: none; }");

    *outModel = new MediaListModel(500, m_core, this);
    listView->setModel(*outModel);
    listView->setItemDelegate(m_libraryDelegate);
    return listView;
}

bool DashboardView::eventFilter(QObject* obj, QEvent* event)
{
    if (m_mainScrollArea && obj == m_mainScrollArea->viewport() &&
        (event->type() == QEvent::Resize || event->type() == QEvent::Show)) {
        updateCarouselHeight();
    }

    if (m_libraryListView && obj == m_libraryListView->viewport() &&
        event->type() == QEvent::ToolTip) {
        return TextWrapUtils::showWrappedMediaItemToolTip(m_libraryListView,
                                                          event);
    }

    if (event->type() == QEvent::Wheel) {
        const bool isHorizontalViewport =
            obj->parent() &&
            obj->parent()->property("isHorizontalListView").toBool();
        const bool isMainViewport = (obj == m_mainScrollArea->viewport());

        if (isHorizontalViewport || isMainViewport) {
            auto* we = static_cast<QWheelEvent*>(event);
            if (m_vScrollController) {
                m_vScrollController->scrollByWheelEvent(we, Qt::Vertical);
            }
            return true;
        }
    }

    return QWidget::eventFilter(obj, event);
}

void DashboardView::adjustLibraryGridHeight()
{
    if (!m_libraryListView || !m_libraryModel) {
        return;
    }

    const int count = m_libraryModel->rowCount();
    if (count == 0) {
        m_libraryListView->setFixedHeight(0);
        return;
    }

    m_libraryListView->setSpacing(0);

    const int padding = 40;
    const int scrollBarWidth =
        qApp->style()->pixelMetric(QStyle::PM_ScrollBarExtent);
    int availableWidth = width() - padding - scrollBarWidth;
    if (availableWidth < 100) {
        availableWidth = 100;
    }

    const int defaultCellWidth = 196;
    const int tolerance = 10;

    int cols = (availableWidth + tolerance) / defaultCellWidth;
    if (cols < 1) {
        cols = 1;
    }

    const int cellWidth = availableWidth / cols;
    const int remainder = availableWidth - (cols * cellWidth);
    const int leftPad = remainder / 2;
    const int rightPad = remainder - leftPad;

    m_libraryListView->setStyleSheet(
        QString("QListView { background: transparent; outline: none; "
                "padding-left: %1px; padding-right: %2px; }")
            .arg(leftPad)
            .arg(rightPad));

    const int imgWidth = cellWidth - 16;
    const int imgHeight = qRound(imgWidth * 9.0 / 16.0);
    const int cellHeight = imgHeight + 16 + 26;

    m_libraryModel->setImageMaxWidth(qRound(imgWidth * devicePixelRatioF()));
    m_libraryDelegate->setTileSize(QSize(cellWidth, cellHeight));
    m_libraryListView->doItemsLayout();

    const int rows = (count + cols - 1) / cols;
    m_libraryListView->setFixedHeight(rows * cellHeight);
}

void DashboardView::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    adjustLibraryGridHeight();
}

void DashboardView::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    updateCarouselHeight();
    
    
    launchDashboardTask(loadDashboardData(CarouselRefreshPolicy::Reuse));
}

bool DashboardView::isManageableDashboardLibraryCard(const MediaItem& item) const
{
    if (!m_libraryModel || item.id.trimmed().isEmpty()) {
        return false;
    }

    const QString normalizedCollectionType = item.collectionType.trimmed().toLower();
    if (normalizedCollectionType == "playlists" ||
        normalizedCollectionType == "boxsets") {
        return false;
    }

    const QString normalizedType = item.type.trimmed().toLower();
    if (normalizedType == "playlist" || normalizedType == "boxset") {
        return false;
    }

    for (int row = 0; row < m_libraryModel->rowCount(); ++row) {
        const QModelIndex index = m_libraryModel->index(row, 0);
        if (!index.isValid()) {
            continue;
        }

        if (m_libraryModel->getItem(index).id == item.id) {
            return true;
        }
    }

    return false;
}

CardContextMenuRequest DashboardView::showCardContextMenu(
    const MediaItem& item, const QPoint& globalPos)
{
    const bool canShowLibraryMenu =
        isManageableDashboardLibraryCard(item) && m_core &&
        m_core->serverManager() &&
        m_core->serverManager()->activeProfile().isValid() &&
        m_core->serverManager()->activeProfile().isAdmin;
    if (!canShowLibraryMenu) {
        return BaseView::showCardContextMenu(item, globalPos);
    }

    VirtualFolder folder;
    folder.itemId = item.id;
    folder.name = item.name;

    LibraryActionMenu menu(folder, false, this);
    const LibraryContextMenuRequest libraryRequest = menu.execRequest(globalPos);

    CardContextMenuRequest request;
    switch (libraryRequest.action) {
    case LibraryContextMenuAction::None:
        return request;
    case LibraryContextMenuAction::EditImages:
        request.action = CardContextMenuAction::EditImages;
        return request;
    case LibraryContextMenuAction::RefreshMetadata:
        request.action = CardContextMenuAction::RefreshMetadata;
        return request;
    case LibraryContextMenuAction::ScanLibraryFiles:
        request.action = CardContextMenuAction::ScanLibraryFiles;
        return request;
    }

    return request;
}

void DashboardView::dispatchCardContextMenuRequest(
    const MediaItem& item, const CardContextMenuRequest& request)
{
    if (!request.isValid()) {
        return;
    }

    if (isManageableDashboardLibraryCard(item)) {
        switch (request.action) {
        case CardContextMenuAction::EditImages:
            openDashboardLibraryImageEditor(item);
            return;
        case CardContextMenuAction::RefreshMetadata:
            launchDashboardTask(
                executeDashboardLibraryRefresh(item, true, true, true));
            return;
        case CardContextMenuAction::ScanLibraryFiles:
            launchDashboardTask(
                executeDashboardLibraryRefresh(item, false, false, false));
            return;
        default:
            break;
        }
    }

    BaseView::dispatchCardContextMenuRequest(item, request);
}

void DashboardView::openDashboardLibraryImageEditor(const MediaItem& item)
{
    if (!m_core || !m_core->serverManager() ||
        !m_core->serverManager()->activeProfile().isValid() ||
        !m_core->serverManager()->activeProfile().isAdmin) {
        ModernToast::showMessage(
            BaseView::tr("This action requires administrator privileges"));
        return;
    }

    MediaImageEditTarget target;
    target.itemId = item.id;
    target.imageItemId =
        item.images.primaryImageItemId.isEmpty() ? item.id
                                                 : item.images.primaryImageItemId;
    target.displayName = item.name;
    target.itemType = item.type;
    target.mediaType = item.mediaType;
    target.collectionType = item.collectionType;
    target.isLibrary = true;

    qDebug() << "[DashboardView] Opening dashboard library image editor"
             << "| itemId=" << item.id
             << "| imageItemId=" << target.imageItemId
             << "| itemType=" << item.type
             << "| collectionType=" << item.collectionType;

    MediaImageEditDialog dialog(m_core, target, this);
    dialog.exec();
    if (!dialog.hasChanges()) {
        return;
    }

    if (m_core->mediaService()) {
        m_core->mediaService()->clearUserViewsCache();
    }
    if (m_libraryModel) {
        m_libraryModel->clearImageCache();
    }
    for (MediaSectionWidget* section : std::as_const(m_libraryGalleries)) {
        if (section && section->gallery()) {
            section->gallery()->clearImageCache();
        }
    }

    qDebug() << "[DashboardView] Library image editor applied changes"
             << "| itemId=" << item.id
             << "| imageItemId=" << target.imageItemId;
    launchDashboardTask(loadDashboardData());
}

QCoro::Task<void> DashboardView::loadDashboardData(CarouselRefreshPolicy carouselPolicy)
{
    const int generation = ++m_loadGeneration;
    const QString contextKey = currentDashboardContextKey();

    if (contextKey != m_dashboardContextKey) {
        qDebug() << "[DashboardView] Dashboard context changed before reload, "
                    "resetting stale state"
                 << "| hasActiveSession=" << !contextKey.isEmpty()
                 << "| previousHadActiveSession="
                 << !m_dashboardContextKey.isEmpty();
        m_dashboardContextKey = contextKey;
        clearDashboardState(true);
    }

    if (contextKey.isEmpty() || !m_core || !m_core->mediaService()) {
        clearDashboardState(true);
        co_return;
    }

    auto* store = ConfigStore::instance();
    const QString sid = currentServerId();
    const bool showResume = store->get<bool>(
        ConfigKeys::forServer(sid, ConfigKeys::ShowContinueWatching), true);
    const bool showLatest = store->get<bool>(
        ConfigKeys::forServer(sid, ConfigKeys::ShowLatestAdded), true);
    const bool showRecommended = store->get<bool>(
        ConfigKeys::forServer(sid, ConfigKeys::ShowRecommended), true);
    const bool showCompleted = store->get<bool>(
        ConfigKeys::forServer(sid, ConfigKeys::ShowCompletedWatching), false);
    const bool showLibraries = store->get<bool>(
        ConfigKeys::forServer(sid, ConfigKeys::ShowMediaLibraries), true);
    const bool showEachLibrary = store->get<bool>(
        ConfigKeys::forServer(sid, ConfigKeys::ShowEachLibrary), true);

    qDebug() << "[DashboardView] loadDashboardData"
             << "| generation=" << generation << "| serverId=" << sid
             << "| showResume=" << showResume
              << "| showLatest=" << showLatest
              << "| showRecommended=" << showRecommended
              << "| showCompleted=" << showCompleted
              << "| showLibraries=" << showLibraries
              << "| showEachLibrary=" << showEachLibrary;

    applyDashboardSectionOrder();

    const MediaCardDelegate::CardStyle style = dashboardGalleryStyle();
    const int galleryHeight = dashboardGalleryHeight(style);

    if (m_resumeGallery) {
        m_resumeGallery->setCardStyle(MediaCardDelegate::LibraryTile);
        m_resumeGallery->setFixedHeight(
            dashboardGalleryHeight(MediaCardDelegate::LibraryTile));
    }
    if (m_latestGallery) {
        m_latestGallery->setCardStyle(style);
        m_latestGallery->setFixedHeight(galleryHeight);
    }
    if (m_recommendGallery) {
        m_recommendGallery->setCardStyle(style);
        m_recommendGallery->setFixedHeight(galleryHeight);
    }
    if (m_completedGallery) {
        m_completedGallery->setCardStyle(style);
        m_completedGallery->setFixedHeight(galleryHeight);
    }

    
    
    
    
    
    const bool shimmerEnabled =
        store->get<bool>(ConfigKeys::ShimmerAnimation, false);

    if (m_resumeSection) {
        m_resumeSection->setVisible(showResume);
        if (showResume && shimmerEnabled && m_resumeGallery &&
            m_resumeGallery->itemCount() == 0) {
            m_resumeGallery->setLoading(true);
        }
    }
    if (m_latestSection) {
        m_latestSection->setVisible(showLatest);
        if (showLatest && shimmerEnabled && m_latestGallery) {
            m_latestGallery->setLoading(true);
        }
    }
    if (m_recommendSection) {
        m_recommendSection->setVisible(showRecommended);
        if (showRecommended && shimmerEnabled && m_recommendGallery) {
            m_recommendGallery->setLoading(true);
        }
    }
    if (m_completedSection) {
        m_completedSection->setVisible(showCompleted);
        if (showCompleted && shimmerEnabled && m_completedGallery) {
            m_completedGallery->setLoading(true);
        }
    }
    if (m_libraryGridSection) {
        m_libraryGridSection->setVisible(showLibraries);
    }
    if (m_librarySectionsContainer) {
        m_librarySectionsContainer->setVisible(showEachLibrary);
    }

    launchDashboardTask(loadResumeSection(showResume, generation));
    launchDashboardTask(loadLatestSection(showLatest, generation));
    applyCarouselPreference(true, carouselPolicy);
    launchDashboardTask(loadRecommendedSection(showRecommended, generation));
    launchDashboardTask(loadCompletedSection(showCompleted, generation));
    launchDashboardTask(loadResourceSection(false, generation));
    launchDashboardTask(loadResourceSection(true, generation));
    launchDashboardTask(
        loadLibrarySections(showLibraries, showEachLibrary, generation));
    co_return;
}

void DashboardView::applyCarouselPreference(bool loadIfEnabled, CarouselRefreshPolicy policy)
{
    updateCarouselHeight();
    const bool enabled = ConfigStore::instance()->get<bool>(
        ConfigKeys::forServer(currentServerId(), ConfigKeys::ShowMediaCarousel), true);
    const bool hasSession = !currentDashboardContextKey().isEmpty();
    qDebug() << "[DashboardView] Carousel preference applied"
             << "| enabled=" << enabled << "| hasSession=" << hasSession
             << "| loadIfEnabled=" << loadIfEnabled
             << "| refresh=" << (policy == CarouselRefreshPolicy::Refresh)
             << "| newSelection=" << (policy == CarouselRefreshPolicy::NewSelection)
             << "| loaded=" << m_featuredLoaded << "| loading=" << m_featuredLoading
             << "| carouselGeneration=" << m_featuredLoadGeneration;

    if (!enabled || !hasSession) {
        ++m_featuredLoadGeneration;
        m_featuredLoaded = false;
        m_featuredLoading = false;
        m_featuredCarousel->setSelectionLoading(false);
        m_featuredCarousel->setItems({});
        return;
    }
    if (!loadIfEnabled) return;
    const QDate today = QDate::currentDate();
    if (m_featuredLoading && m_featuredRequestDate == today &&
        policy != CarouselRefreshPolicy::NewSelection) return;
    if (policy == CarouselRefreshPolicy::Reuse && m_featuredLoaded &&
        m_featuredSelection.date == today && !m_featuredNeedsRefresh) {
        qDebug() << "[DashboardView] Preserving carousel on page return/section refresh"
                 << "| loaded=" << m_featuredLoaded << "| loading=" << m_featuredLoading
                 << "| carouselGeneration=" << m_featuredLoadGeneration;
        return;
    }
    const int carouselGeneration = ++m_featuredLoadGeneration;
    m_featuredLoading = true;
    m_featuredRequestDate = today;
    m_featuredCarousel->setSelectionLoading(true);
    launchDashboardTask(loadFeaturedSection(
        carouselGeneration, policy == CarouselRefreshPolicy::NewSelection));
}

QCoro::Task<void> DashboardView::loadFeaturedSection(int carouselGeneration, bool newSelection)
{
    QPointer<DashboardView> guard(this);
    QPointer<MediaService> service(m_core->mediaService());
    const QString contextKey = currentDashboardContextKey();
    if (!service) {
        m_featuredLoading = false;
        m_featuredCarousel->setSelectionLoading(false);
        co_return;
    }
    const ServerProfile profile = m_core->serverManager()->activeProfile();
    const QDate requestDate = m_featuredRequestDate;
    const int slideLimit = qBound(FeaturedMediaUtils::MinimumSlides,
        ConfigStore::instance()->get<int>(
            ConfigKeys::forServer(profile.id, ConfigKeys::MediaCarouselCount),
            FeaturedMediaUtils::DefaultSlides), FeaturedMediaUtils::MaximumSlides);
    const FeaturedMediaUtils::DailySelection saved = m_featuredSelection.date.isValid()
        ? m_featuredSelection : FeaturedMediaUtils::loadSelection(profile.id, profile.userId);
    const QStringList requestedIds = saved.itemIds.mid(0, slideLimit);
    const bool reuseSelection = !newSelection && saved.date == requestDate;
    qDebug() << "[DashboardView] Loading daily featured selection"
             << "| savedDate=" << saved.date << "| requestDate=" << requestDate
             << "| cachedItems=" << saved.itemIds.size() << "| reuse=" << reuseSelection
             << "| manualReselection=" << newSelection << "| targetCount=" << slideLimit;
    
    const auto isCurrent = [guard, service, carouselGeneration, contextKey]() {
        return guard && service && carouselGeneration == guard->m_featuredLoadGeneration &&
            contextKey == guard->currentDashboardContextKey();
    };
    try {
        QList<MediaItem> items;
        bool refillFailed = false;
        if (reuseSelection && !requestedIds.isEmpty()) {
            
            
            const QList<MediaItem> available = co_await service->getFeaturedItemsByIds(requestedIds);
            if (!isCurrent()) co_return;
            items = FeaturedMediaUtils::orderedItems(requestedIds, available);
            for (int i = int(items.size()) - 1; i >= 0; --i) {
                if (guard->m_featuredUnavailableIds.contains(items.at(i).id)) items.removeAt(i);
            }
            qDebug() << "[DashboardView] Validated daily featured selection"
                     << "| cachedItems=" << saved.itemIds.size()
                     << "| resolved=" << available.size() << "| retained=" << items.size();
        }
        const qsizetype retainedCount = items.size();
        if (!reuseSelection || items.size() < slideLimit) {
            QList<MediaItem> candidates;
            try {
                candidates = co_await service->getFeaturedCandidates();
            } catch (const std::exception&) {
                if (!isCurrent()) co_return;
                if (!reuseSelection) throw;
                
                
                refillFailed = true;
                qWarning() << "[DashboardView] Featured refill failed; retaining validated items"
                           << "| retained=" << items.size();
            }
            if (!isCurrent()) co_return;
            for (int i = int(candidates.size()) - 1; i >= 0; --i) {
                
                
                if (guard->m_featuredUnavailableIds.contains(candidates.at(i).id) ||
                    (reuseSelection && requestedIds.contains(candidates.at(i).id)))
                    candidates.removeAt(i);
            }
            items = reuseSelection
                ? FeaturedMediaUtils::fillVacancies(requestedIds, items, candidates, slideLimit)
                : FeaturedMediaUtils::selectItems(candidates, slideLimit,
                                                 {}, saved.itemIds);
        }
        if (!isCurrent()) co_return;
        if (requestDate != QDate::currentDate()) {
            
            guard->m_featuredLoading = false;
            guard->applyCarouselPreference(true, CarouselRefreshPolicy::Refresh);
            co_return;
        }
        const FeaturedMediaUtils::DailySelection selection = refillFailed ? saved
            : FeaturedMediaUtils::DailySelection{requestDate, FeaturedMediaUtils::itemIds(items)};
        if (!refillFailed)
            FeaturedMediaUtils::saveSelection(profile.id, profile.userId, selection);
        guard->m_featuredSelection = selection;
        guard->m_featuredLoading = false;
        guard->m_featuredLoaded = true;
        guard->m_featuredNeedsRefresh = refillFailed;
        guard->m_featuredCarousel->setSelectionLoading(false);
        guard->m_featuredCarousel->setItems(items);
        qDebug() << "[DashboardView] Featured media loaded"
                 << "| carouselGeneration=" << carouselGeneration << "| items=" << items.size()
                 << "| date=" << requestDate << "| reusedSelection=" << reuseSelection
                 << "| manualReselection=" << newSelection << "| retained=" << retainedCount
                 << "| targetCount=" << slideLimit
                 << "| selectionChanged=" << (selection.itemIds != saved.itemIds);
        
        
        for (const MediaItem& item : items) {
            guard->launchDashboardTask(
                guard->loadFeaturedItemMetadata(item, carouselGeneration));
        }
    } catch (const std::exception&) {
        if (!guard || carouselGeneration != guard->m_featuredLoadGeneration ||
            contextKey != guard->currentDashboardContextKey()) co_return;
        guard->m_featuredLoading = false;
        guard->m_featuredNeedsRefresh = true;
        guard->m_featuredCarousel->setSelectionLoading(false);
        
        
        qWarning() << "[DashboardView] Featured media request failed"
                   << "| carouselGeneration=" << carouselGeneration
                   << "| retainedExisting=" << guard->m_featuredLoaded;
    }
}

QCoro::Task<void> DashboardView::loadFeaturedItemMetadata(
    MediaItem item, int carouselGeneration)
{
    QPointer<DashboardView> guard(this);
    QPointer<MediaService> service(m_core->mediaService());
    const QString contextKey = currentDashboardContextKey();
    if (!service) co_return;
    try {
        const MediaItem detail = co_await service->getFeaturedItemMetadata(item);
        if (!guard || !service || carouselGeneration != guard->m_featuredLoadGeneration ||
            contextKey != guard->currentDashboardContextKey()) co_return;
        if (!detail.id.isEmpty()) guard->m_featuredCarousel->updateItemMetadata(detail);
    } catch (const std::exception&) {
        if (!guard || !service || carouselGeneration != guard->m_featuredLoadGeneration ||
            contextKey != guard->currentDashboardContextKey()) co_return;
        
        qWarning() << "[DashboardView] Featured metadata fallback failed; keeping list metadata"
                   << "| itemId=" << item.id << "| generation=" << carouselGeneration;
    }
}

QCoro::Task<void> DashboardView::executeDashboardLibraryRefresh(
    MediaItem item, bool replaceAllMetadata, bool replaceAllImages,
    bool isMetadataRefresh)
{
    const QString itemId = item.id.trimmed();
    const QString itemName =
        item.name.trimmed().isEmpty() ? BaseView::tr("this item")
                                      : item.name.trimmed();
    if (itemId.isEmpty() || !m_core || !m_core->adminService() ||
        !m_core->mediaService()) {
        co_return;
    }

    if (!m_core->serverManager() ||
        !m_core->serverManager()->activeProfile().isValid() ||
        !m_core->serverManager()->activeProfile().isAdmin) {
        ModernToast::showMessage(
            BaseView::tr("This action requires administrator privileges"));
        co_return;
    }

    QPointer<DashboardView> safeThis(this);
    QPointer<AdminService> adminService(m_core->adminService());
    QPointer<MediaService> mediaService(m_core->mediaService());
    const char* actionName =
        isMetadataRefresh ? "RefreshMetadata" : "ScanLibraryFiles";

    try {
        qDebug() << "[DashboardView] Starting dashboard library action"
                 << "| action=" << actionName
                 << "| itemId=" << itemId
                 << "| itemName=" << item.name
                 << "| replaceAllMetadata=" << replaceAllMetadata
                 << "| replaceAllImages=" << replaceAllImages;
        co_await adminService->refreshItemMetadata(itemId, replaceAllMetadata,
                                                   replaceAllImages);
        if (!safeThis) {
            co_return;
        }

        ModernToast::showMessage(
            isMetadataRefresh
                ? BaseView::tr("Refreshing metadata for \"%1\"...")
                      .arg(itemName)
                : tr("Scanning \"%1\"...").arg(itemName),
            2000);
    } catch (const std::exception& e) {
        if (!safeThis) {
            co_return;
        }

        qWarning() << "[DashboardView] Dashboard library action failed"
                   << "| action=" << actionName
                   << "| itemId=" << itemId
                   << "| itemName=" << item.name
                   << "| error=" << e.what();
        ModernToast::showMessage(
            isMetadataRefresh
                ? BaseView::tr("Metadata refresh failed: %1")
                      .arg(QString::fromUtf8(e.what()))
                : tr("Scan failed: %1").arg(QString::fromUtf8(e.what())),
            3000);
        co_return;
    }

    try {
        if (!mediaService) {
            co_return;
        }

        const MediaItem latestItem = co_await mediaService->getItemDetail(itemId);
        if (safeThis) {
            safeThis->onMediaItemUpdated(latestItem);
        }
    } catch (const std::exception& e) {
        qWarning() << "[DashboardView] Failed to refresh dashboard library card"
                   << "| action=" << actionName
                   << "| itemId=" << itemId
                   << "| error=" << e.what();
    }

    QTimer::singleShot(2000, this, [this, itemId]() {
        if (!m_core || !m_core->mediaService()) {
            return;
        }

        qDebug() << "[DashboardView] Running delayed dashboard library reload"
                 << "| itemId=" << itemId;
        m_core->mediaService()->clearUserViewsCache();
        launchDashboardTask(loadDashboardData());
    });
}

QCoro::Task<void> DashboardView::loadResumeSection(bool show, int generation)
{
    if (!show) {
        if (m_resumeSection) {
            m_resumeSection->setVisible(false);
        }
        co_return;
    }

    QPointer<DashboardView> guard(this);
    QPointer<MediaService> mediaService(m_core->mediaService());
    if (!mediaService) {
        co_return;
    }
    const int requestLimit =
        DashboardRequestLimitUtils::homeSectionRequestLimit(
            currentServerId(), ConfigKeys::ContinueWatchingRequestLimit, 0);

    try {
        QList<MediaItem> rawResumeItems =
            co_await mediaService->getResumeItems(requestLimit, {}, {}, false);
        if (!guard || !mediaService || m_loadGeneration != generation) {
            co_return;
        }

        QList<MediaItem> resumeItems =
            ResumeItemResolver::buildFallbackItems(
                std::move(rawResumeItems), QStringLiteral("dashboard"));
        if (!guard || m_loadGeneration != generation) {
            co_return;
        }

        const QList<MediaItem> existingResumeItems =
            m_resumeGallery ? m_resumeGallery->items() : QList<MediaItem> {};

        if (resumeItems.isEmpty()) {
            m_resumeGallery->setItems({});
            m_resumeGallery->setLoading(false);
            if (m_resumeSection) {
                m_resumeSection->setVisible(false);
            }
            qDebug() << "[DashboardView] resume response is empty"
                     << "| generation=" << generation
                     << "| clearedExisting=" << !existingResumeItems.isEmpty();
            co_return;
        }

        
        
        
        
        if (existingResumeItems.isEmpty()) {
            m_resumeGallery->setItems(resumeItems);
            if (m_resumeSection) {
                m_resumeSection->setVisible(!resumeItems.isEmpty());
            }
        }

        qDebug() << "[DashboardView] prepared resume fallbacks"
                 << "| generation=" << generation
                 << "| retainedExisting=" << !existingResumeItems.isEmpty()
                 << "| display=" << resumeItems.size();

        resumeItems = co_await ResumeItemResolver::enrichSeriesCards(
            mediaService.data(), std::move(resumeItems),
            QStringLiteral("dashboard"));
        if (!guard || m_loadGeneration != generation) {
            co_return;
        }

        resumeItems = ResumeItemResolver::preserveExistingResolvedCards(
            std::move(resumeItems), existingResumeItems,
            QStringLiteral("dashboard"));
        m_resumeGallery->setItems(resumeItems);
        if (m_resumeSection) {
            m_resumeSection->setVisible(!resumeItems.isEmpty());
        }

        qDebug() << "[DashboardView] committed enriched resume items"
                 << "| generation=" << generation
                 << "| display=" << resumeItems.size();
    } catch (const std::exception& e) {
        if (!guard || m_loadGeneration != generation) {
            co_return;
        }

        qDebug() << "Dashboard failed to fetch resume items:" << e.what();
        if (m_resumeGallery) {
            m_resumeGallery->setLoading(false);
        }
        if (m_resumeSection) {
            m_resumeSection->setVisible(
                m_resumeGallery && m_resumeGallery->itemCount() > 0);
        }
    }
}

QCoro::Task<void> DashboardView::loadLatestSection(bool show, int generation)
{
    if (!show) {
        if (m_latestSection) {
            m_latestSection->setVisible(false);
        }
        co_return;
    }

    QPointer<DashboardView> guard(this);
    auto* mediaService = m_core->mediaService();
    const int requestLimit =
        DashboardRequestLimitUtils::homeSectionRequestLimit(
            currentServerId(), ConfigKeys::LatestMediaRequestLimit, 1000);

    try {
        QList<MediaItem> latestItems =
            co_await mediaService->getLatestItems(requestLimit);
        if (!guard || m_loadGeneration != generation) {
            co_return;
        }

        m_latestGallery->setItems(latestItems);
        if (m_latestSection) {
            m_latestSection->setVisible(!latestItems.isEmpty());
        }
    } catch (const std::exception& e) {
        if (!guard || m_loadGeneration != generation) {
            co_return;
        }

        qDebug() << "Dashboard failed to fetch latest items:" << e.what();
        if (m_latestGallery) {
            m_latestGallery->setLoading(false);
        }
        if (m_latestSection) {
            m_latestSection->setVisible(false);
        }
    }
}

QCoro::Task<void> DashboardView::loadRecommendedSection(bool show,
                                                        int generation)
{
    if (!show) {
        if (m_recommendSection) {
            m_recommendSection->setVisible(false);
        }
        co_return;
    }

    QPointer<DashboardView> guard(this);
    auto* mediaService = m_core->mediaService();
    const int requestLimit =
        DashboardRequestLimitUtils::homeSectionRequestLimit(
            currentServerId(), ConfigKeys::RecommendedRequestLimit, 1000);

    try {
        QList<MediaItem> recommendedItems =
            co_await mediaService->getRecommendedMovies(requestLimit);
        if (!guard || m_loadGeneration != generation) {
            co_return;
        }

        m_recommendGallery->setItems(recommendedItems);
        if (m_recommendSection) {
            m_recommendSection->setVisible(!recommendedItems.isEmpty());
        }
    } catch (const std::exception& e) {
        if (!guard || m_loadGeneration != generation) {
            co_return;
        }

        qDebug() << "Dashboard failed to fetch recommended items:" << e.what();
        if (m_recommendGallery) {
            m_recommendGallery->setLoading(false);
        }
        if (m_recommendSection) {
            m_recommendSection->setVisible(false);
        }
    }
}

QCoro::Task<void> DashboardView::loadCompletedSection(bool show,
                                                       int generation)
{
    if (!show) {
        if (m_completedSection) {
            m_completedSection->setVisible(false);
        }
        co_return;
    }

    QPointer<DashboardView> guard(this);
    auto* mediaService = m_core->mediaService();
    const int requestLimit =
        DashboardRequestLimitUtils::homeSectionRequestLimit(
            currentServerId(), ConfigKeys::CompletedWatchingRequestLimit, 0);

    try {
        QList<MediaItem> completedItems =
            co_await mediaService->getPlayedItems(requestLimit);
        if (!guard || m_loadGeneration != generation) {
            co_return;
        }

        m_completedGallery->setItems(completedItems);
        if (m_completedSection) {
            m_completedSection->setVisible(!completedItems.isEmpty());
        }
    } catch (const std::exception& e) {
        if (!guard || m_loadGeneration != generation) {
            co_return;
        }

        qDebug() << "Dashboard failed to fetch completed items:" << e.what();
        if (m_completedGallery) {
            m_completedGallery->setLoading(false);
        }
        if (m_completedSection) {
            m_completedSection->setVisible(false);
        }
    }
}

QCoro::Task<void> DashboardView::loadResourceSection(bool music, int generation)
{
    const int resourceGeneration = music ? ++m_musicGeneration : ++m_liveTvGeneration;
    if (!ConfigStore::instance()->get<bool>(ConfigKeys::forServer(currentServerId(),
            music ? ConfigKeys::ShowMusic : ConfigKeys::ShowLiveTv), true)) {
        (music ? m_musicSection : m_liveTvSection)->hide();
        co_return;
    }
    QPointer<DashboardView> guard(this);
    const QString context = currentDashboardContextKey();
    try {
        MediaResourceItems response;
        if (music)
            response = co_await m_core->mediaService()->getMusicAlbums();
        else
            response = co_await m_core->mediaService()->getLiveTvChannels();
        if (!guard || guard->m_loadGeneration != generation ||
            resourceGeneration != (music ? guard->m_musicGeneration : guard->m_liveTvGeneration) ||
            guard->currentDashboardContextKey() != context)
            co_return;
        auto* gallery = music ? guard->m_musicGallery : guard->m_liveTvGallery;
        auto* section = music ? guard->m_musicSection : guard->m_liveTvSection;
        const auto items = response.items;
        if (!response.available) gallery->setItems({});
        
        
        if (!items.isEmpty())
            gallery->setItems(items);
        section->setVisible(gallery->itemCount() > 0);
        qDebug() << "[DashboardView] Resource section refreshed"
                 << "| music=" << music << "| returned=" << items.size()
                 << "| retained=" << gallery->itemCount();
    } catch (const std::exception&) {
        if (!guard || guard->m_loadGeneration != generation ||
            resourceGeneration != (music ? guard->m_musicGeneration : guard->m_liveTvGeneration) ||
            guard->currentDashboardContextKey() != context)
            co_return;
        auto* gallery = music ? guard->m_musicGallery : guard->m_liveTvGallery;
        auto* section = music ? guard->m_musicSection : guard->m_liveTvSection;
        section->setVisible(gallery->itemCount() > 0);
        if (guard->isVisible()) ModernToast::showMessage(
            tr("Unable to refresh %1. Try again later.").arg(music ? tr("Music") : tr("Live TV")), 2500);
        qWarning() << "[DashboardView] Resource refresh failed; retaining session snapshot"
                   << "| music=" << music << "| retained=" << gallery->itemCount();
    }
}

QCoro::Task<void> DashboardView::loadLibrarySections(bool showLibraries,
                                                     bool showEachLibrary,
                                                     int generation)
{
    if (!showLibraries && !showEachLibrary) {
        applyLibraryVisibility();
        co_return;
    }

    QPointer<DashboardView> guard(this);
    try {
        const QList<MediaItem> views = co_await m_core->mediaService()->getUserViews();
        if (!guard || m_loadGeneration != generation) {
            co_return;
        }
        
        if (!views.isEmpty() || m_homeLibraries.isEmpty()) {
            m_homeLibraries = views;
        } else {
            qDebug() << "[DashboardView] Keeping cached home libraries after empty response"
                     << "| cachedCount=" << m_homeLibraries.size();
        }
        applyLibraryVisibility(true);
    } catch (const std::exception& e) {
        if (!guard || m_loadGeneration != generation) {
            co_return;
        }
        qDebug() << "[DashboardView] Library refresh failed; applying local visibility"
                 << "| cachedCount=" << m_homeLibraries.size() << "| error=" << e.what();
        applyLibraryVisibility();
    }
}

void DashboardView::applyLibraryVisibility(bool refreshItems)
{
    const QString sid = currentServerId();
    auto *store = ConfigStore::instance();
    const bool showLibraries = store->get<bool>(
        ConfigKeys::forServer(sid, ConfigKeys::ShowMediaLibraries), true);
    const bool showEachLibrary = store->get<bool>(
        ConfigKeys::forServer(sid, ConfigKeys::ShowEachLibrary), true);
    const QStringList hiddenLibraries = store->get<QStringList>(
        ConfigKeys::forServer(sid, ConfigKeys::HiddenHomeLibraries));
    QList<MediaItem> userViews;
    for (const MediaItem &view : std::as_const(m_homeLibraries)) {
        if (!hiddenLibraries.contains(view.id)) {
            userViews.append(view);
        }
    }
    qDebug() << "[DashboardView] Applying local library visibility"
             << "| totalCount=" << m_homeLibraries.size()
             << "| visibleCount=" << userViews.size()
             << "| showLibraries=" << showLibraries
             << "| showEachLibrary=" << showEachLibrary;

    m_libraryModel->setItems(showLibraries ? userViews : QList<MediaItem>{});
    m_libraryGridSection->setVisible(showLibraries && !userViews.isEmpty());
    adjustLibraryGridHeight();
    if (!showEachLibrary || userViews.isEmpty()) {
        clearLibraryGallerySections();
        m_librarySectionsContainer->hide();
        return;
    }

    QPointer<MediaService> mediaService(m_core->mediaService());
    const MediaCardDelegate::CardStyle libGalleryStyle =
        dashboardGalleryStyle();
    const int libGalleryHeight = dashboardGalleryHeight(libGalleryStyle);

    bool canReuse = (m_libraryGalleries.size() == userViews.size());
    if (canReuse) {
        for (int i = 0; i < userViews.size(); ++i) {
            if (!m_libraryGalleries[i] ||
                m_libraryGalleries[i]->property("libraryId").toString() !=
                    userViews[i].id ||
                m_libraryGalleries[i]->property("libraryName").toString() !=
                    userViews[i].name) {
                canReuse = false;
                break;
            }
        }
    }

    if (!canReuse) {
        clearLibraryGallerySections();

        for (const MediaItem& view : userViews) {
            auto* section = new MediaSectionWidget(view.name, m_core,
                                                   m_librarySectionsContainer);
            section->setProperty("serverId", sid);
            section->setProperty("libraryId", view.id);
            section->setProperty("libraryName", view.name);

            if (section->layout()) {
                section->layout()->setContentsMargins(0, 20, 0, 0);
            }

            auto* seeAllBtn = new QPushButton(tr("See All >"), section);
            seeAllBtn->setObjectName("section-more-btn");
            seeAllBtn->setCursor(Qt::PointingHandCursor);

            const QString libraryId = view.id;
            const QString libraryName = view.name;
            connect(seeAllBtn, &QPushButton::clicked, this,
                    [this, libraryId, libraryName]() {
                        Q_EMIT navigateToLibrary(libraryId, libraryName);
                    });

            QWidget* headerContainer =
                section->findChild<QWidget*>("section-header");
            if (headerContainer && headerContainer->layout()) {
                headerContainer->layout()->addWidget(seeAllBtn);
            }

            if (section->gallery() && section->gallery()->listView()) {
                section->gallery()->listView()->setProperty(
                    "isHorizontalListView", true);
                section->gallery()->listView()->viewport()->installEventFilter(
                    this);
            }

            connect(section, &MediaSectionWidget::itemClicked, this,
                    [this](const MediaItem& item) {
                        if (isLibraryNavigationItem(item)) {
                            Q_EMIT navigateToLibrary(item.id, item.name);
                        } else {
                            Q_EMIT navigateToDetail(item.id, item.name, item);
                        }
                    });
            connect(section, &MediaSectionWidget::playRequested, this,
                    &BaseView::handlePlayRequested);
            connect(section, &MediaSectionWidget::favoriteRequested, this,
                    &BaseView::handleFavoriteRequested);
            connect(section, &MediaSectionWidget::moreMenuRequested, this,
                    &BaseView::handleMoreMenuRequested);

            m_librarySectionsLayout->addWidget(section);
            m_libraryGalleries.append(section);
        }
    }

    for (int i = 0; i < userViews.size(); ++i) {
        MediaSectionWidget* section = m_libraryGalleries.value(i, nullptr);
        if (!section) {
            continue;
        }

        const MediaItem& view = userViews[i];
        section->setProperty("serverId", sid);
        section->setProperty("libraryId", view.id);
        section->setProperty("libraryName", view.name);
        section->setTitle(view.name);
        section->setCardStyle(libGalleryStyle);
        section->setGalleryHeight(libGalleryHeight);

        const QString libraryId = view.id;
        const bool musicLibrary = view.collectionType == QLatin1String("music");
        if (musicLibrary) {
            section->setCardStyle(MediaCardDelegate::AlbumCover);
            section->setGalleryHeight(240);
        }
        if (!refreshItems && canReuse) {
            continue;
        }
        launchDashboardTask(section->loadAsync(
            [mediaService, libraryId, musicLibrary]() -> QCoro::Task<QList<MediaItem>> {
                if (!mediaService) {
                    co_return QList<MediaItem>{};
                }
                co_return co_await mediaService->getLibraryItems(
                    libraryId, "DateCreated", "Descending", "",
                    musicLibrary ? "MusicAlbum" : "Movie,Series", 0, 20, true);
            }));
    }

    if (m_librarySectionsContainer) {
        m_librarySectionsContainer->setVisible(true);
    }
}

void DashboardView::onMediaItemUpdated(const MediaItem& item)
{
    if (m_featuredCarousel) m_featuredCarousel->updateItem(item);
    for (MediaItem &library : m_homeLibraries) {
        if (library.id == item.id) {
            library = item;
        }
    }
    if (m_resumeGallery) {
        const bool canRemoveFromResume =
            MediaItemUtils::canRemoveFromResume(item);

        if (item.hasResumeContext && !canRemoveFromResume) {
            m_resumeGallery->removeItem(item.id);
        } else {
            m_resumeGallery->updateItem(item);
        }
    }

    if (m_latestGallery) {
        m_latestGallery->updateItem(item);
    }
    if (m_recommendGallery) {
        m_recommendGallery->updateItem(item);
    }
    if (m_completedGallery) {
        const QString sid = currentServerId();
        const bool showCompleted =
            !sid.isEmpty() &&
            ConfigStore::instance()->get<bool>(
                ConfigKeys::forServer(sid, ConfigKeys::ShowCompletedWatching),
                false);
        if (showCompleted && MediaItemUtils::isCompletedWatchingItem(item)) {
            const int completedMaxItems =
                DashboardRequestLimitUtils::homeSectionRequestLimit(
                    sid, ConfigKeys::CompletedWatchingRequestLimit, 0);
            m_completedGallery->prependOrUpdateItem(item, completedMaxItems);
            if (m_completedSection) {
                m_completedSection->setVisible(true);
            }
        } else {
            m_completedGallery->removeItem(item.id);
        }
    }
    if (m_libraryModel) {
        m_libraryModel->updateItem(item);
    }

    for (MediaSectionWidget* section : std::as_const(m_libraryGalleries)) {
        if (section) {
            section->updateItem(item);
        }
    }
}

void DashboardView::onMediaItemRemoved(const QString& itemId)
{
    if (m_featuredCarousel) m_featuredCarousel->removeItem(itemId);
    if (m_featuredSelection.itemIds.contains(itemId) || m_featuredLoading) {
        
        
        m_featuredUnavailableIds.insert(itemId);
        ++m_featuredLoadGeneration;
        m_featuredLoading = false;
        m_featuredNeedsRefresh = true;
        m_featuredCarousel->setSelectionLoading(false);
        applyCarouselPreference(isVisible(), CarouselRefreshPolicy::Refresh);
    }
    for (auto it = m_homeLibraries.begin(); it != m_homeLibraries.end();) {
        if (it->id == itemId) it = m_homeLibraries.erase(it);
        else ++it;
    }
    if (m_resumeGallery) {
        m_resumeGallery->removeItem(itemId);
    }
    if (m_latestGallery) {
        m_latestGallery->removeItem(itemId);
    }
    if (m_recommendGallery) {
        m_recommendGallery->removeItem(itemId);
    }
    if (m_completedGallery) {
        m_completedGallery->removeItem(itemId);
    }
    if (m_libraryModel) {
        m_libraryModel->removeItem(itemId);
    }

    for (MediaSectionWidget* section : std::as_const(m_libraryGalleries)) {
        if (section && section->gallery()) {
            section->gallery()->removeItem(itemId);
        }
    }

    if (m_recommendSection && m_recommendGallery) {
        m_recommendSection->setVisible(m_recommendGallery->itemCount() > 0);
    }
    if (m_completedSection && m_completedGallery) {
        m_completedSection->setVisible(m_completedGallery->itemCount() > 0);
    }
}
