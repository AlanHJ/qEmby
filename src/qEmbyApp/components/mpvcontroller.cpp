#include "mpvcontroller.h"
#include "../managers/logmanager.h"
#include "../managers/pluginhost.h"
#include "../utils/subtitleoptionutils.h"
#include "../utils/subtitlestyleutils.h"
#include "../utils/playerpreferenceutils.h"
#include <QByteArrayView>
#include <QDebug>
#include <QMetaType>
#include <QElapsedTimer>
#include <QCoreApplication>
#include <QFutureWatcher>
#include <QThread>
#include <QPromise>
#include <QtConcurrentRun>
#ifdef Q_OS_WIN
#include "../utils/mpvshaderwarmup.h"
#endif
#include <clocale>
#include <config/configstore.h>
#include <config/config_keys.h>
#ifdef Q_OS_WIN
#include <QDir>
#include <QStandardPaths>
#include <windows.h>
#endif


QAtomicInt MpvController::s_warmedUp(0);


struct node_autofree {
    mpv_node *ptr;
    explicit node_autofree(mpv_node *a_ptr) : ptr(a_ptr) {}
    ~node_autofree() { mpv_free_node_contents(ptr); }
};

MpvController::MpvController(QObject *parent)
    : QObject(parent), m_mpv(nullptr), m_initialTracksScope(reserveRequestId()) {
    m_playbackDiagnosticsTimer.setInterval(10000);
    connect(&m_playbackDiagnosticsTimer, &QTimer::timeout,
            this, &MpvController::requestPlaybackDiagnostics);
}

MpvController::~MpvController() {
    forceCleanup();
}

void MpvController::forceCleanup() {
    cancelVideoSnapshot();
    m_playbackDiagnosticsTimer.stop();
    m_playbackDiagnosticsRequest = 0;
    m_bufferingTimer.invalidate();
    m_propertyRequests.clear();
    m_latestPropertyRequests.clear();
    m_supportedOptions.clear();
    m_mpvConfLockedOptions.clear();
    m_useMpvConf = false;
    m_danmakuPrimarySubtitleBackup.clear();
    if (m_mpv) {
        
        this->blockSignals(true);

        mpv_command_string(m_mpv, "stop");
        
        mpv_set_wakeup_callback(m_mpv, nullptr, nullptr);
        
        mpv_terminate_destroy(m_mpv);
        m_mpv = nullptr;
    }
}

void MpvController::warmupOnce() {
    auto *app = QCoreApplication::instance();
    if (QThread::currentThread() != app->thread()) {
        QMetaObject::invokeMethod(app, &MpvController::warmupOnce, Qt::QueuedConnection);
        return;
    }
    
    
    if (!s_warmedUp.testAndSetOrdered(0, 1)) {
        qDebug() << "[MpvController::warmupOnce] already warmed up, skip";
        return;
    }

    qDebug() << "[MpvController::warmupOnce] dispatch mpv warmup to worker thread"
             << "(preload libmpv DLLs + FFmpeg codec tables to avoid first-play UI freeze)";

    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    auto *watcher = new QFutureWatcher<void>(app);
#ifdef Q_OS_WIN
    const bool localSession = !GetSystemMetrics(SM_REMOTESESSION);
    const bool d3d11 = PlayerPreferenceUtils::usesD3D11Renderer();
    
    auto *surface = localSession && !d3d11 && !ConfigStore::instance()->get<bool>(ConfigKeys::PlayerUseMpvConf, false)
        ? MpvShaderWarmup::createOpenGLSurface(watcher) : nullptr;
#endif
    auto work = QtConcurrent::run([=](QPromise<void> &task) {
        if (task.isCanceled()) return;
        QElapsedTimer timer;
        timer.start();
        MpvController warmup;
        const bool ok = warmup.init();
        qDebug() << "[MpvController::warmupOnce] mpv_initialize completed"
                 << "| ok=" << ok << "| elapsed=" << timer.elapsed() << "ms";


        if (task.isCanceled()) return;
        timer.restart();
        const auto pluginIds = PluginHost::installedPluginIds();
        qDebug() << "[MpvController::warmupOnce] Plugin discovery | count:" << pluginIds.size()
                 << "| elapsedMs:" << timer.elapsed();
#ifdef Q_OS_WIN
        if (ok && !task.isCanceled() && !warmup.m_useMpvConf && localSession && (d3d11 || surface) &&
            warmup.getProperty(QStringLiteral("options/gpu-shader-cache")).toBool() &&
            !warmup.getProperty(QStringLiteral("options/gpu-shader-cache-dir")).toString().isEmpty()) {
            MpvShaderWarmup::renderStartupFrame(warmup, task, surface);
        }
#endif
    });
    QObject::connect(app, &QCoreApplication::aboutToQuit, watcher, [watcher] {
        watcher->cancel();
        watcher->waitForFinished();
    });
    QObject::connect(watcher, &QFutureWatcher<void>::finished, watcher, &QObject::deleteLater);
    watcher->setFuture(work);
}

