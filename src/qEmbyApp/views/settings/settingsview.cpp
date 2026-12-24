#include "settingsview.h"
#include "../../components/modernnumberinput.h"
#include "../../components/settingssubpanel.h"
#include "../../components/slidingstackedwidget.h"
#include "../../managers/thememanager.h" 
#include "pageabout.h"
#include "pageappearance.h"
#include "pagegeneral.h"
#include "pageplayer.h"
#include "pageplugins.h"
#include "pagelibrary.h"
#include <QAbstractButton>
#include <QAbstractSlider>
#include <QApplication>
#include <QComboBox>
#include <QEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QVBoxLayout>
#include <QWheelEvent>

namespace {
enum class SettingsPage { General, Appearance, Library, Player, Plugins, About };
constexpr int kPageRole = Qt::UserRole + 1;
}


SettingsView::SettingsView(QEmbyCore *core, QWidget *parent)
    : BaseView(core, parent) {
  
  setAttribute(Qt::WA_StyledBackground, true);
  setObjectName("SettingsRootView");

  setupUi();
  setupConnections();
  qApp->installEventFilter(this);

  
  
  m_navMenu->setCurrentRow(0);
}

void SettingsView::setupUi() {
  auto *mainLayout = new QHBoxLayout(this);
  
  mainLayout->setContentsMargins(0, 0, 0, 0);
  mainLayout->setSpacing(0);

  
  m_leftPanel = new QWidget(this);
  m_leftPanel->setFixedWidth(260);
  m_leftPanel->setObjectName("SettingsLeftPanel");
  auto *leftLayout = new QVBoxLayout(m_leftPanel);
  
  leftLayout->setContentsMargins(32, 32, 32, 32);
  leftLayout->setSpacing(24);

  
  m_titleLabel = new QLabel(tr("Settings"), m_leftPanel);
  m_titleLabel->setObjectName("SettingsMainTitle");

  
  m_navMenu = new QListWidget(m_leftPanel);
  m_navMenu->setObjectName("SettingsNavMenu");
  m_navMenu->setFocusPolicy(Qt::NoFocus);
  
  m_navMenu->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  m_navMenu->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

  const auto addPage = [this](SettingsPage page, const QString &iconPath, const QString &title) {
    auto *item = new QListWidgetItem(ThemeManager::getAdaptiveIcon(iconPath), title, m_navMenu);
    item->setData(Qt::UserRole, iconPath);
    item->setData(kPageRole, static_cast<int>(page));
    item->setSizeHint(QSize(220, 44));
  };
  addPage(SettingsPage::General, ":/svg/dark/general.svg", tr(" General"));
  addPage(SettingsPage::Appearance, ":/svg/dark/appearance.svg", tr(" Appearance"));
  addPage(SettingsPage::Library, ":/svg/dark/library.svg", tr(" Library"));
  addPage(SettingsPage::Player, ":/svg/dark/player.svg", tr(" Player"));
  addPage(SettingsPage::Plugins, ":/svg/dark/settings.svg", tr(" Plugins"));
  addPage(SettingsPage::About, ":/svg/dark/about.svg", tr(" About"));

  leftLayout->addWidget(m_titleLabel);
  leftLayout->addWidget(m_navMenu);

  
  m_stack = new SlidingStackedWidget(this);
  m_stack->setObjectName("SettingsStack");

  
  
  
  
  const int kPageCount = m_navMenu->count();
  m_scrollAreas.reserve(kPageCount);
  m_scrollAnims.reserve(kPageCount);
  m_scrollTargets.reserve(kPageCount);
  for (int i = 0; i < kPageCount; ++i) {
    auto *placeholder = new QWidget(m_stack);
    placeholder->setAttribute(Qt::WA_StyledBackground, true);
    placeholder->setObjectName("SettingsPagePlaceholder");
    m_stack->addWidget(placeholder);

    m_scrollAreas.append(nullptr);
    m_scrollAnims.append(nullptr);
    m_scrollTargets.append(0);
  }

  mainLayout->addWidget(m_leftPanel);
  mainLayout->addWidget(m_stack, 1);

  
  qApp->postEvent(this, new QEvent(QEvent::StyleChange));
}

