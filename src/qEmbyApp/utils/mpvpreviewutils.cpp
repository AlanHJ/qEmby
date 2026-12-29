#include "mpvpreviewutils.h"
#include "mpvoptionutils.h"

#include <QElapsedTimer>
#include <QByteArray>
#include <QThread>
#include <cmath>
#include <mpv/client.h>
#include <mpv/render.h>

namespace MpvPreviewUtils {
namespace {
void renderUpdated(void *context)
{
    static_cast<std::atomic_bool *>(context)->store(true);
}
}

struct Session::State
{
    
    
    std::unique_ptr<mpv_handle, decltype(&mpv_terminate_destroy)>
        mpv{nullptr, &mpv_terminate_destroy};
    std::atomic_bool needsUpdate{true};
    std::unique_ptr<mpv_render_context, decltype(&mpv_render_context_free)>
        render{nullptr, &mpv_render_context_free};
    QString url;
    QVariantMap networkOptions;
    bool ready = false;
    bool playing = false;
    QImage confirmedImage;
    double confirmedPosition = -1.0;
    bool interruptedSeek = false;
    QElapsedTimer lastFrame;
    uint64_t serial = 0;
};

Session::Session() = default;
Session::~Session() = default;

void Session::reset()
{
    m_state.reset();
}

void Session::pause()
{
    if (!m_state || !m_state->playing) return;
    int paused = 1;
    if (mpv_set_property(m_state->mpv.get(), "pause", MPV_FORMAT_FLAG, &paused) < 0)
        m_state->ready = false;
    m_state->playing = false;
}

Result Session::decode(Request request)
{
    if (!request.cancelled || request.cancelled->load() || request.url.isEmpty()) return {};
    const bool reuse = m_state && m_state->ready && m_state->url == request.url &&
                       m_state->networkOptions == request.networkOptions;
    const bool warmup = request.kind == RequestKind::Warmup;
    const bool advance = request.kind == RequestKind::Advance;
    if (warmup && reuse) return {{}, 0, QStringLiteral("warmup-reused"), true};
    if (advance && !reuse) return {{}, MPV_ERROR_UNINITIALIZED, QStringLiteral("advance")};
    if (!reuse) {
        reset();
        m_state = std::make_unique<State>();
    }
    State &state = *m_state;
    state.ready = advance;
    auto &mpv = state.mpv;
    auto &render = state.render;
    auto &needsUpdate = state.needsUpdate;
    int error = 0;

    if (!reuse) {
        mpv.reset(mpv_create());
        if (!mpv) return {{}, MPV_ERROR_NOMEM, QStringLiteral("create")};

        QVariantMap options{
            {"config", "no"}, {"load-scripts", "no"}, {"terminal", "no"},
            {"vo", "libmpv"}, {"ao", "null"}, {"audio", "no"},
            {"sid", "no"}, {"secondary-sid", "no"}, {"hwdec", "no"},
            {"pause", "yes"}, {"keep-open", "yes"}, {"idle", "yes"},
            {"osc", "no"}, {"osd-level", "0"}, {"audio-display", "no"},
            {"cache", "no"}, {"demuxer-readahead-secs", "0"},
            {"demuxer-seekable-cache", "yes"},
            {"demuxer-max-bytes", "16MiB"}, {"demuxer-max-back-bytes", "16MiB"},
            {"network-timeout", "8"},
            {"vd-lavc-threads", "1"}, {"hr-seek", "no"}
        };
        if (!warmup) {
            options.insert(QStringLiteral("start"), QString::number(request.seconds, 'f', 3));
        }
        for (auto it = options.cbegin(); it != options.cend(); ++it) {
            const int error = MpvOptionUtils::setOption(mpv.get(), it.key(), it.value());
            if (error < 0) return {{}, error, QStringLiteral("option:") + it.key()};
        }
        
        
        for (auto it = request.networkOptions.cbegin(); it != request.networkOptions.cend(); ++it) {
            const int error = MpvOptionUtils::setOption(mpv.get(), it.key(), it.value());
            if (error < 0) return {{}, error, QStringLiteral("network-option:") + it.key()};
        }
        error = mpv_initialize(mpv.get());
        if (error < 0) return {{}, error, QStringLiteral("initialize")};
        if (request.cancelled->load()) return {};

        char api[] = MPV_RENDER_API_TYPE_SW;
        mpv_render_param createParams[] = {
            {MPV_RENDER_PARAM_API_TYPE, api}, {MPV_RENDER_PARAM_INVALID, nullptr}
        };
        mpv_render_context *rawContext = nullptr;
        error = mpv_render_context_create(&rawContext, mpv.get(), createParams);
        if (error < 0) return {{}, error, QStringLiteral("render-context")};
        render.reset(rawContext);
        mpv_render_context_set_update_callback(render.get(), renderUpdated, &needsUpdate);
        if (request.cancelled->load()) return {};

        state.url = request.url;
        state.networkOptions = request.networkOptions;
    }

    QImage image(320, 180, QImage::Format_RGBX8888);
    if (image.isNull()) return {{}, MPV_ERROR_NOMEM, QStringLiteral("image-buffer")};
    int size[] = {image.width(), image.height()};
    char format[] = "rgb0";
    size_t stride = static_cast<size_t>(image.bytesPerLine());
    int block = 0;
    mpv_render_param renderParams[] = {
        {MPV_RENDER_PARAM_SW_SIZE, size},
        {MPV_RENDER_PARAM_SW_FORMAT, format},
        {MPV_RENDER_PARAM_SW_STRIDE, &stride},
        {MPV_RENDER_PARAM_SW_POINTER, image.bits()},
        {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &block},
        {MPV_RENDER_PARAM_INVALID, nullptr}
    };

    if (reuse && !advance) {
        
        
        while (mpv_wait_event(mpv.get(), 0)->event_id != MPV_EVENT_NONE) {}
        needsUpdate.exchange(false);
        if (mpv_render_context_update(render.get()) & MPV_RENDER_UPDATE_FRAME) {
            error = mpv_render_context_render(render.get(), renderParams);
            if (error < 0) return {{}, error, QStringLiteral("drain-render"), reuse};
        }
    }
    if (request.cancelled->load()) {
        state.ready = reuse;
        return {};
    }
    const uint64_t serial = ++state.serial;
    if (advance) {
        if (!state.playing) {
            int paused = 0;
            error = mpv_set_property(mpv.get(), "pause", MPV_FORMAT_FLAG, &paused);
            state.playing = error >= 0;
        }
    } else if (reuse) {
        const QByteArray seconds = QByteArray::number(request.seconds, 'f', 3);
        const char *seek[] = {"seek", seconds.constData(), "absolute+keyframes", nullptr};
        error = mpv_command_async(mpv.get(), serial, seek);
    } else {
        const QByteArray url = request.url.toUtf8();
        const char *load[] = {"loadfile", url.constData(), nullptr};
        error = mpv_command_async(mpv.get(), serial, load);
    }
    if (error < 0) return {{}, error, QStringLiteral("command"), reuse};

    QElapsedTimer deadline;
    deadline.start();
    QElapsedTimer commandClock;
    QElapsedTimer restartClock;
    bool loaded = reuse;
    bool seekStarted = !reuse || advance;
    bool commandCompleted = advance;
    bool playbackRestarted = advance;
    bool frameReady = false;
    double actualPosition = -1.0;
    const auto readSettledPosition = [&]() {
        int seeking = 1;
        double position = -1.0;
        if (mpv_get_property(mpv.get(), "seeking", MPV_FORMAT_FLAG, &seeking) < 0 || seeking ||
            mpv_get_property(mpv.get(), "time-pos", MPV_FORMAT_DOUBLE, &position) < 0 ||
            !std::isfinite(position) || position < 0.0) return false;
        actualPosition = position;
        return true;
    };
    qint64 nextEofCheck = 250;
    while (!request.cancelled->load() && deadline.elapsed() < 12000) {
        if (advance && deadline.elapsed() >= nextEofCheck) {
            int eof = 0;
            if (mpv_get_property(mpv.get(), "eof-reached", MPV_FORMAT_FLAG, &eof) >= 0 && eof)
                return {{}, 0, QStringLiteral("eof"), reuse};
            nextEofCheck = deadline.elapsed() + 250;
        }
        while (mpv_event *event = mpv_wait_event(mpv.get(), 0)) {
            if (event->event_id == MPV_EVENT_NONE) break;
            if (event->event_id == MPV_EVENT_FILE_LOADED) loaded = true;
            if (event->event_id == MPV_EVENT_COMMAND_REPLY && event->reply_userdata == serial) {
                if (event->error < 0) return {{}, event->error, QStringLiteral("command-reply"), reuse};
                commandCompleted = true;
                commandClock.start();
            }
            if (event->event_id == MPV_EVENT_SEEK) {
                seekStarted = true;
                playbackRestarted = false;
                frameReady = false;
                restartClock.invalidate();
            }
            if (event->event_id == MPV_EVENT_PLAYBACK_RESTART && seekStarted &&
                (commandCompleted || !reuse)) {
                playbackRestarted = true;
                restartClock.start();
            }
            if (event->event_id == MPV_EVENT_END_FILE) {
                const auto *end = static_cast<mpv_event_end_file *>(event->data);
                return {{}, end && end->error < 0 ? end->error : MPV_ERROR_NOTHING_TO_PLAY,
                        QStringLiteral("end-file"), reuse};
            }
            if (event->event_id == MPV_EVENT_SHUTDOWN)
                return {{}, MPV_ERROR_NOTHING_TO_PLAY, QStringLiteral("shutdown"), reuse};
        }
        if (warmup) {
            if (loaded && commandCompleted) {
                state.ready = true;
                return {{}, 0, QStringLiteral("warmup"), false};
            }
            QThread::msleep(5);
            continue;
        }
        if (needsUpdate.exchange(false)) {
            const uint64_t flags = mpv_render_context_update(render.get());
            if (flags & MPV_RENDER_UPDATE_FRAME) {
                
                
                if (advance && state.lastFrame.elapsed() < 100) {
                    int skip = 1;
                    mpv_render_param skipParams[] = {
                        {MPV_RENDER_PARAM_SKIP_RENDERING, &skip},
                        {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &block},
                        {MPV_RENDER_PARAM_INVALID, nullptr}
                    };
                    error = mpv_render_context_render(render.get(), skipParams);
                    if (error < 0) return {{}, error, QStringLiteral("skip-render"), reuse};
                    continue;
                }
                mpv_render_frame_info info{};
                error = mpv_render_context_get_info(render.get(), {MPV_RENDER_PARAM_NEXT_FRAME_INFO, &info});
                if (error < 0) return {{}, error, QStringLiteral("frame-info"), reuse};
                error = mpv_render_context_render(render.get(), renderParams);
                if (error < 0) return {{}, error, QStringLiteral("render"), reuse};
                const bool fresh = (info.flags & MPV_RENDER_FRAME_INFO_PRESENT) &&
                    !(info.flags & (MPV_RENDER_FRAME_INFO_REDRAW | MPV_RENDER_FRAME_INFO_REPEAT));
                if (seekStarted && fresh) frameReady = true;
            }
        }


        const bool settled = loaded && commandCompleted && playbackRestarted;
        const bool checkRedraw = reuse && !advance && !frameReady && settled &&
            restartClock.isValid() && restartClock.elapsed() >= 35;
        const bool checkNoop = reuse && !advance && !seekStarted && commandCompleted &&
            commandClock.isValid() && commandClock.elapsed() >= 100 && !state.interruptedSeek;
        constexpr double uncertainSeekToleranceSeconds = 15.0;
        if ((checkRedraw || checkNoop) && !state.confirmedImage.isNull() && readSettledPosition() &&
            std::abs(actualPosition - state.confirmedPosition) < 0.05 &&
            std::abs(request.seconds - actualPosition) <= uncertainSeekToleranceSeconds) {
            state.ready = true;
            state.interruptedSeek = false;
            state.lastFrame.start();
            return {state.confirmedImage, 0, QStringLiteral("confirmed-redraw"), true, actualPosition};
        }
        if (checkRedraw && restartClock.elapsed() >= 350) {
            state.ready = true;
            return {{}, MPV_ERROR_GENERIC, QStringLiteral("unconfirmed-redraw"), reuse, actualPosition};
        }
        if (reuse && !advance && !seekStarted && commandCompleted &&
            commandClock.elapsed() >= 350 && readSettledPosition()) {
            state.ready = true;
            state.interruptedSeek = true;
            return {{}, MPV_ERROR_GENERIC, QStringLiteral("unconfirmed-seek"), true, actualPosition};
        }
        if (settled && frameReady && !advance && !readSettledPosition()) {


            if (restartClock.isValid() && restartClock.elapsed() >= 350) {
                state.ready = true;
                state.interruptedSeek = true;
                return {{}, MPV_ERROR_GENERIC, QStringLiteral("unconfirmed-position"), reuse};
            }
        } else if (settled && frameReady) {


            if (!advance && state.interruptedSeek &&
                std::abs(request.seconds - actualPosition) > uncertainSeekToleranceSeconds) {
                state.ready = true;
                return {{}, MPV_ERROR_GENERIC, QStringLiteral("position-mismatch"), true, actualPosition};
            }
            
            for (int y = 0; y < image.height(); ++y) {
                uchar *row = image.scanLine(y);
                for (int x = 0; x < image.width(); ++x) row[x * 4 + 3] = 255;
            }
            state.ready = true;
            if (!advance) {
                state.interruptedSeek = false;
                state.confirmedImage = image;
                state.confirmedPosition = actualPosition;
            }
            state.lastFrame.start();
            return {image, 0, QStringLiteral("frame"), reuse, actualPosition};
        }
        QThread::msleep(5);
    }
    if (request.cancelled->load()) {
        
        

        state.ready = loaded;
        if (!advance && !warmup) state.interruptedSeek = true;
        return {};
    }
    return {{}, MPV_ERROR_GENERIC, QStringLiteral("timeout"), reuse};
}
}