bool MpvController::init() {
    
    std::setlocale(LC_NUMERIC, "C");

    m_mpv = mpv_create();
    if (!m_mpv) {
        emit errorOccurred(tr("Failed to create MPV instance."));
        return false;
    }

    
    
    
    
    mpv_set_option_string(m_mpv, "osc", "no");
    
    mpv_set_option_string(m_mpv, "load-scripts", "no");
    
    mpv_set_option_string(m_mpv, "config", "no");

    
    
    mpv_set_option_string(m_mpv, "vo", "libmpv");
    
    mpv_set_option_string(m_mpv, "keep-open", "yes");
    
    
    
    
    mpv_set_option_string(m_mpv, "blend-subtitles", "video");
    mpv_set_option_string(m_mpv, "sub-gray", "yes");
    mpv_set_option_string(m_mpv, "sub-blur", "0");
    mpv_set_option_string(m_mpv, "sub-gauss", "0");
    
    
    mpv_set_option_string(m_mpv, "sub-hinting", "none");
    mpv_set_option_string(m_mpv, "sub-ass-hinting", "none");
    mpv_request_log_messages(m_mpv, "info");

    const auto setVideoOption = [this](const char *option, const char *value) {
        const int result = mpv_set_option_string(m_mpv, option, value);
        if (result < 0) {
            qWarning() << "[MpvController] Video option rejected | option:" << option
                       << "| error:" << mpv_error_string(result);
        }
        return result;
    };
    QString vsyncMode = ConfigStore::instance()->get<QString>(
        ConfigKeys::PlayerVideoSync, "display-resample");
    QString hwdec = PlayerPreferenceUtils::hardwareDecodingOption();

#ifdef Q_OS_WIN
    if (PlayerPreferenceUtils::usesD3D11Renderer()) {
        setVideoOption("gpu-api", "d3d11");
        setVideoOption("video-timing-offset", "0");
        if (vsyncMode.startsWith(QLatin1String("display-"))) {
            qInfo() << "[MpvController] Using audio timing for nonblocking D3D11 presentation"
                    << "| configured" << vsyncMode;
            vsyncMode = QStringLiteral("audio");
        }
    } else {
        setVideoOption("gpu-api", "opengl");
        setVideoOption("opengl-es", "no");
    }
    if (GetSystemMetrics(SM_REMOTESESSION) != 0) {
        
        
        hwdec = "no";
        vsyncMode = "audio";
        setVideoOption("profile", "sw-fast");
        setVideoOption("gpu-dumb-mode", "yes");
        if (!PlayerPreferenceUtils::usesD3D11Renderer()) setVideoOption("opengl-pbo", "no");
        setVideoOption("dither-depth", "no");
        qInfo() << "[MpvController] Using software decoding and audio sync for remote desktop";
    }
#endif
    setVideoOption("hwdec", hwdec.toUtf8().constData());
    setVideoOption("video-sync", vsyncMode.toUtf8().constData());
    setVideoOption("interpolation", vsyncMode == "display-resample" ? "yes" : "no");
    qInfo() << "[MpvController] Video options" << "| hwdec" << hwdec << "| video-sync" << vsyncMode;

    
    
    
    const QString audioRules =
        ConfigStore::instance()->get<QString>(ConfigKeys::PlayerAudioLang, "auto");
    const QStringList audioLangCodes =
        PlayerPreferenceUtils::mpvLanguageCodesForRules(audioRules);
    if (!audioLangCodes.isEmpty()) {
        const QByteArray alangValue = audioLangCodes.join(',').toUtf8();
        mpv_set_option_string(m_mpv, "alang", alangValue.constData());
        qDebug() << "[MpvController] Applied audio language rules to MPV"
                 << "| rules=" << audioRules << "| alang=" << alangValue;
    }

    const QString subtitleRules =
        ConfigStore::instance()->get<QString>(ConfigKeys::PlayerSubLang, "auto");
    if (PlayerPreferenceUtils::isSubtitleDisabled(subtitleRules)) {
        mpv_set_option_string(m_mpv, "sid", "no");
        qDebug() << "[MpvController] Subtitle rules disable subtitles"
                 << "| rules=" << subtitleRules;
    } else {
        const QStringList subtitleLangCodes =
            PlayerPreferenceUtils::mpvLanguageCodesForRules(subtitleRules);
        if (!subtitleLangCodes.isEmpty()) {
            const QByteArray slangValue = subtitleLangCodes.join(',').toUtf8();
            mpv_set_option_string(m_mpv, "slang", slangValue.constData());
            qDebug() << "[MpvController] Applied subtitle language rules to MPV"
                     << "| rules=" << subtitleRules << "| slang=" << slangValue;
        }
    }

    
    
    
    bool volNormal = ConfigStore::instance()->get<bool>(ConfigKeys::PlayerVolNormal, false);
    if (volNormal) {
        mpv_set_option_string(m_mpv, "af", "dynaudnorm=g=5:f=250:r=0.9:p=0.5");
    }

    
    
    const bool fastSeek = ConfigStore::instance()->get<bool>(ConfigKeys::PlayerFastSeek, true);
    setVideoOption("hr-seek", fastSeek ? "no" : "absolute");



    
    m_useMpvConf = ConfigStore::instance()->get<bool>(ConfigKeys::PlayerUseMpvConf, false);
    if (m_useMpvConf) {
        const QString mpvConfDir = SubtitleOptionUtils::mpvConfigDirPath();
        mpv_set_option_string(m_mpv, "config-dir", mpvConfDir.toUtf8().constData());
        mpv_set_option_string(m_mpv, "config", "yes");
        mpv_request_log_messages(m_mpv, "v");
    }
#ifdef Q_OS_WIN
    
    if (!m_useMpvConf) {
        const bool d3d11 = PlayerPreferenceUtils::usesD3D11Renderer();
        const char *backend = d3d11 ? "D3D11" : "OpenGL";
        const QString root = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
        const QDir cache(QDir(root).filePath(d3d11 ? QStringLiteral("mpv-shaders")
                                                   : QStringLiteral("mpv-shaders/opengl")));
        if (!root.isEmpty() && QDir().mkpath(cache.absolutePath())) {
            if (setVideoOption("gpu-shader-cache-dir", cache.absolutePath().toUtf8().constData()) >= 0 &&
                setVideoOption("gpu-shader-cache", "yes") >= 0) {
                qInfo() << "[MpvController] Shader disk cache configured | backend:" << backend << "| existing files:"
                        << !cache.isEmpty(QDir::Files);
            }
        } else {
            qWarning() << "[MpvController] Cannot create shader cache directory | backend:" << backend;
        }
    }
#endif

    if (mpv_initialize(m_mpv) < 0) {
        emit errorOccurred(tr("Failed to initialize MPV context."));
        return false;
    }

    for (const auto &option : getProperty(QStringLiteral("options")).toList()) {
        m_supportedOptions.insert(option.toString());
    }
    if (m_useMpvConf) {
        captureMpvConfOptions();
        mpv_request_log_messages(m_mpv, "info");
    }

    qInfo() << "[MpvController] Seek mode | fastSeek:" << fastSeek
            << "| hr-seek:" << getProperty(QStringLiteral("hr-seek")).toString()
            << "| locked:" << isOptionLockedByMpvConf(QStringLiteral("hr-seek"));
    SubtitleStyleUtils::applyToController(this);

    mpv_set_wakeup_callback(m_mpv, MpvController::onMpvEvents, this);

    
    observeProperty("time-pos", MPV_FORMAT_DOUBLE);
    observeProperty("duration", MPV_FORMAT_DOUBLE);
    observeProperty("pause", MPV_FORMAT_FLAG);
    observeProperty("eof-reached", MPV_FORMAT_FLAG);
    
    observeProperty("cache-speed", MPV_FORMAT_INT64);
    observeProperty("volume", MPV_FORMAT_DOUBLE);
    observeProperty("mute", MPV_FORMAT_FLAG);
    observeProperty("speed", MPV_FORMAT_DOUBLE);
    observeProperty("track-list", MPV_FORMAT_NODE);
    observeProperty("aid", MPV_FORMAT_NODE);
    observeProperty("sid", MPV_FORMAT_NODE);
    observeProperty("secondary-sid", MPV_FORMAT_NODE);
    
    
    observeProperty("paused-for-cache", MPV_FORMAT_FLAG);
    observeProperty("seeking", MPV_FORMAT_FLAG);
    
    return true;
}

