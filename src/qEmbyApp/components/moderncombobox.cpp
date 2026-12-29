#include "moderncombobox.h"
#include "moderncomboitemdelegate.h"
#include "fieldpopup.h"
#include "fontpreviewitemdelegate.h"
#include "../managers/thememanager.h"
#include <QAbstractItemView>
#include <QApplication>
#include <QDebug>
#include <QEvent>
#include <QFontMetrics>
#include <QFrame>
#include <QIcon>
#include <QKeyEvent>
#include <QListView>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QRegion>
#include <QScreen>
#include <QScrollBar>
#include <QShortcut>
#include <QStyleOption>
#include <QStyleOptionComboBox>
#include <QStylePainter>
#include <QTimer>
#include <QVBoxLayout>
#include <utility>

namespace {

constexpr int kArrowWidth = 32;
constexpr int kIconSpacing = 8;
constexpr int kItemIconPathRole = Qt::UserRole + 0x100;

} 



ModernComboBox::ModernComboBox(QWidget *parent) : QComboBox(parent) {
  setItemDelegate(new ModernComboItemDelegate(this, this));
  setCursor(Qt::PointingHandCursor);

  
  setSizeAdjustPolicy(QComboBox::AdjustToContents);
  setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

  
  connect(this, qOverload<int>(&QComboBox::currentIndexChanged), this,
          [this](int index) {
            if (m_maxTextWidth > 0 && index >= 0) {
              setToolTip(itemText(index));
            } else {
              setToolTip({});
            }
          });
}

QPalette ModernComboBox::popupItemPalette(QPalette colors) const {
  
  if (m_popupSurface || !m_popupTextColor.isValid()) return colors;
  colors.setColor(QPalette::Text, m_popupTextColor);
  colors.setColor(QPalette::AlternateBase, m_popupHoverColor);
  colors.setColor(QPalette::Highlight, m_popupSelectedColor);
  colors.setColor(QPalette::HighlightedText, m_popupSelectedTextColor);
  return colors;
}

void ModernComboBox::setMaxTextWidth(int pixels) {
  m_maxTextWidth = pixels;
  updateGeometry();
}

void ModernComboBox::setPopupSurface(QWidget *surface, Density density) {
  m_popupSurface = surface;
  m_density = density;
  updateGeometry();
  update();
}

void ModernComboBox::setFieldPopupFontPreview(const QString &sample) {
  m_fieldPopupFontSample = sample;
}

void ModernComboBox::setBeforePopupCallback(std::function<void()> callback) {
  m_beforePopup = std::move(callback);
}

void ModernComboBox::setItemIconPath(int index, const QString &path) {
  setItemData(index, path, kItemIconPathRole);
  setItemIcon(index, path.isEmpty() ? QIcon() : ThemeManager::getAdaptiveIcon(path));
  connect(ThemeManager::instance(), &ThemeManager::themeChanged, this,
          &ModernComboBox::refreshItemIcons, Qt::UniqueConnection);
  updateGeometry();
}

void ModernComboBox::refreshItemIcons() {
  for (int index = 0; index < count(); ++index) {
    const auto path = itemData(index, kItemIconPathRole).toString();
    if (!path.isEmpty()) {
      setItemIcon(index, ThemeManager::getAdaptiveIcon(path));
    }
  }
}

QSize ModernComboBox::sizeHint() const {
  if (isEditable()) {
    return QComboBox::sizeHint();
  }

  

  const QFontMetrics fm(font());
  int maxW = 60; 
  bool hasIcon = false;
  const int itemCount = count();
  for (int i = 0; i < itemCount; ++i) {
    if (!hasIcon && !itemIcon(i).isNull()) {
      hasIcon = true;
    }
    if (m_maxTextWidth <= 0 || maxW < m_maxTextWidth) {
      maxW = qMax(maxW, fm.horizontalAdvance(itemText(i)));
    }
    if (m_maxTextWidth > 0 && maxW >= m_maxTextWidth && hasIcon) {
      break;
    }
  }
  
  if (m_maxTextWidth > 0) {
    maxW = qMin(maxW, m_maxTextWidth);
  }
  
  int w = maxW + (isCompact() ? 18 : 32) + kArrowWidth;
  if (hasIcon) w += iconSize().width() + kIconSpacing;

  QStyleOptionComboBox opt;
  initStyleOption(&opt);
  const int contentHeight = qMax(fm.height(), hasIcon ? iconSize().height() : 0);
  const int h = style()->sizeFromContents(QStyle::CT_ComboBox, &opt,
                                          QSize(w, contentHeight), this).height();
  return QSize(w, h);
}

