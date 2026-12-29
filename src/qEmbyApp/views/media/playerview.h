#ifndef PLAYERVIEW_H
#define PLAYERVIEW_H

#include "../baseview.h"
#include "../../utils/windowplacement.h"
#include "../../utils/videoresize.h"
#include <QElapsedTimer>
#include "../../components/mpvwidget.h"
#include "../../components/playereffecttransition.h"
#include "../../components/modernslider.h"
#include "../../components/loadingoverlay.h" 
#include "../../components/playerdanmakucontroller.h"
#include <models/media/mediaitem.h>
#include <models/media/playbackinfo.h>
#include <services/introdb/introdbservice.h>

#include <QVariant>
#include <QUrl>
#include <QFuture>
#include <QPromise>
#include <QSharedPointer>
#include <qcorotask.h>

#include <QWidget>
#include <QPushButton>
#include <QLabel>
#include <QPropertyAnimation>
#include <QParallelAnimationGroup>
#include <QTimer>
#include <QGraphicsOpacityEffect>
#include <QRect>
#include <QPoint>
#include <QMenu>
#include <QKeyEvent>
#include <QProgressBar>
#include <QHash>
#include <QList>
#include <QPointer>
#include <optional>

class QEmbyCore;
class ElidedLabel;
class RecognitionStatusLabel;
class PlayerOverlayDialog;
class PlayerGlassBackdrop;
class ModernScrollPanel;
class PlayerMediaSwitcherPanel;
class PlayerOsdLayer;
namespace QEmbyPluginPlayback { class Session; }
namespace QEmbyPluginPlaybackHud { struct Provider; struct Options; struct QuickToggle; struct Reveal; }
class QHBoxLayout;
class QScrollArea;
class PlayerSeekIndicator;
class PlayerPreviewController;
class PlayerLongPressHandler;
class PlayerStatisticsOverlay;
class MpvInfoDialog;
class NativeDanmakuOverlay;
class DanmakuProgressSlider;
class QVBoxLayout;

class PlayerView : public BaseView {
    Q_OBJECT
    Q_PROPERTY(QColor glassTint MEMBER m_glassTint)
    Q_PROPERTY(QColor glassBorder MEMBER m_glassBorder)
public:
    explicit PlayerView(QEmbyCore *core, QWidget *parent = nullptr);
    ~PlayerView() override;
    void prepareForStackLeave() override;
#ifdef Q_OS_WIN
    bool handleWindowSizing(void *message, qintptr *result) const
    {
        return m_videoResize.handleSizing(message, result);
    }
#endif

    
    void showPlaybackPreparation(quint64 intent, const QString &title, QElapsedTimer elapsed);
    void playMedia(const QString &mediaId, const QString &title, const QString &streamUrl, long long startPositionTicks = 0, const QVariant& sourceInfoVar = QVariant());

    
    bool isMediaPlaying() const;
    void pausePlayback();
    void resumePlayback();
    void restoreAfterWindowShow(bool shouldResumePlaying);
    void stopAndReport(); 

signals:
    void playerChromeVisibilityChanged(bool visible);
    void playbackTitleChanged(const QString &title);

protected:
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;

private slots:
    void onPositionChanged(double position);
    void onDurationChanged(double duration);
    void onPlaybackStateChanged(bool isPaused);
    void onMpvPropertyChanged(const QString &property, const QVariant &value);
    
    void togglePlayPause();
    void commitSliderSeek();
    
    
    void seekRelative(double delta, bool silent = false);
    
    
    void toggleMute();
    void changeVolume(int delta, bool silent = false);
    void onVolumeSliderMoved(int value);

    void showSpeedMenu();
    void showQualityMenu();
    void showAudioMenu();
    void showSubtitleMenu();
    void showDanmakuMenu();
    void showDanmakuIdentifyDialog();
    void loadLocalDanmakuFile();
    void loadExternalSubtitleFile();
    void openSubtitleSettingsDialog();
    void openDanmakuSettingsDialog();
    void openDanmakuInfoDialog();
    void openMpvInfoDialog();
    void showSettingsMenu(); 
    