void MpvController::onMpvEvents(void *ctx) {
    
    auto *self = static_cast<MpvController *>(ctx);
    QMetaObject::invokeMethod(self, "eventHandler", Qt::QueuedConnection);
}

void MpvController::eventHandler() {
    if (!m_mpv) return;

    while (true) {
        mpv_event *event = mpv_wait_event(m_mpv, 0);
        if (event->event_id == MPV_EVENT_NONE) break;

        const mpv_event_id eventId = event->event_id;
        QElapsedTimer dispatchTime;
        dispatchTime.start();

        switch (event->event_id) {
        case MPV_EVENT_SEEK:
            emit playbackSeeked();
            break;
        case MPV_EVENT_PLAYBACK_RESTART:
            requestPlaybackDiagnostics();
            emit playbackRestarted();
            break;
        case MPV_EVENT_COMMAND_REPLY: {
            if (m_videoSnapshotRequest != 0 && event->reply_userdata == m_videoSnapshotRequest) {
                m_videoSnapshotRequest = 0;
                const auto *reply = static_cast<const mpv_event_command *>(event->data);
                const auto image = event->error >= 0 && reply ? decodeVideoSnapshot(reply->result) : QImage();
                qDebug() << "[MpvController] Video snapshot" << "| result:" << event->error
                         << "| sample:" << image.size();
                if (!image.isNull()) emit videoSnapshotReady(image);
            } else if (event->reply_userdata == m_playbackDiagnosticsRequest &&
                m_playbackDiagnosticsRequest != 0) {
                m_playbackDiagnosticsRequest = 0;
                const auto *reply = static_cast<const mpv_event_command *>(event->data);
                if (!m_discardPlaybackDiagnosticsReply && LogManager::instance()->isEnabled() &&
                    event->error >= 0 && reply && reply->result.format == MPV_FORMAT_STRING &&
                    reply->result.u.string) {
                    qInfo().noquote() << "[MpvController][Playback] Sample |"
                                      << QString::fromUtf8(reply->result.u.string);
                }
            } else {
                emit commandCompleted(event->reply_userdata, event->error);
            }
            break;
        }
        case MPV_EVENT_START_FILE:
            m_currentEntryId = event->data
                ? static_cast<const mpv_event_start_file *>(event->data)->playlist_entry_id : 0;
            m_fileOpened = false;
            cancelVideoSnapshot();
            leaveDanmakuPrimarySubtitleProtection();
            m_propertyRequests.clear();
            m_latestPropertyRequests.clear();
            emit playbackStarting();
            break;
        case MPV_EVENT_VIDEO_RECONFIG:
            emit videoOutputChanged();
            break;
        case MPV_EVENT_FILE_LOADED:
            m_fileOpened = true;
            m_playbackDiagnosticsTimer.start();
            emit fileLoaded();
            requestProperty(QStringLiteral("track-list"), m_initialTracksScope);
            break;
        case MPV_EVENT_END_FILE: {
            m_playbackDiagnosticsTimer.stop();
            m_discardPlaybackDiagnosticsReply = true;
            const auto *prop = static_cast<const mpv_event_end_file *>(event->data);
            if (LogManager::instance()->isEnabled() && prop) {
                qInfo() << "[MpvController][Playback] End"
                        << "| reason:" << static_cast<int>(prop->reason)
                        << "| error:" << mpv_error_string(prop->error)
                        << "| activeBufferMs:"
                        << (m_bufferingTimer.isValid() ? m_bufferingTimer.elapsed() : 0);
            }
            m_bufferingTimer.invalidate();
            m_propertyRequests.clear();
            m_latestPropertyRequests.clear();
            
            emit playbackStopped();
            if (prop && prop->reason == MPV_END_FILE_REASON_EOF) {
                emit endOfFile("eof", 0);
            } else if (prop && prop->reason == MPV_END_FILE_REASON_ERROR) {
                emit endOfFile("error", m_fileOpened ? 0 : prop->playlist_entry_id);
            }
            break;
        }
        case MPV_EVENT_GET_PROPERTY_REPLY: {
            const auto request = m_propertyRequests.take(event->reply_userdata);
            if (m_latestPropertyRequests.value(request) != event->reply_userdata ||
                event->reply_userdata == 0) {
                break;
            }
            m_latestPropertyRequests.remove(request);
            const auto *prop = static_cast<mpv_event_property *>(event->data);
            QVariant value;
            if (event->error >= 0 && prop && prop->data && prop->format == MPV_FORMAT_NODE) {
                value = nodeToVariant(static_cast<mpv_node *>(prop->data));
            }
            deliverPropertyRead(request.first, request.second, value);
            break;
        }
        case MPV_EVENT_PROPERTY_CHANGE: {
            auto *prop = static_cast<mpv_event_property *>(event->data);
            
            
            if (!prop) break;
            const QString propName = QString::fromUtf8(prop->name);
            if (!prop->data || prop->format == MPV_FORMAT_NONE) {
                if (event->reply_userdata != 0)
                    emit observedPropertyChanged(event->reply_userdata, propName, {});
                else if (propName == "sub-text" || propName == "secondary-sub-text")
                    emit propertyChanged(propName, {});
                break;
            }

            if (event->reply_userdata != 0) {
                
                if (prop->format == MPV_FORMAT_STRING) {
                    const auto text = *static_cast<char **>(prop->data);
                    emit observedPropertyChanged(event->reply_userdata, propName,
                                                 text ? QString::fromUtf8(text) : QString());
                }
                break;
            }

            QVariant data;

            if (prop->format == MPV_FORMAT_DOUBLE) {
                data = *static_cast<double *>(prop->data);
                if (propName == "time-pos") emit positionChanged(data.toDouble());
                else if (propName == "duration") emit durationChanged(data.toDouble());
            } else if (prop->format == MPV_FORMAT_FLAG) {
                data = *static_cast<const int *>(prop->data) != 0;
                if (propName == "pause") emit playbackStateChanged(data.toBool());
                if (propName == QLatin1String("paused-for-cache") &&
                    m_playbackDiagnosticsTimer.isActive() &&
                    data.toBool() != m_bufferingTimer.isValid()) {
                    const bool buffering = data.toBool();
                    const qint64 elapsed = buffering ? 0 : m_bufferingTimer.elapsed();
                    if (buffering) {
                        m_bufferingTimer.start();
                    } else {
                        m_bufferingTimer.invalidate();
                    }
                    emit cachePauseChanged(buffering);
                    if (LogManager::instance()->isEnabled()) {
                        qInfo() << "[MpvController][Playback] Cache pause"
                                << "| active:" << buffering << "| elapsedMs:" << elapsed;
                        requestPlaybackDiagnostics();
                    }
                }
            } else if (prop->format == MPV_FORMAT_NODE) {
                data = nodeToVariant(static_cast<mpv_node *>(prop->data));
            } else if (prop->format == MPV_FORMAT_STRING) {
                char *str = *static_cast<char **>(prop->data);
                data = str ? QString::fromUtf8(str) : QString();
            } else if (prop->format == MPV_FORMAT_INT64) {
                data = static_cast<qlonglong>(*static_cast<int64_t *>(prop->data));
            }

            emit propertyChanged(propName, data);
            break;
        }
        case MPV_EVENT_LOG_MESSAGE: {
            auto *msg = static_cast<mpv_event_log_message *>(event->data);
            if (msg) {
                
                
                const auto line = QString::fromUtf8(msg->text).trimmed();
                if (line.contains(QLatin1String("://")) || line.contains(QLatin1Char('?')) ||
                    line.contains(QLatin1String("api_key"), Qt::CaseInsensitive) ||
                    line.contains(QLatin1String("token"), Qt::CaseInsensitive) ||
                    line.contains(QLatin1String("cookie"), Qt::CaseInsensitive) ||
                    line.contains(QLatin1String("authorization"), Qt::CaseInsensitive))
                    break;
                qDebug().noquote() << QString("[MPV %1] %2").arg(msg->prefix, line);
            }
            break;
        }
        default:
            break;
        }
        const qreal dispatchMs = dispatchTime.nsecsElapsed() / 1000000.0;
        if (dispatchMs >= 25.0) {
            
            
            qDebug() << "[MpvController][Timing] Slow event dispatch | event:"
                     << mpv_event_name(eventId) << "| elapsedMs:" << dispatchMs;
        }
    }
}

