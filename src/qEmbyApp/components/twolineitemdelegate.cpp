#include "twolineitemdelegate.h"

#include <QApplication>
#include <QPainter>
#include <QStyle>
#include <QWidget>

void TwoLineItemDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
                                const QModelIndex &index) const
{
    QStyleOptionViewItem row(option);
    initStyleOption(&row, index);
    const QString title = row.text;
    row.text.clear();
    row.showDecorationSelected = true;
    const QString highlightLabel = index.data(HighlightLabelRole).toString();
    row.state.setFlag(QStyle::State_On, !highlightLabel.isEmpty());
    painter->save();
    auto *style = row.widget ? row.widget->style() : QApplication::style();
    style->drawControl(QStyle::CE_ItemViewItem, &row, painter, row.widget);

    const QRect content = row.rect.adjusted(14, 0, -14, 0);
    const bool selected = row.state.testFlag(QStyle::State_Selected);
    const auto titleColor = row.palette.color(selected ? QPalette::HighlightedText : QPalette::Text);
    QFont titleFont(row.font);
    titleFont.setWeight(QFont::DemiBold);
    if (titleFont.pixelSize() > 0) titleFont.setPixelSize(titleFont.pixelSize() + 1);
    else if (titleFont.pointSizeF() > 0) titleFont.setPointSizeF(titleFont.pointSizeF() + 0.75);
    const QFontMetrics titleMetrics(titleFont);
    const QFontMetrics metaMetrics(row.font);
    const int gap = 3;
    const int top = content.center().y() - (titleMetrics.height() + metaMetrics.height() + gap) / 2;
    painter->setClipRect(content, Qt::IntersectClip);
    painter->setFont(titleFont);
    painter->setPen(titleColor);
    painter->drawText(content.left(), top + titleMetrics.ascent(),
                      titleMetrics.elidedText(title, Qt::ElideRight, content.width()));
    painter->setFont(row.font);
    painter->setPen(row.palette.color(QPalette::PlaceholderText));
    QString summary = index.data(Qt::AccessibleDescriptionRole).toString();
    if (!highlightLabel.isEmpty()) summary.prepend(highlightLabel + QStringLiteral(" · "));
    painter->drawText(content.left(), top + titleMetrics.height() + gap + metaMetrics.ascent(),
                      metaMetrics.elidedText(summary, Qt::ElideRight, content.width()));
    painter->restore();
}

QSize TwoLineItemDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &) const
{
    return QSize(0, option.fontMetrics.height() * 2 + 21);
}
