#include "mediagridwidget.h"
#include "mediagridlistview.h"
#include "shimmerwidget.h"
#include "../utils/layoututils.h"
#include "../utils/mediaitemutils.h"
#include "../utils/smoothscrollcontroller.h"
#include "../utils/textwraputils.h"
#include "../views/media/medialistmodel.h"
#include <config/config_keys.h>
#include <config/configstore.h>
#include <QVBoxLayout>
#include <QResizeEvent>
#include <QApplication>
#include <QStyle>
#include <QScroller>
#include <QScrollerProperties>
#include <QWheelEvent>
#include <QScrollBar>
#include <QStyleOptionViewItem>
#include <QTimer>
#include <QVariantAnimation>
#include <QDebug>
#include <algorithm>

MediaGridWidget::MediaGridWidget(QEmbyCore* core, QWidget* parent)
    : QWidget(parent), m_core(core), m_basePadding(20), m_currentStyle(MediaCardDelegate::Poster),
    m_vScrollController(nullptr), m_findBorderAnimation(new QVariantAnimation(this))
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    m_listView = new MediaGridListView(this);
    m_listView->setSelectionMode(QAbstractItemView::NoSelection);
    m_listView->setViewMode(QListView::IconMode);
    m_listView->setResizeMode(QListView::Adjust);
    m_listView->setMovement(QListView::Static);
    m_listView->setSpacing(0);
    m_listView->setUniformItemSizes(true);
    m_listView->setWrapping(true);
    m_listView->setFrameShape(QFrame::NoFrame);
    m_listView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_listView->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_listView->setMouseTracking(true);
    
    
    m_listView->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_listView->viewport()->setAttribute(Qt::WA_Hover);

    
    
    
    
    m_listView->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);

    
    QScroller::grabGesture(m_listView->viewport(), QScroller::LeftMouseButtonGesture);
    QScroller* scroller = QScroller::scroller(m_listView->viewport());
    QScrollerProperties props = scroller->scrollerProperties();
    
    props.setScrollMetric(QScrollerProperties::VerticalOvershootPolicy, QScrollerProperties::OvershootAlwaysOff);
    props.setScrollMetric(QScrollerProperties::HorizontalOvershootPolicy, QScrollerProperties::OvershootAlwaysOff);
    
    props.setScrollMetric(QScrollerProperties::DragStartDistance, 0.0008);
    props.setScrollMetric(QScrollerProperties::MinimumVelocity, 0.025);
    props.setScrollMetric(QScrollerProperties::DragVelocitySmoothingFactor, 0.6);
    props.setScrollMetric(QScrollerProperties::DecelerationFactor, 0.105);
    scroller->setScrollerProperties(props);

    m_vScrollController =
        new SmoothScrollController(m_listView->verticalScrollBar(), this);
    m_vScrollController->setDuration(160);
    connect(scroller, &QScroller::stateChanged, this, [this](QScroller::State state) {
        m_listView->setCoasting(state == QScroller::Scrolling);
        if (state == QScroller::Pressed || state == QScroller::Dragging)
            m_vScrollController->stop();
    });

    
    m_listView->viewport()->installEventFilter(this);

    m_listModel = new MediaListModel(400, m_core, this);
    m_listDelegate = new MediaCardDelegate(m_currentStyle, this);
    m_findBorderAnimation->setStartValue(0.0);
    m_findBorderAnimation->setEndValue(1.0);
    m_findBorderAnimation->setDuration(3000);
    m_findBorderAnimation->setLoopCount(-1);
    connect(m_findBorderAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        const QRect dirty = visibleFindMatchRect();
        if (dirty.isEmpty()) {
            updateFindBorderAnimation();
            return;
        }
        m_listDelegate->setFindBorderPhase(value.toReal());
        m_listView->viewport()->update(dirty);
    });
    connect(ConfigStore::instance(), &ConfigStore::valueChanged, this,
            [this](const QString& key) {
        if (key == ConfigKeys::UiAnimations)
            updateFindBorderAnimation();
    });

    m_listView->setModel(m_listModel);
    m_listView->setItemDelegate(m_listDelegate);
    connect(m_listModel, &MediaListModel::artworkEvidenceChanged,
            this, &MediaGridWidget::updateAutomaticArtworkLayout, Qt::QueuedConnection);
    connect(m_listModel, &QAbstractItemModel::modelReset,
            this, &MediaGridWidget::updateAutomaticArtworkLayout, Qt::QueuedConnection);
    connect(m_listModel, &QAbstractItemModel::rowsRemoved,
            this, &MediaGridWidget::updateAutomaticArtworkLayout, Qt::QueuedConnection);
    connect(m_listModel, &QAbstractItemModel::modelReset, this, &MediaGridWidget::resetFindIndex);
    connect(m_listModel, &QAbstractItemModel::rowsRemoved, this, &MediaGridWidget::resetFindIndex);
    connect(m_listModel, &QAbstractItemModel::rowsMoved, this, &MediaGridWidget::resetFindIndex);
    connect(m_listModel, &QAbstractItemModel::dataChanged, this, &MediaGridWidget::backdropChanged);
    connect(m_listModel, &QAbstractItemModel::modelReset, this, &MediaGridWidget::backdropChanged);
    connect(m_listModel, &QAbstractItemModel::rowsInserted, this, &MediaGridWidget::backdropChanged);
    connect(m_listModel, &QAbstractItemModel::rowsRemoved, this, &MediaGridWidget::backdropChanged);
    connect(m_listModel, &QAbstractItemModel::rowsMoved, this, &MediaGridWidget::backdropChanged);
    connect(m_listModel, &QAbstractItemModel::rowsInserted, this,
            [this](const QModelIndex&, int first, int last) {
        if (m_findTerms.isEmpty())
            return;
        if (last + 1 == m_listModel->rowCount())
            refreshFindMatches(first, m_findRows.isEmpty());
        else
            resetFindIndex();
    });
    connect(m_listModel, &QAbstractItemModel::dataChanged, this,
            [this](const QModelIndex& first, const QModelIndex& last, const QList<int>& roles) {
        if (m_findTerms.isEmpty() || (!roles.isEmpty() && !roles.contains(MediaListModel::ItemDataRole)))
            return;
        m_findTextByRow.resize(m_listModel->rowCount());
        for (int row = first.row(); row <= last.row(); ++row)
            m_findTextByRow[row].clear();
        refreshFindMatches();
    });
    layout->addWidget(m_listView);

    
    m_shimmer = new ShimmerWidget(this);
    m_shimmer->hide();

    connect(m_listView, &QListView::clicked, this, [this](const QModelIndex& index) {
        Q_EMIT itemClicked(m_listModel->getItem(index));
    });
    
    m_scrollPriorityTimer.setSingleShot(true);
    m_scrollPriorityTimer.setInterval(50);
    connect(&m_scrollPriorityTimer, &QTimer::timeout, this,
            [this]() { updateVisibleImagePriority(false); });
    connect(m_listView->verticalScrollBar(), &QScrollBar::valueChanged, this,
            [this](int value) {
                if (value > 0)
                    notifyLoadMoreIfNeeded();
                if (!m_scrollPriorityTimer.isActive())
                    m_scrollPriorityTimer.start();
                updateFindBorderAnimation();
                Q_EMIT backdropChanged();
            });

    
    
    
    connect(m_listDelegate, &MediaCardDelegate::playRequested, this, &MediaGridWidget::playRequested);
    connect(m_listDelegate, &MediaCardDelegate::favoriteRequested, this, &MediaGridWidget::favoriteRequested);
    connect(m_listDelegate, &MediaCardDelegate::moreMenuRequested, this, &MediaGridWidget::moreMenuRequested);
    
}

