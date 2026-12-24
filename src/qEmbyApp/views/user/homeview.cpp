#include "homeview.h"
#include <memory>
#include <QElapsedTimer>
#include "../../utils/servericonutils.h"
#include "../../components/minimusicplayer.h"
#include "../../managers/musicplaybackmanager.h"
#include "../../components/sidebarlibraryrow.h"
#include "../../components/searchcompleterpopup.h"
#include "../../components/searchscopelineedit.h"
#include "../../components/downloadmanagerdialog.h"
#include "../../components/elidedlabel.h"
#include "../../components/fieldpopup.h"
#include "../../components/loadingoverlay.h"
#include "../../components/sidebarserverdelegate.h"
#include "../../components/moderntoast.h"
#include "../../components/slidingstackedwidget.h"
#include "../../components/webdavsyncdialog.h"
#include "../../managers/thememanager.h"
#include "../../managers/searchhistorymanager.h"
#include "../../managers/playbackmanager.h"
#include "../../utils/smoothscrollcontroller.h"
#include "../../utils/windowutils.h"
#include "../admin/manageview.h" 
#include "../media/detailview.h"
#include "../media/libraryview.h"
#include "../media/playerview.h"
#include "../media/seasonview.h" 
#include "../search/searchview.h"
#include "../settings/settingsview.h"
#include "categoryview.h"
#include "config/config_keys.h"
#include "config/configstore.h"
#include "config/webdavprofilestore.h"
#include "dashboardview.h"
#include "favoritesview.h"
#include <QAction>
#include <QApplication>
#include <QAbstractItemView>
#include <QAbstractItemModel>
#include <QCompleter>
#include <QCursor>
#include <QDebug>
#include <QEvent>
#include <QFrame>
#include <QGraphicsDropShadowEffect>
#include <QGridLayout>
#include <QHash>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QIcon>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMargins>
#include <QPointer> 
#include <QPropertyAnimation>
#include <QPushButton>
#include <QScrollBar>
#include <QSize>
#include <QShowEvent>
#include <QShortcut>
#include <QStringListModel>
#include <QStyle>
#include <QTimer>
#include <QTransform>
#include <QUrl>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <models/profile/serverprofile.h>
#include <qembycore.h>
#include <qcorotask.h>
#include <services/auth/authservice.h>
#include <services/manager/servermanager.h>
#include <services/media/mediaservice.h>

namespace
{
constexpr int kFloatingSidebarWidth = 240;
constexpr int kPinnedSidebarWidth = 152;
constexpr int kServerIconSize = 32;
constexpr int kSidebarHiddenOffset = 30;
constexpr int kLeftEdgeTriggerWidth = 15;
constexpr int kRightEdgeTriggerWidth = 20;
constexpr int kSidebarLibraryNameRole = Qt::UserRole + 1;
const auto kServerAddressFormat = QUrl::RemoveUserInfo | QUrl::RemoveQuery | QUrl::RemoveFragment;
} 

HomeView::HomeView(QEmbyCore *core, QWidget *parent) : QWidget(parent), m_core(core)
{
    setAttribute(Qt::WA_StyledBackground, true);
    setObjectName("home-view");

    
    QString pos = ConfigStore::instance()->get<QString>(ConfigKeys::SidebarPosition, "left");
    m_sidebarOnRight = (pos == "right");
    m_sidebarPinned = ConfigStore::instance()->get<bool>(ConfigKeys::SidebarPinned, false);

    setupUi();
    if (!m_sidebarPinned)
    {
        hideSidebar();
    }

    connect(ThemeManager::instance(), &ThemeManager::themeChanged, this,
            [this](ThemeManager::Theme) {
                applySidebarMetrics(m_sidebarPinned);
                applySidebarIcons();
            });

    
    PlaybackManager::instance()->init(m_core);
    connect(PlaybackManager::instance(), &PlaybackManager::prepareEmbeddedPlayer,
            this, &HomeView::prepareEmbeddedPlayer);
    connect(PlaybackManager::instance(), &PlaybackManager::requestEmbeddedPlay, this,
            [this](const QString &id, const QString &title, const QString &url, long long ticks,
                   const QVariant &extraData) { pushView(createPlayerView(id, title, url, ticks, extraData)); });

    
    
    connect(PlaybackManager::instance(), &PlaybackManager::playbackFinished, this,
            [this]()
            {
                QWidget *current = m_contentSwitcher->currentWidget();
                if (current)
                {
                    QShowEvent showEvent;
                    QCoreApplication::sendEvent(current, &showEvent);
                }
            });
}

HomeView::~HomeView()
{
    MusicPlaybackManager::instance()->stop();
    m_isDestroying = true;

    if (m_contentSwitcher)
    {
        disconnect(m_contentSwitcher, nullptr, this, nullptr);
        const auto playerViews = m_contentSwitcher->findChildren<PlayerView *>();
        for (PlayerView *playerView : playerViews)
        {
            disconnect(playerView, nullptr, this, nullptr);
        }
    }
}


PlayerView *HomeView::activePlayerView() const
{
    if (m_isDestroying || !m_contentSwitcher)
    {
        return nullptr;
    }

    QWidget *current = m_contentSwitcher->currentWidget();
    if (current && current->property("routeType").toString() == "PlayerView")
    {
        return qobject_cast<PlayerView *>(current);
    }
    return nullptr;
}

void HomeView::setupUi()
{
    this->setProperty("showGlobalSearch", true);
    this->setProperty("viewTitle", qApp->applicationName());
    this->setProperty("showGlobalBack", true);
    this->setProperty("showGlobalHome", true);
    this->setProperty("showGlobalFav", true);

    auto *mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(0, 0, 0, 0);

    
    m_contentLayout = new QHBoxLayout();
    m_contentLayout->setContentsMargins(0, 0, 0, 0);
    m_contentLayout->setSpacing(0);

    m_contentSwitcher = new SlidingStackedWidget(this);
    m_contentSwitcher->setObjectName("home-content");

    
    m_dashboardView = new DashboardView(m_core, this);
    m_favoritesView = new FavoritesView(m_core, this);

    connect(m_dashboardView, &DashboardView::navigateToLibrary, this,
            [this](const QString &id, const QString &name)
            {
                m_libraryList->clearSelection();

                
                for (int i = 0; i < m_libraryList->count(); ++i)
                {
                    if (m_libraryList->item(i)->data(Qt::UserRole).toString() == id)
                    {
                        m_libraryList->item(i)->setSelected(true);
                        break;
                    }
                }
                pushView(createLibraryView(id, name));
            });

    connect(m_dashboardView, &DashboardView::navigateToCategory, this,
            [this](const QString &categoryId, const QString &title)
            {
                m_libraryList->clearSelection();
                pushView(createCategoryView(categoryId, title));
            });

    connect(m_favoritesView, &FavoritesView::navigateToCategory, this,
            [this](const QString &categoryId, const QString &title)
            {
                m_libraryList->clearSelection();
                pushView(createCategoryView("Favorite_" + categoryId, title));
            });

    auto navigateToDetailSlot = [this](const QString &itemId, const QString &itemName, const MediaItem &seedItem)
    { pushView(createDetailView(itemId, itemName, seedItem)); };

    connect(m_dashboardView, &DashboardView::navigateToDetail, this, navigateToDetailSlot);
    connect(m_favoritesView, &FavoritesView::navigateToDetail, this, navigateToDetailSlot);
    auto navigateToFolderSlot = [this](const QString &id, const QString &name)
    { pushView(createLibraryView(id, name)); };
    connect(m_favoritesView, &FavoritesView::navigateToFolder, this, navigateToFolderSlot);
    auto navigateToPersonSlot = [this](const QString &id, const QString &name)
    { pushView(createPersonView(id, name)); };
    connect(m_favoritesView, &FavoritesView::navigateToPerson, this, navigateToPersonSlot);

    
    
    
    auto navigateToPlayerSlot = [this](const QString &id, const QString &title, const QString &url, long long ticks,
                                       const QVariant &extraData) { launchPlayer(id, title, url, ticks, extraData); };
    connect(m_dashboardView, &BaseView::navigateToPlayer, this, navigateToPlayerSlot);
    connect(m_favoritesView, &BaseView::navigateToPlayer, this, navigateToPlayerSlot);

    
    auto navigateToSeasonSlot = [this](const QString &seriesId, const QString &seasonId, const QString &seasonName)
    { pushView(createSeasonView(seriesId, seasonId, seasonName)); };
    connect(m_dashboardView, &BaseView::navigateToSeason, this, navigateToSeasonSlot);
    connect(m_favoritesView, &BaseView::navigateToSeason, this, navigateToSeasonSlot);

    m_contentSwitcher->addWidget(m_dashboardView);
    m_contentSwitcher->addWidget(m_favoritesView);
    auto* findShortcut = new QShortcut(QKeySequence(QKeySequence::Find), this);
    findShortcut->setEnabled(false);
    connect(findShortcut, &QShortcut::activated, this, [this]() {
        if (auto* view = qobject_cast<BaseView*>(m_contentSwitcher->currentWidget()))
            view->openFindBar();
    });
    m_lastRouteType = m_contentSwitcher->currentWidget()
                          ? m_contentSwitcher->currentWidget()->property("routeType").toString()
                          : QString();

    connect(m_contentSwitcher, &QStackedWidget::currentChanged, this,
            [this, findShortcut](int )
            {
                QWidget *current = m_contentSwitcher->currentWidget();
                const auto* baseView = qobject_cast<BaseView*>(current);
                findShortcut->setEnabled(baseView && baseView->supportsPageFind());
                const QString currentRouteType = current ? current->property("routeType").toString() : QString();

                if (m_lastRouteType == "ManageView" && currentRouteType != "ManageView" &&
                    !m_switchingServer)
                {
                    qDebug() << "[HomeView] Left management view — refreshing sidebar library list";
                    scheduleProfileRefresh();
                }
                m_lastRouteType = currentRouteType;
                if (m_sidebarPinned)
                    syncSidebarSelection();

                Q_EMIT searchScopeChanged();
                Q_EMIT homeContentSwitched();

                if (current)
                {
                    bool isImmersive = current->property("isImmersive").toBool();
                    m_miniMusicPlayer->setSuppressed(isImmersive);
                    syncSidebarVisibility();
                    
                    Q_EMIT immersiveStateChanged(isImmersive);
                }
            });

    m_contentLayout->addWidget(m_contentSwitcher, 1);
    mainLayout->addLayout(m_contentLayout);
    m_miniMusicPlayer = new MiniMusicPlayer(m_core, this);
    mainLayout->addWidget(m_miniMusicPlayer);
    connect(MusicPlaybackManager::instance(), &MusicPlaybackManager::errorOccurred,
            this, [](const QString& message) { ModernToast::showMessage(message, 2500); });

    
    m_navStack.clear();

    setupSidebar();

    m_edgeTrigger = new QWidget(this);
    m_edgeTrigger->setFixedWidth(15);
    m_edgeTrigger->setCursor(Qt::PointingHandCursor);
    m_edgeTrigger->setAttribute(Qt::WA_TransparentForMouseEvents, false);
    m_edgeTrigger->installEventFilter(this);

    
    
    
    if (m_sidebarPinned)
    {
        
        m_sidebar->hide();
        m_edgeTrigger->hide();
    }
}


