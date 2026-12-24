#ifndef DETAILVIEW_H
#define DETAILVIEW_H

#include "../baseview.h"
#include "models/media/mediaitem.h"
#include <qcorotask.h>
#include <QHash>
#include <QSet>

class QScrollArea;
class QVBoxLayout;
class QGridLayout;
class QLabel;
class QPushButton;
class QLineEdit;
class QIntValidator;
class FlowLayout;
class MusicTrackListWidget;
class ModernMenuButton;
class SmoothScrollController;

class DetailActionWidget;
class DetailBottomInfoWidget;
class MediaSectionWidget; 
class QGraphicsDropShadowEffect;

class DetailView : public BaseView {
  Q_OBJECT

public:
  explicit DetailView(QEmbyCore *core, QWidget *parent = nullptr);
  
  
  
  
  void loadItem(QString itemId, MediaItem seedItem = {});

public Q_SLOTS:
  void onMediaItemUpdated(const MediaItem &item) override;

  void beginOptimisticPlayedUpdate() override;
  void endOptimisticPlayedUpdate() override;

protected:
  void onMediaItemRemoved(const QString &itemId) override;
  void resizeEvent(QResizeEvent *event) override;
  bool eventFilter(QObject *obj, QEvent *event) override;
  void showEvent(QShowEvent *event) override;

private slots:
  void scrollToTop() override;
  QCoro::Task<void> onVersionChanged(int index);
  void onOverviewMoreClicked(const QString &link);

private:
  void setupUi();
  MusicTrackListWidget* m_musicTracks = nullptr;
  QString m_owningLibraryId;
  QCoro::Task<void> resolveArtworkContext(MediaItem item);
  void applyPosterPresentation();
  void updateBackdrop();
  void applyHeader(const MediaItem &item, const QString &episodeTag);
  void applyTagline(const MediaItem &item);
  void updateOverviewElidedText();
  void updateTagLayoutHeight();
  void updateSectionSpacing();
  void updateMetaRow(const MediaItem &item,
                     const QString &leadingMeta = QString());
  QString formatRunTime(long long ticks);
  void clearLayout(QLayout *layout);
  bool shouldShowDisplayNumber(const MediaItem &item) const;
  bool isCurrentActionItem(const QString &itemId) const;
  QStringList buildNumberCandidates(const MediaItem &item) const;
  QString extractDisplayNumber(const MediaItem &item) const;
  void updateDisplayNumber(const QString &number);
  void copyDisplayedNumber();
  void markManualSeriesSelection(const QString &reason);
  void rememberSeriesSelection(const MediaItem &episode,
                               const QString &reason = QString(),
                               bool persist = false);
  void retainSelectedStreams(MediaItem &item, int index) const;
  void applySourceControls(const MediaItem &item, int sourceIndex);
  void applyRememberedStreams(const MediaItem &item,
                              const MediaSourceInfo &source);
  void applySeriesPlayableItemToUi(MediaItem playableItem,
                                   bool scrollToEpisode = false);
  QCoro::Task<void> applySeriesPlayableItem(MediaItem playableItem,
                                            bool scrollToEpisode = false);

  void updateUi(MediaItem item, bool isSilentRefresh = false);

  
  
  QCoro::Task<void> fetchAndApplyPlaybackInfo(QString itemId);

  
  void applySeedToUi(const MediaItem &seed);

  
  
  void buildTagButtons(const QStringList &genres);
  void applyCastSection(const MediaItem &item);
  QCoro::Task<void> refreshCastItems(QStringList personIds, int generation);
  void applyCollectionGalleryLayout(const QList<MediaItem> &collections);
  QCoro::Task<void> executePlay(MediaItem targetItem, long long startTicks);
  QCoro::Task<void> executePlaySeason(MediaItem seasonItem);
  QCoro::Task<void> executeExternalPlay(MediaItem targetItem, QString playerPath);
  QCoro::Task<void> fetchSeriesNextUp(QString targetId,
                                      bool applyToUi = true);
  void updateSeasonSwitcher(int currentIndex);
  void updateEpisodeHeaderControlsVisibility();
  void updateEpisodeJumpControl(int episodeCount);
  int episodeGalleryVisibleCardCapacity() const;
  MediaItem episodeForJumpNumber(int episodeNumber) const;
  void submitEpisodeJump();
  QCoro::Task<void> loadEpisodesForSeason(int idx,
                                          QString highlightEpisodeId = QString(),
                                          bool scrollToHighlight = false,
                                          bool manualSelection = false);

  
  static QCoro::Task<void>
  executeFetchSecondaries(QPointer<DetailView> safeThis, QPointer<QEmbyCore> core,
                          QString targetId, QString itemType);
  static QCoro::Task<void> executeSilentRefresh(QPointer<DetailView> safeThis,
                                                QPointer<QEmbyCore> core,
                                                QString itemId);
  static QCoro::Task<void> executeLoadImages(QPointer<DetailView> safeThis,
                                             QEmbyCore *core, MediaItem item,
                                             bool allowPrimaryBackdropFallback);

  
  
  QCoro::Task<void> loadDetailCacheAndStartPrefetch(QString itemId,
                                                    MediaItem seedItem,
                                                    QString cacheServerId,
                                                    QString cacheUserId);
  