    void cycleVideoScale();
    void toggleFullscreenWindow();

    void showControls();
    void hideControls();
    void reportProgressToServer();
    void onBackClicked();


    
    
    void updateLoadingState();
    void updateDanmakuButtonState();

private:
    void setupUi();
    void updateTitleElision();
    void adjustWindowToVideo(QSize displaySize);
    void updateOverlayLayout();
    void updateHudDensity();
    void updateToastPlacement(bool aboveProgress);
    void updateTimeLabelWidths();
    void updateDanmakuInsets();
    void syncWindowControlIcons();
    void clearMediaSwitcherCache();
    void setMediaSwitcherError(const QString &message);
    void retryMediaSwitcherLoad();
    void applyMediaSwitcherMode();
    void updateMediaSwitcherButton();
    bool shouldShowDanmakuHudControls() const;
    bool useHudMediaSwitcher() const;
    QString formatMediaSwitcherPlaybackTitle(const MediaItem &item) const;
    bool findAdjacentPart(int direction, QString &mediaId, QString &title,
                          long long &startPositionTicks) const;
    QString mediaSequenceAnchorId() const;
    bool findNextResumeMediaFromCache(QString &mediaId,
                                      QString &title,
                                      long long &startPositionTicks,
                                      bool skipCurrentSeries) const;
    void populateRightSidebarFromCache();
    void showHudMediaSwitcher();
    void hideHudMediaSwitcher();
    void syncHudMediaSwitcherContent();
    bool findAdjacentMediaFromCache(int direction, QString &mediaId,
                                    QString &title,
                                    long long &startPositionTicks) const;
    
    
    void setupRightSidebar();
    
    
    QCoro::Task<void> showRightSidebar();
    QCoro::Task<void> ensureMediaSwitcherDataLoaded();
    QCoro::Task<void> loadMediaSwitcherData(quint64 loadGeneration,
                                          QSharedPointer<QPromise<void>> promise);
    QCoro::Task<void> autoPlayNextMediaIfEnabled();
    QCoro::Task<void> switchAdjacentMedia(int direction);
    QCoro::Task<void> switchFromMediaSwitcher(QString mediaId,
                                              QString title,
                                              long long startPositionTicks,
                                              bool automatic = false);
    
    void hideRightSidebar(bool immediate = false);
    void setEffectivePlaybackSpeed(double speed);
    void handlePointerActivity(const QPoint &globalPos);
    void setCursorHidden(bool hidden);
    bool areControlsFullyVisible() const;
    void setPlayerChromeVisible(bool visible);

    void stopTransientUiAnimations(bool immediate = false);
    void beginViewTeardown();

    QPushButton* createHudButton(const QString& iconPath, const QSize& size = QSize(24, 24));
    QString formatTime(double seconds, double totalSeconds) const;
    void capturePlaybackTracks();
    void applyPlaybackTracks(const QVariantList &tracks);
    void reloadCurrentStream(bool shouldPlay);
    MpvWidget::SourceKind playbackSourceKind() const;
    bool loadPlaybackStream(const QString &url, double startSeconds = 0.0, qint64 initialTicks = -1);
    QCoro::Task<void> retryMappedStream(QString originalUrl, double startSeconds);
    void resolveInitialTrackTargets();
    bool supportsVideoQuality() const;
    bool isCurrentPlayback(quint64 generation) const;
    void updateQualityButton();
    void applyVideoQuality(VideoQuality quality, const MediaSourceInfo &source, int audioIndex);
    QCoro::Task<MediaSourceInfo> negotiateVideoQuality(VideoQuality quality, int audioIndex);
    QCoro::Task<void> openInitialStream(QString url, QString session, long long startTicks);
    QCoro::Task<void> switchVideoQuality(VideoQuality quality, int audioIndex = -2);
    QCoro::Task<void> startPlaybackSession(QString negotiatedSession, long long ticks);
    void resumePlaybackAfterFinishedSeek();

    
    QString externalSubtitleConfigKey() const;
    QString readPersistedExternalSubtitle() const;
    void persistExternalSubtitle(const QString &absPath);
    void clearPersistedExternalSubtitle();
    void applyPersistedExternalSubtitleIfAny();
    QString openPlayerFileDialog(const QString &title, const QString &startDir,
                                 const QString &filter);
    
