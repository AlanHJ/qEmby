#ifndef TWOLINEITEMDELEGATE_H
#define TWOLINEITEMDELEGATE_H

#include <QIcon>
#include <QList>
#include <QPersistentModelIndex>
#include <QStyledItemDelegate>

class LoadingSpinner;
class QAbstractItemView;


class TwoLineItemDelegate : public QStyledItemDelegate
{
    Q_OBJECT

public:
    static constexpr int HighlightLabelRole = Qt::UserRole + 3;
    static constexpr int SubtitleRole = Qt::UserRole + 4;
    struct TitleColumn {
        int role;
        QIcon icon;
        QString widthSample;
    };

    explicit TwoLineItemDelegate(QAbstractItemView *view, const QIcon &actionIcon = {},
                                 const QString &actionToolTip = {});
    void setTitleColumns(const QList<TitleColumn> &columns);
    void setActionLoading(bool loading, const QModelIndex &index = {});
    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;

signals:
    void actionTriggered(const QModelIndex &index);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QRect actionRect(const QRect &row) const;
    QModelIndex actionAt(const QPoint &pos) const;
    void updateSpinner();

    QAbstractItemView *m_view;
    QList<TitleColumn> m_titleColumns;
    QIcon m_actionIcon;
    QString m_actionToolTip;
    QPersistentModelIndex m_pressedAction;
    QPersistentModelIndex m_loadingIndex;
    LoadingSpinner *m_spinner = nullptr;
    bool m_loading = false;
};

#endif