QSize ModernComboBox::minimumSizeHint() const { return sizeHint(); }

void ModernComboBox::showPopup() {
  if (m_beforePopup) {
    m_beforePopup();
  }
  ensurePolished();
  
  
  
  if (m_popupSurface || (!isEditable() && qobject_cast<ModernComboItemDelegate *>(itemDelegate()))) {
    showFieldPopup();
    return;
  }
  
  
  
  
  
  if (window() && window()->isFullScreen()) {
    showEmbeddedPopup();
    return;
  }

  polishPopupView();
  QComboBox::showPopup();

  adjustPopupGeometry();
  
  QTimer::singleShot(0, this, &ModernComboBox::adjustPopupGeometry);
}

void ModernComboBox::configurePopupScrollBar(QFrame *frame, QListView *list) {
  const auto setting = property("flush-right-scrollbar");
  if (setting.isValid() && !setting.toBool()) return;

  
  
  frame->setProperty("flush-right-scrollbar", true);
  list->setProperty("flush-right-scrollbar", true);
  frame->ensurePolished();
  auto *layout = frame->layout();
  const auto inset = frame->contentsMargins();
  const int padding = qMax(0, inset.left() - inset.right());
  const auto updateInset = [layout, padding](int minimum, int maximum) {
    layout->setContentsMargins(0, 0, maximum > minimum ? 0 : padding, 0);
  };
  auto *bar = list->verticalScrollBar();
  connect(bar, &QScrollBar::rangeChanged, layout, updateInset);
  updateInset(bar->minimum(), bar->maximum());
}

void ModernComboBox::showFieldPopup() {
  closeEmbeddedPopup();
  if (count() == 0) return;

  const bool playerSurface = !m_popupSurface.isNull();
  auto *popup = playerSurface
      ? new FieldPopup(this, m_popupSurface.data())
      : new FieldPopup(this, window(), QStringLiteral("modernComboEmbeddedFrame"));
  m_embeddedPopup = popup;
  popup->installEventFilter(this);
  auto *layout = new QVBoxLayout(popup);
  
  const auto insetMargins = isCompact() ? QMargins(4, 4, 4, 4) : QMargins(5, 5, 1, 5);
  layout->setContentsMargins(playerSurface ? insetMargins : QMargins());
  auto *list = new QListView(popup);
  list->setObjectName(playerSurface ? QStringLiteral("playerFieldOptions")
                                   : QStringLiteral("modernComboEmbeddedList"));
  layout->addWidget(list);
  if (!playerSurface) configurePopupScrollBar(popup, list);
  list->setIconSize(iconSize());
  list->setFrameShape(QFrame::NoFrame);
  list->setEditTriggers(QAbstractItemView::NoEditTriggers);
  list->setMouseTracking(true);
  list->setSelectionMode(QAbstractItemView::SingleSelection);
  list->setUniformItemSizes(true);
  if (!m_fieldPopupFontSample.isEmpty()) {
    list->setItemDelegate(new FontPreviewItemDelegate(m_fieldPopupFontSample, list));
  } else {
    list->setItemDelegate(new ModernComboItemDelegate(this, list));
  }
  list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
  list->setModel(model());
  list->setRootIndex(rootModelIndex());
  list->setModelColumn(modelColumn());

  if (auto *source = qobject_cast<QListView *>(view())) {
    for (int row = 0; row < count(); ++row) {
      if (source->isRowHidden(row)) list->setRowHidden(row, true);
    }
  }

  const QModelIndex current = model()->index(currentIndex(), modelColumn(), rootModelIndex());
  list->setCurrentIndex(current);
  auto choose = [this, popup](const QModelIndex &index) {
    if (!popup->isVisible() || !index.isValid() ||
        !index.flags().testFlag(Qt::ItemIsEnabled) || !index.flags().testFlag(Qt::ItemIsSelectable)) return;
    const int row = index.row();
    const QString text = itemText(row);
    QPointer<ModernComboBox> combo(this);
    popup->dismiss();
    if (combo) combo->setCurrentIndex(row);
    if (combo) emit combo->activated(row);
    if (combo) emit combo->textActivated(text);
  };
  connect(list, &QListView::clicked, this, choose);
  connect(list, &QListView::activated, this, choose);
  popup->ensurePolished();
  list->ensurePolished();
  list->viewport()->setAutoFillBackground(false);
  int rows = 0;
  int rowsHeight = 0;
  for (int row = 0; row < count() && rows < maxVisibleItems(); ++row) {
    if (list->isRowHidden(row)) continue;
    rowsHeight += list->sizeHintForIndex(model()->index(row, modelColumn(), rootModelIndex())).height();
    ++rows;
  }
  if (!rows) {
    closeEmbeddedPopup();
    return;
  }
  const auto inset = popup->contentsMargins() + layout->contentsMargins();
  popup->open(rowsHeight + inset.top() + inset.bottom(), list);
  if (current.isValid()) list->scrollTo(current, QAbstractItemView::PositionAtCenter);
  update();
  qDebug() << "[ModernComboBox] Field popup" << "playerSurface" << playerSurface
           << "rows" << rows << "current" << currentIndex() << "geometry" << popup->geometry()
           << "inset" << inset << "visible" << popup->isVisible();
}