void MediaGridWidget::setBasePadding(int padding) {
    m_basePadding = padding;
    adjustGrid();
}

void MediaGridWidget::setFindText(const QString& text)
{
    const QStringList terms = text.normalized(QString::NormalizationForm_KC).toCaseFolded()
        .simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (terms == m_findTerms)
        return;

    m_findTerms = terms;
    m_currentFindMatch = -1;
    m_findRows.clear();
    if (m_findTerms.isEmpty()) {
        m_findTextByRow.clear();
        updateFindHighlight(false);
        return;
    }

    refreshFindMatches(0, true);
}

void MediaGridWidget::stepFindMatch(int direction)
{
    const int count = m_findRows.size();
    if (count == 0)
        return;
    m_currentFindMatch = (m_currentFindMatch + count + direction) % count;
    updateFindHighlight(true);
}

void MediaGridWidget::resetFindIndex()
{
    if (m_findTerms.isEmpty())
        return;
    const bool revealFirstMatch = m_findRows.isEmpty();
    m_findTextByRow.clear();
    m_findRows.clear();
    m_currentFindMatch = -1;
    refreshFindMatches(0, revealFirstMatch);
}

void MediaGridWidget::refreshFindMatches(int firstRow, bool reveal)
{
    const int currentRow = m_findRows.value(m_currentFindMatch, -1);
    if (firstRow == 0)
        m_findRows.clear();

    const auto items = m_listModel->items();
    m_findTextByRow.resize(items.size());
    for (int row = firstRow; row < items.size(); ++row) {
        QString& searchable = m_findTextByRow[row];
        if (searchable.isEmpty())
            searchable = MediaItemUtils::loadedSearchText(items.at(row));
        if (std::all_of(m_findTerms.cbegin(), m_findTerms.cend(),
                        [&searchable](const QString& term) { return searchable.contains(term); }))
            m_findRows.append(row);
    }

    m_currentFindMatch = -1;
    if (!m_findRows.isEmpty()) {
        const auto next = std::lower_bound(m_findRows.cbegin(), m_findRows.cend(), currentRow);
        m_currentFindMatch = next == m_findRows.cend() ? 0 : int(next - m_findRows.cbegin());
    }
    updateFindHighlight(reveal);
}