    int findSubtitleTrackIdByPath(const QString &absPath) const;
    
    void showToast(const QString& msg);
    void requestPlaybackMetrics();
    void discardPlaybackMetrics();
    void updateStatisticsDisplay(const QVariantMap &metrics);
    void setScaleIcon();
    void applyVideoScale(int mode);
    void syncFullscreenScale();
    void preparePlaybackWindow(bool newItem);
    QString formatDanmakuProviderLabel(QString provider) const;
    QString formatDanmakuSourceServiceLabel(QString provider,
                                            QString serverName) const;
    QString buildDanmakuMenuLabelText() const;
    QString buildDanmakuTooltipText() const;
    void closeActivePlayerDialog();
    void trackPlayerDialog(PlayerOverlayDialog *dialog);
    MpvInfoDialog *activeMpvInfoDialog() const;
    void updatePowerInhibition();
    QCoro::Task<void> requestIntroDBSegments();
    void checkAndSkipSegment(double position);

    void showPlayerMenu(ModernScrollPanel *panel, QPushButton *anchor);
    void closePlayerMenu();
    QPointer<ModernScrollPanel> m_activePopup;
    QPointer<QPushButton> m_menuAnchor;
    QPointer<PlayerOverlayDialog> m_activePlayerDialog;

    QCoro::Task<void> fetchPlaybackLogo(QString mediaId, QString logoTag);
    static QCoro::Task<void> resolveDanmakuPlaybackContext(
        QPointer<PlayerView> safeThis,
        QPointer<QEmbyCore> core,
        QString mediaId,
        QString fallbackTitle,
        MediaSourceInfo sourceInfo);

    MpvWidget *m_mpvWidget;
    NativeDanmakuOverlay *m_nativeDanmakuOverlay = nullptr;
    PlayerGlassBackdrop *m_glassBackdrop = nullptr;
    QColor m_glassTint;
    QColor m_glassBorder;

    
    QWidget *m_topHUD;
    QWidget *m_bottomHUD;
    QVBoxLayout *m_bottomControlsLayout = nullptr;
    QHBoxLayout *m_controlGroups = nullptr;
    QHBoxLayout *m_transportLayout = nullptr;
    QHBoxLayout *m_actionLayout = nullptr;
    QWidget *m_toastSlot = nullptr;
    QHBoxLayout *m_toastSlotLayout = nullptr;
    QList<QPushButton *> m_hudIconButtons;
    bool m_compactHud = false;
    bool m_toastAboveProgress = false;
    QSize m_lastSliderCheckViewport;
    int m_lastSliderBottomOffset = -1;
    int m_lastSliderHeight = -1;
    PlayerStatisticsOverlay *m_statisticsOverlay;
    LoadingOverlay *m_loadingOverlay; 

    
    QLabel *m_logoLabel;
    QGraphicsOpacityEffect *m_logoOpacity;

    
    QGraphicsOpacityEffect *m_speedOpacity;

    
    PlayerOsdLayer *m_osdLayer = nullptr;
    PlayerSeekIndicator *m_seekHoverIndicator = nullptr;
    PlayerPreviewController *m_previewController = nullptr;
    