void ModernComboBox::adjustPopupGeometry() {
  auto *popupView = view();
  auto *popupContainer = popupView ? popupView->window() : nullptr;
  if (!popupView || !popupContainer || popupContainer == window() ||
      !popupContainer->isVisible() || m_embeddedPopup || count() == 0) {
    return;
  }

  if (auto *popupLayout = popupContainer->layout()) {
    popupLayout->activate();
  }
  popupView->doItemsLayout();

  
  
  const auto *listView = qobject_cast<QListView *>(popupView);
  const int spacing = listView ? listView->spacing() : 0;
  int contentHeight = 0;
  int visibleRows = 0;
  bool hasMoreRows = false;
  for (int row = 0; row < count(); ++row) {
    if (listView && listView->isRowHidden(row)) {
      continue;
    }
    if (visibleRows >= maxVisibleItems()) {
      hasMoreRows = true;
      break;
    }
    const QModelIndex index = model()->index(row, modelColumn(), rootModelIndex());
    const int itemHeight = qMax(popupView->sizeHintForIndex(index).height(),
                               popupView->visualRect(index).height());
    contentHeight += qMax(0, itemHeight) + 2 * spacing;
    ++visibleRows;
  }
  if (visibleRows == 0) {
    return;
  }

  
  const int frameHeight = popupContainer->height() - popupView->viewport()->height();
  const int desiredHeight = contentHeight + qMax(0, frameHeight);
  QRect target = popupContainer->geometry();
  const QRect original = target;
  target.setHeight(desiredHeight);

  if (const QScreen *popupScreen = screen()) {
    const QRect available = popupScreen->availableGeometry();
    constexpr int gap = 5;
    const int aboveY = mapToGlobal(QPoint(0, 0)).y() - gap;
    const int belowY = mapToGlobal(QPoint(0, height())).y() + gap;
    const int aboveSpace = qMax(0, aboveY - available.top());
    const int belowSpace = qMax(0, available.bottom() + 1 - belowY);
    bool openAbove = original.bottom() < aboveY + gap;
    if ((openAbove ? aboveSpace : belowSpace) < desiredHeight) {
      openAbove = aboveSpace > belowSpace;
    }
    target.setHeight(qMin(desiredHeight, openAbove ? aboveSpace : belowSpace));
    target.moveTop(openAbove ? aboveY - target.height() : belowY);
    target.moveTop(qBound(available.top(), target.top(),
                          available.bottom() + 1 - target.height()));

    
    if (hasMoreRows || target.height() < desiredHeight) {
      target.setWidth(qMax(target.width(),
                           width() + popupView->verticalScrollBar()->sizeHint().width()));
    }
    target.setWidth(qMin(target.width(), available.width()));
    target.moveLeft(qBound(available.left(), target.left(),
                           available.right() + 1 - target.width()));
  }

  if (target != original) {
    popupContainer->setGeometry(target);
    if (auto *popupLayout = popupContainer->layout()) {
      popupLayout->activate();
    }
    popupView->doItemsLayout();
    popupView->scrollTo(popupView->currentIndex(), QAbstractItemView::EnsureVisible);
    qDebug() << "ModernComboBox popup geometry corrected"
             << "rows=" << count() << "visibleRows=" << visibleRows
             << "contentHeight=" << contentHeight << "frameHeight=" << frameHeight
             << "before=" << original << "after=" << popupContainer->geometry()
             << "viewportHeight=" << popupView->viewport()->height();
  }

  
  
  QPainterPath outline;
  outline.addRoundedRect(QRectF(popupContainer->rect()), 12, 12);
  const QRegion mask(outline.toFillPolygon().toPolygon());
  if (popupContainer->mask() != mask) popupContainer->setMask(mask);
}

void ModernComboBox::hidePopup() {
  closeEmbeddedPopup();
  QComboBox::hidePopup();
}

