#include "twolineitemdelegate.h"
#include "loadingspinner.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QCursor>
#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QStyle>
#include <QToolTip>
#include <QWidget>

TwoLineItemDelegate::TwoLineItemDelegate(QAbstractItemView *view, const QIcon &actionIcon,
                                         const QString &actionToolTip)
    : QStyledItemDelegate(view), m_view(view), m_actionIcon(actionIcon), m_actionToolTip(actionToolTip)
{
    if (m_actionIcon.isNull()) return;
    m_spinner = new LoadingSpinner(view->viewport());
    m_spinner->setFixedSize(16, 16);
    m_spinner->hide();
    view->setMouseTracking(true);
    view->viewport()->installEventFilter(this);
}

void TwoLineItemDelegate::setTitleColumns(const QList<TitleColumn> &columns)
{
    m_titleColumns = columns;
    m_view->viewport()->update();
}

QRect TwoLineItemDelegate::actionRect(const QRect &row) const
{
    constexpr int side = 30;
    return QRect(row.right() - side - 9, row.top() + (row.height() - side) / 2, side, side);
}

QModelIndex TwoLineItemDelegate::actionAt(const QPoint &pos) const
{
    const auto index = m_view->indexAt(pos);
    if (index.isValid() && actionRect(m_view->visualRect(index)).contains(pos)) return index;
    return {};
}

void TwoLineItemDelegate::setActionLoading(bool loading, const QModelIndex &index)
{
    if (!m_spinner) return;
    m_loading = loading;
    m_loadingIndex = loading ? index : QModelIndex();
    m_pressedAction = QModelIndex();
    auto *viewport = m_view->viewport();
    if (!loading && viewport->underMouse() && actionAt(viewport->mapFromGlobal(QCursor::pos())).isValid())
        viewport->setCursor(Qt::PointingHandCursor);
    else
        viewport->unsetCursor();
    updateSpinner();
    viewport->update();
}

void TwoLineItemDelegate::updateSpinner()
{

    const QRect row = m_loadingIndex.isValid() ? m_view->visualRect(m_loadingIndex) : QRect();
    const QRect action = actionRect(row);
    const bool visible = !row.isEmpty() && m_view->viewport()->rect().intersects(action);
    if (visible) {
        const QRect target = QStyle::alignedRect(m_view->layoutDirection(), Qt::AlignCenter,
                                                  m_spinner->size(), action);
        if (m_spinner->geometry() != target) m_spinner->setGeometry(target);
    }
    if (m_spinner->isHidden() == visible) m_spinner->setVisible(visible);
}

