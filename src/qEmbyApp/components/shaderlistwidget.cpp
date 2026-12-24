#include "shaderlistwidget.h"

#include <QCursor>
#include <QDrag>
#include <QDragEnterEvent>
#include <QHelpEvent>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QSignalBlocker>
#include <QStyle>
#include <QStyleOptionViewItem>
#include <QStyledItemDelegate>
#include <QToolTip>
#include <algorithm>
#include <utility>

class ShaderListWidget::RowDelegate final : public QStyledItemDelegate
{
public:
    explicit RowDelegate(ShaderListWidget *view) : QStyledItemDelegate(view), m_view(view) {}

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QStyleOptionViewItem row(option);
        initStyleOption(&row, index);
        const auto *style = m_view->style();
        const auto source = index.data(SourceRole).toString();
        const QRect action = m_view->actionRect(option.rect);
        QFont badgeFont = row.font;
        if (badgeFont.pixelSize() > 0) badgeFont.setPixelSize(qMax(10, badgeFont.pixelSize() - 1));
        else badgeFont.setPointSizeF(qMax(qreal(7), badgeFont.pointSizeF() - 1));
        const QFontMetrics badgeMetrics(badgeFont);
        const int badgeWidth = badgeMetrics.horizontalAdvance(source) + 12;
        const int badgeHeight = badgeMetrics.height() + 2;
        const QRect badge = QStyle::visualRect(row.direction, option.rect,
            QRect(option.rect.right() - 33 - badgeWidth, option.rect.center().y() - badgeHeight / 2,
                  badgeWidth, badgeHeight));
        const QRect textRect = style->subElementRect(QStyle::SE_ItemViewItemText, &row, m_view);
        const int textWidth = row.direction == Qt::RightToLeft
            ? textRect.right() - badge.right() : badge.left() - textRect.left();
        row.text = row.fontMetrics.elidedText(row.text, Qt::ElideRight, qMax(0, textWidth - 10));
        style->drawControl(QStyle::CE_ItemViewItem, &row, painter, m_view);

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        const bool imported = index.data(ImportedRole).toBool();
        painter->setPen(Qt::NoPen);
        painter->setBrush(imported ? m_view->m_importedBadgeBackground : m_view->m_badgeBackground);
        painter->drawRoundedRect(badge, 5, 5);
        painter->setFont(badgeFont);
        painter->setPen(imported ? m_view->m_importedBadgeText : m_view->m_badgeText);
        painter->drawText(badge, Qt::AlignCenter, source);

        if (index.data(RemovableRole).toBool()) {
            const bool confirming = m_view->m_confirmingActions.contains(QPersistentModelIndex(index));
            const bool hovered = action.contains(m_view->viewport()->mapFromGlobal(QCursor::pos()));
            if (confirming || hovered) {
                painter->setPen(Qt::NoPen);
                painter->setBrush(confirming ? m_view->m_confirmBackground : m_view->m_actionHover);
                painter->drawRoundedRect(action, 5, 5);
            }
            const QIcon &icon = confirming ? m_view->m_confirmIcon : m_view->m_removeIcon;
            QRect iconRect(0, 0, 14, 14);
            iconRect.moveCenter(action.center());
            icon.paint(painter, iconRect);
        }
        painter->restore();
    }

private:
    ShaderListWidget *m_view;
};

ShaderListWidget::ShaderListWidget(Mode mode, QWidget *parent) : QListWidget(parent), m_mode(mode)
{
    setItemDelegate(new RowDelegate(this));
    setSelectionMode(QAbstractItemView::ExtendedSelection);
    setDragDropMode(mode == Mode::Chain ? QAbstractItemView::DragDrop : QAbstractItemView::DragOnly);
    setDefaultDropAction(mode == Mode::Chain ? Qt::MoveAction : Qt::CopyAction);
    setDragDropOverwriteMode(false);
    setDropIndicatorShown(false);
    setMouseTracking(true);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setUniformItemSizes(true);
    setMinimumHeight(190);
    setMaximumHeight(270);
}

void ShaderListWidget::setDropSource(ShaderListWidget *source)
{
    m_dropSource = source;
}

void ShaderListWidget::setActionIcons(const QIcon &remove, const QIcon &confirm)
{
    m_removeIcon = remove;
    m_confirmIcon = confirm;
    viewport()->update();
}

void ShaderListWidget::setActionDescriptions(const QString &remove, const QString &confirm, const QString &confirmSelection)
{
    m_removeDescription = remove;
    m_confirmDescription = confirm;
    m_confirmSelectionDescription = confirmSelection;
}

void ShaderListWidget::setPlaceholderText(const QString &text)
{
    m_placeholderText = text;
    viewport()->update();
}

