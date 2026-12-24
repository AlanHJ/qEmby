#pragma once

#include <QPointer>
#include <QStyledItemDelegate>

class ModernComboBox;

class ModernComboItemDelegate final : public QStyledItemDelegate {
  Q_OBJECT
public:
  ModernComboItemDelegate(ModernComboBox *combo, QObject *parent);
  void paint(QPainter *painter, const QStyleOptionViewItem &option,
             const QModelIndex &index) const override;
  QSize sizeHint(const QStyleOptionViewItem &option,
                 const QModelIndex &index) const override;

private:
  QPointer<ModernComboBox> m_combo;
};
