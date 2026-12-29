#ifndef MPVCONTROLLER_H
#define MPVCONTROLLER_H

#include <QObject>
#include <QVariant>
#include <QString>
#include <QAtomicInt>
#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QPair>
#include <QSet>
#include <QTimer>
#include <mpv/client.h>

class MpvController : public QObject {
    Q_OBJECT
public:
    explicit MpvController(QObject *parent = nullptr);
    ~MpvController() override;

    mpv_handle *mpv() const { return m_mpv; }
    qint64 currentEntryId() const { return m_currentEntryId; }

    
    bool init();

    
    void forceCleanup();

    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    static void warmupOnce();

    int observeProperty(const QString &property, mpv_format format, uint64_t id = 0);
    int setProperty(const QString &property, const QVariant &value);
    QVariant getProperty(const QString &property);
    bool supportsOption(const QString &option) const;
    bool isOptionLockedByMpvConf(const QString &property);
    QVariant subtitleOptionBeforeDanmaku(const QString &option);
    void enterDanmakuPrimarySubtitleProtection();
    void leaveDanmakuPrimarySubtitleProtection();
    quint64 reserveRequestId();
    
    
    void requestProperty(const QString &property, quint64 scope = 0);
    void discardPropertyRequests(quint64 scope);
    int command(const QVariant &params, QVariant *resultOut);
    QVariant command(const QVariant &params);
    quint64 commandAsync(const QVariantList &params);
    void requestVideoSnapshot();
    void cancelVideoSnapshot();

signals:
    
    void propertyChanged(const QString &property, const QVariant &value);
    void propertyRead(const QString &property, const QVariant &value);
    void scopedPropertyRead(quint64 scope, const QString &property, const QVariant &value);
    void observedPropertyChanged(quint64 observerId, const QString &property, const QVariant &value);

    
    void positionChanged(double position);
    void durationChanged(double duration);
    void playbackStateChanged(bool isPaused);
    void playbackStarting();
    void playbackSeeked();
    void playbackRestarted();
    void cachePauseChanged(bool paused);
    void commandCompleted(quint64 id, int error);
    void videoSnapshotReady(const QImage &image);
    void playbackStopped();
    void videoOutputChanged();
    void fileLoaded();
    void fileTracksReady(const QVariantList &tracks);
    void endOfFile(const QString &reason, qint64 failedOpeningId);
    void errorOccurred(const QString &errorMsg);

public slots:
    void eventHandler();

private:
    static void onMpvEvents(void *ctx);
    void captureMpvConfOptions();
    void requestPlaybackDiagnostics();
    void deliverPropertyRead(quint64 scope, const QString &property, const QVariant &value);
    QImage decodeVideoSnapshot(const mpv_node &result) const;

    
    void setNode(mpv_node *dst, const QVariant &src);
    void freeNode(mpv_node *dst);
    QVariant nodeToVariant(const mpv_node *node);
    mpv_node_list *createList(mpv_node *dst, bool is_map, int num);

    mpv_handle *m_mpv;
    quint64 m_propertyRequestSerial = 0;
    const quint64 m_initialTracksScope;
    using PropertyRequest = QPair<quint64, QString>;
    QHash<quint64, PropertyRequest> m_propertyRequests;
    QHash<PropertyRequest, quint64> m_latestPropertyRequests;
    QTimer m_playbackDiagnosticsTimer;
    QElapsedTimer m_bufferingTimer;
    quint64 m_playbackDiagnosticsRequest = 0;
    quint64 m_videoSnapshotRequest = 0;
    bool m_discardPlaybackDiagnosticsReply = false;
    bool m_fileOpened = false;
    qint64 m_currentEntryId = 0;
    QSet<QString> m_supportedOptions;
    QSet<QString> m_mpvConfLockedOptions;
    bool m_useMpvConf = false;
    QHash<QString, QVariant> m_danmakuPrimarySubtitleBackup;

    
    
    static QAtomicInt s_warmedUp;
};

#endif 
