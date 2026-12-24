#ifndef HOMEVIEW_H
#define HOMEVIEW_H

#include <QStack>
#include <QElapsedTimer>
#include <QWidget>
#include <QHBoxLayout>
#include <QPropertyAnimation>
#include <QPointer>
#include <QPair>
#include <QStringList>
#include <qcorotask.h>
#include <optional>
#include <models/media/mediaitem.h>

class QTimer;
class QEmbyCore;
class SlidingStackedWidget;
class QLabel;
class QPushButton;
class QAction;
class QListWidget;
class QCompleter;
class QStringListModel;
class ElidedLabel;
class QGridLayout;
class FieldPopup;
class LoadingOverlay;
class QVBoxLayout;
class DashboardView;
class FavoritesView;
class SettingsView;
class SmoothScrollController;
class SeasonView; 
class PlaybackManager; 
class PlayerView;      
class ManageView;      
class WebdavProfileStore;
class MiniMusicPlayer;
class SearchScopeLineEdit;


struct RouteInfo {
    QPointer<QWidget> widget; 
    bool isDynamic;           
    QString routeType;        
    QString routeId;          
    QString routeTitle;       
    QString routeExtraId;     
    QString owningLibraryId;
    QStringList searchLibraryIds;
};

class HomeView : public QWidget
{
    Q_OBJECT
public:
    explicit HomeView(QEmbyCore* core, QWidget *parent = nullptr);
    ~HomeView() override;
    
    
    QCoro::Task<void> refreshProfile();

    
    void triggerScopedSearch(const QString& query);
    void attachSearchScopePicker(SearchScopeLineEdit* picker);

    
    bool canNavigateBack() const;

    bool canGoHome() const;

    bool canGoFav() const;

    
    PlayerView* activePlayerView() const;

public Q_SLOTS:
    
    void navigateBack();
    void goHome();
    void goFav();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

signals:
    void logoutRequested();
    void canNavigateBackChanged(bool canBack);
    void homeContentSwitched();
    void serverSwitchingChanged(bool switching);
    void serverSwitched();
    void searchScopeChanged();
    
    
    void immersiveStateChanged(bool isImmersive);
    void playerChromeVisibilityChanged(bool visible);

private:
    void scheduleProfileRefresh();
    void setupUi();
    void setupSidebar();
    void openServerMenu();
    void checkSidebarAutoHide();
    QCoro::Task<void> switchServer(QString serverId);
    void setServerSwitching(bool switching);
    void cancelServerSwitch();

    void showSidebar();
    void hideSidebar();
    void applySidebarPosition();
    void applySidebarPinned(bool pinned);
    bool isCurrentViewImmersive() const;
    int sidebarWidthForMode(bool pinned) const;
    void applySidebarMetrics(bool pinned);
    void syncSidebarSelection();
    void updateServerArrow();
    void applySidebarIcons();
    void applySidebarCustomVisibility();
    void syncSidebarVisibility();
    void openCloudSyncDialog();
    void setupSearchHistory();
    void updateSearchCompleter(const QString &text = QString());
    QString currentSearchServerId() const;
    QList<QPair<QString, QString>> availableSearchLibraries() const;
    QString currentSearchLibraryId() const;
    void setSearchLibraryIds(const QStringList& libraryIds);
    void triggerGlobalSearch(const QString& query);
    void triggerSearch(const QString& query, const QStringList& libraryIds);

    
    void pushView(QWidget* view);
    void resetToView(QWidget* view, bool animate = true);

    QWidget* createDetailView(const QString& itemId, const QString& itemName = "", const MediaItem& seedItem = {});
    QWidget* createCategoryView(const QString& categoryId, const QString& title = "");
    QWidget* createLibraryView(const QString& libraryId, const QString& title = "",
                               const QString& owningLibraryId = {});
    QWidget* createPersonView(const QString& personId, const QString& personName = "");
    QWidget* createSearchView(const QString& query, const QStringList& libraryIds);
    QWidget* createFilteredView(const QString& filterType, const QString& filterValue);
    PlayerView* createPlayerShell(const QString& mediaId, const QString& title);
    void prepareEmbeddedPlayer(quint64 intent, const QString& id, const QString& title, QElapsedTimer elapsed);
    QWidget* createPlayerView(const QString& mediaId, const QString& title, const QString& streamUrl, long long startPositionTicks, const QVariant &extraData);
    QWidget* createSettingsView();
    QWidget* createManageView(); 
    
    
    QWidget* createSeasonView(const QString& seriesId, const QString& seasonId, const QString& seasonName);

    
    void launchPlayer(const QString& mediaId, const QString& title, const QString& streamUrl, long long startPositionTicks, const QVariant& extraData);

    QEmbyCore* m_core;
    MiniMusicPlayer* m_miniMusicPlayer = nullptr;

    SlidingStackedWidget* m_contentSwitcher = nullptr;
    QPointer<PlayerView> m_preparingPlayer;
    bool m_isDestroying = false;
    QStack<RouteInfo> m_navStack; 

    DashboardView* m_dashboardView = nullptr;
    FavoritesView* m_favoritesView = nullptr;

    QWidget* m_sidebar = nullptr;
    QWidget* m_edgeTrigger = nullptr;
    QPropertyAnimation* m_sidebarAnim = nullptr;
    QTimer* m_sidebarAutoHideTimer = nullptr;   
    bool m_sidebarOnRight = false;
    bool m_sidebarPinned = false;
    bool m_sidebarPinnedApplied = false;
    QHBoxLayout* m_contentLayout = nullptr;

    QPushButton* m_serverButton = nullptr;
    QGridLayout* m_serverHeaderLayout = nullptr;
    QLabel* m_serverArrow = nullptr;
    QPointer<FieldPopup> m_serverMenu;
    LoadingOverlay* m_serverSwitchOverlay = nullptr;
    bool m_switchingServer = false;
    quint64 m_serverSwitchAttempt = 0;
    QLabel* m_serverIconLabel = nullptr;
    QHBoxLayout* m_serverInfoLayout = nullptr;
    QVBoxLayout* m_sidebarFooterActionsLayout = nullptr;
    ElidedLabel* m_serverNameLabel = nullptr;
    ElidedLabel* m_serverAddressLabel = nullptr;
    SearchScopeLineEdit* m_searchBox = nullptr;
    QAction* m_searchAction = nullptr;
    QCompleter* m_searchCompleter = nullptr;
    QStringListModel* m_searchHistoryModel = nullptr;
    QStringList m_searchLibraryIds;

    QPushButton* m_btnHome = nullptr;
    QPushButton* m_btnFavorites = nullptr;
    QWidget* m_navArea = nullptr;
    QWidget* m_searchSpacer = nullptr;
    QListWidget* m_libraryList = nullptr;
    SmoothScrollController* m_sidebarLibraryScrollController = nullptr;

    QLabel* m_userAvatarLabel = nullptr;
    QHBoxLayout* m_userInfoLayout = nullptr;
    ElidedLabel* m_userNameLabel = nullptr;
    QPushButton* m_btnCloudSync = nullptr;
    QPushButton* m_btnSettings = nullptr;
    QPushButton* m_btnManage = nullptr;
    QPushButton* m_btnDownloads = nullptr;
    QPushButton* m_btnLogout = nullptr;
    WebdavProfileStore* m_webdavStore = nullptr;

    std::optional<QCoro::Task<void>> m_pendingProfileRefreshTask;
    int m_profileRefreshGeneration = 0;
    QString m_sidebarLibraryServerId;
    QString m_sidebarLibraryUserId;
    QString m_lastRouteType;
};

#endif 