void MpvController::requestPlaybackDiagnostics() {
    if (!m_playbackDiagnosticsTimer.isActive() || m_playbackDiagnosticsRequest ||
        !LogManager::instance()->isEnabled()) {
        return;
    }

    
    
    m_discardPlaybackDiagnosticsReply = false;
    m_playbackDiagnosticsRequest = commandAsync({
        QStringLiteral("expand-text"),
        QStringLiteral("positionSec=${=time-pos:n/a} cachePause=${paused-for-cache:n/a}"
                       " bufferSec=${=demuxer-cache-duration:n/a}"
                       " inputBytesPerSec=${=cache-speed:n/a}"
                       " cacheIdle=${demuxer-cache-idle:n/a} seeking=${seeking:n/a}"
                       " networkTimeoutSec=${=options/network-timeout:n/a}"
                       " streamBufferBytes=${=options/stream-buffer-size:n/a}"
                       " cachePauseWaitSec=${=options/cache-pause-wait:n/a}"
                       " hwdec=${hwdec-current:n/a} videoSync=${options/video-sync:n/a}"
                       " interpolation=${options/interpolation:n/a} displaySync=${display-sync-active:n/a}"
                       " outputDrops=${=frame-drop-count:n/a}"
                       " decoderDrops=${=decoder-frame-drop-count:n/a}")
    });
}