QStringList ShaderListWidget::selectedShaderIds() const
{
    QStringList ids;
    for (int row = 0; row < count(); ++row) {
        const auto *entry = item(row);
        if (entry->isSelected() && !entry->isHidden()) ids.append(entry->data(ShaderIdRole).toString());
    }
    return ids;
}

QRect ShaderListWidget::actionRect(const QRect &row) const
{
    return QStyle::visualRect(layoutDirection(), row,
        QRect(row.right() - 27, row.center().y() - 11, 22, 22));
}

QModelIndex ShaderListWidget::actionAt(const QPoint &position) const
{
    const auto index = indexAt(position);
    if (index.data(RemovableRole).toBool() && actionRect(visualRect(index)).contains(position)) return index;
    return {};
}

void ShaderListWidget::activateRemoval(const QModelIndex &index)
{
    if (m_confirmingActions.contains(QPersistentModelIndex(index))) {
        QList<int> rows;
        for (const auto &armed : std::as_const(m_confirmingActions)) {
            if (armed.isValid() && !isRowHidden(armed.row())) rows.append(armed.row());
        }
        std::sort(rows.begin(), rows.end());
        m_confirmingActions.clear();
        viewport()->update();
        emit removeRequested(rows);
        return;
    }

    m_confirmingActions.clear();
    if (selectionModel()->isSelected(index)) {
        for (const auto &selected : selectedIndexes()) {
            if (!isRowHidden(selected.row()) && selected.data(RemovableRole).toBool())
                m_confirmingActions.append(QPersistentModelIndex(selected));
        }
    } else {
        m_confirmingActions.append(QPersistentModelIndex(index));
    }
    viewport()->update();
}

bool ShaderListWidget::viewportEvent(QEvent *event)
{
    if (event->type() == QEvent::ToolTip) {
        auto *help = static_cast<QHelpEvent *>(event);
        const auto index = actionAt(help->pos());
        if (index.isValid()) {
            auto description = m_removeDescription;
            if (m_confirmingActions.contains(QPersistentModelIndex(index))) {
                description = m_confirmingActions.size() > 1
                    ? m_confirmSelectionDescription.arg(m_confirmingActions.size()) : m_confirmDescription;
            }
            QToolTip::showText(help->globalPos(), description, viewport(), actionRect(visualRect(index)));
            return true;
        }
    }
    if (event->type() == QEvent::MouseMove || event->type() == QEvent::Leave) viewport()->update();
    return QListWidget::viewportEvent(event);
}

void ShaderListWidget::focusOutEvent(QFocusEvent *event)
{
    m_confirmingActions.clear();
    viewport()->update();
    QListWidget::focusOutEvent(event);
}

void ShaderListWidget::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Delete && currentIndex().data(RemovableRole).toBool()) {
        if (!event->isAutoRepeat()) activateRemoval(currentIndex());
        event->accept();
        return;
    }
    m_confirmingActions.clear();
    viewport()->update();
    QListWidget::keyPressEvent(event);
}

void ShaderListWidget::mousePressEvent(QMouseEvent *event)
{
    const auto index = actionAt(event->position().toPoint());
    if (event->button() == Qt::LeftButton && index.isValid()) {
        setFocus(Qt::MouseFocusReason);
        m_pressedAction = index;
        event->accept();
        return;
    }
    m_confirmingActions.clear();
    viewport()->update();
    QListWidget::mousePressEvent(event);
}

void ShaderListWidget::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && m_pressedAction.isValid()) {
        const auto index = actionAt(event->position().toPoint());
        const bool activate = index == m_pressedAction;
        m_pressedAction = QPersistentModelIndex();
        event->accept();
        if (activate) activateRemoval(index);
        return;
    }
    QListWidget::mouseReleaseEvent(event);
}

void ShaderListWidget::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (actionAt(event->position().toPoint()).isValid()) {
        event->accept();
        return;
    }
    QListWidget::mouseDoubleClickEvent(event);
}

bool ShaderListWidget::isLibraryDrag(const QDropEvent *event) const
{
    return m_dropSource && event->source() == m_dropSource.data() && event->possibleActions().testFlag(Qt::CopyAction);
}

