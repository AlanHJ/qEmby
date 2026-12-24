#include "favoritesview.h"
#include "../../utils/smoothscrollcontroller.h"
#include <qembycore.h>
#include <services/media/mediaservice.h>
#include <config/configstore.h>
#include <config/config_keys.h>
#include <services/manager/servermanager.h>
#include "../../components/horizontallistviewgallery.h"
#include "../../managers/libraryartworkmanager.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QScrollArea>
#include <QLabel>
#include <QListView>
#include <QPushButton>
#include <QScrollBar>
#include <QShowEvent>
#include <QWheelEvent>
#include <QDebug>
#include <QPointer> 

FavoritesView::FavoritesView(QEmbyCore* core, QWidget *parent)
    : BaseView(core, parent), m_vScrollController(nullptr)
{
    setObjectName("favorites-view");
    
    
    setupUi();
    connect(m_core->serverManager(), &ServerManager::activeServerChanged, this,
            [this](const ServerProfile &profile) {
                if (m_serverId.isEmpty() || (profile.id == m_serverId && profile.userId == m_userId))
                    return;
                ++m_loadGeneration;
                m_serverId.clear();
                m_userId.clear();
                for (auto *gallery : {m_moviesGallery, m_seriesGallery, m_collectionsGallery,
                                      m_playlistsGallery, m_peopleGallery, m_foldersGallery}) {
                    gallery->setItems({});
                    gallery->parentWidget()->hide();
                }
            });
}

void FavoritesView::setupUi()
{
    auto *favLayout = new QVBoxLayout(this);
    favLayout->setContentsMargins(0, 0, 0, 0);

    m_mainScrollArea = new QScrollArea(this);
    m_mainScrollArea->setObjectName("favorites-scroll");
    m_mainScrollArea->setWidgetResizable(true);
    m_mainScrollArea->setFrameShape(QFrame::NoFrame);
    m_mainScrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    QWidget *container = new QWidget(m_mainScrollArea);
    container->setObjectName("favorites-container");
    auto *containerLayout = new QVBoxLayout(container);
    containerLayout->setContentsMargins(20, 20, 20, 20);
    containerLayout->setSpacing(0); 

    
    bool isTile = LibraryArtworkManager::instance()->fallbackViewMode() == QLatin1String("tile");
    MediaCardDelegate::CardStyle defaultStyle = isTile ? MediaCardDelegate::LibraryTile : MediaCardDelegate::Poster;
    int galleryHeight = isTile ? 230 : 300;

    
    auto addGallerySection = [this, containerLayout, galleryHeight](QWidget* header, HorizontalListViewGallery** outGallery, MediaCardDelegate::CardStyle style) {
        auto *section = new QWidget();
        auto *layout = new QVBoxLayout(section);
        layout->setContentsMargins(0, 0, 0, 30); 
        layout->setSpacing(0);
        layout->addWidget(header);

        
        *outGallery = new HorizontalListViewGallery(m_core, section);
        (*outGallery)->setFixedHeight(style == MediaCardDelegate::Cast ? 300 : galleryHeight);
        (*outGallery)->setCardStyle(style); 

        
        (*outGallery)->listView()->setProperty("isHorizontalListView", true);
        (*outGallery)->listView()->viewport()->installEventFilter(this);

        
        
        
        connect(*outGallery, &HorizontalListViewGallery::itemClicked, this, [this](const MediaItem& item) {
            if (item.type == "BoxSet" || item.type == "Playlist" || item.type == "Folder") {
                Q_EMIT navigateToFolder(item.id, item.name);
            } else if (item.type == "Person") { 
                Q_EMIT navigateToPerson(item.id, item.name);
            } else {
                Q_EMIT navigateToDetail(item.id, item.name, item);
            }
        });

        
        connect(*outGallery, &HorizontalListViewGallery::playRequested, this, &BaseView::handlePlayRequested);
        connect(*outGallery, &HorizontalListViewGallery::favoriteRequested, this, &BaseView::handleFavoriteRequested);
        connect(*outGallery, &HorizontalListViewGallery::moreMenuRequested, this, &BaseView::handleMoreMenuRequested);

        layout->addWidget(*outGallery);
        containerLayout->addWidget(section);
    };

    
    m_moviesHeader = createSectionHeader(tr("Favorite Movies"), "Movie");
    addGallerySection(m_moviesHeader, &m_moviesGallery, defaultStyle);

    
    m_seriesHeader = createSectionHeader(tr("Favorite Shows"), "Series");
    addGallerySection(m_seriesHeader, &m_seriesGallery, defaultStyle);

    
    m_collectionsHeader = createSectionHeader(tr("Favorite Collections"), "BoxSet");
    addGallerySection(m_collectionsHeader, &m_collectionsGallery, defaultStyle);

    
    m_playlistsHeader = createSectionHeader(tr("Favorite Playlists"), "Playlist");
    addGallerySection(m_playlistsHeader, &m_playlistsGallery, defaultStyle);

    
    m_peopleHeader = createSectionHeader(tr("Favorite People"), "Person");
    addGallerySection(m_peopleHeader, &m_peopleGallery, MediaCardDelegate::Cast);

    
    m_foldersHeader = createSectionHeader(tr("Favorite Folders"), "Folder");
    addGallerySection(m_foldersHeader, &m_foldersGallery, defaultStyle);

    containerLayout->addStretch();
    m_mainScrollArea->setWidget(container);
    favLayout->addWidget(m_mainScrollArea);

    m_vScrollController =
        new SmoothScrollController(m_mainScrollArea->verticalScrollBar(), this);
    m_vScrollController->setDuration(160);

    m_mainScrollArea->viewport()->installEventFilter(this);
}

