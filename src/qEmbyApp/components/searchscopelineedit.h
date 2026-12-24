#ifndef SEARCHSCOPELINEEDIT_H
#define SEARCHSCOPELINEEDIT_H

#include <QLineEdit>
#include <QList>
#include <QPair>
#include <QStringList>

class QAction;
class QFrame;
class QGraphicsOpacityEffect;
class QVariantAnimation;
class QVBoxLayout;
class SearchHistoryChip;

class SearchScopeLineEdit : public QLineEdit
{
    Q_OBJECT

public:
    explicit SearchScopeLineEdit(QWidget* parent = nullptr);
    void setSearchScope(const QList<QPair<QString, QString>>& libraries,
                        const QString& currentLibraryId, const QStringList& selectedLibraryIds);
    bool isScopeMenuVisible() const;

Q_SIGNALS:
    void scopeMenuOpening();
    void scopeSelectionRequested(const QStringList& libraryIds);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    void openScopeMenu();
    void dismissScopeMenu(bool immediate = false);
    void animatePopup(bool opening);
    void applyPopupProgress(qreal progress);
    void syncPopupSelection();
    void updateScopeAction();

    QList<QPair<QString, QString>> m_libraries;
    QList<QPair<QString, SearchHistoryChip*>> m_libraryButtons;
    QString m_currentLibraryId;
    QStringList m_selectedLibraryIds;
    QFrame* m_scopePopup;
    QVBoxLayout* m_popupLayout;
    QFrame* m_popupCard = nullptr;
    QGraphicsOpacityEffect* m_popupOpacity = nullptr;
    QVariantAnimation* m_popupAnimation;
    QPoint m_popupAnchor;
    int m_popupSlide = 8;
    qreal m_popupProgress = 0.0;
    bool m_popupClosing = false;
    QAction* m_scopeAction;
    SearchHistoryChip* m_allButton = nullptr;
    SearchHistoryChip* m_currentButton = nullptr;
};

#endif
