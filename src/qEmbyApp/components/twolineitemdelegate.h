#ifndef TWOLINEITEMDELEGATE_H
#define TWOLINEITEMDELEGATE_H

#include <QStyledItemDelegate>


class TwoLineItemDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    static constexpr int HighlightLabelRole = Qt::UserRole + 3;

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;
};

#endif
