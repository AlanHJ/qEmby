#include "categoryview.h"
#include "../../components/elidedlabel.h"
#include "../../components/mediagridwidget.h"
#include "../../components/modernsortbutton.h"
#include "../../components/artworkviewbutton.h"
#include "../../managers/libraryartworkmanager.h"
#include "../../managers/thememanager.h"
#include "../../utils/dashboardrequestlimitutils.h"
#include "../../utils/mediaitemutils.h"
#include "../../utils/resumeitemresolver.h"
#include <QDebug>
#include <QCryptographicHash>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPointer> 
#include <QPropertyAnimation>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QTimer>
#include <QVBoxLayout>
#include <config/config_keys.h>
#include <config/configstore.h>
#include <qembycore.h>
#include <services/manager/servermanager.h>
#include <services/media/mediaservice.h>
#include <utility>

namespace {
constexpr int kInitialPageSize = 60;
constexpr int kPageSizeProbeLimit = 1000;
} 

CategoryView::CategoryView(QEmbyCore *core, QWidget *parent)
    : BaseView(core, parent) {
  setAttribute(Qt::WA_StyledBackground, true);
  setObjectName("category-view");

  auto *mainLayout = new QVBoxLayout(this);
  mainLayout->setContentsMargins(0, 0, 0, 0);
  mainLayout->setSpacing(0);

  
  
  QScrollArea *headerScrollArea = new QScrollArea(this);
  headerScrollArea->setFrameShape(QFrame::NoFrame);
  headerScrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  headerScrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  headerScrollArea->setWidgetResizable(true);

  headerScrollArea->setStyleSheet(
      "QScrollArea { background: transparent; border: none; } "
      "QWidget#category-header-container { background: transparent; }");

  headerScrollArea->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  headerScrollArea->setFixedHeight(65);

  QWidget *headerContainer = new QWidget(headerScrollArea);
  headerContainer->setObjectName("category-header-container");

  auto *headerLayout = new QHBoxLayout(headerContainer);
  headerLayout->setContentsMargins(20, 15, 20, 10);
  headerLayout->setSpacing(20);
  headerLayout->setAlignment(Qt::AlignVCenter);

  setupTopBar(headerLayout);
  headerScrollArea->setWidget(headerContainer);

  mainLayout->addWidget(headerScrollArea);
  

  
  m_mediaGrid = new MediaGridWidget(m_core, this);
  connect(m_core->serverManager(), &ServerManager::activeServerChanged, this, [this]() {
    ++m_requestGeneration;
    m_page = {};
    m_mediaGrid->setItems({});
    updateCategoryStats();
  });
  connect(m_mediaGrid, &MediaGridWidget::loadMoreRequested, this, [this]() {
    if (m_page.mode == CategoryPagination::OnScroll && m_page.hasMore && !m_page.loading)
      QCoro::connect(loadCategoryPage(), this, []() {});
  });
  
  m_mediaGrid->setLibraryArtworkPolicyEnabled(false);
  mainLayout->addWidget(m_mediaGrid);
  enablePageFind(m_mediaGrid);

  
  connect(m_mediaGrid, &MediaGridWidget::itemClicked, this,
          [this](const MediaItem &item) {
            if (item.type == "BoxSet" || item.type == "Playlist" ||
                item.type == "Folder") {
              Q_EMIT navigateToFolder(item.id, item.name);
            } else if (item.type == "Person") {
              Q_EMIT navigateToPerson(item.id, item.name);
            } else {
              Q_EMIT navigateToDetail(item.id, item.name, item);
            }
          });

  
  
  
  connect(m_mediaGrid, &MediaGridWidget::playRequested, this,
          &BaseView::handlePlayRequested);
  connect(m_mediaGrid, &MediaGridWidget::favoriteRequested, this,
          &BaseView::handleFavoriteRequested);
  connect(m_mediaGrid, &MediaGridWidget::moreMenuRequested, this,
          &BaseView::handleMoreMenuRequested);
  connect(LibraryArtworkManager::instance(), &LibraryArtworkManager::configurationChanged, this, [this]() {
    if (isCastStyleCategory(m_currentCategory)) return;
    const auto anchor = m_mediaGrid->captureViewAnchor();
    restoreViewPreference();
    m_mediaGrid->restoreViewAnchor(anchor);
  });
  
}