void SettingsView::ensurePageAt(int row) {
  if (row < 0 || row >= m_scrollAreas.size()) {
    return;
  }
  if (m_scrollAreas[row]) {
    
    return;
  }

  qDebug() << "[SettingsView] Lazy instantiate page row=" << row;

  SettingsPageBase *page = nullptr;
  switch (static_cast<SettingsPage>(m_navMenu->item(row)->data(kPageRole).toInt())) {
  case SettingsPage::General:
    page = new PageGeneral(m_core, m_stack);
    break;
  case SettingsPage::Appearance:
    page = new PageAppearance(m_core, m_stack);
    break;
  case SettingsPage::Library:
    page = new PageLibrary(m_core, m_stack);
    break;
  case SettingsPage::Player:
    page = new PagePlayer(m_core, m_stack);
    break;
  case SettingsPage::Plugins:
    page = new PagePlugins(m_core, m_stack);
    break;
  case SettingsPage::About:
    page = new PageAbout(m_core, m_stack);
    break;
  default:
    return;
  }

  auto *scroll = page->scrollArea();
  m_scrollAreas[row] = scroll;
  auto *anim = new QPropertyAnimation(scroll->verticalScrollBar(), "value", this);
  anim->setEasingCurve(QEasingCurve::OutCubic);
  anim->setDuration(450);
  m_scrollAnims[row] = anim;
  
  for (auto *panel : page->findChildren<SettingsSubPanel *>()) {
    connect(panel, &SettingsSubPanel::expansionAboutToChange, anim, &QAbstractAnimation::stop);
  }
  connect(page, &SettingsPageBase::scrollToTopRequested, this, [anim, scroll] {
    anim->stop();
    scroll->verticalScrollBar()->setValue(0);
  });

  
  
  QWidget *placeholder = m_stack->widget(row);
  const bool wasBlocked = m_stack->blockSignals(true);
  m_stack->insertWidget(row, page); 
  m_stack->removeWidget(placeholder);
  m_stack->blockSignals(wasBlocked);
  placeholder->deleteLater();
}

void SettingsView::setupConnections() {
  
  connect(m_navMenu, &QListWidget::currentRowChanged, this, [this](int row) {
    if (row >= 0) {
      ensurePageAt(row);
      m_stack->setCurrentIndex(row);
    }
  });

  
  connect(ThemeManager::instance(), &ThemeManager::themeChanged, this,
          &SettingsView::onThemeChanged);
}


void SettingsView::onThemeChanged() {
  for (int i = 0; i < m_navMenu->count(); ++i) {
    auto *item = m_navMenu->item(i);
    
    QString svgPath = item->data(Qt::UserRole).toString();
    if (!svgPath.isEmpty()) {
      
      item->setIcon(ThemeManager::getAdaptiveIcon(svgPath));
    }
  }
}

bool SettingsView::eventFilter(QObject *obj, QEvent *event) {
  if (event->type() == QEvent::MouseButtonPress ||
      event->type() == QEvent::KeyPress) {
    auto *input = qobject_cast<ModernNumberInput *>(QApplication::focusWidget());
    if (input && isAncestorOf(input)) {
      if (event->type() == QEvent::MouseButtonPress) {
        const auto *mouse = static_cast<QMouseEvent *>(event);
        const auto *target = qobject_cast<QWidget *>(obj);
        if (target && target->window() == input->window() &&
            !input->rect().contains(input->mapFromGlobal(mouse->globalPosition().toPoint()))) {
          input->clearFocus();
        }
      } else if (obj == input) {
        const auto *key = static_cast<QKeyEvent *>(event);
        if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
          
          event->accept();
          input->clearFocus();
          return true;
        }
      }
    }
  }

  if (event->type() == QEvent::Show) {
    auto *widget = qobject_cast<QWidget *>(obj);
    if (widget && widget->focusPolicy() != Qt::NoFocus && isAncestorOf(widget)) {
      
      const auto *combo = qobject_cast<QComboBox *>(widget);
      if ((combo && !combo->isEditable()) || qobject_cast<QAbstractButton *>(widget) ||
          qobject_cast<QAbstractSlider *>(widget) || qobject_cast<QScrollArea *>(widget)) {
        widget->setFocusPolicy(Qt::NoFocus);
        if (widget->hasFocus()) {
          widget->clearFocus();
        }
      }
    }
  }

  if (event->type() == QEvent::Wheel) {
    
    for (int i = 0; i < m_scrollAreas.size(); ++i) {
      
      if (!m_scrollAreas[i]) {
        continue;
      }
      if (obj == m_scrollAreas[i]->viewport()) {
        auto *we   = static_cast<QWheelEvent *>(event);
        auto *vBar = m_scrollAreas[i]->verticalScrollBar();
        auto *anim = m_scrollAnims[i];

        if (vBar && anim) {
          int currentVal = vBar->value();

          
          if (anim->state() == QAbstractAnimation::Running) {
            currentVal = m_scrollTargets[i];
          }

          
          int step      = we->angleDelta().y();
          int newTarget = currentVal - step;

          
          newTarget = qBound(vBar->minimum(), newTarget, vBar->maximum());

          if (newTarget != vBar->value()) {
            m_scrollTargets[i] = newTarget;
            anim->stop();
            anim->setStartValue(vBar->value());
            anim->setEndValue(newTarget);
            anim->start();
          }
        }
        return true; 
      }
    }
  }

  return QWidget::eventFilter(obj, event);
}