QWidget *HomeView::createDetailView(const QString &itemId, const QString &itemName, const MediaItem &seedItem)
{
    auto *view = new DetailView(m_core, this);

    view->setProperty("isDynamic", true);
    view->setProperty("routeType", "DetailView");
    view->setProperty("routeId", itemId);
    view->setProperty("routeTitle", itemName);

    
    
    view->loadItem(itemId, seedItem);

    connect(view, &DetailView::navigateToDetail, this,
            [this](const QString &id, const QString &name, const MediaItem &seed) { pushView(createDetailView(id, name, seed)); });
    connect(view, &DetailView::navigateToFolder, this,
            [this](const QString &id, const QString &name) { pushView(createLibraryView(id, name)); });
    connect(view, &BaseView::navigateToPerson, this,
            [this](const QString &id, const QString &name)
            {
                pushView(createPersonView(id, name)); 
            });

    connect(view, &BaseView::navigateToPlayer, this,
            [this](const QString &id, const QString &title, const QString &url, long long ticks,
                   const QVariant &extraData) { launchPlayer(id, title, url, ticks, extraData); });

    
    connect(view, &BaseView::navigateToSeason, this,
            [this](const QString &seriesId, const QString &seasonId, const QString &seasonName)
            { pushView(createSeasonView(seriesId, seasonId, seasonName)); });

    connect(view, &DetailView::triggerSearch, this, &HomeView::triggerGlobalSearch);
    connect(view, &BaseView::navigateToFilteredView, this,
            [this](const QString &type, const QString &value)
            { pushView(createFilteredView(type, value)); });

    return view;
}

QWidget *HomeView::createCategoryView(const QString &categoryId, const QString &title)
{
    auto *view = new CategoryView(m_core, this);
    view->setProperty("isDynamic", true);
    view->setProperty("routeType", "CategoryView");
    view->setProperty("routeId", categoryId);
    view->setProperty("routeTitle", title);

    QTimer::singleShot(0, view, [view, categoryId, title]()
                       { QCoro::connect(view->loadCategory(categoryId, title), view, []() {}); });

    connect(view, &CategoryView::navigateToDetail, this,
            [this](const QString &id, const QString &name, const MediaItem &seed) { pushView(createDetailView(id, name, seed)); });

    connect(view, &CategoryView::navigateToFolder, this,
            [this](const QString &id, const QString &name) { pushView(createLibraryView(id, name)); });

    connect(view, &CategoryView::navigateToPerson, this,
            [this](const QString &id, const QString &name) { pushView(createPersonView(id, name)); });

    
    connect(view, &BaseView::navigateToPlayer, this,
            [this](const QString &id, const QString &title, const QString &url, long long ticks,
                   const QVariant &extraData) { launchPlayer(id, title, url, ticks, extraData); });

    
    connect(view, &BaseView::navigateToSeason, this,
            [this](const QString &seriesId, const QString &seasonId, const QString &seasonName)
            { pushView(createSeasonView(seriesId, seasonId, seasonName)); });

    return view;
}

QWidget *HomeView::createLibraryView(const QString &libraryId, const QString &title,
                                    const QString &owningLibraryId)
{
    auto *view = new LibraryView(m_core, this);
    view->setProperty("isDynamic", true);
    view->setProperty("routeType", "LibraryView");
    view->setProperty("routeId", libraryId);
    view->setProperty("routeTitle", title);
    view->setProperty("owningLibraryId", owningLibraryId.isEmpty() ? libraryId : owningLibraryId);

    view->loadLibrary(libraryId, title);

    connect(view, &LibraryView::navigateToDetail, this,
            [this](const QString &id, const QString &name, const MediaItem &seed) { pushView(createDetailView(id, name, seed)); });

    connect(view, &LibraryView::navigateToFolder, this,
            [this, view](const QString &id, const QString &name) {
                pushView(createLibraryView(id, name, view->property("owningLibraryId").toString()));
            });

    connect(view, &BaseView::navigateToPerson, this,
            [this](const QString &id, const QString &name) { pushView(createPersonView(id, name)); });

    
    connect(view, &BaseView::navigateToPlayer, this,
            [this](const QString &id, const QString &title, const QString &url, long long ticks,
                   const QVariant &extraData) { launchPlayer(id, title, url, ticks, extraData); });

    
    connect(view, &BaseView::navigateToSeason, this,
            [this](const QString &seriesId, const QString &seasonId, const QString &seasonName)
            { pushView(createSeasonView(seriesId, seasonId, seasonName)); });

    return view;
}


QWidget *HomeView::createPersonView(const QString &personId, const QString &personName)
{
    
    auto *view = new LibraryView(m_core, this);
    view->setProperty("isDynamic", true);
    view->setProperty("routeType", "PersonView"); 
    view->setProperty("routeId", personId);
    view->setProperty("routeTitle", personName);

    
    
    
    connect(view, &BaseView::navigateBack, this, &HomeView::navigateBack);

    
    connect(view, &BaseView::navigateToDetail, this,
            [this](const QString &id, const QString &name, const MediaItem &seed) { pushView(createDetailView(id, name, seed)); });

    
    connect(view, &BaseView::navigateToPerson, this,
            [this](const QString &id, const QString &name) { pushView(createPersonView(id, name)); });

    
    connect(view, &BaseView::navigateToPlayer, this,
            [this](const QString &id, const QString &title, const QString &url, long long ticks,
                   const QVariant &extraData) { launchPlayer(id, title, url, ticks, extraData); });

    
    connect(view, &BaseView::navigateToSeason, this,
            [this](const QString &seriesId, const QString &seasonId, const QString &seasonName)
            { pushView(createSeasonView(seriesId, seasonId, seasonName)); });

    
    connect(view, &BaseView::triggerSearch, this, &HomeView::triggerGlobalSearch);

    
    
    
    view->loadPerson(personId, personName);

    return view;
}

QWidget *HomeView::createSearchView(const QString &query, const QStringList &libraryIds)
{
    auto *view = new SearchView(m_core, this);
    view->setProperty("isDynamic", true);
    view->setProperty("routeType", "SearchView");
    view->setProperty("searchLibraryIds", libraryIds);
    view->setProperty("routeId", query);

    view->performSearch(query, libraryIds);

    connect(view, &SearchView::navigateToDetail, this,
            [this](const QString &id, const QString &name, const MediaItem &seed) { pushView(createDetailView(id, name, seed)); });

    connect(view, &SearchView::navigateToFolder, this,
            [this](const QString &id, const QString &name) { pushView(createLibraryView(id, name)); });

    connect(view, &SearchView::navigateToPerson, this,
            [this](const QString &id, const QString &name) { pushView(createPersonView(id, name)); });

    
    connect(view, &BaseView::navigateToPlayer, this,
            [this](const QString &id, const QString &title, const QString &url, long long ticks,
                   const QVariant &extraData) { launchPlayer(id, title, url, ticks, extraData); });

    
    connect(view, &BaseView::navigateToSeason, this,
            [this](const QString &seriesId, const QString &seasonId, const QString &seasonName)
            { pushView(createSeasonView(seriesId, seasonId, seasonName)); });

    return view;
}




QWidget *HomeView::createFilteredView(const QString &filterType, const QString &filterValue)
{
    auto *view = new LibraryView(m_core, this);
    view->setProperty("isDynamic", true);
    view->setProperty("routeType", "FilteredView");
    view->setProperty("routeId", filterType + ":" + filterValue);
    view->setProperty("routeTitle", filterValue);
    view->setProperty("routeExtraId", filterType);

    connect(view, &BaseView::navigateToDetail, this,
            [this](const QString &id, const QString &name, const MediaItem &seed) { pushView(createDetailView(id, name, seed)); });
    connect(view, &BaseView::navigateToFolder, this,
            [this](const QString &id, const QString &name) { pushView(createLibraryView(id, name)); });
    connect(view, &BaseView::navigateToPerson, this,
            [this](const QString &id, const QString &name) { pushView(createPersonView(id, name)); });
    connect(view, &BaseView::navigateToPlayer, this,
            [this](const QString &id, const QString &title, const QString &url, long long ticks,
                   const QVariant &extraData) { launchPlayer(id, title, url, ticks, extraData); });
    connect(view, &BaseView::navigateToSeason, this,
            [this](const QString &seriesId, const QString &seasonId, const QString &seasonName)
            { pushView(createSeasonView(seriesId, seasonId, seasonName)); });

    view->loadFiltered(filterType, filterValue);

    return view;
}




QWidget *HomeView::createSeasonView(const QString &seriesId, const QString &seasonId, const QString &seasonName)
{
    auto *view = new SeasonView(m_core, this);
    view->setProperty("isDynamic", true);
    view->setProperty("routeType", "SeasonView");
    view->setProperty("routeId", seasonId);
    
    view->setProperty("routeExtraId", seriesId);
    view->setProperty("routeTitle", seasonName);

    
    view->loadSeason(seriesId, seasonId, seasonName);

    connect(view, &BaseView::navigateBack, this, &HomeView::navigateBack);

    
    connect(view, &BaseView::navigateToDetail, this,
            [this](const QString &id, const QString &name, const MediaItem &seed) { pushView(createDetailView(id, name, seed)); });

    
    connect(view, &BaseView::navigateToPlayer, this,
            [this](const QString &id, const QString &title, const QString &url, long long ticks,
                   const QVariant &extraData) { launchPlayer(id, title, url, ticks, extraData); });

    return view;
}

PlayerView *HomeView::createPlayerShell(const QString &mediaId, const QString &title)
{
    
    QWidget *host = this;
    if (m_contentSwitcher && WindowUtils::useNativeEmbeddedPlayer())
        host = m_contentSwitcher;
    auto *view = new PlayerView(m_core, host);
    PlaybackManager::instance()->registerVideoOwner(view);
    view->setProperty("isDynamic", true);
    view->setProperty("routeType", "PlayerView");
    view->setProperty("routeId", mediaId);
    view->setProperty("routeTitle", title);

    
    connect(view, &BaseView::navigateBack, this, &HomeView::navigateBack);
    connect(view, &PlayerView::playerChromeVisibilityChanged, this,
            [this, view](bool visible)
            {
                if (m_isDestroying || !m_contentSwitcher)
                {
                    return;
                }

                if (activePlayerView() == view)
                {
                    Q_EMIT playerChromeVisibilityChanged(visible);
                }
            });

    return view;
}

