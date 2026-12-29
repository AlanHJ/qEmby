#include "moderncomboitemdelegate.h"
#include "moderncombobox.h"
#include <QPainter>
#include <QPainterPath>
#include <QStyle>
#include <QStyleOptionViewItem>

ModernComboItemDelegate::ModernComboItemDelegate(ModernComboBox *combo, QObject *parent)
    : QStyledItemDelegate(parent), m_combo(combo) {}

QSize ModernComboItemDelegate::sizeHint(const QStyleOptionViewItem &option,
                                        const QModelIndex &index) const {
  QSize size = QStyledItemDelegate::sizeHint(option, index);
  const int rowHeight = m_combo && m_combo->isCompact() ? 30 : 36;
  size.setHeight(qMax(rowHeight, size.height()));
  return size;
}

void ModernComboItemDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
                                    const QModelIndex &index) const {
  QStyleOptionViewItem opt = option;
  initStyleOption(&opt, index);
  if (m_combo) opt.palette = m_combo->popupItemPalette(opt.palette);
  if (opt.features.testFlag(QStyleOptionViewItem::HasCheckIndicator) ||
      index.data(Qt::AccessibleDescriptionRole).toString() == "separator") {
    QStyledItemDelegate::paint(painter, opt, index);
    return;
  }

  
  const bool current = m_combo && index.row() == m_combo->currentIndex();
  const bool enabled = opt.state.testFlag(QStyle::State_Enabled);
  const bool active = enabled && (opt.state.testFlag(QStyle::State_MouseOver) ||
                                  opt.state.testFlag(QStyle::State_Selected));
  const bool rtl = opt.direction == Qt::RightToLeft;
  const QRect row = opt.rect.adjusted(0, 1, 0, -1);
  painter->save();
  painter->setClipRect(opt.rect, Qt::IntersectClip);
  painter->setRenderHint(QPainter::Antialiasing);
  if (current || active) {
    painter->setPen(Qt::NoPen);
    painter->setBrush(current ? opt.palette.highlight() : opt.palette.alternateBase());
    painter->drawRoundedRect(row, 7, 7);
  }
  if (!enabled) painter->setOpacity(0.45);
  const QColor ink = current ? opt.palette.highlightedText().color() : opt.palette.text().color();
  QRect label = row.adjusted(10, 0, -29, 0);
  if (!opt.icon.isNull()) {
    const QSize size = opt.decorationSize.boundedTo(QSize(20, 20));
    QRect iconRect(QPoint(label.left(), row.top() + (row.height() - size.height()) / 2), size);
    opt.icon.paint(painter, QStyle::visualRect(opt.direction, row, iconRect),
                   Qt::AlignCenter, enabled ? QIcon::Normal : QIcon::Disabled);
    label.setLeft(iconRect.right() + 9);
  }
  painter->setPen(ink);
  painter->setFont(opt.font);
  const Qt::Alignment align = Qt::AlignVCenter | Qt::AlignAbsolute | (rtl ? Qt::AlignRight : Qt::AlignLeft);
  painter->drawText(QStyle::visualRect(opt.direction, row, label), int(align) | Qt::TextSingleLine,
                    opt.fontMetrics.elidedText(opt.text, Qt::ElideRight, qMax(0, label.width())));
  if (current) {
    const QPointF center(rtl ? row.left() + 15 : row.right() - 15, row.center().y() + 0.5);
    QPainterPath tick;
    tick.moveTo(center + QPointF(-5, 0));
    tick.lineTo(center + QPointF(-1.5, 3.5));
    tick.lineTo(center + QPointF(5, -3.5));
    painter->setPen(QPen(ink, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter->setBrush(Qt::NoBrush);
    painter->drawPath(tick);
  }
  painter->restore();
}