bool TwoLineItemDelegate::eventFilter(QObject *watched, QEvent *event)
{
    if (watched != m_view->viewport())
        return QStyledItemDelegate::eventFilter(watched, event);

    auto *viewport = m_view->viewport();
    switch (event->type()) {
    case QEvent::Paint:
        if (m_loading) updateSpinner();
        break;
    case QEvent::ToolTip: {
        auto *help = static_cast<QHelpEvent *>(event);
        const auto index = actionAt(help->pos());
        if (!index.isValid() || m_loading) break;
        QToolTip::showText(help->globalPos(), m_actionToolTip, viewport, actionRect(m_view->visualRect(index)));
        return true;
    }
    case QEvent::MouseMove: {
        const QPoint pos = static_cast<QMouseEvent *>(event)->position().toPoint();
        const bool overAction = !m_loading && actionAt(pos).isValid();
        if (overAction != (viewport->cursor().shape() == Qt::PointingHandCursor)) {
            if (overAction) viewport->setCursor(Qt::PointingHandCursor);
            else viewport->unsetCursor();
            viewport->update();
        }
        if (m_pressedAction.isValid()) return true;
        break;
    }
    case QEvent::Leave:
        viewport->unsetCursor();
        viewport->update();
        break;
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
    case QEvent::MouseButtonRelease: {
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() != Qt::LeftButton) break;
        const auto index = actionAt(mouse->position().toPoint());
        if (event->type() == QEvent::MouseButtonRelease) {
            if (!m_pressedAction.isValid()) break;
            const bool trigger = !m_loading && index == m_pressedAction;
            m_pressedAction = QModelIndex();
            viewport->update();
            if (trigger) emit actionTriggered(index);
            return true;
        }
        if (!index.isValid()) break;
        if (!m_loading && event->type() == QEvent::MouseButtonPress) {
            QToolTip::hideText();
            m_view->setFocus(Qt::MouseFocusReason);
            m_pressedAction = index;
            viewport->update(m_view->visualRect(index));
        }
        return true;
    }
    default:
        break;
    }
    return false;
}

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

    QRect content = row.rect.adjusted(14, 0, -14, 0);
    if (!m_actionIcon.isNull()) {
        const QRect action = actionRect(row.rect);
        content.setRight(action.left() - 6);
        if (index != m_loadingIndex) {
            painter->save();
            const bool hover = !m_loading && row.state.testFlag(QStyle::State_MouseOver) &&
                               action.contains(m_view->viewport()->mapFromGlobal(QCursor::pos()));
            if (hover) {
                painter->setRenderHint(QPainter::Antialiasing);
                painter->setPen(Qt::NoPen);
                painter->setBrush(row.palette.color(QPalette::HighlightedText));
                painter->setOpacity(index == m_pressedAction ? 0.24 : 0.14);
                painter->drawRoundedRect(action, 8, 8);
            }
            painter->setOpacity(m_loading ? 0.35 : hover ? 1.0 : 0.85);
            m_actionIcon.paint(painter, action.adjusted(5, 5, -5, -5));
            painter->restore();
        }
    }
    const bool selected = row.state.testFlag(QStyle::State_Selected);
    const auto titleColor = row.palette.color(selected ? QPalette::HighlightedText : QPalette::Text);
    QFont titleFont(row.font);
    titleFont.setWeight(QFont::DemiBold);
    const QFontMetrics titleMetrics(titleFont);
    const QFontMetrics metaMetrics(row.font);
    const int gap = 2;
    const int top = content.center().y() - (titleMetrics.height() + metaMetrics.height() + gap) / 2;
    painter->setClipRect(content, Qt::IntersectClip);


    QRect titleRect(content.left(), top, content.width(), titleMetrics.height());
    QFont columnFont(row.font);
    constexpr qreal columnScale = 0.9;
    if (columnFont.pixelSize() > 0)
        columnFont.setPixelSize(qRound(columnFont.pixelSize() * columnScale));
    else if (columnFont.pointSizeF() > 0)
        columnFont.setPointSizeF(columnFont.pointSizeF() * columnScale);
    const QFontMetrics columnMetrics(columnFont);
    painter->setFont(columnFont);
    painter->setPen(selected ? titleColor : row.palette.color(QPalette::PlaceholderText));
    const int iconSide = columnMetrics.height();
    for (auto column = m_titleColumns.crbegin(); column != m_titleColumns.crend(); ++column) {
        const QString value = index.data(column->role).toString();
        const int width = qMax(columnMetrics.horizontalAdvance(column->widthSample),
                               columnMetrics.horizontalAdvance(value));
        const QRect valueRect(titleRect.right() - width + 1, top, width, titleRect.height());
        const QRect iconRect(valueRect.left() - iconSide - 3,
                             top + (titleRect.height() - iconSide) / 2, iconSide, iconSide);
        column->icon.paint(painter, iconRect);
        painter->drawText(valueRect, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, value);
        titleRect.setRight(iconRect.left() - 10);
    }
    painter->setFont(titleFont);
    painter->setPen(titleColor);
    if (titleRect.width() > 0) {
        painter->save();
        painter->setClipRect(titleRect, Qt::IntersectClip);
        painter->drawText(titleRect.left(), top + titleMetrics.ascent(),
                          titleMetrics.elidedText(title, Qt::ElideRight, titleRect.width()));
        painter->restore();
    }
    painter->setFont(row.font);
    painter->setPen(row.palette.color(QPalette::PlaceholderText));
    QString summary = index.data(SubtitleRole).toString();
    if (summary.isNull()) summary = index.data(Qt::AccessibleDescriptionRole).toString();
    if (!highlightLabel.isEmpty()) summary.prepend(highlightLabel + QStringLiteral(" · "));
    painter->drawText(content.left(), top + titleMetrics.height() + gap + metaMetrics.ascent(),
                      metaMetrics.elidedText(summary, Qt::ElideRight, content.width()));
    painter->restore();
}

QSize TwoLineItemDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &) const
{
    return QSize(0, option.fontMetrics.height() * 2 + 15);
}
