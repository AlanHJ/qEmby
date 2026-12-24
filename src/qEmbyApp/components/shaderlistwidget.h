#pragma once

#include <QColor>
#include <QIcon>
#include <QListWidget>
#include <QPersistentModelIndex>
#include <QPointer>
#include <QStringList>

class ShaderListWidget final : public QListWidget
{
    Q_OBJECT
    Q_PROPERTY(QColor badgeBackground MEMBER m_badgeBackground)
    Q_PROPERTY(QColor badgeText MEMBER m_badgeText)
    Q_PROPERTY(QColor importedBadgeBackground MEMBER m_importedBadgeBackground)
    Q_PROPERTY(QColor importedBadgeText MEMBER m_importedBadgeText)
    Q_PROPERTY(QColor actionHover MEMBER m_actionHover)
    Q_PROPERTY(QColor confirmBackground MEMBER m_confirmBackground)
    Q_PROPERTY(QColor dropLine MEMBER m_dropLine)

public:
    enum class Mode { Library, Chain };
    enum ItemRole { ShaderIdRole = Qt::UserRole, SourceRole, ImportedRole, RemovableRole };

    explicit ShaderListWidget(Mode mode, QWidget *parent = nullptr);
    void setDropSource(ShaderListWidget *source);
    void setActionIcons(const QIcon &remove, const QIcon &confirm);
    void setActionDescriptions(const QString &remove, const QString &confirm, const QString &confirmSelection);
    void setPlaceholderText(const QString &text);
    QStringList selectedShaderIds() const;

signals:
    void removeRequested(const QList<int> &rows);
    void shadersDropped(const QStringList &ids, int row);
    void orderChanged();

protected:
    void paintEvent(QPaintEvent *event) override;
    bool viewportEvent(QEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void startDrag(Qt::DropActions supportedActions) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    class RowDelegate;
    QRect actionRect(const QRect &row) const;
    QModelIndex actionAt(const QPoint &position) const;
    void activateRemoval(const QModelIndex &index);
    void setDropRow(int row);
    int insertionRow(const QPoint &position) const;
    void moveSelectedRows(int destination);
    bool isLibraryDrag(const QDropEvent *event) const;

    QPointer<ShaderListWidget> m_dropSource;
    Mode m_mode;
    QPersistentModelIndex m_pressedAction;
    QList<QPersistentModelIndex> m_confirmingActions;
    int m_dropRow = -1;
    QIcon m_removeIcon;
    QIcon m_confirmIcon;
    QString m_removeDescription;
    QString m_confirmDescription;
    QString m_confirmSelectionDescription;
    QString m_placeholderText;
    QColor m_badgeBackground;
    QColor m_badgeText;
    QColor m_importedBadgeBackground;
    QColor m_importedBadgeText;
    QColor m_actionHover;
    QColor m_confirmBackground;
    QColor m_dropLine;
};
