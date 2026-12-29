#include "flowlayout.h"
#include <QVector>
#include <QWidget>

FlowLayout::FlowLayout(QWidget *parent, int margin, int hSpacing, int vSpacing)
    : QLayout(parent), m_hSpace(hSpacing), m_vSpace(vSpacing)
{
    setContentsMargins(margin, margin, margin, margin);
}

FlowLayout::FlowLayout(int margin, int hSpacing, int vSpacing)
    : m_hSpace(hSpacing), m_vSpace(vSpacing)
{
    setContentsMargins(margin, margin, margin, margin);
}

FlowLayout::~FlowLayout()
{
    while (!itemList.isEmpty())
        delete itemList.takeFirst();
}

void FlowLayout::addItem(QLayoutItem *item)
{
    itemList.append(item);
    invalidate();
}

int FlowLayout::horizontalSpacing() const
{
    if (m_hSpace >= 0) {
        return m_hSpace;
    } else {
        return smartSpacing(QStyle::PM_LayoutHorizontalSpacing);
    }
}

int FlowLayout::verticalSpacing() const
{
    if (m_vSpace >= 0) {
        return m_vSpace;
    } else {
        return smartSpacing(QStyle::PM_LayoutVerticalSpacing);
    }
}

int FlowLayout::count() const
{
    return itemList.size();
}

QLayoutItem *FlowLayout::itemAt(int index) const
{
    return itemList.value(index);
}

QLayoutItem *FlowLayout::takeAt(int index)
{
    if (index >= 0 && index < itemList.size()) {
        QLayoutItem *item = itemList.takeAt(index);
        invalidate();
        return item;
    }
    return nullptr;
}

Qt::Orientations FlowLayout::expandingDirections() const
{
    return { };
}

bool FlowLayout::hasHeightForWidth() const
{
    return true;
}

int FlowLayout::heightForWidth(int width) const
{
    int height = doLayout(QRect(0, 0, width, 0), true);
    return height;
}

void FlowLayout::invalidate()
{
    QLayout::invalidate();
    updateParentGeometry();
}

void FlowLayout::setGeometry(const QRect &rect)
{
    QLayout::setGeometry(rect);
    doLayout(rect, false);
}

void FlowLayout::setFirstLineTrailingSpacing(int spacing)
{
    const int safeSpacing = qMax(0, spacing);
    if (m_firstLineTrailingSpacing == safeSpacing) {
        return;
    }

    m_firstLineTrailingSpacing = safeSpacing;
    invalidate();
}

int FlowLayout::firstLineTrailingSpacing() const
{
    return m_firstLineTrailingSpacing;
}

void FlowLayout::setHorizontalAlignment(Qt::Alignment alignment)
{
    const Qt::Alignment normalized = alignment & Qt::AlignHorizontal_Mask;
    const Qt::Alignment target = normalized ? normalized : Qt::AlignLeft;
    if (m_hAlignment == target) {
        return;
    }

    m_hAlignment = target;
    invalidate();
}

Qt::Alignment FlowLayout::horizontalAlignment() const
{
    return m_hAlignment;
}

QSize FlowLayout::sizeHint() const
{
    QSize size = minimumSize();
    int width = -1;

    if (const auto *parentWidget = qobject_cast<const QWidget *>(parent())) {
        width = parentWidget->contentsRect().width();
        const QWidget *p = parentWidget->parentWidget();
        while (width <= 0 && p) {
            width = p->contentsRect().width();
            p = p->parentWidget();
        }
    } else if (geometry().isValid()) {
        width = geometry().width();
    }

    if (width > 0) {
        size.setWidth(qMax(size.width(), width));
        size.setHeight(heightForWidth(width));
    }

    return size;
}

QSize FlowLayout::minimumSize() const
{
    QSize size;
    for (const QLayoutItem *item : itemList) {
        if (const QWidget *wid = item->widget(); wid && wid->isHidden()) {
            continue;
        }
        size = size.expandedTo(item->minimumSize());
    }

    const QMargins margins = contentsMargins();
    size += QSize(margins.left() + margins.right(), margins.top() + margins.bottom());
    return size;
}