void HomeView::prepareEmbeddedPlayer(quint64 intent, const QString &id, const QString &title,
                                     QElapsedTimer elapsed)
{
    if (m_preparingPlayer) navigateBack();
    m_contentSwitcher->finishAnimation();
    
    struct PendingLaunch {
        QElapsedTimer timer;
        bool visible = false;
        bool resolved = false;
        QString id, title, url;
        long long ticks = 0;
        QVariant data;
    };
    auto pending = std::make_shared<PendingLaunch>();
    pending->timer = elapsed;
    auto *view = createPlayerShell(id, title);
    m_preparingPlayer = view;
    view->showPlaybackPreparation(intent, title, pending->timer);
    auto launch = [home = QPointer<HomeView>(this), view, pending, intent]() {
        if (!home || home->m_preparingPlayer != view || !pending->visible || !pending->resolved ||
            home->activePlayerView() != view)
            return;
        if (pending->url.isEmpty() || !PlaybackManager::instance()->isCurrentVideoIntent(intent)) {
            home->navigateBack();
            return;
        }
        home->m_preparingPlayer.clear();
        view->setProperty("routeId", pending->id);
        view->setProperty("routeTitle", pending->title);
        qDebug() << "[QuickPlay] launch intent=" << intent << "ms=" << pending->timer.elapsed();
        view->playMedia(pending->id, pending->title, pending->url, pending->ticks, pending->data);
    };
    connect(m_contentSwitcher, &SlidingStackedWidget::animationFinished, view,
            [pending, launch, intent]() {
                qDebug() << "[QuickPlay] page visible intent=" << intent << "ms=" << pending->timer.elapsed();
                pending->visible = true;
                launch();
            }, Qt::SingleShotConnection);
    connect(PlaybackManager::instance(), &PlaybackManager::embeddedCardResolved, view,
            [pending, launch, intent](quint64 generation, const QString &mediaId, const QString &playTitle,
                                      const QString &url, long long ticks, const QVariant &data) {
                if (generation != intent) return;
                pending->id = mediaId;
                pending->title = playTitle;
                pending->url = url;
                pending->ticks = ticks;
                pending->data = data;
                pending->resolved = true;
                launch();
            }, Qt::SingleShotConnection);
    pushView(view);
}

QWidget *HomeView::createPlayerView(const QString &mediaId, const QString &title, const QString &streamUrl,
                                    long long startPositionTicks, const QVariant &extraData)
{
    auto *view = createPlayerShell(mediaId, title);
    
    
    
    
    QPointer<PlayerView> safeView(view);
    const quint64 intent = PlaybackManager::instance()->videoIntent();
    auto launchPlay = [safeView, mediaId, title, streamUrl, startPositionTicks, extraData, intent]()
    {
        if (safeView && PlaybackManager::instance()->isCurrentVideoIntent(intent))
        {
            safeView->playMedia(mediaId, title, streamUrl, startPositionTicks, extraData);
        }
    };

    if (m_contentSwitcher)
    {
        
        
        
        connect(m_contentSwitcher, &SlidingStackedWidget::animationFinished, view,
                launchPlay, Qt::SingleShotConnection);
    }
    else
    {
        
        launchPlay();
    }

    return view;
}




void HomeView::launchPlayer(const QString &mediaId, const QString &title, const QString &streamUrl,
                            long long startPositionTicks, const QVariant &extraData)
{
    PlaybackManager::instance()->startPlayback(mediaId, title, streamUrl, startPositionTicks, extraData);
}

QWidget *HomeView::createSettingsView()
{
    auto *view = new SettingsView(m_core, this);
    view->setProperty("isDynamic", true);
    view->setProperty("routeType", "SettingsView");
    view->setProperty("routeId", "settings_global");
    view->setProperty("routeTitle", tr("Settings"));

    
    connect(view, &BaseView::navigateBack, this, &HomeView::navigateBack);

    return view;
}

QWidget *HomeView::createManageView()
{
    auto *view = new ManageView(m_core, this);
    view->setProperty("isDynamic", true);
    view->setProperty("routeType", "ManageView");
    view->setProperty("routeId", "manage_global");
    view->setProperty("routeTitle", tr("Server Management"));

    connect(view, &BaseView::navigateBack, this, &HomeView::navigateBack);

    return view;
}

