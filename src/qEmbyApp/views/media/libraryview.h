#ifndef LIBRARYVIEW_H
#define LIBRARYVIEW_H

#include "../baseview.h"
#include <qembycore.h>
#include <models/media/mediaitem.h>
#include <QHash>
#include <QList>
#include <QSet>
#include <QStringList>
#include <qcorotask.h>

class QPushButton;
class QButtonGroup;
class MediaGridWidget;
class ModernSortButton;
class ArtworkViewButton;
class ElidedLabel;
class QLabel;
struct QEMBYCORE_EXPORT MediaQueryPage;

class LibraryView : public BaseView
{
    Q_OBJECT
public:
    enum ViewMode {
        LibraryMode,
        PersonMode,
        FilteredMode
    };

    explicit LibraryView(QEmbyCore* core, QWidget *parent = nullptr);
    
    
    QCoro::Task<void> loadLibrary(QString libraryId, QString libraryName);
    QCoro::Task<void> loadPerson(QString personId, QString personName);
    QCoro::Task<void> loadFiltered(QString filterType, QString filterValue);

protected:
    
    void onMediaItemUpdated(const MediaItem& item) override;
    void onMediaItemRemoved(const QString& itemId) override;

private slots:
    
    QCoro::Task<void> onFilterChanged();

private:
    enum class PaginationMode { Detect, Automatic, OnScroll };
    struct ServerPagination {
        PaginationMode mode = PaginationMode::Detect;
        int pageSize = 0;
    };

    struct QueryState {
        ViewMode mode = LibraryMode;
        QString targetId;
        QString sortBy;
        QString sortOrder;
        QString filters;
        QString includeTypes;
        QString genreFilter;
        QString tagFilter;
        QString studioFilter;
        bool recursive = false;
        bool includeChildCount = false;
        bool needsPlaylistEnrichment = false;
    };

    void setupTopBar(class QHBoxLayout* headerLayout);
    
    void updateFavBtnState();
    void updatePersonOverview();
    QCoro::Task<void> openPersonOverview();
    QCoro::Task<QList<MediaItem>> enrichPlaylistItemsForRemoval(QList<MediaItem> items, int generation);
    QueryState buildCurrentQueryState(const QString& sortBy, const QString& sortOrder) const;
    bool isQueryValid(const QueryState& query) const;
    void resetPaginationState();
    void updateStatsLabel();
    QCoro::Task<MediaQueryPage> fetchPage(const QueryState& query, int startIndex, int limit);
    QCoro::Task<void> loadItemsPage(int generation);
    void queueAutomaticPage();
    QString currentPreferenceTargetId() const;
    void applyViewMode(bool isTile);
    
    void saveSortPreference();
    void restoreSortPreference();
    void saveViewPreference(bool isTile);
    void restoreViewPreference();
    void saveTabPreference();
    void restoreTabPreference();

    ViewMode m_currentMode;        
    QString m_currentLibraryId;
    QString m_currentPersonId;     
    QString m_filterType;          
    QString m_filterValue;         
    MediaItem m_currentMediaItem;  
    bool m_isFavorite = false;     

    ElidedLabel* m_titleLabel;
    QWidget* m_personOverviewWidget = nullptr;
    ElidedLabel* m_personOverviewLabel = nullptr;
    QPushButton* m_personOverviewMoreBtn = nullptr;
    QPushButton* m_favBtn;         
    
    QWidget* m_tabBarWidget;       
    QButtonGroup* m_tabGroup;
    ModernSortButton* m_sortButton; 
    ArtworkViewButton* m_viewSwitchBtn;
    QLabel* m_statsLabel;

    MediaGridWidget* m_mediaGrid;
    QueryState m_activeQuery;
    QString m_paginationServerId;
    QHash<QString, ServerPagination> m_paginationByServer;
    ServerPagination m_pagination;
    QList<MediaItem> m_loadedItems;
    QSet<QString> m_loadedItemIds;
    QHash<QString, QStringList> m_playlistEntryIds;
    bool m_playlistEntryIdsFetched = false;
    int m_totalItemCount = -1;
    int m_nextStartIndex = 0;
    int m_requestGeneration = 0;
    bool m_isResolvingTarget = false;
    bool m_hasMoreItems = false;
    bool m_isLoadingPage = false;
};

#endif 