void CategoryView::setupTopBar(QHBoxLayout *headerLayout) {
  
  m_titleLabel = new ElidedLabel(this);
  m_titleLabel->setObjectName("library-title");
  m_titleLabel->setStyleSheet("padding: 0px;");
  headerLayout->addWidget(m_titleLabel);

  headerLayout->addStretch();

  
  QWidget *filterBarWidget = new QWidget(this);
  auto *filterLayout = new QHBoxLayout(filterBarWidget);
  filterLayout->setContentsMargins(0, 0, 0, 0);
  filterLayout->setSpacing(10);

  
  m_refreshBtn = new QPushButton(filterBarWidget);
  m_refreshBtn->setObjectName("refresh-btn");
  m_refreshBtn->setFixedSize(28, 28);
  m_refreshBtn->setCursor(Qt::PointingHandCursor);
  m_refreshBtn->setToolTip(tr("Refresh Recommendations"));
  auto refreshIcon = []() {
    return QIcon(ThemeManager::instance()->isDarkMode()
                     ? ":/svg/dark/refresh.svg"
                     : ":/svg/light/refresh.svg");
  };
  m_refreshBtn->setIcon(refreshIcon());
  m_refreshBtn->setIconSize(QSize(16, 16));
  m_refreshBtn->setVisible(false); 

  connect(ThemeManager::instance(), &ThemeManager::themeChanged, this,
          [this, refreshIcon]() { m_refreshBtn->setIcon(refreshIcon()); });

  
  m_refreshAnimation = new QPropertyAnimation(this, QByteArray());
  m_refreshAnimation->setDuration(800);
  m_refreshAnimation->setStartValue(0.0);
  m_refreshAnimation->setEndValue(360.0);
  m_refreshAnimation->setEasingCurve(QEasingCurve::Linear);

  connect(m_refreshAnimation, &QPropertyAnimation::valueChanged, this,
          [this, refreshIcon](const QVariant &value) {
            qreal angle = value.toReal();
            QPixmap originalPix =
                refreshIcon().pixmap(QSize(32, 32)); 
            QPixmap rotatedPix(originalPix.size());
            rotatedPix.fill(Qt::transparent);
            QPainter painter(&rotatedPix);
            painter.setRenderHint(QPainter::Antialiasing, true);
            painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
            painter.translate(rotatedPix.width() / 2.0,
                              rotatedPix.height() / 2.0);
            painter.rotate(angle);
            painter.translate(-originalPix.width() / 2.0,
                              -originalPix.height() / 2.0);
            painter.drawPixmap(0, 0, originalPix);
            painter.end();
            m_refreshBtn->setIcon(QIcon(rotatedPix));
          });

  connect(m_refreshAnimation, &QPropertyAnimation::finished, this,
          [this, refreshIcon]() {
            m_refreshBtn->setIcon(refreshIcon());
            m_refreshBtn->setEnabled(true); 
          });

  connect(m_refreshBtn, &QPushButton::clicked, this,
          [this]() { refreshData(); });

  
  m_sortButton = new ModernSortButton(filterBarWidget);
  m_sortButton->setSortItems({tr("Date Added"), tr("Date Played"), tr("Title"),
                              tr("Runtime"), tr("Premiere Date")});
  connect(m_sortButton, &ModernSortButton::sortChanged, this,
          &CategoryView::onFilterChanged);

  m_viewSwitchBtn = new ArtworkViewButton(filterBarWidget);
  connect(m_viewSwitchBtn, &ArtworkViewButton::modeSelected, this,
          [this](ArtworkViewButton::Mode mode) {
    const auto anchor = m_mediaGrid->captureViewAnchor();
    saveViewPreference(mode == ArtworkViewButton::FollowDefault ? QString() :
        mode == ArtworkViewButton::Landscape ? QStringLiteral("tile") : QStringLiteral("poster"));
    restoreViewPreference();
    m_mediaGrid->restoreViewAnchor(anchor);
  });

  m_statsLabel = new QLabel(tr("0 Items"), filterBarWidget);
  m_statsLabel->setObjectName("library-stats-label");
  m_statsLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

  filterLayout->addWidget(m_refreshBtn);
  filterLayout->addWidget(m_sortButton);
  filterLayout->addWidget(m_viewSwitchBtn);
  filterLayout->addWidget(m_statsLabel);

  headerLayout->addWidget(filterBarWidget);
}