int MpvController::observeProperty(const QString &property, mpv_format format, uint64_t id) {
    return m_mpv ? mpv_observe_property(m_mpv, id, property.toUtf8().constData(), format)
                 : MPV_ERROR_UNINITIALIZED;
}

int MpvController::setProperty(const QString &property, const QVariant &value) {
    if (!m_mpv) return MPV_ERROR_UNINITIALIZED;
    mpv_node node;
    memset(&node, 0, sizeof(mpv_node)); 
    setNode(&node, value);
    int err = mpv_set_property(m_mpv, property.toUtf8().constData(), MPV_FORMAT_NODE, &node);
    freeNode(&node);
    if (err < 0) {
        if (property.startsWith(QStringLiteral("secondary-sub-"))) {
            qDebug() << "[MpvController] setProperty failed"
                     << "| property:" << property
                     << "| error:" << mpv_error_string(err);
        } else {
            qWarning() << "[MpvController] setProperty failed"
                       << "| property:" << property
                       << "| error:" << mpv_error_string(err);
        }
    }
    return err;
}

quint64 MpvController::reserveRequestId() {
    return ++m_propertyRequestSerial;
}

void MpvController::deliverPropertyRead(quint64 scope, const QString &property, const QVariant &value) {
    if (scope == m_initialTracksScope)
        emit fileTracksReady(value.toList());
    else if (scope != 0)
        emit scopedPropertyRead(scope, property, value);
    else
        emit propertyRead(property, value);
}

