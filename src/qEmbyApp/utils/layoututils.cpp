#include "layoututils.h"
#include "../components/moderncombobox.h"

#include <QAbstractItemView>
#include <QSet>
#include <algorithm>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayout>
#include <QScreen>
#include <QDebug>

namespace LayoutUtils {

QList<int> visibleItemRows(const QAbstractItemView *view, const QSize &cellSize) {
    
    const QWidget *viewport = view ? view->viewport() : nullptr;
    if (!viewport || !viewport->isVisible() || viewport->rect().isEmpty())
        return {};

    QRect visible = viewport->rect();
    for (const QWidget *child = viewport; child->parentWidget(); child = child->parentWidget()) {
        const QWidget *parent = child->parentWidget();
        visible.moveTopLeft(child->mapTo(parent, visible.topLeft()));
        visible = visible.intersected(parent->rect());
        if (visible.isEmpty())
            return {};
    }

    
    const QRect rect = viewport->rect();
    const int stepX = qMax(1, cellSize.width() / 2);
    const int stepY = qMax(1, cellSize.height() / 2);
    QSet<int> found;
    for (int y = rect.top(); ; y = qMin(y + stepY, rect.bottom())) {
        for (int x = rect.left(); ; x = qMin(x + stepX, rect.right())) {
            const QModelIndex index = view->indexAt(QPoint(x, y));
            if (index.isValid())
                found.insert(index.row());
            if (x == rect.right()) break;
        }
        if (y == rect.bottom()) break;
    }
    auto rows = found.values();
    std::sort(rows.begin(), rows.end());
    return rows;
}

QRectF fitCentered(QSizeF contentSize, const QRectF &bounds) {
    if (contentSize.isEmpty() || bounds.isEmpty()) return {};
    QRectF fitted(QPointF(), contentSize.scaled(bounds.size(), Qt::KeepAspectRatio));
    fitted.moveCenter(bounds.center());
    return fitted;
}

void fixWindowToContents(QWidget *window, const QSize &preferredSize) {
    if (!window || !window->isWindow()) {
        return;
    }

    window->ensurePolished();
    QSize target = preferredSize;
    if (auto *layout = window->layout()) {
        
        
        
        
        target = target.expandedTo(layout->totalMinimumSize());
    }
    if (auto *screen = window->screen()) {
        target = target.boundedTo(screen->availableGeometry().size());
    }
    if (window->minimumSize() != target || window->maximumSize() != target) {
        qInfo() << "[LayoutUtils] Fixed window size | preferred:" << preferredSize
                << "| target:" << target << "| previous:" << window->size();
        window->setFixedSize(target);
    }
}

QHBoxLayout *createInfoRow(const QString &label, QLabel *&valueLabel) {
    auto *row = new QHBoxLayout();
    row->setContentsMargins(0, 0, 0, 0);

    auto *keyLabel = new QLabel(label);
    keyLabel->setObjectName("ManageInfoKey");
    keyLabel->setFixedWidth(120);

    valueLabel = new QLabel(QString::fromUtf8("—"));
    valueLabel->setObjectName("ManageInfoValue");
    valueLabel->setWordWrap(true);

    row->addWidget(keyLabel);
    row->addWidget(valueLabel, 1);
    return row;
}

ModernComboBox *createStyledCombo(QWidget *parent) {
    auto *combo = new ModernComboBox(parent);
    combo->setObjectName("ManageLibComboBox");
    combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    return combo;
}

QFrame *createSeparator(QWidget *parent) {
    auto *sep = new QFrame(parent);
    sep->setFrameShape(QFrame::HLine);
    sep->setObjectName("ManageLibSeparator");
    return sep;
}

QLabel *createSectionLabel(const QString &text, QWidget *parent) {
    auto *label = new QLabel(text, parent);
    label->setObjectName("ManageInfoKey");
    return label;
}

void clearLayout(QLayout *layout) {
    if (!layout) {
        return;
    }

    while (QLayoutItem *item = layout->takeAt(0)) {
        if (QWidget *widget = item->widget()) {
            widget->deleteLater();
        }
        if (QLayout *childLayout = item->layout()) {
            clearLayout(childLayout);
            delete childLayout;
        }
        delete item;
    }
}

} 