  QCoro::Task<void> prefetchItemDetail(QString itemId, QString cacheServerId,
                                       QString cacheUserId,
                                       QString cachedFingerprint);
  
  
  
  void maybeFlushDeferredUpdate(const QString &itemId);
  void executeDeferredUpdate(MediaItem item, bool isSilentRefresh = false);
  void startSecondaryFetches(const QString &targetId,
                             const QString &detectedType);
  void applyCachedSecondaryData(const QString &targetId,
                                const QString &detectedType);
  void applyRelatedSections(bool requestsFinished);
  void finishFailedDetailLoad();
  void persistDetailCacheSnapshot(const QString &reason = QString());

  QCoro::Task<void> switchToSeason(int idx,
                                   bool manualSelection = false);

  
  QString m_currentItemId;
  MediaItem m_currentMediaItem;
  MediaItem m_currentPlayableItem;
  bool m_isFavorite = false;
  QString m_rawOverview;
  QString m_cleanOverviewText;
  int m_lastOverviewWidth = -1;

  
  
  
  bool m_skipNextSilentRefresh = false;
  
  bool m_skipSilentRefresh = false;
  
  
  QString m_pendingDeferredFetchId;
  
  MediaItem m_pendingFetchedItem;
  bool m_pendingFetchReady = false;
  bool m_pendingAnimationGuardDone = false;
  bool m_pendingFetchedItemFromCache = false;
  bool m_detailLoadFailed = false;
  QString m_detailCacheServerId;
  QString m_detailCacheUserId;
  QString m_cachedDetailFingerprint;
  QString m_cachedSectionsFingerprint;
  MediaItem m_cachedSeriesPlayableItem;
  QList<MediaItem> m_cachedSeriesSeasons;
  QList<MediaItem> m_cachedSeasonEpisodes;
  
  struct RelatedSection {
    QList<MediaItem> items;
    bool available = false;
    bool displayed = false;
  };
  RelatedSection m_additionalParts;
  RelatedSection m_collections;
  RelatedSection m_similarItems;
  QString m_cachedSeasonId;
  QString m_manualSelectedSeasonId;
  QString m_manualSelectedEpisodeId;
  int m_cachedSeasonIndex = -1;
  int m_manualSelectedSeasonIndex = -1;
  bool m_hasManualSeriesSelection = false;
  bool m_hasCachedSeriesPlayableItem = false;
  bool m_hasCachedSeriesSeasons = false;
  bool m_hasCachedSeasonEpisodes = false;
  bool m_appliedCachedSeriesSeasonsToUi = false;
  bool m_appliedCachedSeasonEpisodesToUi = false;
  QString m_appliedCastFingerprint;
  QHash<QString, MediaItem> m_castItems;
  QSet<QString> m_loadedCastItemIds;
  int m_castGeneration = 0;
  QString m_appliedSeriesPlayableFingerprint;

  
  
  
  QString m_appliedSourcesFingerprint;
  QString m_appliedStreamsFingerprint;
  int m_playbackInfoGeneration = 0;

  
  
  
  QString m_appliedBottomInfoFingerprint;

  
  QScrollArea *m_mainScrollArea;
  QWidget *m_contentWidget;
  QGridLayout *m_infoLayout;

  QLabel *m_logoLabel;
  QLabel *m_posterLabel;
  QGraphicsDropShadowEffect *m_posterShadow = nullptr; 
  QStringList m_headerImageKey;
  int m_headerImageGeneration = 0;
  QPixmap m_currentPosterPix;
  QPixmap m_currentBackdropPix;

  QWidget *m_textContainer;
  QLabel *m_titleLabel;
  QWidget *m_metaRowWidget;
  QLabel *m_ratingStarLabel;
  QLabel *m_metaLabel;
  QPushButton *m_numberButton;
  QLabel *m_taglineLabel;
  QLabel *m_overviewLabel;

  QWidget *m_tagsWidget;
  FlowLayout *m_tagsLayout;

  DetailActionWidget *m_actionWidget;
  DetailBottomInfoWidget *m_bottomInfoWidget;

  
  QWidget *m_seasonSectionReserveWidget = nullptr;
  MediaSectionWidget *m_seasonWidget;  
  QWidget *m_episodeSectionReserveWidget = nullptr;
  MediaSectionWidget *m_episodeWidget; 
  QWidget *m_castSectionReserveWidget = nullptr;
  MediaSectionWidget *m_castWidget;
  MediaSectionWidget *m_additionalPartsWidget;
  MediaSectionWidget *m_collectionWidget;
  MediaSectionWidget *m_similarWidget;

  
  QWidget *m_episodeHeaderControls = nullptr;
  ModernMenuButton *m_seasonSwitcher =
      nullptr; 
  QLineEdit *m_episodeJumpEdit = nullptr;
  QIntValidator *m_episodeJumpValidator = nullptr;
  int m_episodeTileWidth = 0;
  QList<MediaItem> m_seriesSeasons; 
  QList<MediaItem> m_currentSeasonEpisodes; 
  int m_currentSeasonIndex = 0;     

  SmoothScrollController *m_vScrollController = nullptr;
};

#endif 