void MpvController::requestProperty(const QString &property, quint64 scope) {
    if (!m_mpv) {
        if (scope != 0) deliverPropertyRead(scope, property, {});
        return;
    }
    const quint64 id = reserveRequestId();
    const PropertyRequest request{scope, property};
    m_propertyRequests.remove(m_latestPropertyRequests.value(request));
    m_propertyRequests.insert(id, request);
    m_latestPropertyRequests.insert(request, id);
    const int error = mpv_get_property_async(m_mpv, id, property.toUtf8().constData(), MPV_FORMAT_NODE);
    if (error < 0) {
        m_propertyRequests.remove(id);
        m_latestPropertyRequests.remove(request);
        qDebug() << "[MpvController] Async property request failed | property:"
                 << property << "| error:" << error;
        deliverPropertyRead(scope, property, {});
    }
}

void MpvController::discardPropertyRequests(quint64 scope) {
    for (auto it = m_latestPropertyRequests.begin(); it != m_latestPropertyRequests.end();) {
        if (it.key().first == scope) {
            m_propertyRequests.remove(it.value());
            it = m_latestPropertyRequests.erase(it);
        } else {
            ++it;
        }
    }
}

QVariant MpvController::getProperty(const QString &property) {
    if (!m_mpv) return QVariant();
    mpv_node node;
    memset(&node, 0, sizeof(mpv_node)); 
    QElapsedTimer readTime;
    readTime.start();
    int err = mpv_get_property(m_mpv, property.toUtf8().constData(), MPV_FORMAT_NODE, &node);
    const qreal readMs = readTime.nsecsElapsed() / 1000000.0;
    if (readMs >= 25.0) {
        
        qDebug() << "[MpvController][Timing] Slow property read | property:"
                 << property << "| elapsedMs:" << readMs << "| result:" << err;
    }
    if (err < 0) return QVariant();
    node_autofree f(&node);
    return nodeToVariant(&node);
}

void MpvController::captureMpvConfOptions() {
    
    
    const QByteArray prefix("Setting option '");
    for (auto *event = mpv_wait_event(m_mpv, 0); event->event_id != MPV_EVENT_NONE;
         event = mpv_wait_event(m_mpv, 0)) {
        if (event->event_id != MPV_EVENT_LOG_MESSAGE) {
            continue;
        }
        const auto *message = static_cast<const mpv_event_log_message *>(event->data);
        if (!message || !message->text || message->log_level != MPV_LOG_LEVEL_V) {
            continue;
        }
        const QByteArray line(message->text);
        if (!line.startsWith(prefix)) {
            continue;
        }
        const auto end = line.indexOf('\'', prefix.size());
        if (end < 0) {
            continue;
        }
        QString option = QString::fromUtf8(line.mid(prefix.size(), end - prefix.size()));
        if (option == QLatin1String("no-hr-seek")) option = QStringLiteral("hr-seek");
        if (option != QLatin1String("hr-seek") &&
            !option.startsWith(QLatin1String("sub-")) &&
            !option.startsWith(QLatin1String("secondary-sub-")) &&
            !option.startsWith(QLatin1String("ass-"))) {
            continue;
        }
        if (option.startsWith(QLatin1String("sub-ass-style-overrides-"))) {
            option = QStringLiteral("sub-ass-style-overrides");
        } else if (option.startsWith(QLatin1String("sub-ass-force-style-"))) {
            option = QStringLiteral("sub-ass-force-style");
        }
        const QString canonical = getProperty(
            QStringLiteral("option-info/%1/name").arg(option)).toString();
        m_mpvConfLockedOptions.insert(canonical.isEmpty() ? option : canonical);
    }
    if (!m_mpvConfLockedOptions.isEmpty()) {
        QStringList sorted = m_mpvConfLockedOptions.values();
        sorted.sort();
        qInfo().noquote()
            << "[MpvController] Respecting mpv.conf options | locked:"
            << sorted.join(QStringLiteral(", "));
    }
}

bool MpvController::supportsOption(const QString &option) const {
    return m_supportedOptions.contains(option);
}

bool MpvController::isOptionLockedByMpvConf(const QString &property) {
    return m_useMpvConf && supportsOption(property) &&
        (m_mpvConfLockedOptions.contains(property) ||
         getProperty(QStringLiteral("option-info/%1/set-locally").arg(property)).toBool());
}

