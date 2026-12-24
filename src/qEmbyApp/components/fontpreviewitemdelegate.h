#ifndef FONTPREVIEWITEMDELEGATE_H
#define FONTPREVIEWITEMDELEGATE_H

#include <QStyledItemDelegate>
#include <QString>

class FontPreviewItemDelegate : public QStyledItemDelegate
{
public:
    explicit FontPreviewItemDelegate(QString sample, QObject *parent = nullptr);

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override;

private:
    QString m_sample;
};

#endif