int FlowLayout::doLayout(const QRect &rect, bool testOnly) const
{
    int left, top, right, bottom;
    getContentsMargins(&left, &top, &right, &bottom);
    QRect effectiveRect = rect.adjusted(+left, +top, -right, -bottom);
    int x = effectiveRect.x();
    int y = effectiveRect.y();
    int lineHeight = 0;

    struct LineItem {
        QLayoutItem *item = nullptr;
        QPoint pos;
        QSize size;
    };
    QVector<LineItem> currentLine;
    int currentLineRightEdge = effectiveRect.x();
    int currentLineMaxRight = effectiveRect.right();

    const auto flushLine = [&]() {
        if (testOnly || currentLine.isEmpty()) {
            currentLine.clear();
            return;
        }

        int offsetX = 0;
        const Qt::Alignment hAlign = m_hAlignment & Qt::AlignHorizontal_Mask;
        if (hAlign == Qt::AlignHCenter || hAlign == Qt::AlignRight) {
            const int availableWidth = currentLineMaxRight - effectiveRect.x() + 1;
            const int usedWidth = currentLineRightEdge - effectiveRect.x();
            const int extra = qMax(0, availableWidth - usedWidth);
            offsetX = (hAlign == Qt::AlignHCenter) ? (extra / 2) : extra;
        }

        for (const LineItem &entry : currentLine) {
            entry.item->setGeometry(
                QRect(QPoint(entry.pos.x() + offsetX, entry.pos.y()), entry.size));
        }
        currentLine.clear();
    };

    for (QLayoutItem *item : itemList) {
        const QWidget *wid = item->widget();
        if (wid && wid->isHidden()) {
            continue;
        }
        int spaceX = horizontalSpacing();
        if (spaceX == -1) {
            spaceX = wid ? wid->style()->layoutSpacing(
                               QSizePolicy::PushButton,
                               QSizePolicy::PushButton,
                               Qt::Horizontal)
                         : 0;
        }
        int spaceY = verticalSpacing();
        if (spaceY == -1) {
            spaceY = wid ? wid->style()->layoutSpacing(
                               QSizePolicy::PushButton,
                               QSizePolicy::PushButton,
                               Qt::Vertical)
                         : 0;
        }

        const QSize itemSize = item->sizeHint();
        int lineRight = (y == effectiveRect.y())
                            ? qMax(effectiveRect.x(),
                                   effectiveRect.right() - m_firstLineTrailingSpacing)
                            : effectiveRect.right();
        int nextX = x + itemSize.width() + spaceX;
        if (nextX - spaceX > lineRight && lineHeight > 0) {
            flushLine();
            x = effectiveRect.x();
            y = y + lineHeight + spaceY;
            lineRight = effectiveRect.right();
            nextX = x + itemSize.width() + spaceX;
            lineHeight = 0;
        }

        if (!testOnly) {
            if (currentLine.isEmpty()) {
                currentLineMaxRight = lineRight;
            }
            currentLine.append({item, QPoint(x, y), itemSize});
            currentLineRightEdge = x + itemSize.width();
        }

        x = nextX;
        lineHeight = qMax(lineHeight, itemSize.height());
    }
    flushLine();
    return y + lineHeight - rect.y() + bottom;
}

int FlowLayout::smartSpacing(QStyle::PixelMetric pm) const
{
    QObject *parent = this->parent();
    if (!parent) {
        return -1;
    } else if (parent->isWidgetType()) {
        QWidget *pw = static_cast<QWidget *>(parent);
        return pw->style()->pixelMetric(pm, nullptr, pw);
    } else {
        return static_cast<QLayout *>(parent)->spacing();
    }
}

void FlowLayout::updateParentGeometry() const
{
    auto *parentWidget = qobject_cast<QWidget *>(parent());
    if (!parentWidget) {
        return;
    }

    parentWidget->updateGeometry();
    if (QWidget *outerWidget = parentWidget->parentWidget()) {
        outerWidget->updateGeometry();
    }
}