QVariant MpvController::subtitleOptionBeforeDanmaku(const QString &option) {
    const QVariant current = getProperty(option);
    const auto it = m_danmakuPrimarySubtitleBackup.constFind(option);
    if (it != m_danmakuPrimarySubtitleBackup.cend() &&
        current == SubtitleStyleUtils::danmakuPrimarySubtitleOptions().value(option)) {
        return it.value();
    }
    return current;
}

void MpvController::enterDanmakuPrimarySubtitleProtection() {
    if (!m_mpv) {
        return;
    }

    const auto &protectedValues = SubtitleStyleUtils::danmakuPrimarySubtitleOptions();
    QStringList changedOptions;
    for (auto it = protectedValues.cbegin(); it != protectedValues.cend(); ++it) {
        const QVariant current = getProperty(it.key());
        if (current.isValid() && current != it.value() && setProperty(it.key(), it.value()) >= 0) {
            m_danmakuPrimarySubtitleBackup.insert(it.key(), current);
            changedOptions.append(it.key());
        }
    }
    if (!changedOptions.isEmpty()) {
        qDebug() << "[MpvController] Applied danmaku primary subtitle protection | saved:"
                 << changedOptions;
    }
}

void MpvController::leaveDanmakuPrimarySubtitleProtection() {
    if (m_danmakuPrimarySubtitleBackup.isEmpty()) {
        return;
    }

    QStringList restoredOptions;
    if (m_mpv) {
        const auto &protectedValues = SubtitleStyleUtils::danmakuPrimarySubtitleOptions();
        for (auto it = m_danmakuPrimarySubtitleBackup.cbegin();
             it != m_danmakuPrimarySubtitleBackup.cend(); ++it) {
            
            if (getProperty(it.key()) == protectedValues.value(it.key()) &&
                setProperty(it.key(), it.value()) >= 0) {
                restoredOptions.append(it.key());
            }
        }
    }
    qDebug() << "[MpvController] Left danmaku primary subtitle protection | restored:"
             << restoredOptions;
    m_danmakuPrimarySubtitleBackup.clear();
}

int MpvController::command(const QVariant &params, QVariant *resultOut) {
    if (!m_mpv) return MPV_ERROR_UNINITIALIZED;

    mpv_node node;
    memset(&node, 0, sizeof(mpv_node));
    setNode(&node, params);

    mpv_node mpvResult;
    memset(&mpvResult, 0, sizeof(mpv_node)); 

    int err = mpv_command_node(m_mpv, &node, &mpvResult);
    freeNode(&node);
    node_autofree f(&mpvResult);

    if (err < 0) {
        QString commandName = params.toMap().value(QStringLiteral("name")).toString();
        const QVariantList args = params.toList();
        if (!args.isEmpty()) {
            commandName = args.first().toString();
        }
        qWarning() << "[MpvController] command failed"
                   << "| command:" << (commandName.isEmpty()
                                           ? QStringLiteral("<unknown>")
                                           : commandName)
                   << "| error:" << mpv_error_string(err);
        return err;
    }

    if (resultOut) {
        *resultOut = nodeToVariant(&mpvResult);
    }
    return err;
}

QVariant MpvController::command(const QVariant &params) {
    QVariant result;
    const int err = command(params, &result);
    return err < 0 ? QVariant() : result;
}

quint64 MpvController::commandAsync(const QVariantList &params) {
    if (!m_mpv) return 0;
    const quint64 id = reserveRequestId();
    mpv_node node{};
    setNode(&node, params);
    const int error = mpv_command_node_async(m_mpv, id, &node);
    freeNode(&node);
    return error < 0 ? 0 : id;
}

void MpvController::requestVideoSnapshot() {
    cancelVideoSnapshot();
    m_videoSnapshotRequest = commandAsync({QStringLiteral("screenshot-raw"),
                                           QStringLiteral("video"), QStringLiteral("rgba")});
}

void MpvController::cancelVideoSnapshot() {
    if (m_mpv && m_videoSnapshotRequest)
        mpv_abort_async_command(m_mpv, m_videoSnapshotRequest);
    m_videoSnapshotRequest = 0;
}