QWidget* FavoritesView::createSectionHeader(const QString& title, const QString& itemType)
{
    QWidget* w = new QWidget(this);
    auto* l = new QHBoxLayout(w);
    l->setContentsMargins(0, 0, 0, 10); 

    QLabel* label = new QLabel(title, w);
    label->setObjectName("dashboard-section-title");

    l->addWidget(label);
    l->addStretch();

    
    if (!itemType.isEmpty()) {
        QPushButton* moreBtn = new QPushButton(tr("See All >"), w);
        moreBtn->setObjectName("section-more-btn");
        moreBtn->setCursor(Qt::PointingHandCursor);

        connect(moreBtn, &QPushButton::clicked, this, [this, title, itemType]() {
            
            Q_EMIT navigateToCategory(itemType, title);
        });

        l->addWidget(moreBtn);
    }

    return w;
}

bool FavoritesView::eventFilter(QObject* obj, QEvent* event)
{
    if (event->type() == QEvent::Wheel) {
        bool isHorizontalViewport = obj->parent() && obj->parent()->property("isHorizontalListView").toBool();
        bool isMainViewport = (obj == m_mainScrollArea->viewport());

        if (isHorizontalViewport || isMainViewport) {
            QWheelEvent* we = static_cast<QWheelEvent*>(event);
            if (m_vScrollController) {
                m_vScrollController->scrollByWheelEvent(we, Qt::Vertical);
            }
            return true;
        }
    }

    return QWidget::eventFilter(obj, event);
}

void FavoritesView::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    loadFavoritesData(); 
}


QCoro::Task<void> FavoritesView::loadFavoritesData()
{
    QPointer<FavoritesView> guard(this);
    QPointer<MediaService> service(m_core->mediaService());
    const auto profile = m_core->serverManager()->activeProfile();
    if (!profile.isValid())
        co_return;

    m_serverId = profile.id;
    m_userId = profile.userId;
    const quint64 generation = ++m_loadGeneration;
    const bool isTile = LibraryArtworkManager::instance()->fallbackViewMode() == QLatin1String("tile");
    const bool showFolders = ConfigStore::instance()->get<bool>(
        ConfigKeys::forServer(profile.id, ConfigKeys::ShowFavoriteFolders), false);

    
    struct Section {
        QPointer<HorizontalListViewGallery> gallery;
        QCoro::Task<QList<MediaItem>> (*fetch)(MediaService *);
    };
    const Section sections[] = {
        {m_moviesGallery, [](MediaService *s) { return s->getFavoriteMovies(50); }},
        {m_seriesGallery, [](MediaService *s) { return s->getFavoriteSeries(50); }},
        {m_collectionsGallery, [](MediaService *s) { return s->getFavoriteCollections(50); }},
        {m_playlistsGallery, [](MediaService *s) { return s->getFavoritePlaylists(50); }},
        {m_peopleGallery, [](MediaService *s) { return s->getFavoritePeople(50); }},
        {m_foldersGallery, [](MediaService *s) { return s->getFavoriteFolders(50); }},
    };

    for (const auto section : sections) {
        if (!guard || !service || !section.gallery || generation != m_loadGeneration)
            co_return;
        if (section.gallery == m_foldersGallery && !showFolders) {
            section.gallery->parentWidget()->hide();
            continue;
        }
        if (section.gallery != m_peopleGallery) {
            section.gallery->setCardStyle(isTile ? MediaCardDelegate::LibraryTile : MediaCardDelegate::Poster);
            section.gallery->setFixedHeight(isTile ? 230 : 300);
        }
        try {
            const auto items = co_await section.fetch(service.data());
            if (!guard || generation != m_loadGeneration || !section.gallery)
                co_return;
            section.gallery->setItems(items);
            section.gallery->parentWidget()->setVisible(!items.isEmpty());
        } catch (const std::exception &) {
            if (!guard || generation != m_loadGeneration)
                co_return;
            qWarning() << "[FavoritesView] Failed to load favorites section | generation:" << generation;
        }
    }
}




void FavoritesView::onMediaItemUpdated(const MediaItem& item)
{
    
    
    
    
    
    if (m_moviesGallery) m_moviesGallery->updateItem(item);
    if (m_seriesGallery) m_seriesGallery->updateItem(item);
    if (m_collectionsGallery) m_collectionsGallery->updateItem(item);
    if (m_playlistsGallery) m_playlistsGallery->updateItem(item);
    if (m_peopleGallery) m_peopleGallery->updateItem(item);
    if (m_foldersGallery) m_foldersGallery->updateItem(item);
}

void FavoritesView::onMediaItemRemoved(const QString& itemId)
{
    if (!m_playlistsGallery) {
        return;
    }

    m_playlistsGallery->removeItem(itemId);
    if (m_playlistsHeader && m_playlistsHeader->parentWidget()) {
        m_playlistsHeader->parentWidget()->setVisible(m_playlistsGallery->itemCount() > 0);
    }
}