void HomeView::setupSidebar()
{
    m_sidebar = new QWidget(this);
    m_sidebar->setObjectName("floating-sidebar");
    m_sidebar->setProperty("pinned", m_sidebarPinned);
    m_sidebar->setProperty("sidebarSide", m_sidebarOnRight ? "right" : "left");

    
    if (!m_sidebarPinned)
    {
        auto *shadow = new QGraphicsDropShadowEffect(this);
        shadow->setBlurRadius(25);
        shadow->setColor(QColor(0, 0, 0, 30));
        shadow->setOffset(m_sidebarOnRight ? -4 : 4, 0);
        m_sidebar->setGraphicsEffect(shadow);
    }

    auto *layout = new QVBoxLayout(m_sidebar);
    layout->setContentsMargins(16, 20, 0, 20);
    layout->setSpacing(6);

    
    m_serverHeaderLayout = new QGridLayout();
    m_serverButton = new QPushButton(m_sidebar);
    m_serverButton->setObjectName("sidebar-server-button");
    m_serverButton->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_serverButton->setCursor(Qt::PointingHandCursor);
    m_serverButton->setFocusPolicy(Qt::TabFocus);
    m_serverButton->setAccessibleName(tr("Switch server"));
    connect(m_serverButton, &QPushButton::clicked, this, &HomeView::openServerMenu);
    m_serverHeaderLayout->addWidget(m_serverButton, 0, 0);

    auto *serverInfoWidget = new QWidget(m_sidebar);
    serverInfoWidget->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_serverInfoLayout = new QHBoxLayout(serverInfoWidget);

    m_serverIconLabel = new QLabel(serverInfoWidget);
    m_serverIconLabel->setScaledContents(true);

    auto *serverNameLayout = new QVBoxLayout();
    serverNameLayout->setContentsMargins(0, 0, 0, 0);
    serverNameLayout->setSpacing(0);
    serverNameLayout->setAlignment(Qt::AlignVCenter);

    m_serverNameLabel = new ElidedLabel(serverInfoWidget);
    m_serverNameLabel->setObjectName("sidebar-server-name");
    m_serverNameLabel->setTextFormat(Qt::PlainText);

    m_serverAddressLabel = new ElidedLabel(serverInfoWidget);
    m_serverAddressLabel->setObjectName("sidebar-server-address");

    serverNameLayout->addWidget(m_serverNameLabel);
    serverNameLayout->addWidget(m_serverAddressLabel);

    m_serverInfoLayout->addWidget(m_serverIconLabel, 0, Qt::AlignVCenter);
    m_serverInfoLayout->addLayout(serverNameLayout);
    m_serverHeaderLayout->addWidget(serverInfoWidget, 0, 0);
    m_serverArrow = new QLabel(m_sidebar);
    m_serverArrow->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_serverHeaderLayout->addWidget(m_serverArrow, 0, 0, Qt::AlignRight | Qt::AlignVCenter);
    layout->addLayout(m_serverHeaderLayout);

    m_serverSwitchOverlay = new LoadingOverlay(this);
    m_serverSwitchOverlay->setObjectName("login-loading-overlay");
    m_serverSwitchOverlay->setAmbientMode(true);
    m_serverSwitchOverlay->setCancellable(true);
    m_serverSwitchOverlay->setStatusText(tr("Switching server..."));
    connect(m_serverSwitchOverlay, &LoadingOverlay::cancelRequested, this, &HomeView::cancelServerSwitch);

    
    m_navArea = new QWidget(m_sidebar);
    auto *navLayout = new QVBoxLayout(m_navArea);
    navLayout->setContentsMargins(0, 0, 16, 0);
    navLayout->setSpacing(0);

    m_searchBox = new SearchScopeLineEdit(m_navArea);
    m_searchBox->setObjectName("sidebar-search");
    m_searchBox->setPlaceholderText(tr("Search..."));
    m_searchAction = new QAction(this);
    m_searchAction->setText(tr("Search"));
    m_searchBox->addAction(m_searchAction, QLineEdit::LeadingPosition);
    attachSearchScopePicker(m_searchBox);
    navLayout->addWidget(m_searchBox);
    m_searchSpacer = new QWidget(m_navArea);
    m_searchSpacer->setFixedHeight(10);
    navLayout->addWidget(m_searchSpacer);

    
    connect(m_searchBox, &QLineEdit::returnPressed, this,
            [this]()
            {
                if (m_searchCompleter && m_searchCompleter->popup()) {
                    m_searchCompleter->popup()->hide();
                }
                triggerScopedSearch(m_searchBox->text());
                m_searchBox->clear(); 
                if (m_searchCompleter && m_searchCompleter->popup()) {
                    m_searchCompleter->popup()->hide();
                }
            });
    setupSearchHistory();

    m_btnHome = new QPushButton(tr("Home"), m_navArea);
    m_btnFavorites = new QPushButton(tr("Favorites"), m_navArea);

    m_btnHome->setObjectName("sidebar-btn");

    m_btnFavorites->setObjectName("sidebar-btn");

    navLayout->addWidget(m_btnHome);
    navLayout->addWidget(m_btnFavorites);

    auto *sep1 = new QFrame(m_navArea);
    sep1->setObjectName("sidebar-sep");
    navLayout->addSpacing(3);
    navLayout->addWidget(sep1);
    navLayout->addSpacing(3);

    layout->addWidget(m_navArea);

    
    auto *libTitle = new QLabel(tr("MEDIA (%1 total)").arg(0), m_sidebar);
    libTitle->setObjectName("sidebar-title");
    libTitle->setWordWrap(true);
    auto *libraryCount = new QLabel(m_sidebar);
    libraryCount->setObjectName("sidebar-library-count");
    libraryCount->setAlignment(Qt::AlignCenter);
    auto *libraryHeading = new QHBoxLayout();
    libraryHeading->setSpacing(4);
    libraryHeading->addWidget(libTitle, 1);
    libraryHeading->addWidget(libraryCount, 0, Qt::AlignVCenter);
    layout->addLayout(libraryHeading);

    m_libraryList = new QListWidget(m_sidebar);
    m_libraryList->setObjectName("sidebar-list");
    
    const auto updateLibraryCount = [this, libTitle, libraryCount, libraryHeading]() {
        const QStringList hiddenIds = ConfigStore::instance()->get<QStringList>(
            ConfigKeys::forServer(m_sidebarLibraryServerId, ConfigKeys::HiddenHomeLibraries));
        QStringList hiddenNames;
        for (int i = 0; i < m_libraryList->count(); ++i) {
            const auto *item = m_libraryList->item(i);
            if (hiddenIds.contains(item->data(Qt::UserRole).toString())) {
                hiddenNames.append(item->data(kSidebarLibraryNameRole).toString());
            }
        }
        const bool pinned = ConfigStore::instance()->get<bool>(ConfigKeys::SidebarPinned, false);
        libraryHeading->setContentsMargins(0, 0, pinned ? 12 : 0, 0);
        libraryCount->setVisible(pinned);
        if (pinned) {
            libTitle->setText(tr("MEDIA"));
            libraryCount->setText(hiddenNames.isEmpty()
                                      ? QString::number(m_libraryList->count())
                                      : tr("%1 (-%2)").arg(m_libraryList->count()).arg(hiddenNames.size()));
        } else {
            libTitle->setText(hiddenNames.isEmpty()
                                  ? tr("MEDIA (%1 total)").arg(m_libraryList->count())
                                  : tr("MEDIA (%1 total, %2 hidden)")
                                        .arg(m_libraryList->count()).arg(hiddenNames.size()));
        }
        if (hiddenNames.isEmpty()) {
            libTitle->setToolTip(QString());
        } else {
            
            const QString details = tr("Hidden libraries:\n%1")
                                        .arg(hiddenNames.join(QLatin1Char('\n')));
            libTitle->setToolTip(QStringLiteral("<qt>%1</qt>").arg(
                details.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br/>"))));
        }
        libraryCount->setToolTip(libTitle->toolTip());
    };
    connect(m_libraryList->model(), &QAbstractItemModel::rowsInserted,
            libTitle, updateLibraryCount);
    connect(m_libraryList->model(), &QAbstractItemModel::rowsRemoved,
            libTitle, updateLibraryCount);
    connect(m_libraryList->model(), &QAbstractItemModel::modelReset,
            libTitle, updateLibraryCount);
    connect(ConfigStore::instance(), &ConfigStore::valueChanged, libTitle,
            [this, updateLibraryCount](const QString &key, const QVariant &) {
                if (key == ConfigKeys::SidebarPinned ||
                    key == ConfigKeys::forServer(
                               m_sidebarLibraryServerId, ConfigKeys::HiddenHomeLibraries)) {
                    updateLibraryCount();
                }
            });
    updateLibraryCount();
    connect(m_libraryList->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            [this](const QItemSelection &selected, const QItemSelection &deselected) {
                const auto updateRows = [this](const QItemSelection &items, bool active) {
                    for (const auto &index : items.indexes()) {
                        auto *item = m_libraryList->item(index.row());
                        if (!item)
                            continue;
                        if (auto *row = qobject_cast<SidebarLibraryRow *>(m_libraryList->itemWidget(item)))
                            row->setSelected(active);
                    }
                };
                updateRows(deselected, false);
                updateRows(selected, true);
            });
    m_libraryList->setFocusPolicy(Qt::NoFocus);
    m_libraryList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_libraryList->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_libraryList->setTextElideMode(Qt::ElideRight);
    m_libraryList->setWordWrap(false);
    m_sidebarLibraryScrollController =
        new SmoothScrollController(m_libraryList->verticalScrollBar(), this);
    m_sidebarLibraryScrollController->setDuration(160);
    m_libraryList->viewport()->installEventFilter(this);
    layout->addWidget(m_libraryList, 1);

    

    auto *sep2 = new QFrame(m_sidebar);
    sep2->setObjectName("sidebar-sep");
    layout->addSpacing(3);
    layout->addWidget(sep2);
    layout->addSpacing(3);

    
    auto *userInfoWidget = new QWidget(m_sidebar);
    m_userInfoLayout = new QHBoxLayout(userInfoWidget);
    m_userInfoLayout->setContentsMargins(0, 0, 0, 10);
    m_userInfoLayout->setSpacing(10);
    m_userInfoLayout->setAlignment(Qt::AlignVCenter);

    m_userAvatarLabel = new QLabel(userInfoWidget);
    m_userAvatarLabel->setFixedSize(20, 20);
    m_userAvatarLabel->setScaledContents(true);

    m_userNameLabel = new ElidedLabel(userInfoWidget);
    m_userNameLabel->setObjectName("sidebar-user-name");

    m_btnCloudSync = new QPushButton(userInfoWidget);
    m_btnCloudSync->setObjectName("sidebar-icon-btn");
    m_btnCloudSync->setCursor(Qt::PointingHandCursor);
    m_btnCloudSync->setToolTip(tr("Cloud Sync (WebDAV)"));

    m_btnDownloads = new QPushButton(userInfoWidget);
    m_btnDownloads->setObjectName("sidebar-icon-btn");
    m_btnDownloads->setCursor(Qt::PointingHandCursor);
    m_btnDownloads->setToolTip(tr("Downloads"));

    m_userInfoLayout->addWidget(m_userAvatarLabel);
    m_userInfoLayout->addWidget(m_userNameLabel, 1);
    m_userInfoLayout->addWidget(m_btnCloudSync, 0, Qt::AlignVCenter);
    m_userInfoLayout->addWidget(m_btnDownloads, 0, Qt::AlignVCenter);
    layout->addWidget(userInfoWidget);

    auto *footerActionsWidget = new QWidget(m_sidebar);
    m_sidebarFooterActionsLayout = new QVBoxLayout(footerActionsWidget);
    m_sidebarFooterActionsLayout->setContentsMargins(0, 0, 16, 0);
    m_sidebarFooterActionsLayout->setSpacing(6);

    m_btnSettings = new QPushButton(tr("Settings"), footerActionsWidget);
    m_btnManage = new QPushButton(tr("Manage"), footerActionsWidget);
    m_btnLogout = new QPushButton(tr("Logout"), footerActionsWidget);

    m_btnSettings->setObjectName("sidebar-btn");

    m_btnManage->setObjectName("sidebar-btn");

    m_btnLogout->setObjectName("sidebar-btn-danger");

    m_sidebarFooterActionsLayout->addWidget(m_btnSettings);
    m_sidebarFooterActionsLayout->addWidget(m_btnManage);
    m_sidebarFooterActionsLayout->addWidget(m_btnLogout);
    layout->addWidget(footerActionsWidget);

    
    connect(m_btnLogout, &QPushButton::clicked, this,
            [this]()
            {
                
                if (m_contentSwitcher->currentWidget() != m_dashboardView)
                {
                    resetToView(m_dashboardView);
                }
                Q_EMIT logoutRequested();
            });

    
    connect(m_btnHome, &QPushButton::clicked, this,
            [this]()
            {
                if (!canGoHome())
                {
                    ModernToast::showMessage(tr("Refreshing Home..."), 1000);
                }
                goHome(); 
            });

    connect(m_btnFavorites, &QPushButton::clicked, this,
            [this]()
            {
                if (!canGoFav())
                {
                    ModernToast::showMessage(tr("Refreshing Favorites..."), 1000);
                }
                goFav(); 
            });

    connect(m_btnSettings, &QPushButton::clicked, this,
            [this]()
            {
                m_libraryList->clearSelection();

                
                QWidget *current = m_contentSwitcher->currentWidget();
                if (current && current->property("routeType").toString() == "SettingsView")
                {
                    return;
                }

                
                pushView(createSettingsView());
            });
    connect(m_btnManage, &QPushButton::clicked, this,
            [this]()
            {
                m_libraryList->clearSelection();

                
                QWidget *current = m_contentSwitcher->currentWidget();
                if (current && current->property("routeType").toString() == "ManageView")
                {
                    return;
                }

                pushView(createManageView());
            });
    connect(m_btnCloudSync, &QPushButton::clicked, this,
            [this]()
            {
                if (m_libraryList)
                {
                    m_libraryList->clearSelection();
                }
                openCloudSyncDialog();
            });
    connect(m_btnDownloads, &QPushButton::clicked, this,
            [this]()
            {
                m_libraryList->clearSelection();
                DownloadManagerDialog::showManager(m_core, this);
            });

    connect(m_libraryList, &QListWidget::itemClicked, this,
            [this](QListWidgetItem *item)
            {
                QString viewId = item->data(Qt::UserRole).toString();
                QString cleanName = item->data(kSidebarLibraryNameRole).toString();
                if (cleanName.isEmpty())
                {
                    cleanName = item->data(Qt::ToolTipRole).toString();
                }
                if (cleanName.isEmpty())
                {
                    cleanName = item->text();
                }

                QWidget *current = m_contentSwitcher->currentWidget();
                
                if (current && current->property("routeId").toString() == viewId)
                {
                    return;
                }
                pushView(createLibraryView(viewId, cleanName));
            });

    m_sidebarAnim = new QPropertyAnimation(m_sidebar, "pos", this);
    m_sidebarAnim->setDuration(350);
    m_sidebarAnim->setEasingCurve(QEasingCurve::OutCubic);

    m_sidebar->installEventFilter(this);
    m_sidebar->setMouseTracking(true); 

    
    m_sidebarAutoHideTimer = new QTimer(this);
    m_sidebarAutoHideTimer->setSingleShot(true);
    m_sidebarAutoHideTimer->setInterval(5000);
    connect(m_sidebarAutoHideTimer, &QTimer::timeout, this, &HomeView::checkSidebarAutoHide);

    
    connect(ConfigStore::instance(), &ConfigStore::valueChanged, this,
            [this](const QString &key, const QVariant &value)
            {
                if (key == ConfigKeys::SidebarPosition)
                {
                    m_sidebarOnRight = (value.toString() == "right");
                    applySidebarPosition();
                }
                else if (key == ConfigKeys::SidebarPinned)
                {
                    bool pinned = value.toBool();
                    m_sidebarPinned = pinned;
                    applySidebarPinned(pinned);
                }
                else if (key == ConfigKeys::SidebarCustomEnabled ||
                         key == ConfigKeys::SidebarHideSearch ||
                         key == ConfigKeys::SidebarHideHome ||
                         key == ConfigKeys::SidebarHideFavorites)
                {
                    applySidebarCustomVisibility();
                }
            });

    applySidebarMetrics(m_sidebarPinned);
    applySidebarIcons();
    applySidebarCustomVisibility();
}

void HomeView::checkSidebarAutoHide()
{
    if (m_sidebarPinned || !m_sidebar->isVisible() || isCurrentViewImmersive())
        return;

    
    const QPoint cursor = QCursor::pos();
    const bool overMenu = m_serverMenu && m_serverMenu->isVisible() &&
                          m_serverMenu->rect().contains(m_serverMenu->mapFromGlobal(cursor));
    if (overMenu || m_sidebar->rect().contains(m_sidebar->mapFromGlobal(cursor)) ||
        m_searchBox->isScopeMenuVisible()) {
        m_sidebarAutoHideTimer->start();
        return;
    }
    hideSidebar();
}

void HomeView::openServerMenu()
{
    if (m_switchingServer || (m_serverMenu && m_serverMenu->isVisible()))
        return;

    const auto servers = m_core->serverManager()->servers();
    const QString activeId = m_core->serverManager()->activeProfile().id;
    if (servers.isEmpty())
        return;

    auto *popup = new FieldPopup(m_serverButton, this);
    m_serverMenu = popup;
    popup->setObjectName("sidebar-server-menu");
    popup->installEventFilter(this);
    auto *shadow = new QGraphicsDropShadowEffect(popup);
    shadow->setBlurRadius(18);
    shadow->setOffset(0, 5);
    auto shadowColor = popup->palette().shadow().color();
    shadowColor.setAlpha(70);
    shadow->setColor(shadowColor);
    popup->setGraphicsEffect(shadow);
    constexpr int maxRows = 5;
    const int rightInset = servers.size() > maxRows ? 1 : 5;
    auto *layout = new QVBoxLayout(popup);
    layout->setContentsMargins(5, 5, rightInset, 5);
    layout->setSpacing(0);
    auto *list = new QListWidget(popup);
    list->setAccessibleName(tr("Switch server"));
    list->setItemDelegate(new SidebarServerDelegate(list));
    const int iconSize = m_sidebarPinned ? 16 : 20;
    list->setIconSize(QSize(iconSize, iconSize));
    list->setCursor(Qt::PointingHandCursor);
    list->setMouseTracking(true);
    list->setUniformItemSizes(true);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    layout->addWidget(list);

    auto *detail = new ElidedLabel(popup);
    detail->setObjectName("sidebar-server-detail");
    detail->setTextFormat(Qt::PlainText);
    detail->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    auto *footer = new QHBoxLayout();
    const int detailInset = m_sidebarPinned ? 5 : 9;
    footer->setContentsMargins(detailInset, 0, detailInset + 5 - rightInset, 0);
    footer->addWidget(detail);
    layout->addLayout(footer);
    connect(list, &QListWidget::currentItemChanged, detail, [detail](QListWidgetItem *item) {
        if (!item)
            return;
        detail->setFullText(item->data(SidebarServerDelegate::Detail).toString());
        detail->setToolTip(item->toolTip());
    });
    connect(list, &QListWidget::itemEntered, list, [list](QListWidgetItem *item) {
        list->setCurrentItem(item);
    });

    QHash<QString, int> names;
    QHash<QPair<QString, QString>, int> accounts;
    for (const auto &server : servers) {
        ++names[server.name];
        ++accounts[{server.name, server.userName}];
    }
    for (const auto &server : servers) {
        const QString name = server.name.isEmpty() ? tr("My Server") : server.name;
        const QString title = server.userName.isEmpty() ? name : tr("%1 · %2").arg(name, server.userName);
        const QUrl url = QUrl(server.url).adjusted(kServerAddressFormat);
        const QString address = url.toDisplayString();
        const QString host = url.authority();
        const auto icon = ServerIconUtils::loadIcon(server, list->iconSize(), list->devicePixelRatioF());
        auto *item = new QListWidgetItem(QIcon(icon), name, list);
        if (server.isValid() && !server.userId.isEmpty() && !server.url.isEmpty())
            item->setData(SidebarServerDelegate::ServerId, server.id);
        if (names.value(server.name) > 1) {
            const bool sameAccount = accounts.value({server.name, server.userName}) > 1;
            item->setData(SidebarServerDelegate::Disambiguation,
                          sameAccount || server.userName.isEmpty() ? host + url.path() : server.userName);
        }
        item->setData(SidebarServerDelegate::Detail,
                      server.userName.isEmpty() ? host : tr("%1 · %2").arg(server.userName, host));
        item->setData(Qt::AccessibleTextRole, title);
        item->setData(Qt::AccessibleDescriptionRole, address);
        item->setToolTip(QStringLiteral("<qt>%1<br/>%2</qt>").arg(title.toHtmlEscaped(), address.toHtmlEscaped()));
        if (server.id == activeId) {
            item->setData(SidebarServerDelegate::Active, true);
            item->setData(Qt::AccessibleTextRole, tr("%1 · %2").arg(tr("Current"), title));
            list->setCurrentItem(item);
        }
    }
    if (!list->currentItem())
        list->setCurrentRow(0);

    const auto choose = [this, popup](QListWidgetItem *item) {
        if (!item || !popup->isVisible())
            return;
        const QString serverId = item->data(SidebarServerDelegate::ServerId).toString();
        popup->dismiss();
        if (serverId != m_core->serverManager()->activeProfile().id)
            QCoro::connect(switchServer(serverId), this, []() {});
    };
    connect(list, &QListWidget::itemClicked, this, choose);
    connect(list, &QListWidget::itemActivated, this, choose);
    popup->ensurePolished();
    const int rows = qMin(list->count(), maxRows);
    const auto margins = layout->contentsMargins();
    detail->setFixedHeight(detail->fontMetrics().height() + 15);
    popup->open(rows * list->sizeHintForRow(0) + margins.top() + margins.bottom()
                    + detail->height() + 2 * popup->frameWidth(), list);
    if (list->currentItem())
        list->scrollToItem(list->currentItem(), QAbstractItemView::PositionAtCenter);
}

void HomeView::setServerSwitching(bool switching)
{
    m_switchingServer = switching;
    if (switching) {
        m_serverSwitchOverlay->setGeometry(rect());
        m_serverSwitchOverlay->setReducedMotion(ConfigStore::instance()->get<bool>(ConfigKeys::UiAnimations, false));
        m_serverSwitchOverlay->start(150);
    } else {
        m_serverSwitchOverlay->forceStop();
    }
    Q_EMIT serverSwitchingChanged(switching);
}

void HomeView::cancelServerSwitch()
{
    if (!m_switchingServer)
        return;
    ++m_serverSwitchAttempt;
    m_core->authService()->cancelPendingAuthentication();
    setServerSwitching(false);
    qInfo() << "[HomeView] Server switch cancelled";
}

QCoro::Task<void> HomeView::switchServer(QString serverId)
{
    if (m_switchingServer)
        co_return;
    if (serverId.isEmpty()) {
        ModernToast::showMessage(tr("Sign in to this server again before switching."), 3000);
        co_return;
    }

    QPointer<HomeView> guard(this);
    const quint64 attempt = ++m_serverSwitchAttempt;
    setServerSwitching(true);
    qInfo() << "[HomeView] Validating saved session for server switch | attempt:" << attempt;

    bool validated = false;
    try {
        const auto profile = co_await m_core->authService()->validateSession(serverId);
        validated = profile.isValid() && profile.id == serverId;
    } catch (const std::exception &) {
        
    }
    if (!guard || attempt != m_serverSwitchAttempt)
        co_return;
    if (!validated || m_core->serverManager()->activeProfile().id != serverId) {
        setServerSwitching(false);
        qWarning() << "[HomeView] Saved session validation failed | attempt:" << attempt;
        ModernToast::showMessage(tr("Could not switch servers. Check the connection or sign in again."), 3500);
        co_return;
    }

    ConfigStore::instance()->set(ConfigKeys::LastSelectedServerId, serverId);
    resetToView(m_dashboardView, false);
    Q_EMIT serverSwitched();
    scheduleProfileRefresh();
    hideSidebar();
    setServerSwitching(false);
    qInfo() << "[HomeView] Server switched | attempt:" << attempt;
}

void HomeView::openCloudSyncDialog()
{
    if (!m_webdavStore)
    {
        m_webdavStore = new WebdavProfileStore(this);
        m_webdavStore->load();
        qInfo() << "[HomeView] WebdavProfileStore loaded | hasProfile:"
                << m_webdavStore->hasProfile();
    }

    ServerManager *serverManager = m_core ? m_core->serverManager() : nullptr;
    WebdavSyncDialog dialog(m_webdavStore, serverManager, this);
    dialog.exec();
}

void HomeView::triggerScopedSearch(const QString &query)
{
    triggerSearch(query, m_searchLibraryIds);
}

void HomeView::triggerGlobalSearch(const QString &query)
{
    triggerSearch(query, {});
}

void HomeView::attachSearchScopePicker(SearchScopeLineEdit *picker)
{
    const auto syncPicker = [this, picker]() {
        picker->setSearchScope(availableSearchLibraries(), currentSearchLibraryId(), m_searchLibraryIds);
    };
    connect(this, &HomeView::searchScopeChanged, picker, syncPicker);
    connect(this, &HomeView::serverSwitched, picker, &QLineEdit::clear);
    connect(picker, &SearchScopeLineEdit::scopeMenuOpening, this, syncPicker);
    connect(picker, &SearchScopeLineEdit::scopeSelectionRequested, this, &HomeView::setSearchLibraryIds);
    syncPicker();
}

QList<QPair<QString, QString>> HomeView::availableSearchLibraries() const
{
    const auto profile = m_core->serverManager()->activeProfile();
    if (!m_libraryList || profile.id != m_sidebarLibraryServerId ||
        profile.userId != m_sidebarLibraryUserId)
        return {};

    QList<QPair<QString, QString>> libraries;
    for (int row = 0; row < m_libraryList->count(); ++row) {
        const auto* item = m_libraryList->item(row);
        const QString id = item->data(Qt::UserRole).toString();
        if (!id.isEmpty())
            libraries.append({id, item->data(kSidebarLibraryNameRole).toString()});
    }
    return libraries;
}

QString HomeView::currentSearchLibraryId() const
{
    const auto* view = m_contentSwitcher ? m_contentSwitcher->currentWidget() : nullptr;
    return view ? view->property("owningLibraryId").toString() : QString();
}

void HomeView::setSearchLibraryIds(const QStringList &libraryIds)
{
    QStringList selection;
    const auto libraries = availableSearchLibraries();
    for (const auto& library : libraries) {
        if (libraryIds.contains(library.first) && !selection.contains(library.first))
            selection.append(library.first);
    }
    m_searchLibraryIds = selection;
    Q_EMIT searchScopeChanged();
}

void HomeView::triggerSearch(const QString &query, const QStringList &libraryIds)
{
    const QString trimmedQuery = query.trimmed();
    if (trimmedQuery.isEmpty())
        return;

    SearchHistoryManager::instance()->recordSearch(currentSearchServerId(),
                                                   trimmedQuery);

    
    m_libraryList->clearSelection();
    pushView(createSearchView(trimmedQuery, libraryIds));
}

void HomeView::setupSearchHistory()
{
    if (!m_searchBox) {
        return;
    }

    m_searchHistoryModel = new QStringListModel(this);
    m_searchCompleter = new QCompleter(m_searchHistoryModel, this);
    m_searchCompleter->setCaseSensitivity(Qt::CaseInsensitive);
    m_searchCompleter->setFilterMode(Qt::MatchContains);
    m_searchCompleter->setCompletionMode(QCompleter::PopupCompletion);
    m_searchCompleter->setMaxVisibleItems(8);
    m_searchCompleter->setPopup(new SearchCompleterPopup());
    if (auto *popup =
            qobject_cast<SearchCompleterPopup *>(m_searchCompleter->popup())) {
        popup->setMaxVisibleRows(m_searchCompleter->maxVisibleItems());
    }
    m_searchBox->setCompleter(m_searchCompleter);

    connect(m_searchBox, &QLineEdit::textEdited, this,
            [this](const QString &text) { updateSearchCompleter(text); });

    connect(SearchHistoryManager::instance(), &SearchHistoryManager::historyChanged,
            this, [this](const QString &serverId) {
                if (serverId == currentSearchServerId()) {
                    updateSearchCompleter(m_searchBox ? m_searchBox->text()
                                                      : QString());
                }
            });
    connect(SearchHistoryManager::instance(), &SearchHistoryManager::enabledChanged,
            this, [this](bool ) {
                updateSearchCompleter(m_searchBox ? m_searchBox->text()
                                                  : QString());
            });
    connect(SearchHistoryManager::instance(),
            &SearchHistoryManager::autocompleteEnabledChanged, this,
            [this](bool ) {
                updateSearchCompleter(m_searchBox ? m_searchBox->text()
                                                  : QString());
            });

    if (m_core && m_core->serverManager()) {
        connect(m_core->serverManager(), &ServerManager::activeServerChanged, this,
                [this](const ServerProfile &profile) {
                    if (profile.id != m_sidebarLibraryServerId ||
                        profile.userId != m_sidebarLibraryUserId)
                        setSearchLibraryIds({});
                    updateSearchCompleter(m_searchBox ? m_searchBox->text()
                                                      : QString());
                });
    }

    updateSearchCompleter();
}

void HomeView::updateSearchCompleter(const QString &text)
{
    if (!m_searchHistoryModel || !m_searchCompleter || !m_searchBox) {
        return;
    }

    const QStringList suggestions =
        SearchHistoryManager::instance()->completionSuggestions(
            currentSearchServerId(), text, 8);
    m_searchHistoryModel->setStringList(suggestions);

    if (!SearchHistoryManager::instance()->isAutocompleteEnabled() ||
        text.trimmed().isEmpty() ||
        suggestions.isEmpty() || !m_searchBox->hasFocus()) {
        if (m_searchCompleter->popup()) {
            m_searchCompleter->popup()->hide();
        }
        return;
    }

    if (auto *popup =
            qobject_cast<SearchCompleterPopup *>(m_searchCompleter->popup())) {
        popup->setHighlightText(text);
        popup->syncWidthToAnchor(m_searchBox);
    }

    m_searchCompleter->setCompletionPrefix(text);
    if (auto *popup =
            qobject_cast<SearchCompleterPopup *>(m_searchCompleter->popup())) {
        m_searchCompleter->complete(popup->popupRectForAnchor(m_searchBox));
        return;
    }

    m_searchCompleter->complete();
}

QString HomeView::currentSearchServerId() const
{
    if (!m_core || !m_core->serverManager()) {
        return {};
    }
    return m_core->serverManager()->activeProfile().id;
}





void HomeView::pushView(QWidget *view)
{
    QWidget *current = m_contentSwitcher->currentWidget();
    if (current == view)
        return;

    if (m_contentSwitcher->indexOf(view) == -1)
    {
        m_contentSwitcher->addWidget(view);
    }

    
    if (current)
    {
        RouteInfo info;
        info.widget = current;
        info.isDynamic = current->property("isDynamic").toBool();
        info.routeType = current->property("routeType").toString();
        info.routeId = current->property("routeId").toString();
        info.routeTitle = current->property("routeTitle").toString();
        
        info.routeExtraId = current->property("routeExtraId").toString();
        info.owningLibraryId = current->property("owningLibraryId").toString();
        info.searchLibraryIds = current->property("searchLibraryIds").toStringList();
        m_navStack.push(info);
    }

    
    const int MAX_ACTIVE_VIEWS = 12;
    int activeDynamicCount = 0;

    
    for (int i = m_navStack.size() - 1; i >= 0; --i)
    {
        if (m_navStack[i].isDynamic && m_navStack[i].widget)
        {
            activeDynamicCount++;
            if (activeDynamicCount > MAX_ACTIVE_VIEWS)
            {
                
                m_contentSwitcher->removeWidget(m_navStack[i].widget);
                m_navStack[i].widget->deleteLater();
                
                
            }
        }
    }

    
    QMetaObject::invokeMethod(view, "scrollToTop", Qt::QueuedConnection);

    m_contentSwitcher->slideInWgt(view, SlidingStackedWidget::RightToLeft);
    Q_EMIT canNavigateBackChanged(!m_navStack.isEmpty());
}

void HomeView::navigateBack()
{
    if (m_preparingPlayer) {
        
        
        m_preparingPlayer.clear();
        m_contentSwitcher->finishAnimation();
    }
    QWidget *current = m_contentSwitcher->currentWidget();

    
    
    
    if (auto *baseView = qobject_cast<BaseView *>(current))
    {
        if (baseView->handleBackNavigation())
        {
            qDebug() << "[HomeView] Back navigation consumed by current view"
                     << "| routeType="
                     << current->property("routeType").toString();
            return;
        }

        qDebug() << "[HomeView] Preparing current view for back navigation"
                 << "| routeType="
                 << current->property("routeType").toString();
        baseView->prepareForStackLeave();
    }

    if (!m_navStack.isEmpty())
    {
        RouteInfo prevInfo = m_navStack.pop();
        QWidget *targetView = prevInfo.widget;

        
        if (!targetView && prevInfo.isDynamic)
        {
            if (prevInfo.routeType == "DetailView")
            {
                MediaItem seed;
                seed.id = prevInfo.routeId;
                seed.owningLibraryId = prevInfo.owningLibraryId;
                targetView = createDetailView(prevInfo.routeId, prevInfo.routeTitle, seed);
            }
            else if (prevInfo.routeType == "LibraryView")
            {
                targetView = createLibraryView(prevInfo.routeId, prevInfo.routeTitle, prevInfo.owningLibraryId);
            }
            else if (prevInfo.routeType == "CategoryView")
            {
                targetView = createCategoryView(prevInfo.routeId, prevInfo.routeTitle);
            }
            else if (prevInfo.routeType == "SearchView")
            {
                targetView = createSearchView(prevInfo.routeId, prevInfo.searchLibraryIds);
            }
            else if (prevInfo.routeType == "SettingsView")
            {
                targetView = createSettingsView();
            }
            else if (prevInfo.routeType == "PersonView")
            {
                targetView = createPersonView(prevInfo.routeId, prevInfo.routeTitle);
            }
            else if (prevInfo.routeType == "SeasonView")
            {
                
                targetView = createSeasonView(prevInfo.routeExtraId, prevInfo.routeId, prevInfo.routeTitle);
            }
            else if (prevInfo.routeType == "ManageView")
            {
                targetView = createManageView();
            }
            else if (prevInfo.routeType == "FilteredView")
            {
                targetView = createFilteredView(prevInfo.routeExtraId, prevInfo.routeTitle);
            }

            if (targetView && m_contentSwitcher->indexOf(targetView) == -1)
            {
                m_contentSwitcher->addWidget(targetView);
            }
        }

        
        if (!targetView)
            targetView = m_dashboardView;

        
        
        
        

        m_contentSwitcher->slideInWgt(targetView, SlidingStackedWidget::LeftToRight);
        Q_EMIT canNavigateBackChanged(!m_navStack.isEmpty());

        
        
        
        if (current && current->property("isDynamic").toBool())
        {
            m_contentSwitcher->disposeWidgetWhenSafe(current);
        }
    }
}

void HomeView::goHome()
{
    if (m_contentSwitcher->currentWidget() == m_dashboardView)
    {
        QCoro::connect(m_dashboardView->loadDashboardData(), m_dashboardView,
                       []() {});
        return;
    }
    m_libraryList->clearSelection();
    resetToView(m_dashboardView);
}

void HomeView::goFav()
{
    if (m_contentSwitcher->currentWidget() == m_favoritesView)
    {
        
        m_favoritesView->loadFavoritesData();
        return;
    }
    m_libraryList->clearSelection();
    resetToView(m_favoritesView);
}

void HomeView::resetToView(QWidget *view, bool animate)
{
    if (!animate)
        m_contentSwitcher->finishAnimation();
    if (m_contentSwitcher->currentWidget() == view && (animate || m_navStack.isEmpty()))
        return;

    
    QList<QPointer<QWidget>> widgetsToDelete;
    while (!m_navStack.isEmpty())
    {
        RouteInfo info = m_navStack.pop();
        if (info.isDynamic && info.widget && info.widget != view)
        {
            m_contentSwitcher->removeWidget(info.widget);
            widgetsToDelete.append(info.widget);
        }
    }

    QWidget *current = m_contentSwitcher->currentWidget();
    if (auto *baseView = qobject_cast<BaseView *>(current))
    {
        qDebug() << "[HomeView] Preparing current view for reset navigation"
                 << "| routeType="
                 << current->property("routeType").toString();
        baseView->prepareForStackLeave();
    }

    if (m_contentSwitcher->indexOf(view) == -1)
    {
        m_contentSwitcher->addWidget(view);
    }

    
    QMetaObject::invokeMethod(view, "scrollToTop", Qt::QueuedConnection);

    if (animate)
        m_contentSwitcher->slideInWgt(view, SlidingStackedWidget::Automatic);
    else
        m_contentSwitcher->setCurrentWidget(view);
    Q_EMIT canNavigateBackChanged(false);

    
    if (current && current->property("isDynamic").toBool() && current != view)
    {
        widgetsToDelete.append(QPointer<QWidget>(current));
    }

    if (!widgetsToDelete.isEmpty())
    {
        for (const QPointer<QWidget> &widget : widgetsToDelete)
        {
            if (widget)
            {
                m_contentSwitcher->disposeWidgetWhenSafe(widget);
            }
        }
    }
}

bool HomeView::canNavigateBack() const
{
    return !m_navStack.isEmpty();
}

bool HomeView::canGoHome() const
{
    if (!m_contentSwitcher || !m_dashboardView)
        return false;
    return m_contentSwitcher->currentWidget() != m_dashboardView;
}

bool HomeView::canGoFav() const
{
    if (!m_contentSwitcher || !m_favoritesView)
        return false;
    return m_contentSwitcher->currentWidget() != m_favoritesView;
}

void HomeView::scheduleProfileRefresh()
{
    m_pendingProfileRefreshTask = refreshProfile();
}


QCoro::Task<void> HomeView::refreshProfile()
{
    
    QPointer<HomeView> guard(this);
    const int refreshGeneration = ++m_profileRefreshGeneration;

    ServerProfile activeProfile = m_core->serverManager()->activeProfile();
    const bool canReuseExistingLibraries =
        !m_sidebarLibraryServerId.isEmpty() &&
        m_sidebarLibraryServerId == activeProfile.id &&
        m_sidebarLibraryUserId == activeProfile.userId;
    const int previousLibraryCount = m_libraryList ? m_libraryList->count() : 0;
    if (!canReuseExistingLibraries) {
        m_sidebarLibraryServerId = activeProfile.id;
        m_sidebarLibraryUserId = activeProfile.userId;
        m_libraryList->clear();
    }
    auto isRefreshStillCurrent = [this, guard, refreshGeneration, activeProfile]()
    {
        if (!guard)
            return false;

        const ServerProfile currentProfile = m_core->serverManager()->activeProfile();
        return refreshGeneration == m_profileRefreshGeneration &&
               currentProfile.id == activeProfile.id &&
               currentProfile.userId == activeProfile.userId;
    };

    
    m_serverIconLabel->setPixmap(ServerIconUtils::loadIcon(
        activeProfile, QSize(kServerIconSize, kServerIconSize), m_serverIconLabel->devicePixelRatioF()));

    QString displayName = activeProfile.name.isEmpty() ? tr("My Server") : activeProfile.name;
    m_serverNameLabel->setFullText(displayName);
    const QString address = QUrl(activeProfile.url).toDisplayString(kServerAddressFormat);
    m_serverAddressLabel->setFullText(address);
    m_serverButton->setAccessibleDescription(displayName);
    m_serverButton->setToolTip(QStringLiteral("<qt>%1<br/>%2<br/>%3</qt>").arg(
        displayName.toHtmlEscaped(), address.toHtmlEscaped(), tr("Switch server").toHtmlEscaped()));

    applySidebarIcons();

    
    m_btnManage->setVisible(activeProfile.isAdmin);
    m_btnDownloads->setVisible(activeProfile.canDownloadMedia);

    const QString userRoleText = activeProfile.isAdmin ? tr("Administrator") : tr("User");
    QString displayUserName = activeProfile.userName.isEmpty() ? userRoleText : activeProfile.userName;
    m_userNameLabel->setFullText(displayUserName);
    m_userNameLabel->setProperty("userRoleText", userRoleText);
    applySidebarMetrics(m_sidebarPinned);

    try
    {
        QList<MediaItem> views = co_await m_core->mediaService()->getUserViews();
        if (!isRefreshStillCurrent())
        {
            qDebug() << "[HomeView] Ignoring stale sidebar library refresh after initial fetch"
                     << "| generation=" << refreshGeneration
                     << "| previousLibraryCount=" << previousLibraryCount;
            co_return;
        }

        if (views.isEmpty())
        {
            qDebug() << "[HomeView] Sidebar library refresh returned empty views, clearing cache and retrying"
                     << "| generation=" << refreshGeneration
                     << "| previousLibraryCount=" << previousLibraryCount
                     << "| canReuseExistingLibraries=" << canReuseExistingLibraries;
            m_core->mediaService()->clearUserViewsCache();
            views = co_await m_core->mediaService()->getUserViews();

            if (!isRefreshStillCurrent())
            {
                qDebug() << "[HomeView] Ignoring stale sidebar library refresh after retry"
                         << "| generation=" << refreshGeneration
                         << "| previousLibraryCount=" << previousLibraryCount;
                co_return;
            }

            qDebug() << "[HomeView] Sidebar library retry completed"
                     << "| generation=" << refreshGeneration
                     << "| retriedViewCount=" << views.size();
        }

        QWidget *currentView = m_contentSwitcher ? m_contentSwitcher->currentWidget() : nullptr;
        const QString currentRouteType = currentView ? currentView->property("routeType").toString() : QString();
        const QString currentRouteId = currentView ? currentView->property("routeId").toString() : QString();
        const bool shouldKeepExistingLibraries =
            views.isEmpty() && previousLibraryCount > 0 && canReuseExistingLibraries;

        if (!shouldKeepExistingLibraries)
        {
            if (canReuseExistingLibraries)
                m_libraryList->clear();
            for (const auto &view : views)
            {
                auto *row = new SidebarLibraryRow(activeProfile.id, view.id, view.collectionType,
                                                  view.name, m_sidebarPinned, m_libraryList);
                auto *item = new QListWidgetItem();
                item->setSizeHint(row->sizeHint());
                item->setData(Qt::UserRole, view.id);
                item->setData(kSidebarLibraryNameRole, view.name);
                item->setData(Qt::ToolTipRole, view.name);
                item->setData(Qt::AccessibleTextRole, view.name);
                m_libraryList->addItem(item);
                m_libraryList->setItemWidget(item, row);
            }
        }
        else
        {
            qDebug() << "[HomeView] Keeping existing sidebar library list because refreshed views are unexpectedly empty"
                     << "| generation=" << refreshGeneration
                     << "| previousLibraryCount=" << previousLibraryCount
                     << "| routeType=" << currentRouteType
                     << "| routeId=" << currentRouteId;
        }

        syncSidebarSelection();

        qDebug() << "[HomeView] Sidebar library refresh applied"
                 << "| generation=" << refreshGeneration
                 << "| fetchedViewCount=" << views.size()
                 << "| sidebarCount=" << m_libraryList->count()
                 << "| preservedExisting=" << shouldKeepExistingLibraries
                 << "| routeType=" << currentRouteType
                 << "| routeId=" << currentRouteId;
        setSearchLibraryIds(m_searchLibraryIds);
    }
    catch (const std::exception &e)
    {
        if (!isRefreshStillCurrent())
        {
            qDebug() << "[HomeView] Ignoring stale sidebar library refresh failure"
                     << "| generation=" << refreshGeneration
                     << "| previousLibraryCount=" << previousLibraryCount
                     << "| error=" << e.what();
            co_return;
        }
        qDebug() << "[HomeView] Failed to load library views for sidebar"
                 << "| generation=" << refreshGeneration
                 << "| previousLibraryCount=" << previousLibraryCount
                 << "| error=" << e.what();
    }
}

void HomeView::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);

    
    
    if (m_sidebarPinned && !m_sidebarPinnedApplied)
    {
        m_sidebarPinnedApplied = true;
        applySidebarPinned(true);
    }
    else if (m_sidebarPinned && m_sidebarPinnedApplied)
    {
        
        if (m_contentLayout->indexOf(m_sidebar) == -1)
        {
            if (m_sidebarOnRight)
            {
                m_contentLayout->addWidget(m_sidebar);
            }
            else
            {
                m_contentLayout->insertWidget(0, m_sidebar);
            }
            m_sidebar->show();
        }
    }

    syncSidebarVisibility();
    scheduleProfileRefresh();
}