    PlayerLongPressHandler *m_longPressHandler = nullptr;

    
    QWidget *m_rightSidebar;
    QWidget *m_rightTrigger;
    QPropertyAnimation *m_rightSidebarAnim;
    
    
    QLabel *m_sidebarTitleLabel;
    class QListWidget *m_resumeList;

    QPushButton *m_backBtn;
    QLabel *m_titleLabel;
    RecognitionStatusLabel *m_recognitionStatus = nullptr;
    QPushButton *m_minBtn;
    QPushButton *m_maxBtn;
    QPointer<QWidget> m_observedPlayerWindow;
    QPushButton *m_closeBtn;
    QLabel *m_networkSpeedLabel;

    
    QLabel *m_currentTimeLabel;
    DanmakuProgressSlider *m_progressSlider = nullptr;
    QLabel *m_totalTimeLabel;

    
    QPushButton *m_prevMediaBtn;
    QPushButton *m_playPauseBtn;
    QPushButton *m_rewindBtn;
    QPushButton *m_forwardBtn;
    QPushButton *m_nextMediaBtn;
    
    
    QPushButton *m_volumeBtn;
    ModernSlider *m_volumeSlider;

    ElidedLabel *m_toastLabel = nullptr;
    QTimer *m_toastTimer;

    QPushButton *m_speedBtn = nullptr;
    QPushButton *m_qualityBtn = nullptr;
    QPushButton *m_mediaSwitchBtn = nullptr;
    QPushButton *m_audioBtn = nullptr;
    QPushButton *m_subtitleBtn = nullptr;
    QPushButton *m_danmakuBtn = nullptr;
    QPushButton *m_settingsBtn = nullptr;
    QPushButton *m_scaleBtn = nullptr;      
    QPushButton *m_fullscreenBtn = nullptr; 
    PlayerMediaSwitcherPanel *m_mediaSwitchDrawer = nullptr;
    QScrollArea *m_mediaSwitchScroll = nullptr;
    int m_bottomHudBaseHeight = 110;

    PlayerDanmakuController *m_danmakuController = nullptr;
    QList<QPointer<QEmbyPluginPlayback::Session>> m_playbackPlugins;
    struct PlaybackHudToggle {
        QPointer<QEmbyPluginPlayback::Session> session;
        const QEmbyPluginPlaybackHud::Provider *provider;
        const QEmbyPluginPlaybackHud::Options *options;
        const QEmbyPluginPlaybackHud::QuickToggle *quickToggle;
        const QEmbyPluginPlaybackHud::Reveal *reveal;
        bool applied = false;
        std::optional<bool> pendingTransition;
        QString unavailableReason;
    };
    QHash<QString, PlaybackHudToggle> m_playbackHudToggles;
    bool m_playbackPluginAnimation = false;
    PlayerEffectTransition *m_playbackEffectTransition = nullptr;
    PlayerEffectTransition::HudButton m_pendingEffectButton;
    bool m_playbackEffectEnabled = false;
    QString m_revealId;
    double m_revealCoverage = 0;
    void finishPlaybackReveal();
    void cancelPlaybackEffect();
    void addPlaybackQuickToggles(QHBoxLayout *layout);
    void setPlaybackPluginAnimation(bool animation);
    void showPlaybackPluginOptions(const QString &id, bool settings);
    QCoro::Task<void> resolvePlaybackPluginSeriesAnimation(QString seriesId);
    QPointer<QEmbyPluginPlayback::Session> m_aiSubtitles;

    QGraphicsOpacityEffect *m_topOpacity;
    QGraphicsOpacityEffect *m_bottomOpacity;
    QParallelAnimationGroup *m_fadeGroup;
    QTimer *m_hideTimer; 
    QTimer *m_reportTimer;
    QTimer *m_mousePollTimer;
    
    
    QTimer *m_bufferTimer;

