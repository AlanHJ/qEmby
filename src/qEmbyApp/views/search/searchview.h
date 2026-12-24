#ifndef SEARCHVIEW_H
#define SEARCHVIEW_H

#include "../baseview.h"
#include <models/media/mediaitem.h>
#include <QStringList>
#include <qcorotask.h>

class MediaGridWidget;
class QLabel;
class QButtonGroup;
class QPushButton;
class ModernSortButton;

class SearchView : public BaseView
{
    Q_OBJECT
public:
    explicit SearchView(QEmbyCore* core, QWidget *parent = nullptr);

    
    QCoro::Task<void> performSearch(QString query, QStringList libraryIds);

protected:
    
    void onMediaItemUpdated(const MediaItem& item) override;

private slots:
    
    QCoro::Task<void> onTabChanged(int tabId);

    
    void onViewModeChanged();
    void onSortChanged();

private:
    void setupUi();
    void setupTopBar(class QHBoxLayout* headerLayout);
    void saveSortPreference();
    void restoreSortPreference();
    void applyCurrentSort();

    QString m_currentQuery;
    QStringList m_currentLibraryIds;
    QString m_preferenceServerId;
    QString m_searchUserId;
    quint64 m_requestGeneration = 0;

    
    QList<MediaItem> m_currentItems;

    QLabel* m_titleLabel;
    QLabel* m_statsLabel;

    QButtonGroup* m_tabGroup;
    MediaGridWidget* m_mediaGrid;

    QPushButton* m_btnViewToggle;
    ModernSortButton* m_sortButton;
};

#endif 