void HomeView::hideEvent(QHideEvent *event)
{
    cancelServerSwitch();
    
    
    if (m_sidebarPinned && m_sidebarPinnedApplied)
    {
        m_contentLayout->removeWidget(m_sidebar);
        m_sidebar->hide();
    }

    QWidget::hideEvent(event);
}

void HomeView::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (m_serverSwitchOverlay)
        m_serverSwitchOverlay->setGeometry(rect());

    
    if (m_sidebarPinned)
        return;

    const int sidebarW = m_sidebar->width();

    if (m_sidebarOnRight)
    {
        
        m_edgeTrigger->setGeometry(width() - kRightEdgeTriggerWidth, 0, kRightEdgeTriggerWidth, height());

        
        bool isShown = (m_sidebar->x() < width() && m_sidebar->x() >= width() - sidebarW);
        if (isShown)
        {
            m_sidebar->setGeometry(width() - sidebarW, 0, sidebarW, height());
        }
        else
        {
            m_sidebar->setGeometry(width() + kSidebarHiddenOffset, 0, sidebarW, height());
        }
    }
    else
    {
        
        m_edgeTrigger->setGeometry(0, 0, kLeftEdgeTriggerWidth, height());

        if (m_sidebar->x() < 0)
        {
            m_sidebar->setGeometry(-sidebarW - kSidebarHiddenOffset, 0, sidebarW, height());
        }
        else
        {
            m_sidebar->setGeometry(0, 0, sidebarW, height());
        }
    }
}

