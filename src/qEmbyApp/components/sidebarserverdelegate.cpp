#include "sidebarserverdelegate.h"

#include "../managers/thememanager.h"
#include <QApplication>
#include <QPainter>
#include <QStyle>
#include <QWidget>

void SidebarServerDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
                                  const QModelIndex &index) const
{
    QStyleOptionViewItem row(option);
    initStyleOption(&row, index);
    const QString name = row.text;
    const QIcon icon = row.icon;
    const bool active = index.data(Active).toBool();
    const bool narrow = row.rect.width() < 140;
    row.text.clear();
    row.icon = QIcon();
    row.features.setFlag(QStyleOptionViewItem::HasDecoration, false);
    row.showDecorationSelected = true;
    row.state.setFlag(QStyle::State_HasFocus, false);

    painter->save();
    auto *style = row.widget ? row.widget->style() : QApplication::style();
    style->drawControl(QStyle::CE_ItemViewItem, &row, painter, row.widget);

    const int inset = narrow ? 5 : 9;
    const int gap = narrow ? 5 : 10;
    const int side = option.decorationSize.width();
    QRect content = row.rect.adjusted(inset, 0, -inset, 0);
    const int center = content.top() + content.height() / 2;
    icon.paint(painter, QRect(content.left(), center - side / 2, side, side));
    content.adjust(side + gap, 0, 0, 0);

    
    if (active) {
        const int mark = narrow ? 12 : 15;
        const auto check = ThemeManager::getAdaptiveIcon(
            QStringLiteral(":/svg/light/check.svg"), row.palette.color(QPalette::HighlightedText));
        check.paint(painter, QRect(content.right() - mark + 1, center - mark / 2, mark, mark));
        content.adjust(0, 0, -mark - 4, 0);
    }

    painter->setClipRect(content, Qt::IntersectClip);
    const QString detail = index.data(Disambiguation).toString();
    if (!detail.isEmpty()) {
        QFont small(row.font);
        small.setWeight(QFont::Normal);
        if (small.pixelSize() > 0)
            small.setPixelSize(qMax(10, small.pixelSize() - 2));
        const QFontMetrics metrics(small);
        const QString text = metrics.elidedText(detail, Qt::ElideMiddle, content.width() / 2);
        painter->setFont(small);
        painter->setPen(row.palette.color(QPalette::PlaceholderText));
        painter->drawText(content, Qt::AlignRight | Qt::AlignVCenter, text);
        content.adjust(0, 0, -metrics.horizontalAdvance(text) - 5, 0);
    }
    painter->setFont(row.font);
    painter->setPen(row.palette.color(QPalette::Text));
    painter->drawText(content, Qt::AlignLeft | Qt::AlignVCenter,
                      row.fontMetrics.elidedText(name, Qt::ElideRight, content.width()));
    painter->restore();
}

QSize SidebarServerDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &) const
{
    return QSize(0, qMax(36, option.fontMetrics.height() + 16));
}
