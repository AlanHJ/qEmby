#include "fieldpopup.h"

#include <QApplication>
#include <QFocusEvent>
#include <QKeyEvent>
#include <QLayout>

FieldPopup::FieldPopup(QWidget *anchor, QWidget *surface, const QString &styleName)
    : QFrame(surface), m_anchor(anchor)
{
    setObjectName(styleName);
    setAutoFillBackground(false);
    setFrameShape(QFrame::NoFrame);
    setAttribute(Qt::WA_DeleteOnClose);
    setAttribute(Qt::WA_NoMousePropagation);
    connect(anchor, &QObject::destroyed, this, &QWidget::close);
}

void FieldPopup::open(int preferredHeight, QWidget *initialFocus)
{
    m_preferredHeight = preferredHeight;
    m_returnFocus = QApplication::focusWidget();
    layout()->setSizeConstraint(QLayout::SetNoConstraint);
    if (!positionAtField()) {
        close();
        return;
    }
    show();
    raise();
    initialFocus->setFocus(Qt::PopupFocusReason);
    qApp->installEventFilter(this);
}

bool FieldPopup::positionAtField()
{
    const QRect bounds = parentWidget()->contentsRect().adjusted(6, 6, -6, -6);
    const QRect field(m_anchor->mapTo(parentWidget(), QPoint()), m_anchor->size());
    if (!bounds.isValid() || !bounds.intersects(field) || m_anchor->visibleRegion().isEmpty())
        return false;
    const int gap = 4;
    const int below = qMax(0, bounds.bottom() - field.bottom() - gap);
    const int above = qMax(0, field.top() - bounds.top() - gap);
    const bool openBelow = below >= m_preferredHeight || below >= above;
    const int h = qMin(m_preferredHeight, openBelow ? below : above);
    if (h <= 0) return false;
    const int w = qMin(field.width(), bounds.width());
    const int x = qBound(bounds.left(), field.left(), bounds.right() - w + 1);
    const int y = openBelow ? field.bottom() + 1 + gap : field.top() - gap - h;
    setGeometry(x, y, w, h);
    return true;
}

void FieldPopup::dismiss()
{
    qApp->removeEventFilter(this);
    if (m_returnFocus && m_returnFocus->isVisible() && isAncestorOf(QApplication::focusWidget()))
        m_returnFocus->setFocus(Qt::PopupFocusReason);
    close();
}

void FieldPopup::hideEvent(QHideEvent *event)
{
    qApp->removeEventFilter(this);
    QFrame::hideEvent(event);
}

bool FieldPopup::eventFilter(QObject *watched, QEvent *event)
{
    auto *widget = qobject_cast<QWidget *>(watched);
    if (!widget || !m_anchor) return false;
    const auto type = event->type();
    if (type == QEvent::MouseButtonPress && widget != this && !isAncestorOf(widget)) {
        const bool onField = widget == m_anchor || m_anchor->isAncestorOf(widget);
        dismiss();
        return onField;
    }
    if (type == QEvent::ShortcutOverride || type == QEvent::KeyPress) {
        if ((widget == this || isAncestorOf(widget)) &&
            static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
            event->accept();
            if (type == QEvent::KeyPress) dismiss();
            return true;
        }
    }
    if (type == QEvent::FocusIn && widget != this && !isAncestorOf(widget)) {
        const auto reason = static_cast<QFocusEvent *>(event)->reason();
        if (reason == Qt::TabFocusReason || reason == Qt::BacktabFocusReason) close();
    } else if ((type == QEvent::Move || type == QEvent::Resize) &&
        (widget == m_anchor || widget->isAncestorOf(m_anchor))) {
        if (!positionAtField()) close();
    } else if ((type == QEvent::Hide && (widget == m_anchor || widget->isAncestorOf(m_anchor))) ||
               (type == QEvent::WindowDeactivate && widget == window())) {
        close();
    }
    return false;
}