bool HomeView::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_serverMenu.data() && (event->type() == QEvent::Show || event->type() == QEvent::Hide)) {
        m_serverButton->setDown(event->type() == QEvent::Show);
        updateServerArrow();
    }
    if (m_libraryList && watched == m_libraryList->viewport() &&
        event->type() == QEvent::Wheel)
    {
        auto *wheelEvent = static_cast<QWheelEvent *>(event);
        if (m_sidebarLibraryScrollController &&
            m_sidebarLibraryScrollController->scrollByWheelEvent(wheelEvent, Qt::Vertical))
        {
            return true;
        }
    }

    
    if (m_sidebarPinned)
    {
        return QWidget::eventFilter(watched, event);
    }

    if (watched == m_edgeTrigger && event->type() == QEvent::Enter)
    {
        showSidebar();
        return true;
    }

    if ((watched == m_sidebar && event->type() == QEvent::Leave) ||
        (watched == m_serverMenu.data() &&
         (event->type() == QEvent::Leave || event->type() == QEvent::Hide)))
    {
        
        QTimer::singleShot(0, this, [this]() {
            if (m_sidebarAutoHideTimer->isActive())
                checkSidebarAutoHide();
        });
    }
    return QWidget::eventFilter(watched, event);
}

void HomeView::showSidebar()
{
    
    if (m_sidebarPinned || isCurrentViewImmersive())
        return;

    
    bool reduceAnimations = ConfigStore::instance()->get<bool>(ConfigKeys::UiAnimations, false);
    if (reduceAnimations)
    {
        if (m_sidebarOnRight)
        {
            m_sidebar->move(width() - m_sidebar->width(), 0);
        }
        else
        {
            m_sidebar->move(0, 0);
        }
        m_sidebarAutoHideTimer->start(); 
        return;
    }

    if (m_sidebarAnim->state() == QAbstractAnimation::Running)
        m_sidebarAnim->stop();
    m_sidebarAnim->setStartValue(m_sidebar->pos());

    if (m_sidebarOnRight)
    {
        m_sidebarAnim->setEndValue(QPoint(width() - m_sidebar->width(), 0));
    }
    else
    {
        m_sidebarAnim->setEndValue(QPoint(0, 0));
    }
    m_sidebarAnim->start();
    m_sidebarAutoHideTimer->start(); 
}