bool CategoryView::isCastStyleCategory(const QString &categoryType) const {
  return categoryType == "Favorite_Person" || categoryType == "Person";
}

QString CategoryView::currentViewPreferenceCategoryId() const {
  const QString categoryType = m_currentCategory.trimmed();
  if (categoryType.isEmpty() || isCastStyleCategory(categoryType)) {
    return QString();
  }

  return QStringLiteral("category_%1").arg(categoryType);
}

void CategoryView::applyViewMode(bool isTile) {
  m_mediaGrid->setCardStyle(isTile ? MediaCardDelegate::LibraryTile
                                   : MediaCardDelegate::Poster);
}

void CategoryView::saveViewPreference(QString viewMode) {
  if (!m_core || !m_core->serverManager()) {
    return;
  }

  const QString serverId = m_core->serverManager()->activeProfile().id;
  const QString categoryId = currentViewPreferenceCategoryId();
  if (serverId.isEmpty() || categoryId.isEmpty()) {
    return;
  }

  auto *store = ConfigStore::instance();
  store->set(
      ConfigKeys::forCategory(serverId, categoryId, ConfigKeys::CategoryViewMode),
      viewMode);

  qDebug() << "[CategoryView] View preference saved:"
           << "server=" << serverId << "category=" << categoryId
           << "mode=" << viewMode;
}

void CategoryView::restoreViewPreference() {
  auto *store = ConfigStore::instance();
  
  
  const QString defaultMode = LibraryArtworkManager::instance()->defaultLayoutMode();
  const QString defaultViewMode =
      m_currentCategory == QLatin1String("resume") || defaultMode == QLatin1String("tile")
          ? QStringLiteral("tile")
          : QStringLiteral("poster");

  QString viewMode;
  if (m_core && m_core->serverManager()) {
    const QString serverId = m_core->serverManager()->activeProfile().id;
    const QString categoryId = currentViewPreferenceCategoryId();
    if (!serverId.isEmpty() && !categoryId.isEmpty()) {
      viewMode = store->get<QString>(
          ConfigKeys::forCategory(serverId, categoryId, ConfigKeys::CategoryViewMode));
      qDebug() << "[CategoryView] View preference restored:"
               << "server=" << serverId << "category=" << categoryId
               << "mode=" << viewMode << "default=" << defaultViewMode;
    } else {
      qDebug() << "[CategoryView] View preference fallback to default:"
               << "mode=" << defaultViewMode;
    }
  }

  const bool followsDefault = viewMode.isEmpty();
  m_viewSwitchBtn->setMode(followsDefault ? ArtworkViewButton::FollowDefault :
      viewMode == QLatin1String("tile") ? ArtworkViewButton::Landscape : ArtworkViewButton::Portrait);
  const QString resolvedMode = followsDefault ? defaultViewMode : viewMode;
  const bool automaticPage = followsDefault && defaultMode == QLatin1String("auto") &&
      m_currentCategory != QLatin1String("resume") && !isCastStyleCategory(m_currentCategory);
  qDebug() << "[CategoryView] Uniform page layout applied"
           << "| category=" << m_currentCategory << "| defaultMode=" << defaultMode
           << "| followsDefault=" << followsDefault
           << "| resolvedMode=" << (automaticPage ? QStringLiteral("auto") : resolvedMode);
  m_mediaGrid->setAutomaticArtworkLayout(automaticPage);
  if (!automaticPage) applyViewMode(resolvedMode == QLatin1String("tile"));
}

int CategoryView::dashboardCategoryRequestLimit(
    const QString &categoryType) const {
  const QString serverId =
      (m_core && m_core->serverManager())
          ? m_core->serverManager()->activeProfile().id
          : QString();

  if (categoryType == "resume") {
    return DashboardRequestLimitUtils::configuredRequestLimit(
        serverId, ConfigKeys::ContinueWatchingRequestLimit, 0);
  }
  if (categoryType == "latest") {
    return DashboardRequestLimitUtils::configuredRequestLimit(
        serverId, ConfigKeys::LatestMediaRequestLimit, 1000);
  }
  if (categoryType == "recommended") {
    return DashboardRequestLimitUtils::configuredRequestLimit(
        serverId, ConfigKeys::RecommendedRequestLimit, 1000);
  }
  if (categoryType == "played") {
    return DashboardRequestLimitUtils::configuredRequestLimit(
        serverId, ConfigKeys::CompletedWatchingRequestLimit, 0);
  }
  return 0;
}


