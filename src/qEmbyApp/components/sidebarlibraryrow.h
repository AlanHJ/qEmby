#ifndef SIDEBARLIBRARYROW_H
#define SIDEBARLIBRARYROW_H
#include <QWidget>
#include <QString>
class QLabel;
class ElidedLabel;
class QPushButton;

class SidebarLibraryRow : public QWidget
{
    Q_OBJECT
public:
    SidebarLibraryRow(QString serverId, QString libraryId, const QString &collectionType,
                      const QString &title, bool pinned, QWidget *parent = nullptr);
    void setPinned(bool pinned);
    void setSelected(bool selected);
    QSize sizeHint() const override;
protected:
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
private:
    void refreshVisibility();
    void refreshIcon();
    QString m_serverId;
    QString m_libraryId;
    QString m_iconPath;
    bool m_pinned = false;
    bool m_selected = false;
    QLabel *m_icon = nullptr;
    ElidedLabel *m_name = nullptr;
    QPushButton *m_visibilityButton = nullptr;
};
#endif
