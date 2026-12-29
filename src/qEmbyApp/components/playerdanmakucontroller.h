#ifndef PLAYERDANMAKUCONTROLLER_H
#define PLAYERDANMAKUCONTROLLER_H

#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantMap>

#include <models/danmaku/danmakumodels.h>
#include <models/media/playerlaunchcontext.h>
#include <qcorotask.h>

class QEmbyCore;
class MpvWidget;
class NativeDanmakuOverlay;

class PlayerDanmakuController : public QObject
{
    Q_OBJECT
public:
    explicit PlayerDanmakuController(QEmbyCore *core,
                                     MpvWidget *mpvWidget,
                                     NativeDanmakuOverlay *nativeDanmakuOverlay,
                                     QObject *parent = nullptr);

    void setPlaybackContext(const PlayerLaunchContext &context, bool fileLoaded = false);
    void clearPlaybackContext();
    void prepareForMediaReload();

    bool isDanmakuEnabled() const;
    bool isDanmakuVisible() const;
    bool hasDanmakuTrack() const;
    bool hasPreparedDanmaku() const;
    bool isLoading() const;
    bool hasPlaybackContext() const;
    QString sourceTitle() const;
    QString sourceProvider() const;
    QString sourceServerId() const;
    QString sourceServerName() const;
    int commentCount() const;
    DanmakuMediaContext mediaContext() const;
    QString activeTargetId() const;
    QString activeEndpointId() const;

    QList<QVariantMap> contentSubtitleTracks() const;
    void selectSubtitleTrack(const QVariant &data);

    void setDanmakuEnabled(bool enabled);
    void setDanmakuVisible(bool visible);
    void applyRenderSettings();
    void reload(const QString &manualKeyword = QString());
    void loadFromCandidate(DanmakuMatchCandidate candidate,
                           bool saveAsManualMatch = true);
    void loadLocalFile(QString filePath);
    void prefetchNextEpisode(QString mediaId);

signals:
    void commentPayloadChanged(const QList<DanmakuComment> &comments);
    void stateChanged();
    void toastRequested(const QString &message);

private:
    QCoro::Task<void> prefetchTask(QString mediaId, quint64 requestId);
    QCoro::Task<void> composeTrackTask(quint64 requestId, quint64 revision);
    void setCommentPayload(QList<DanmakuComment> comments);
    void launchTask(QCoro::Task<void> &&task);
    DanmakuMediaContext buildMediaContext(const PlayerLaunchContext &context) const;
    bool isDanmakuTrackMap(const QVariantMap &trackMap) const;
    void onTrackListChanged();
    void syncSubtitleSelectionFromTrackList();
    void attachDanmakuTrack();
    void refreshDanmakuTrackId(int remainingRetries = 5);
    void removeDanmakuTrack();
    bool prefersNativeRenderer() const;
    bool shouldUseNativeRenderer() const;
    void syncNativeDanmaku();
    void updateDanmakuPresentation();
    void applyTrackSelection();
    void applySubtitleStyleSettings();
    bool subtitleStyleMatchesNotification() const;
    void applyDanmakuMotionStabilityProfile();
    void clearDanmakuMotionStabilityProfile();

    QCoro::Task<void> loadDanmakuTask(
        quint64 requestId, QString manualKeyword = {},
        DanmakuMatchCandidate candidate = {}, bool saveAsManualMatch = false);

    QPointer<QEmbyCore> m_core;
    QPointer<MpvWidget> m_mpvWidget;
    QPointer<NativeDanmakuOverlay> m_nativeDanmakuOverlay;
    QVariant m_trackListNotification;
    QVariant m_pendingTrackList;
    QTimer m_trackListDebounce;
    PlayerLaunchContext m_launchContext;
    DanmakuMediaContext m_mediaContext;
    DanmakuMatchCandidate m_activeCandidate;
    QString m_assFilePath;
    QString m_sourceTitle;
    QString m_sourceProvider;
    QString m_sourceServerId;
    QString m_sourceServerName;
    QString m_activeTargetId;
    QString m_activeEndpointId;
    QList<DanmakuComment> m_commentPayload;
    int m_commentCount = 0;
    int m_danmakuTrackId = -1;
    int m_selectedSubtitleTrackId = -1;
    int m_styledSubtitleTrackId = -1;
    bool m_styledSubtitleIsAss = false;
    bool m_fileLoaded = false;
    bool m_visible = true;
    bool m_loading = false;
    bool m_motionStabilityProfileApplied = false;
    QVariantMap m_optionsBeforeMotionProfile;
    bool m_nativePayloadDirty = false;
    bool m_assRenderSettingsDirty = false;
    bool m_composingTrack = false;
    bool m_composeFailed = false;
    quint64 m_renderRevision = 0;
    bool m_assDanmakuUnavailable = false;
    quint64 m_requestSerial = 0;
};

#endif 