QCoro::Task<void> CategoryView::loadCategory(QString categoryType, QString title) {
  
  QPointer<CategoryView> guard(this);

  m_currentCategory = categoryType;
  m_titleLabel->setFullText(title);

  
  m_sortButton->blockSignals(true);
  if (categoryType == "latest") {
    m_sortButton->setCurrentIndex(0); 
    m_sortButton->setDescending(true);
    m_sortButton->setEnabled(false);
  } else if (categoryType == "resume") {
    m_sortButton->setCurrentIndex(1); 
    m_sortButton->setDescending(true);
    m_sortButton->setEnabled(false);
  } else if (categoryType == "played") {
    m_sortButton->setCurrentIndex(1); 
    m_sortButton->setDescending(true);
    m_sortButton->setEnabled(true);
  } else if (categoryType == "Favorite_Movie" || categoryType == "Movie" ||
             categoryType == "Favorite_Series" || categoryType == "Series") {
    m_sortButton->setCurrentIndex(1); 
    m_sortButton->setDescending(true);
    m_sortButton->setEnabled(true);
  } else if (categoryType == "recommended") {
    m_sortButton->setCurrentIndex(0);
    m_sortButton->setDescending(true);
    m_sortButton->setEnabled(false); 
  } else {
    m_sortButton->setCurrentIndex(
        0); 
    m_sortButton->setDescending(true);
    m_sortButton->setEnabled(true);
  }
  m_sortButton->blockSignals(false);

  
  if (isCastStyleCategory(categoryType)) {
    m_mediaGrid->setAutomaticArtworkLayout(false);
    m_mediaGrid->setCardStyle(MediaCardDelegate::Cast);
    m_viewSwitchBtn->setVisible(false); 
  } else {
    restoreViewPreference();
    m_viewSwitchBtn->setVisible(true);
  }

  
  m_refreshBtn->setVisible(categoryType == "recommended");

  
  co_await onFilterChanged();
}

void CategoryView::updateCategoryStats() {
  const int loaded = m_mediaGrid->itemCount();
  
  if (m_page.hasMore && m_page.total > loaded &&
      m_currentCategory != "played" && m_currentCategory != "resume") {
    const int total = m_page.requestLimit > 0 ? qMin(m_page.requestLimit, m_page.total)
                                             : m_page.total;
    m_statsLabel->setText(tr("%1 / %2 Items").arg(loaded).arg(total));
  } else {
    m_statsLabel->setText(tr("%1 Items").arg(loaded));
  }
}

void CategoryView::queueNextPage() {
  if (!m_page.hasMore || m_page.loading)
    return;
  QTimer::singleShot(0, this, [this, generation = m_requestGeneration]() {
    if (generation == m_requestGeneration && m_page.hasMore && !m_page.loading)
      QCoro::connect(loadCategoryPage(), this, []() {});
  });
}