void HomeView::hideSidebar()
{
    
    if (m_sidebarPinned)
        return;

    m_sidebarAutoHideTimer->stop();
    if (m_serverMenu && m_serverMenu->isVisible())
        m_serverMenu->dismiss();

    
    bool reduceAnimations = ConfigStore::instance()->get<bool>(ConfigKeys::UiAnimations, false);
    if (reduceAnimations)
    {
        if (m_sidebarOnRight)
        {
            m_sidebar->move(width() + kSidebarHiddenOffset, 0);
        }
        else
        {
            m_sidebar->move(-m_sidebar->width() - kSidebarHiddenOffset, 0);
        }
        return;
    }

    if (m_sidebarAnim->state() == QAbstractAnimation::Running)
        m_sidebarAnim->stop();
    m_sidebarAnim->setStartValue(m_sidebar->pos());

    if (m_sidebarOnRight)
    {
        m_sidebarAnim->setEndValue(QPoint(width() + kSidebarHiddenOffset, 0));
    }
    else
    {
        m_sidebarAnim->setEndValue(QPoint(-m_sidebar->width() - kSidebarHiddenOffset, 0));
    }
    m_sidebarAnim->start();
}

bool HomeView::isCurrentViewImmersive() const
{
    QWidget *current = m_contentSwitcher ? m_contentSwitcher->currentWidget() : nullptr;
    return current && current->property("isImmersive").toBool();
}

int HomeView::sidebarWidthForMode(bool pinned) const
{
    if (!pinned)
        return kFloatingSidebarWidth;
    
    return qMax(kPinnedSidebarWidth, qRound(kPinnedSidebarWidth * ThemeManager::fontScaleFactor()));
}

void HomeView::applySidebarMetrics(bool pinned)
{
    if (!m_sidebar)
    {
        return;
    }

    m_sidebar->setFixedWidth(sidebarWidthForMode(pinned));

    auto *layout = qobject_cast<QVBoxLayout *>(m_sidebar->layout());
    const int horizontalInset = pinned ? 7 : 16;
    if (layout)
    {
        if (pinned)
        {
            layout->setContentsMargins(horizontalInset, 12, 0, 12);
            layout->setSpacing(5);
        }
        else
        {
            layout->setContentsMargins(horizontalInset, 20, 0, 20);
            layout->setSpacing(6);
        }
    }

    if (m_navArea && m_navArea->layout())
    {
        m_navArea->layout()->setContentsMargins(0, 0, horizontalInset, 0);
    }

    if (m_sidebarFooterActionsLayout)
    {
        m_sidebarFooterActionsLayout->setContentsMargins(0, 0, horizontalInset, 0);
        m_sidebarFooterActionsLayout->setSpacing(pinned ? 2 : 6);
    }

    if (m_serverInfoLayout)
    {
        m_serverHeaderLayout->setContentsMargins(0, 0, horizontalInset, 0);
        m_serverArrow->setContentsMargins(0, 0, pinned ? 6 : 8, 0);
        m_serverInfoLayout->setContentsMargins(pinned ? QMargins(4, 8, 22, 8)
                                                      : QMargins(8, 5, 28, 5));
        m_serverInfoLayout->setSpacing(pinned ? 4 : 10);
        const int iconSize = pinned ? 20 : kServerIconSize;
        m_serverIconLabel->setFixedSize(iconSize, iconSize);
        updateServerArrow();
    }

    if (m_serverNameLabel)
    {
        m_serverNameLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    }

    if (m_serverAddressLabel)
    {
        m_serverAddressLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        m_serverAddressLabel->setVisible(!pinned);
    }

    if (m_userInfoLayout)
    {
        m_userInfoLayout->setContentsMargins(pinned ? QMargins(6, 0, horizontalInset + 2, 4)
                                                    : QMargins(0, 0, horizontalInset, 10));
        m_userInfoLayout->setSpacing(pinned ? 6 : 8);
        m_userInfoLayout->setAlignment(Qt::AlignVCenter);
    }

    if (m_userAvatarLabel)
    {
        const int avatarSize = pinned ? 16 : 20;
        m_userAvatarLabel->setFixedSize(avatarSize, avatarSize);
        m_userAvatarLabel->setVisible(true);
    }

    const int sidebarActionIconSize = pinned ? 16 : 22;
    auto applySidebarActionIconSize = [sidebarActionIconSize](QPushButton* button)
    {
        if (button)
        {
            button->setIconSize(QSize(sidebarActionIconSize, sidebarActionIconSize));
        }
    };
    applySidebarActionIconSize(m_btnHome);
    applySidebarActionIconSize(m_btnFavorites);
    applySidebarActionIconSize(m_btnSettings);
    applySidebarActionIconSize(m_btnManage);
    applySidebarActionIconSize(m_btnLogout);

    for (auto *button : {m_btnCloudSync, m_btnDownloads}) {
        button->setFixedSize(20, 20);
        button->setIconSize(QSize(13, 13));
    }

    if (m_userNameLabel)
    {
        m_userNameLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        const QString userName = m_userNameLabel->fullText();
        const QString userRole = m_userNameLabel->property("userRoleText").toString();
        if (pinned && !userRole.isEmpty())
        {
            m_userNameLabel->setToolTip(userName.isEmpty() ? userRole : userName + "\n" + userRole);
        }
        else
        {
            m_userNameLabel->setToolTip(userName);
        }
    }
}

