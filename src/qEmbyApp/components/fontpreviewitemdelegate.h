#ifndef FONTPREVIEWITEMDELEGATE_H
#define FONTPREVIEWITEMDELEGATE_H

#include <QStyledItemDelegate>
#include <QString>

class FontPreviewItemDelegate : public QStyledItemDelegate
{
public:
    static constexpr int FontFamilyRole = Qt::UserRole + 0x101;

    explicit FontPreviewItemDelegate(QString sample, QObject *parent = nullptr);

    QSize sizeHint(const QStyleOptionViewItem &option,
                   const QModelIndex &index) const override;
    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override;

private:
    QString m_sample;
};

#endif
