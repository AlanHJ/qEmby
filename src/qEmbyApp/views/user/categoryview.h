#ifndef CATEGORYVIEW_H
#define CATEGORYVIEW_H

#include "../baseview.h" 
#include <models/media/mediaitem.h>
#include <QList>
#include <QSet>
#include <QString>
#include <qcorotask.h>

class MediaGridWidget;
class ElidedLabel;
class ModernSortButton;
class ArtworkViewButton;
class QPushButton;
class QLabel;
class QHBoxLayout;

class QPropertyAnimation;

class CategoryView : public BaseView {
    Q_OBJECT
public:
    explicit CategoryView(QEmbyCore* core, QWidget *parent = nullptr);
    
    
    QCoro::Task<void> loadCategory(QString categoryType, QString title);

protected:
    
    void onMediaItemUpdated(const MediaItem& item) override;
    
    
    void onMediaItemRemoved(const QString& itemId) override;

private slots:
    
    QCoro::Task<void> onFilterChanged();

private:
    struct CategoryPagination {
        enum Mode { Detect, Automatic, OnScroll };
        Mode mode = Detect;
        QString favoriteType;
        QString sortBy;
        QString sortOrder;
        int requestLimit = 0;
        int pageSize = 300;
        int offset = 0;
        int total = -1;
        bool loading = false;
        bool hasMore = false;
        QSet<QString> seenIds;
        QSet<QByteArray> pageFingerprints;
    } m_page;

    void setupTopBar(QHBoxLayout* headerLayout);
    bool isCastStyleCategory(const QString& categoryType) const;
    QString currentViewPreferenceCategoryId() const;
    void applyViewMode(bool isTile);
    void saveViewPreference(QString viewMode);
    void restoreViewPreference();
    int dashboardCategoryRequestLimit(const QString& categoryType) const;
    QCoro::Task<void> loadCategoryPage();
    void updateCategoryStats();
    void queueNextPage();

    
    QCoro::Task<void> refreshData();

    QString m_currentCategory;
    
    ElidedLabel* m_titleLabel;
    ModernSortButton* m_sortButton; 
    ArtworkViewButton* m_viewSwitchBtn;
    QPushButton* m_refreshBtn;   
    QLabel* m_statsLabel;
    
    MediaGridWidget* m_mediaGrid;
    int m_requestGeneration = 0;

    
    QPropertyAnimation* m_refreshAnimation = nullptr;
};

#endif 