void HomeView::syncSidebarSelection()
{
    auto *current = m_contentSwitcher->currentWidget();
    const auto markPage = [](QPushButton *button, bool active) {
        if (button->property("activePage").toBool() == active)
            return;
        button->setProperty("activePage", active);
        button->style()->unpolish(button);
        button->style()->polish(button);
        button->update();
    };
    if (m_sidebarPinned) {
        markPage(m_btnHome, current == m_dashboardView);
        markPage(m_btnFavorites, current == m_favoritesView);
        markPage(m_btnSettings, m_lastRouteType == "SettingsView");
        markPage(m_btnManage, m_lastRouteType == "ManageView");
    }

    const QString libraryId = currentSearchLibraryId();
    if (!libraryId.isEmpty()) {
        for (int i = 0; i < m_libraryList->count(); ++i) {
            auto *item = m_libraryList->item(i);
            if (item->data(Qt::UserRole).toString() == libraryId) {
                if (!item->isSelected())
                    m_libraryList->setCurrentItem(item, QItemSelectionModel::ClearAndSelect);
                return;
            }
        }
    }
    m_libraryList->clearSelection();
}

void HomeView::updateServerArrow()
{
    const int side = m_sidebarPinned ? 13 : 16;
    auto arrow = ThemeManager::getAdaptiveIcon(":/svg/light/chevron-down.svg").pixmap(side, side);
    if (m_serverMenu && m_serverMenu->isVisible())
        arrow = arrow.transformed(QTransform().rotate(180));
    m_serverArrow->setPixmap(arrow);
}

void HomeView::applySidebarIcons()
{
    if (m_searchAction)
    {
        m_searchAction->setIcon(
            ThemeManager::getAdaptiveIcon(":/svg/light/search.svg"));
    }
    if (m_btnHome)
    {
        m_btnHome->setIcon(
            ThemeManager::getAdaptiveIcon(":/svg/light/home.svg"));
    }
    if (m_btnFavorites)
    {
        m_btnFavorites->setIcon(
            ThemeManager::getAdaptiveIcon(":/svg/light/heart.svg"));
    }
    if (m_btnSettings)
    {
        m_btnSettings->setIcon(
            ThemeManager::getAdaptiveIcon(":/svg/light/settings.svg"));
    }
    if (m_btnManage)
    {
        m_btnManage->setIcon(
            ThemeManager::getAdaptiveIcon(":/svg/light/server.svg"));
    }
    if (m_btnCloudSync)
    {
        m_btnCloudSync->setIcon(
            ThemeManager::getAdaptiveIcon(":/svg/light/cloud-sync.svg"));
    }
    if (m_btnDownloads)
    {
        m_btnDownloads->setIcon(
            ThemeManager::getAdaptiveIcon(":/svg/light/download-sidebar.svg"));
    }
    if (m_btnLogout)
    {
        m_btnLogout->setIcon(
            ThemeManager::getAdaptiveIcon(":/svg/light/logout.svg"));
    }
    if (m_userAvatarLabel && m_core && m_core->serverManager())
    {
        const ServerProfile activeProfile = m_core->serverManager()->activeProfile();
        const QString avatarIconPath = activeProfile.isAdmin
                                           ? QStringLiteral(":/svg/light/user-admin.svg")
                                           : QStringLiteral(":/svg/light/user.svg");
        m_userAvatarLabel->setPixmap(
            ThemeManager::getAdaptiveIcon(avatarIconPath).pixmap(20, 20));
    }
}

void HomeView::applySidebarCustomVisibility()
{
    const bool customEnabled = ConfigStore::instance()->get<bool>(ConfigKeys::SidebarCustomEnabled, false);

    if (!customEnabled)
    {
        if (m_searchBox) m_searchBox->setVisible(true);
        if (m_searchSpacer) m_searchSpacer->setVisible(true);
        if (m_btnHome) m_btnHome->setVisible(true);
        if (m_btnFavorites) m_btnFavorites->setVisible(true);
        return;
    }

    const bool hideSearch = ConfigStore::instance()->get<bool>(ConfigKeys::SidebarHideSearch, false);
    const bool hideHome = ConfigStore::instance()->get<bool>(ConfigKeys::SidebarHideHome, false);
    const bool hideFav = ConfigStore::instance()->get<bool>(ConfigKeys::SidebarHideFavorites, false);

    if (m_searchBox) m_searchBox->setVisible(!hideSearch);
    if (m_searchSpacer) m_searchSpacer->setVisible(!hideSearch);
    if (m_btnHome) m_btnHome->setVisible(!hideHome);
    if (m_btnFavorites) m_btnFavorites->setVisible(!hideFav);
}

void HomeView::syncSidebarVisibility()
{
    if (!m_sidebar || !m_edgeTrigger)
    {
        return;
    }

    const bool isImmersive = isCurrentViewImmersive();
    qDebug() << "[HomeView] Sync sidebar visibility:"
             << "pinned =" << m_sidebarPinned << "immersive =" << isImmersive;

    if (m_sidebarAnim && m_sidebarAnim->state() == QAbstractAnimation::Running)
    {
        m_sidebarAnim->stop();
    }
    if (m_sidebarAutoHideTimer)
    {
        m_sidebarAutoHideTimer->stop();
    }

    if (isImmersive)
    {
        m_sidebar->hide();
        m_edgeTrigger->hide();
        return;
    }

    if (m_sidebarPinned)
    {
        m_sidebar->show();
        m_edgeTrigger->hide();
        return;
    }

    const int sidebarW = m_sidebar->width();
    if (m_sidebarOnRight)
    {
        m_sidebar->setGeometry(width() + kSidebarHiddenOffset, 0, sidebarW, height());
        m_edgeTrigger->setGeometry(width() - kRightEdgeTriggerWidth, 0, kRightEdgeTriggerWidth, height());
    }
    else
    {
        m_sidebar->setGeometry(-sidebarW - kSidebarHiddenOffset, 0, sidebarW, height());
        m_edgeTrigger->setGeometry(0, 0, kLeftEdgeTriggerWidth, height());
    }

    m_sidebar->show();
    m_edgeTrigger->show();
}

void HomeView::applySidebarPosition()
{
    m_sidebar->setProperty("sidebarSide", m_sidebarOnRight ? "right" : "left");
    m_sidebar->style()->unpolish(m_sidebar);
    m_sidebar->style()->polish(m_sidebar);

    
    if (m_sidebarPinned)
    {
        m_contentLayout->removeWidget(m_sidebar);
        if (m_sidebarOnRight)
        {
            m_contentLayout->addWidget(m_sidebar);
        }
        else
        {
            m_contentLayout->insertWidget(0, m_sidebar);
        }
        syncSidebarVisibility();
        return;
    }

    const int sidebarW = m_sidebar->width();

    
    if (auto *shadow = qobject_cast<QGraphicsDropShadowEffect *>(m_sidebar->graphicsEffect()))
    {
        shadow->setOffset(m_sidebarOnRight ? -4 : 4, 0);
    }

    
    if (m_sidebarOnRight)
    {
        m_edgeTrigger->setGeometry(width() - kRightEdgeTriggerWidth, 0, kRightEdgeTriggerWidth, height());
    }
    else
    {
        m_edgeTrigger->setGeometry(0, 0, kLeftEdgeTriggerWidth, height());
    }

    
    if (m_sidebarAnim->state() == QAbstractAnimation::Running)
        m_sidebarAnim->stop();
    if (m_sidebarOnRight)
    {
        m_sidebar->setGeometry(width() + kSidebarHiddenOffset, 0, sidebarW, height());
    }
    else
    {
        m_sidebar->setGeometry(-sidebarW - kSidebarHiddenOffset, 0, sidebarW, height());
    }
}




void HomeView::applySidebarPinned(bool pinned)
{
    qDebug() << "[HomeView] Sidebar pinned mode changed:" << pinned
             << "position:" << (m_sidebarOnRight ? "right" : "left");

    if (m_sidebar->property("pinned").toBool() != pinned) {
        m_sidebar->setProperty("pinned", pinned);
        m_sidebar->style()->unpolish(m_sidebar);
        m_sidebar->style()->polish(m_sidebar);
        
        const auto children = m_sidebar->findChildren<QWidget *>();
        for (auto *widget : children) {
            if (widget != m_libraryList->verticalScrollBar() &&
                !widget->objectName().startsWith(QLatin1String("sidebar-")))
                continue;
            widget->style()->unpolish(widget);
            widget->style()->polish(widget);
            widget->update();
        }
        for (int i = 0; i < m_libraryList->count(); ++i) {
            auto *item = m_libraryList->item(i);
            if (auto *row = qobject_cast<SidebarLibraryRow *>(m_libraryList->itemWidget(item))) {
                row->setPinned(pinned);
                item->setSizeHint(row->sizeHint());
            }
        }
    }
    if (pinned)
    {
        
        if (m_sidebarAnim->state() == QAbstractAnimation::Running)
            m_sidebarAnim->stop();
        m_sidebarAutoHideTimer->stop();

        
        m_sidebar->setGraphicsEffect(nullptr);

        
        applySidebarMetrics(true);
        syncSidebarSelection();
        m_sidebar->setMinimumHeight(0);
        m_sidebar->setMaximumHeight(QWIDGETSIZE_MAX);

        
        if (m_sidebarOnRight)
        {
            m_contentLayout->addWidget(m_sidebar);
        }
        else
        {
            m_contentLayout->insertWidget(0, m_sidebar);
        }
        syncSidebarVisibility();
        m_sidebar->raise(); 
    }
    else
    {
        
        m_contentLayout->removeWidget(m_sidebar);
        m_sidebar->setParent(this); 

        
        auto *shadow = new QGraphicsDropShadowEffect(this);
        shadow->setBlurRadius(25);
        shadow->setColor(QColor(0, 0, 0, 30));
        shadow->setOffset(m_sidebarOnRight ? -4 : 4, 0);
        m_sidebar->setGraphicsEffect(shadow);

        
        applySidebarMetrics(false);
        syncSidebarVisibility();
    }
}
