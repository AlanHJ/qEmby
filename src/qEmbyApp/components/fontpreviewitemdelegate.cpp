#include "fontpreviewitemdelegate.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QPainter>
#include <QStyle>
#include <QWidget>
#include <utility>

FontPreviewItemDelegate::FontPreviewItemDelegate(QString sample, QObject *parent)
    : QStyledItemDelegate(parent), m_sample(std::move(sample))
{
}

void FontPreviewItemDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
                                    const QModelIndex &index) const
{
    QStyledItemDelegate::paint(painter, option, index);
    if (!index.data(Qt::FontRole).isValid()) return;

    QStyleOptionViewItem row(option);
    initStyleOption(&row, index);
    const auto *style = row.widget ? row.widget->style() : QApplication::style();
    const int textInset = style->pixelMetric(QStyle::PM_FocusFrameHMargin, &row, row.widget) + 1;
    QRect textRect = style->subElementRect(QStyle::SE_ItemViewItemText, &row, row.widget)
                         .adjusted(textInset, 0, -textInset, 0);
    if (const auto *view = qobject_cast<const QAbstractItemView *>(row.widget)) {
        const QRect viewport = view->viewport()->rect();
        textRect.setRight(qMin(textRect.right(), viewport.right() - textInset));
    }

    constexpr int gap = 16;
    const int nameWidth = row.fontMetrics.horizontalAdvance(row.text);
    const int sampleWidth = row.fontMetrics.horizontalAdvance(m_sample);
    if (nameWidth + gap + sampleWidth > textRect.width()) return;

    painter->save();
    painter->setClipRect(textRect, Qt::IntersectClip);
    painter->setFont(row.font);
    const bool selected = row.state.testFlag(QStyle::State_Selected);
    style->drawItemText(painter, textRect, Qt::AlignRight | Qt::AlignVCenter | Qt::TextSingleLine,
                        row.palette, row.state.testFlag(QStyle::State_Enabled), m_sample,
                        selected ? QPalette::HighlightedText : QPalette::Text);
    painter->restore();
}