void MediaGridWidget::updateFindHighlight(bool reveal)
{
    const int row = m_findRows.value(m_currentFindMatch, -1);
    m_listDelegate->setFindMatches(m_findRows, row);
    m_listView->viewport()->update();
    if (reveal && row >= 0)
        m_listView->scrollTo(m_listModel->index(row, 0), QAbstractItemView::PositionAtCenter);
    updateFindBorderAnimation();
    Q_EMIT findMatchesChanged(m_currentFindMatch + 1, m_findRows.size());
    Q_EMIT backdropChanged();
}

QRect MediaGridWidget::visibleFindMatchRect() const
{
    const int row = m_findRows.value(m_currentFindMatch, -1);
    if (!isVisible() || row < 0)
        return {};
    const QRect card = m_listView->visualRect(m_listModel->index(row, 0));
    if (card.isEmpty())
        return {};
    return card.adjusted(-4, -4, 4, 4).intersected(m_listView->viewport()->rect());
}

void MediaGridWidget::updateFindBorderAnimation()
{
    const QRect dirty = visibleFindMatchRect();
    const bool running = m_findBorderAnimation->state() == QAbstractAnimation::Running;
    const bool animate = !dirty.isEmpty() &&
        !ConfigStore::instance()->get<bool>(ConfigKeys::UiAnimations, false);
    if (animate == running)
        return;
    if (animate) {
        m_listDelegate->setFindBorderPhase(0.0);
        m_findBorderAnimation->start();
    } else {
        m_findBorderAnimation->stop();
        m_listDelegate->setFindBorderPhase(-1.0);
    }
    if (!dirty.isEmpty())
        m_listView->viewport()->update(dirty);
}

void MediaGridWidget::setLibraryArtworkPolicyEnabled(bool enabled)
{
    if (m_listModel->property("artworkPolicyEligible").toBool() == enabled) return;
    m_listModel->setProperty("artworkPolicyEligible", enabled);
    m_listModel->clearImageCache();
    adjustGrid();
    updateVisibleImagePriority();
}