QCoro::Task<void> CategoryView::loadCategoryPage() {
  QPointer<CategoryView> guard(this);
  QPointer<MediaService> service(m_core->mediaService());
  if (!service || !m_page.hasMore || m_page.loading)
    co_return;

  const int generation = m_requestGeneration;
  const bool first = m_page.offset == 0;
  const bool probe = !first && m_page.mode == CategoryPagination::Detect;
  const bool recommended = m_currentCategory == "recommended";
  const bool played = m_currentCategory == "played";
  const bool resume = m_currentCategory == "resume";
  const int start = probe ? 0 : m_page.offset;
  int limit = probe ? kPageSizeProbeLimit : (first ? kInitialPageSize : m_page.pageSize);
  if (m_page.total >= 0 && !recommended)
    limit = qMin(limit, m_page.total - start);
  if (m_page.requestLimit > 0) {
    const int used = probe ? 0 : ((played || recommended) ? m_mediaGrid->itemCount() : start);
    limit = qMin(limit, m_page.requestLimit - used);
  }
  if (limit <= 0) {
    m_page.hasMore = false;
    updateCategoryStats();
    co_return;
  }

  m_page.loading = true;
  try {
    MediaQueryPage page;
    if (resume)
      page = co_await service->getResumeItemsPage(m_page.sortBy, m_page.sortOrder, start, limit);
    else if (played)
      page = co_await service->getPlayedItemsPage(m_page.sortBy, m_page.sortOrder, start, limit);
    else if (recommended)
      page = co_await service->getRecommendedMoviesPage(start, limit);
    else if (m_currentCategory == "latest")
      page = co_await service->getLatestItemsPage(m_page.sortBy, m_page.sortOrder, start, limit);
    else
      page = co_await service->getFavoriteItemsPage(m_page.favoriteType, m_page.sortBy,
          m_page.sortOrder, start, limit, MediaService::FavoriteFields::Cards);
    if (!guard || !service || generation != m_requestGeneration)
      co_return;

    const int returned = page.items.size();
    const int next = qMax(m_page.offset, start + returned);
    const int rawEnd = page.startIndex + returned;
    const int total = page.hasTotalRecordCount && page.totalRecordCount >= rawEnd
                          ? page.totalRecordCount : m_page.total;
    bool more = returned > 0 && (total < 0 || rawEnd < total);

    
    const int skip = probe ? qMin(m_page.offset, returned) : 0;

    
    QByteArray fingerprint;
    if (returned > skip) {
      QStringList ids;
      ids.reserve(page.items.size());
      for (const auto &item : std::as_const(page.items))
        ids.append(item.id);
      ids.sort();
      
      const QByteArray prefix = recommended && start == 0 ? QByteArrayLiteral("draw:") : QByteArray();
      fingerprint = QCryptographicHash::hash(prefix + ids.join('|').toUtf8(), QCryptographicHash::Sha256);
      if (m_page.pageFingerprints.contains(fingerprint)) {
        qWarning() << "[CategoryView] repeated page" << m_currentCategory << start;
        more = false;
        page.items.clear();
      }
    }

    if (skip && !page.items.isEmpty())
      page.items.remove(0, skip);
    if (resume && !page.items.isEmpty()) {
      page.items = co_await ResumeItemResolver::resolve(service.data(), std::move(page.items),
                                                       QStringLiteral("category-page"));
    } else if (played && !page.items.isEmpty()) {
      page.items.removeIf([this](const MediaItem &item) {
        return m_page.seenIds.contains(item.type == "Episode" ? item.seriesId : item.id);
      });
      page.items = co_await service->resolveCompletedItems(std::move(page.items));
    }
    if (!guard || !service || generation != m_requestGeneration)
      co_return;

    if (!fingerprint.isEmpty())
      m_page.pageFingerprints.insert(fingerprint);
    if (more && returned < limit && m_page.mode != CategoryPagination::OnScroll) {
      m_page.mode = CategoryPagination::OnScroll;
      m_page.pageSize = returned;
    } else if (probe) {
      m_page.mode = CategoryPagination::Automatic;
    }
    m_page.total = total;
    m_page.offset = next;
    page.items.removeIf([this](const MediaItem &item) {
      if (item.id.isEmpty() || m_page.seenIds.contains(item.id))
        return true;
      m_page.seenIds.insert(item.id);
      return false;
    });
    const int added = page.items.size();
    if (first)
      m_mediaGrid->setItems(page.items);
    else if (added > 0)
      m_mediaGrid->appendItems(page.items);

    const int loaded = m_mediaGrid->itemCount();
    const int counted = (played || recommended) ? loaded : next;
    m_page.hasMore = more && (m_page.requestLimit <= 0 || counted < m_page.requestLimit)
                         && (!recommended || total < 0 || loaded < total);
    m_page.loading = false;
    updateCategoryStats();
    qDebug() << "[CategoryView] category page" << m_currentCategory
             << "start=" << start << "limit=" << limit << "returned=" << returned
             << "added=" << added << "loaded=" << loaded << "total=" << total
             << "onScroll=" << (m_page.mode == CategoryPagination::OnScroll)
             << "more=" << m_page.hasMore;
    
    if (m_page.mode != CategoryPagination::OnScroll || !loaded || (!probe && !added))
      queueNextPage();
  } catch (const std::exception &) {
    if (!guard || generation != m_requestGeneration)
      co_return;
    m_page.loading = false;
    
    m_page.mode = CategoryPagination::OnScroll;
    m_statsLabel->setText(tr("Error Loading Items"));
    qWarning() << "[CategoryView] category page failed" << m_currentCategory << start;
  }
}