    QString m_currentMediaId;
    QString m_currentMediaSourceId; 
    QString m_currentPlaySessionId; 
    MediaItem m_currentMediaItem;
    MediaSourceInfo m_currentMediaSourceInfo;
    MediaSourceInfo m_transcodeSource;
    VideoQuality m_videoQuality;
    bool m_qualityChanging = false;
    quint64 m_cardIntent = 0;
    QElapsedTimer m_cardElapsed;
    bool m_waitingForInitialStream = false;
    QHash<QUrl, int> m_externalSubtitleIndices;
    
    
    QString m_originalStreamUrl; 
    QVariant m_currentSourceInfoVar; 

    bool m_isPlaying;
    bool m_openingStream = false;
    bool m_isBuffering = false;
    bool m_isSeeking = false;   
    bool m_playerChromeVisible = true;
    
    double m_currentPosition;
    double m_totalDuration = 0.0; 
    double m_pendingSeekSeconds = 0.0;
    bool m_reloadPending = false;
    MpvWidget::SeekAccuracy m_reloadSeekAccuracy = MpvWidget::SeekAccuracy::Exact;
    bool m_mappingFailed = false;
    qint64 m_deferredMappedStartTicks = -1;
    bool m_reloadShouldPlay = false;
    double m_osdSeekPreviewPosition = -1.0;
    
    double m_currentSpeed = 1.0;
    int m_videoScaleMode = 1;
    
    
    double m_currentVolume = 100.0;
    bool m_isMuted = false;

    bool m_showNetworkSpeed = true; 
    bool m_useRelayNetworkSpeed = false;
    bool m_showStatisticsOverlay = false; 
    bool m_fileLoaded = false;
    quint64 m_metricsScope = 0;
    qsizetype m_metricsPending = 0;
    QVariantMap m_playbackMetrics;
    qint64 m_effectiveNetworkSpeed = 0;
    bool m_hasSetVideoSize = false;
    QSize m_pendingVideoSize;
    WindowUtils::Placement m_pendingPlacement;
    bool m_hasReportedStop = false; 
    bool m_isPlaybackFinished = false;
    bool m_autoPlayAdvanceInProgress = false;
    bool m_danmakuPrefetchAttempted = false;
    bool m_isViewTearingDown = false;
    bool m_powerInhibitionHeld = false;
    bool m_isRightSidebarVisible = false; 
    
    
    QString m_switcherPendingItemId;
    
    
    bool m_isSeriesMode = false;
    bool m_isLiveTv = false;
    QString m_playbackProfileId;
    QString m_playbackUserId;
    QString m_seriesId;
    QString m_seriesName;

    
    IntroDBService::EpisodeSegments m_episodeSegments;
    bool m_introSkipped = false;
    bool m_outroSkipped = false;
    bool m_segmentsRequested = false;

    
    QString m_switcherCacheMediaId;
    bool m_switcherCacheReady = false;
    bool m_switcherHudPrepared = false;
    QFuture<void> m_switcherLoadFuture;
    QSharedPointer<QPromise<void>> m_switcherLoadPromise;
    quint64 m_switcherLoadGeneration = 0;
    QString m_switcherLoadError;
    quint64 m_playbackGeneration = 0;
    quint64 m_switcherRequestGeneration = 0;
    QList<MediaItem> m_playbackParts;
    QString m_partsOwnerId; 
    QString m_partsServerId;
    QString m_partsUserId;
    QList<MediaItem> m_switcherResumeItems;
    QList<MediaItem> m_switcherSeriesSeasons;
    QHash<QString, QList<MediaItem>> m_switcherSeasonEpisodes;

    QString m_fullTitle;
    
    WindowUtils::WindowPreferences m_windowPrefs;
    WindowUtils::VideoResize m_videoResize{this};
    bool m_fullscreenScaleActive = false;
    QPoint m_dragPos;
    QPoint m_lastMousePos; 
    bool m_didDrag = false; 
    QTimer *m_singleClickTimer = nullptr; 

    
    int m_targetAudioStreamIndex = -2;
    int m_targetSubStreamIndex = -2;
};

#endif 