void MediaGridWidget::setCardStyle(MediaCardDelegate::CardStyle style) {
    if (m_currentStyle == style) return;
    m_currentStyle = style;

    
    m_listDelegate->setStyle(style);
    const bool preferThumb =
        style == MediaCardDelegate::LibraryTile ||
        style == MediaCardDelegate::EpisodeList;
    m_listModel->setPreferThumb(preferThumb);
    m_listModel->clearImageCache();

    
    if (style == MediaCardDelegate::EpisodeList) {
        m_listView->setViewMode(QListView::ListMode);
        m_listView->setFlow(QListView::TopToBottom);
        m_listView->setWrapping(false);
        m_listView->setSpacing(5); 
    } else {
        m_listView->setViewMode(QListView::IconMode);
        m_listView->setFlow(QListView::LeftToRight);
        m_listView->setWrapping(true);
        m_listView->setSpacing(0);
    }

    adjustGrid();
    updateVisibleImagePriority();
}

void MediaGridWidget::setAutomaticArtworkLayout(bool enabled)
{
    if (m_automaticArtworkLayout != enabled) {
        m_automaticArtworkLayout = enabled;
        m_listModel->setProperty("automaticPageArtwork", enabled);
        m_listModel->clearImageCache();
        if (enabled && m_listModel->loadedArtworkState() == ArtworkPolicyUtils::State::Unknown)
            setCardStyle(MediaCardDelegate::Poster);
    }
    updateAutomaticArtworkLayout();
}

void MediaGridWidget::updateAutomaticArtworkLayout()
{
    if (!m_automaticArtworkLayout) return;
    const auto state = m_listModel->loadedArtworkState();
    
    if (state == ArtworkPolicyUtils::State::Unknown && m_listModel->rowCount() > 0) return;
    const auto style = ArtworkPolicyUtils::isLandscape(state)
        ? MediaCardDelegate::LibraryTile : MediaCardDelegate::Poster;
    if (style == m_currentStyle) return;
    const auto anchor = captureViewAnchor();
    qDebug() << "[MediaGridWidget] Automatic uniform layout changed"
             << "| state=" << int(state) << "| landscape=" << (style == MediaCardDelegate::LibraryTile)
             << "| loadedItems=" << m_listModel->rowCount();
    setCardStyle(style);
    restoreViewAnchor(anchor);
}

void MediaGridWidget::setLoading(bool loading)
{
    if (!m_shimmer) {
        return;
    }

    if (loading) {
        
        QStyleOptionViewItem opt;
        const QSize cardSize = m_listDelegate->sizeHint(opt, QModelIndex());
        m_shimmer->setCardSize(cardSize);
        m_shimmer->setShowSubtitle(false);
        m_shimmer->setGeometry(m_listView->geometry());
        m_shimmer->raise();
        m_shimmer->show();
        m_shimmer->startAnimation();
    } else {
        m_shimmer->stopAnimation();
        m_shimmer->hide();
    }
}

void MediaGridWidget::setItems(const QList<MediaItem>& items) {
    m_listModel->setItems(items);
    adjustGrid();
    
    
    if (m_shimmer && !items.isEmpty()) {
        m_shimmer->stopAnimation();
        m_shimmer->hide();
    }
    if (!items.isEmpty()) {
        QMetaObject::invokeMethod(
            this,
            [this]() {
                updateVisibleImagePriority();
            },
            Qt::QueuedConnection);
    }
}

void MediaGridWidget::appendItems(const QList<MediaItem>& items)
{
    m_listModel->appendItems(items);
    QMetaObject::invokeMethod(this, [this]() {
        updateAutomaticArtworkLayout();
        updateVisibleImagePriority();
    }, Qt::QueuedConnection);
}




void MediaGridWidget::updateItem(const MediaItem& item) {
    if (m_listModel) {
        m_listModel->updateItem(item);
    }
}