void ShaderListWidget::startDrag(Qt::DropActions supportedActions)
{
    const auto action = m_mode == Mode::Chain ? Qt::MoveAction : Qt::CopyAction;
    auto indexes = selectedIndexes();
    indexes.removeIf([this](const QModelIndex &index) { return item(index.row())->isHidden(); });
    if (!supportedActions.testFlag(action) || indexes.isEmpty()) return;
    auto *data = model()->mimeData(indexes);
    if (!data) return;

    auto *drag = new QDrag(this);
    drag->setMimeData(data);
    const auto underPointer = indexAt(viewport()->mapFromGlobal(QCursor::pos()));
    const auto preview = indexes.contains(underPointer) ? underPointer : indexes.constFirst();
    const auto previewRect = visualRect(preview).intersected(viewport()->rect());
    if (!previewRect.isEmpty()) {
        auto pixmap = viewport()->grab(previewRect);
        if (indexes.size() > 1 && !pixmap.isNull()) {
            QPainter painter(&pixmap);
            painter.setRenderHint(QPainter::Antialiasing);
            const auto countText = QString::number(indexes.size());
            const int width = qMax(22, fontMetrics().horizontalAdvance(countText) + 10);
            const QRectF badge(pixmap.deviceIndependentSize().width() - width - 5,
                (pixmap.deviceIndependentSize().height() - 22) / 2, width, 22);
            painter.setPen(Qt::NoPen);
            painter.setBrush(m_badgeBackground);
            painter.drawRoundedRect(badge, 6, 6);
            painter.setPen(m_badgeText);
            painter.drawText(badge, Qt::AlignCenter, countText);
        }
        drag->setPixmap(pixmap);
        drag->setHotSpot(QPoint(qMin(16, previewRect.width() / 2), previewRect.height() / 2));
    }
    drag->exec(action, action);
}

void ShaderListWidget::dragEnterEvent(QDragEnterEvent *event)
{
    if (isLibraryDrag(event) || (m_mode == Mode::Chain && event->source() == this)) QListWidget::dragEnterEvent(event);
    else event->ignore();
}

void ShaderListWidget::dragMoveEvent(QDragMoveEvent *event)
{
    const bool fromLibrary = isLibraryDrag(event);
    if (fromLibrary || (m_mode == Mode::Chain && event->source() == this)) {
        QListWidget::dragMoveEvent(event);
        setDropRow(insertionRow(event->position().toPoint()));
        event->setDropAction(fromLibrary ? Qt::CopyAction : Qt::MoveAction);
        event->accept();
    } else {
        event->ignore();
    }
}

void ShaderListWidget::dragLeaveEvent(QDragLeaveEvent *event)
{
    setDropRow(-1);
    QListWidget::dragLeaveEvent(event);
}

void ShaderListWidget::dropEvent(QDropEvent *event)
{
    setDropRow(-1);
    const bool fromLibrary = isLibraryDrag(event);
    if (!fromLibrary && (m_mode != Mode::Chain || event->source() != this)) {
        event->ignore();
        return;
    }

    const int row = insertionRow(event->position().toPoint());
    QDragLeaveEvent leave;
    QListWidget::dragLeaveEvent(&leave);
    event->setDropAction(fromLibrary ? Qt::CopyAction : Qt::MoveAction);
    event->accept();
    if (fromLibrary) {
        const auto ids = m_dropSource->selectedShaderIds();
        emit shadersDropped(ids, row);
    } else {
        moveSelectedRows(row);
    }
}

void ShaderListWidget::moveSelectedRows(int destination)
{
    QList<int> selectedRows;
    int first = destination;
    for (int row = 0; row < count(); ++row) {
        if (!item(row)->isSelected()) continue;
        selectedRows.append(row);
        if (row < destination) --first;
    }
    bool changed = false;
    for (qsizetype index = 0; index < selectedRows.size(); ++index)
        changed |= selectedRows.at(index) != first + index;
    if (!changed) return;

    auto *current = currentItem();
    QList<QListWidgetItem *> moved;
    {
        const QSignalBlocker blocked(this);
        for (auto it = selectedRows.crbegin(); it != selectedRows.crend(); ++it)
            moved.prepend(takeItem(*it));
        for (auto *entry : moved) {
            insertItem(first++, entry);
            entry->setSelected(true);
        }
        setCurrentItem(current, QItemSelectionModel::NoUpdate);
    }
    emit orderChanged();
}

int ShaderListWidget::insertionRow(const QPoint &position) const
{
    const auto index = indexAt(QPoint(viewport()->width() / 2, position.y()));
    if (!index.isValid()) return count();
    return index.row() + (position.y() > visualRect(index).center().y() ? 1 : 0);
}

void ShaderListWidget::setDropRow(int row)
{
    if (m_dropRow == row) return;
    m_dropRow = row;
    viewport()->update();
}

void ShaderListWidget::paintEvent(QPaintEvent *event)
{
    QListWidget::paintEvent(event);
    QPainter painter(viewport());
    bool empty = true;
    for (int row = 0; row < count() && empty; ++row) empty = item(row)->isHidden();
    if (empty) {
        painter.setPen(m_badgeText);
        painter.drawText(viewport()->rect().adjusted(12, 8, -12, -8), Qt::AlignCenter | Qt::TextWordWrap, m_placeholderText);
    }
    if (m_dropRow >= 0) {
        const int y = m_dropRow < count() ? visualItemRect(item(m_dropRow)).top()
            : (count() ? visualItemRect(item(count() - 1)).bottom() : 8);
        painter.setPen(QPen(m_dropLine, 2, Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(8, qMax(2, y), viewport()->width() - 8, qMax(2, y));
    }
}