bool ModernComboBox::eventFilter(QObject *watched, QEvent *event) {
  if (!event) {
    return QComboBox::eventFilter(watched, event);
  }

  
  if (m_embeddedPopup && watched == m_embeddedPopup.data()) {
    if (qobject_cast<FieldPopup *>(watched)) {
      if (event->type() == QEvent::Hide) {
        m_embeddedPopup.clear();
        QComboBox::hidePopup();
        update();
      }
      return false;
    }
    
    if (event->type() == QEvent::MouseButtonPress ||
        event->type() == QEvent::MouseButtonDblClick) {
      closeEmbeddedPopup();
      return true;
    }
  }

  return QComboBox::eventFilter(watched, event);
}



void ModernComboBox::showEmbeddedPopup() {
  closeEmbeddedPopup();

  QWidget *host = window();
  if (!host || count() == 0) {
    return;
  }

  
  
  
  
  auto *overlay = new QWidget(host);
  overlay->setAttribute(Qt::WA_DeleteOnClose);
  overlay->setObjectName(QStringLiteral("modernComboEmbeddedOverlay"));
  overlay->setGeometry(host->rect());
  overlay->installEventFilter(this);

  
  auto *listFrame = new QFrame(overlay);
  listFrame->setObjectName(QStringLiteral("modernComboEmbeddedFrame"));
  listFrame->setFrameStyle(QFrame::NoFrame);

  auto *frameLayout = new QVBoxLayout(listFrame);
  frameLayout->setContentsMargins(0, 0, 0, 0);
  frameLayout->setSpacing(0);

  auto *listWidget = new QListWidget(listFrame);
  listWidget->setObjectName(QStringLiteral("modernComboEmbeddedList"));
  frameLayout->addWidget(listWidget);
  configurePopupScrollBar(listFrame, listWidget);
  listWidget->setMouseTracking(true);
  listWidget->setIconSize(iconSize());
  listWidget->setItemDelegate(new ModernComboItemDelegate(this, listWidget));
  listWidget->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
  listWidget->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  listWidget->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  listWidget->setFocusPolicy(Qt::StrongFocus);
  listWidget->setFrameStyle(QFrame::NoFrame);
  listWidget->setContentsMargins(0, 0, 0, 0);

  
  for (int i = 0; i < count(); ++i) {
    auto *item = new QListWidgetItem(itemIcon(i), itemText(i));
    item->setData(Qt::UserRole, itemData(i));
    const auto flags = model()->index(i, modelColumn(), rootModelIndex()).flags();
    item->setFlags(flags & (Qt::ItemIsEnabled | Qt::ItemIsSelectable));
    listWidget->addItem(item);
  }

  
  if (currentIndex() >= 0 && currentIndex() < listWidget->count()) {
    listWidget->setCurrentRow(currentIndex());
  }

  
  constexpr int kMaxVisibleItems = 12;
  listFrame->ensurePolished();
  listWidget->ensurePolished();
  const int visibleItems = qMin(count(), qMin(kMaxVisibleItems, maxVisibleItems()));
  int popupH = listFrame->contentsMargins().top() + listFrame->contentsMargins().bottom();
  for (int row = 0; row < visibleItems; ++row)
    popupH += listWidget->sizeHintForRow(row);
  int popupW = qMax(width(), 240);

  
  popupH = qMin(popupH, host->height() / 2);

  
  const QPoint comboBottomLeft = mapTo(host, QPoint(0, height()));
  const QPoint comboTopLeft = mapTo(host, QPoint(0, 0));

  int popupX = comboBottomLeft.x();
  int popupY = comboBottomLeft.y() + 4; 

  
  if (popupY + popupH > host->height() - 10) {
    popupY = comboTopLeft.y() - popupH - 4;
  }

  
  if (popupX + popupW > host->width() - 10) {
    popupX = host->width() - popupW - 10;
  }

  popupX = qMax(10, popupX);
  popupY = qMax(10, popupY);

  listFrame->setGeometry(popupX, popupY, popupW, popupH);

  
  overlay->show();
  overlay->raise();
  listFrame->show();
  listWidget->setFocus();

  
  if (currentIndex() >= 0 && currentIndex() < listWidget->count()) {
    listWidget->scrollToItem(listWidget->item(currentIndex()),
                             QAbstractItemView::PositionAtCenter);
  }

  m_embeddedPopup = overlay;

  
  
  const auto choose = [this, listWidget](QListWidgetItem *item) {
    if (!item || !item->flags().testFlag(Qt::ItemIsEnabled) ||
        !item->flags().testFlag(Qt::ItemIsSelectable)) return;
    const int row = listWidget->row(item);
    if (row < 0 || row >= count()) return;
    closeEmbeddedPopup();
    setCurrentIndex(row);
  };
  connect(listWidget, &QListWidget::itemClicked, this, choose);

  
  auto *escShortcut =
      new QShortcut(QKeySequence(Qt::Key_Escape), overlay,
                    nullptr, nullptr, Qt::WidgetWithChildrenShortcut);
  connect(escShortcut, &QShortcut::activated, this,
          [this]() { closeEmbeddedPopup(); });

  
  auto *enterShortcut =
      new QShortcut(QKeySequence(Qt::Key_Return), listWidget,
                    nullptr, nullptr, Qt::WidgetWithChildrenShortcut);
  connect(enterShortcut, &QShortcut::activated, this,
          [choose, listWidget]() { choose(listWidget->currentItem()); });
}