void MediaGridWidget::prependOrUpdateItem(const MediaItem& item, int maxItems) {
    if (m_listModel) {
        m_listModel->prependOrUpdateItem(item, maxItems);
        QMetaObject::invokeMethod(
            this,
            [this]() {
                updateVisibleImagePriority();
            },
            Qt::QueuedConnection);
    }
}


void MediaGridWidget::removeItem(const QString& itemId) {
    if (m_listModel) {
        m_listModel->removeItem(itemId);
    }
}


int MediaGridWidget::itemCount() const {
    return m_listModel ? m_listModel->rowCount() : 0;
}

QList<MediaItem> MediaGridWidget::items() const
{
    return m_listModel->items();
}


int MediaGridWidget::saveScrollPosition() const {
    if (m_listView && m_listView->verticalScrollBar())
        return m_listView->verticalScrollBar()->value();
    return 0;
}


void MediaGridWidget::restoreScrollPosition(int pos) {
    if (m_listView && m_listView->verticalScrollBar()) {
        if (m_vScrollController) {
            m_vScrollController->scrollTo(pos, false);
        } else {
            m_listView->verticalScrollBar()->setValue(pos);
        }
    }
}

void MediaGridWidget::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    adjustGrid();
    
    if (m_shimmer && m_shimmer->isVisible()) {
        m_shimmer->setGeometry(m_listView->geometry());
    }
    updateVisibleImagePriority();
    updateFindBorderAnimation();
}

bool MediaGridWidget::eventFilter(QObject* obj, QEvent* event) {
    if (obj == m_listView->viewport() && event->type() == QEvent::ToolTip) {
        return TextWrapUtils::showWrappedMediaItemToolTip(m_listView, event);
    }

    
    if (event->type() == QEvent::Wheel && obj == m_listView->viewport()) {
        QWheelEvent* we = static_cast<QWheelEvent*>(event);
        const QPoint delta = we->pixelDelta().isNull() ? we->angleDelta() : we->pixelDelta();
        if (qAbs(delta.y()) >= qAbs(delta.x())) {
            if (delta.y() != 0)
                QScroller::scroller(m_listView->viewport())->stop();
            if (m_vScrollController) {
                m_vScrollController->scrollByWheelEvent(we, Qt::Vertical);
            }
            const auto* scrollBar = m_listView->verticalScrollBar();
            if (delta.y() < 0 && scrollBar->value() == scrollBar->maximum())
                notifyLoadMoreIfNeeded();
            return true;
        }
    }
    return QWidget::eventFilter(obj, event);
}

void MediaGridWidget::notifyLoadMoreIfNeeded()
{
    if (!m_listView || !m_listModel || m_listModel->rowCount() <= 0) {
        return;
    }

    QScrollBar* vBar = m_listView->verticalScrollBar();
    if (!vBar) {
        return;
    }

    if (vBar->value() == vBar->maximum()) {
        Q_EMIT loadMoreRequested();
    }
}

MediaGridWidget::ViewAnchor MediaGridWidget::captureViewAnchor() const
{
    ViewAnchor anchor;
    if (!m_listView || !m_listModel) return anchor;
    anchor.scrollPosition = saveScrollPosition();
    anchor.currentItemId = m_listModel->getItem(m_listView->currentIndex()).id;
    const QRect viewport = m_listView->viewport()->rect();
    for (int y = viewport.top(); y <= qMin(viewport.bottom(), 80); y += 8) {
        for (int x = viewport.left(); x <= viewport.right(); x += 16) {
            const auto index = m_listView->indexAt(QPoint(x, y));
            if (!index.isValid()) continue;
            anchor.itemId = m_listModel->getItem(index).id;
            anchor.offset = m_listView->visualRect(index).top();
            return anchor;
        }
    }
    return anchor;
}