QImage MpvController::decodeVideoSnapshot(const mpv_node &result) const {
    if (result.format != MPV_FORMAT_NODE_MAP || !result.u.list) return {};

    qint64 width = 0, height = 0, stride = 0;
    QByteArrayView pixelFormat;
    const mpv_byte_array *pixels = nullptr;
    const auto *fields = result.u.list;
    for (int index = 0; index < fields->num; ++index) {
        const QByteArrayView key(fields->keys[index]);
        const auto &value = fields->values[index];
        if (key == "w" && value.format == MPV_FORMAT_INT64) width = value.u.int64;
        else if (key == "h" && value.format == MPV_FORMAT_INT64) height = value.u.int64;
        else if (key == "stride" && value.format == MPV_FORMAT_INT64) stride = value.u.int64;
        else if (key == "format" && value.format == MPV_FORMAT_STRING) pixelFormat = QByteArrayView(value.u.string);
        else if (key == "data" && value.format == MPV_FORMAT_BYTE_ARRAY) pixels = value.u.ba;
    }
    if (!pixels || !pixels->data || pixelFormat != "rgba" || width <= 0 || height <= 0 ||
        width > 32768 || height > 32768 || stride < width * 4 ||
        stride > qint64(pixels->size) / height) return {};

    const QImage frame(static_cast<const uchar *>(pixels->data), int(width), int(height),
                       qsizetype(stride), QImage::Format_RGBA8888);
    
    return frame.scaled(QSize(256, 144), Qt::KeepAspectRatio, Qt::FastTransformation).copy();
}



mpv_node_list *MpvController::createList(mpv_node *dst, bool is_map, int num) {
    dst->format = is_map ? MPV_FORMAT_NODE_MAP : MPV_FORMAT_NODE_ARRAY;
    auto *list = new mpv_node_list();
    dst->u.list = list;
    list->values = new mpv_node[num]();
    if (is_map) list->keys = new char *[num]();
    return list;
}

void MpvController::setNode(mpv_node *dst, const QVariant &src) {
    if (src.typeId() == QMetaType::QString) {
        dst->format = MPV_FORMAT_STRING;
        dst->u.string = qstrdup(src.toString().toUtf8().constData());
    } else if (src.typeId() == QMetaType::Bool) {
        dst->format = MPV_FORMAT_FLAG;
        dst->u.flag = src.toBool() ? 1 : 0;
    } else if (src.typeId() == QMetaType::Int || src.typeId() == QMetaType::LongLong || src.typeId() == QMetaType::Double) {
        if (src.typeId() == QMetaType::Double) {
            dst->format = MPV_FORMAT_DOUBLE;
            dst->u.double_ = src.toDouble();
        } else {
            dst->format = MPV_FORMAT_INT64;
            dst->u.int64 = src.toLongLong();
        }
    } else if (src.canConvert<QVariantList>()) {
        QVariantList qlist = src.toList();
        mpv_node_list *list = createList(dst, false, qlist.size());
        list->num = qlist.size();
        for (int n = 0; n < qlist.size(); ++n) setNode(&list->values[n], qlist[n]);
    } else if (src.canConvert<QVariantMap>()) {
        QVariantMap qmap = src.toMap();
        mpv_node_list *list = createList(dst, true, qmap.size());
        list->num = qmap.size();
        int n = 0;
        for (auto it = qmap.constKeyValueBegin(); it != qmap.constKeyValueEnd(); ++it) {
            list->keys[n] = qstrdup(it->first.toUtf8().constData());
            setNode(&list->values[n], it->second);
            ++n;
        }
    } else {
        dst->format = MPV_FORMAT_NONE;
    }
}

void MpvController::freeNode(mpv_node *dst) {
    switch (dst->format) {
    case MPV_FORMAT_STRING:
        delete[] dst->u.string;
        break;
    case MPV_FORMAT_NODE_ARRAY:
    case MPV_FORMAT_NODE_MAP: {
        mpv_node_list *list = dst->u.list;
        if (list) {
            for (int n = 0; n < list->num; ++n) {
                if (list->keys) delete[] list->keys[n];
                if (list->values) freeNode(&list->values[n]);
            }
            delete[] list->keys;
            delete[] list->values;
        }
        delete list;
        break;
    }
    default: break;
    }
    dst->format = MPV_FORMAT_NONE;
}

QVariant MpvController::nodeToVariant(const mpv_node *node) {
    switch (node->format) {
    case MPV_FORMAT_STRING: return QVariant(QString::fromUtf8(node->u.string));
    case MPV_FORMAT_FLAG: return QVariant(static_cast<bool>(node->u.flag));
    case MPV_FORMAT_INT64: return QVariant(static_cast<qlonglong>(node->u.int64));
    case MPV_FORMAT_DOUBLE: return QVariant(node->u.double_);
    case MPV_FORMAT_NODE_ARRAY: {
        mpv_node_list *list = node->u.list;
        QVariantList qlist;
        for (int n = 0; n < list->num; ++n) qlist.append(nodeToVariant(&list->values[n]));
        return QVariant(qlist);
    }
    case MPV_FORMAT_NODE_MAP: {
        mpv_node_list *list = node->u.list;
        QVariantMap qmap;
        for (int n = 0; n < list->num; ++n) qmap.insert(QString::fromUtf8(list->keys[n]), nodeToVariant(&list->values[n]));
        return QVariant(qmap);
    }
    default: return QVariant();
    }
}