QCoro::Task<void> CategoryView::onFilterChanged() {
  ++m_requestGeneration;
  m_page = {};
  
  m_mediaGrid->setItems(QList<MediaItem>());
  m_mediaGrid->setLoading(false);
  m_statsLabel->setText(tr("Loading..."));

  
  QString sortBy = "SortName";
  switch (m_sortButton->currentIndex()) {
  case 0:
    sortBy = "DateCreated";
    break;
  case 1:
    sortBy = "DatePlayed";
    break;
  case 2:
    sortBy = "SortName";
    break;
  case 3:
    sortBy = "Runtime";
    break;
  case 4:
    sortBy = "PremiereDate";
    break;
  }
  QString sortOrder = m_sortButton->isDescending() ? "Descending" : "Ascending";
  m_page.sortBy = sortBy;
  m_page.sortOrder = sortOrder;
  m_page.requestLimit = dashboardCategoryRequestLimit(m_currentCategory);
  QString type = m_currentCategory;
  if (type.startsWith(QStringLiteral("Favorite_")))
    type.remove(0, QStringLiteral("Favorite_").size());
  if (type == "Movie" || type == "Series" || type == "BoxSet" ||
      type == "Playlist" || type == "Folder" || type == "Person") {
    m_page.favoriteType = type;
  } else if (type != "resume" && type != "latest" && type != "recommended" && type != "played") {
    updateCategoryStats();
    co_return;
  }
  m_page.hasMore = true;
  co_await loadCategoryPage();
}




void CategoryView::onMediaItemUpdated(const MediaItem &item) {
  if (m_mediaGrid) {
    if (!m_page.favoriteType.isEmpty() && m_page.seenIds.contains(item.id) && !item.isFavorite()) {
      onMediaItemRemoved(item.id);
      return;
    }
    
    if (m_currentCategory == "resume") {
      const bool isSeriesDetailWithoutResumeContext =
          item.type == "Series" && !item.hasResumeContext;
      const bool canRemoveFromResume =
          MediaItemUtils::canRemoveFromResume(item);

      
      if ((!isSeriesDetailWithoutResumeContext || item.userData.played) &&
          !canRemoveFromResume) {
        m_mediaGrid->removeItem(item.id);
        
        m_statsLabel->setText(tr("%1 Items").arg(m_mediaGrid->itemCount()));
        return;
      }
    }
    if (m_currentCategory == "played") {
      if (MediaItemUtils::isCompletedWatchingItem(item)) {
        m_page.seenIds.insert(item.id);
        m_mediaGrid->prependOrUpdateItem(item);
      } else {
        m_mediaGrid->removeItem(item.id);
      }
      m_statsLabel->setText(tr("%1 Items").arg(m_mediaGrid->itemCount()));
      return;
    }

    
    m_mediaGrid->updateItem(item);
  }
}





void CategoryView::onMediaItemRemoved(const QString &itemId) {
  if (m_mediaGrid) {
    if (!m_page.favoriteType.isEmpty()) {
      if (!m_page.seenIds.remove(itemId))
        return;
      --m_page.offset;
      if (m_page.total > 0)
        --m_page.total;
      const bool retry = m_page.loading;
      if (retry) {
        ++m_requestGeneration;
        m_page.loading = false;
      }
      m_mediaGrid->removeItem(itemId);
      updateCategoryStats();
      if (retry)
        QCoro::connect(loadCategoryPage(), this, []() {});
      return;
    }
    m_mediaGrid->removeItem(itemId);
    
    m_statsLabel->setText(tr("%1 Items").arg(m_mediaGrid->itemCount()));
  }
}






QCoro::Task<void> CategoryView::refreshData() {
  QPointer<CategoryView> guard(this);
  m_refreshBtn->setEnabled(false); 

  
  bool reduceAnimations =
      ConfigStore::instance()->get<bool>(ConfigKeys::UiAnimations, false);
  if (!reduceAnimations) {
    m_refreshAnimation->setLoopCount(-1); 
    m_refreshAnimation->start();
  }

  auto *mediaService = m_core->mediaService();
  mediaService->clearRecommendCache();
  co_await onFilterChanged();

  if (!guard)
    co_return;

  
  if (m_refreshAnimation->state() == QAbstractAnimation::Running) {
    m_refreshAnimation->setLoopCount(m_refreshAnimation->currentLoop() + 1);
    
  } else {
    m_refreshBtn->setEnabled(true); 
  }
}