void MediaGridWidget::restoreViewAnchor(const ViewAnchor& anchor)
{
    if (!m_listView || !m_listModel) return;
    QModelIndex visible;
    for (int row = 0; row < m_listModel->rowCount(); ++row) {
        const auto index = m_listModel->index(row, 0);
        const auto id = m_listModel->getItem(index).id;
        if (id == anchor.currentItemId && !id.isEmpty()) m_listView->setCurrentIndex(index);
        if (id == anchor.itemId && !id.isEmpty()) visible = index;
    }
    if (!visible.isValid()) { restoreScrollPosition(anchor.scrollPosition); return; }
    const QRect rect = m_listView->visualRect(visible);
    const int offset = qMax(anchor.offset, -qMax(0, rect.height() - 1));
    auto* bar = m_listView->verticalScrollBar();
    bar->setValue(bar->value() + rect.top() - offset);
    updateVisibleImagePriority();
}

void MediaGridWidget::hideEvent(QHideEvent* event)
{
    m_scrollPriorityTimer.stop();
    m_findBorderAnimation->stop();
    m_listDelegate->setFindBorderPhase(-1.0);
    m_listModel->setPriorityRows({});
    QWidget::hideEvent(event);
}

void MediaGridWidget::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    QTimer::singleShot(0, this, [this]() {
        updateVisibleImagePriority();
        updateFindBorderAnimation();
    });
}

void MediaGridWidget::updateVisibleImagePriority(bool force)
{
    m_scrollPriorityTimer.stop();
    if (!m_listView || !m_listModel) {
        return;
    }

    QStyleOptionViewItem option;
    const QSize cellSize = m_listDelegate->sizeHint(option, QModelIndex());
    const auto rows = LayoutUtils::visibleItemRows(m_listView, cellSize);
    m_listModel->setPriorityRows(rows, force);
}

void MediaGridWidget::adjustGrid() {
    if (!m_listView || !m_listModel) return;

    int scrollBarWidth = qApp->style()->pixelMetric(QStyle::PM_ScrollBarExtent);
    int availableWidth = this->width() - scrollBarWidth;
    if (availableWidth < 100) availableWidth = 100;

    
    if (m_currentStyle == MediaCardDelegate::EpisodeList) {
        int padding = m_basePadding;
        
        
        
        
        m_listView->setLeftInset(padding);
        
        
        
        
        int cellWidth = availableWidth - padding - padding; 
        if (cellWidth < 100) cellWidth = 100;
        
        m_listDelegate->setTileSize(QSize(cellWidth, 160));
        const int requestWidth = qBound(
            160, qRound(250 * devicePixelRatioF()), 768);
        m_listModel->setImageMaxWidth(requestWidth);
    } else {
        availableWidth -= (m_basePadding * 2);
        int defaultCellWidth = 150;
        if (m_currentStyle == MediaCardDelegate::LibraryTile) {
            defaultCellWidth = 250; 
        } else if (m_currentStyle == MediaCardDelegate::Cast) {
            defaultCellWidth = 140; 
        }

        int tolerance = 5;
        int cols = (availableWidth + tolerance) / defaultCellWidth;
        if (cols < 1) cols = 1;

        int cellWidth = availableWidth / cols;
        int remainder = availableWidth - (cols * cellWidth);
        int leftPad = m_basePadding + remainder / 2;

        m_listView->setLeftInset(leftPad);

        int imgWidth = cellWidth - 16;
        int imgHeight = imgWidth;

        if (m_currentStyle == MediaCardDelegate::Poster || m_currentStyle == MediaCardDelegate::Cast) {
            imgHeight = qRound(imgWidth * 1.5);        
        } else if (m_currentStyle == MediaCardDelegate::LibraryTile) {
            imgHeight = qRound(imgWidth * 9.0 / 16.0); 
        }

        int cellHeight = imgHeight + 60;
        m_listDelegate->setTileSize(QSize(cellWidth, cellHeight));
        const int requestWidth = qBound(
            160, qRound(imgWidth * devicePixelRatioF()), 768);
        m_listModel->setImageMaxWidth(requestWidth);
    }
    
    m_listView->doItemsLayout();
}











































