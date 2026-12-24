#ifndef SIDEBARSERVERDELEGATE_H
#define SIDEBARSERVERDELEGATE_H

#include <QStyledItemDelegate>

class SidebarServerDelegate final : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    enum Role { ServerId = Qt::UserRole, Active, Detail, Disambiguation };

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &) const override;
};

#endif