void ModernComboBox::closeEmbeddedPopup() {
  if (m_embeddedPopup) {
    m_embeddedPopup->removeEventFilter(this);
    m_embeddedPopup->close();
    m_embeddedPopup = nullptr;
    update();
  }
}



void ModernComboBox::polishPopupView() {
  auto *popupView = view();
  if (!popupView) {
    return;
  }

  popupView->setMouseTracking(true);
  popupView->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
  popupView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

  
  popupView->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);

  
  
  auto *popupContainer = qobject_cast<QFrame *>(popupView->window());
  if (popupContainer && popupContainer != window()) {
    
    const bool firstOpen = popupContainer->objectName() != QStringLiteral("modernComboPopupContainer");
    if (firstOpen) popupContainer->setObjectName(QStringLiteral("modernComboPopupContainer"));
    if (!popupContainer->testAttribute(Qt::WA_TranslucentBackground)) {
      popupContainer->setWindowFlag(Qt::FramelessWindowHint);
      popupContainer->setAttribute(Qt::WA_TranslucentBackground);
    }
    popupContainer->setFrameStyle(QFrame::NoFrame);
    if (firstOpen && popupContainer->testAttribute(Qt::WA_WState_Polished)) {
      popupContainer->style()->unpolish(popupContainer);
      popupContainer->style()->polish(popupContainer);
    }
    popupContainer->ensurePolished();
  }

  
  
  
  popupView->ensurePolished();
  popupView->viewport()->ensurePolished();
  popupView->viewport()->setAutoFillBackground(false);
  popupView->doItemsLayout();
  qDebug() << "[ModernComboBox] Popup theme" << ThemeManager::instance()->isDarkMode()
           << "text" << m_popupTextColor << "selected" << m_popupSelectedColor
           << "view" << popupView->palette().color(QPalette::Text)
           << "rows" << count();
}



void ModernComboBox::paintEvent(QPaintEvent *event) {
  if (isEditable()) {
    QComboBox::paintEvent(event);
    return;
  }

  QStylePainter painter(this);

  QStyleOptionComboBox opt;
  initStyleOption(&opt);
  if (m_embeddedPopup && m_embeddedPopup->isVisible()) opt.state |= QStyle::State_On;

  
  QString text = opt.currentText;
  const QIcon icon = opt.currentIcon;
  opt.currentText.clear();
  opt.currentIcon = QIcon();

  
  painter.drawComplexControl(QStyle::CC_ComboBox, opt);

  
  QRect textRect = rect().adjusted(m_popupSurface ? 12 : 16, 0, -kArrowWidth, 0);

  const QFontMetrics fm(font());
  const QSize iconExtent = opt.iconSize.boundedTo(textRect.size());
  const bool hasIcon = !icon.isNull() && !iconExtent.isEmpty();
  const int iconSpace = hasIcon ? iconExtent.width() + kIconSpacing : 0;
  text = fm.elidedText(text, Qt::ElideRight, qMax(0, textRect.width() - iconSpace));
  if (hasIcon) {
    const int left = textRect.left();
    const QRect iconRect(left, textRect.top() + (textRect.height() - iconExtent.height()) / 2,
                         iconExtent.width(), iconExtent.height());
    icon.paint(&painter, iconRect, Qt::AlignCenter, isEnabled() ? QIcon::Normal : QIcon::Disabled);
    textRect.setLeft(left + iconSpace);
  }

  painter.setPen(opt.palette.color(QPalette::ButtonText));
  painter.setFont(this->font());
  painter.drawText(textRect, int(Qt::AlignLeft | Qt::AlignVCenter) | Qt::TextSingleLine, text);
}
