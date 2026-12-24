#include "playeraudioutils.h"
#include "mpvoptionutils.h"

#include <QDebug>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <memory>

namespace {

bool decodeAudio(const QEmbyPluginPlayback::AudioRequest &request, const std::atomic_bool &cancelled, const QString &pcm)
{
    std::unique_ptr<mpv_handle, decltype(&mpv_terminate_destroy)> mpv(mpv_create(), mpv_terminate_destroy);
    if (!mpv) return false;
    const bool cached = !request.bufferedClip.isEmpty();
    QVariantMap options = request.networkOptions;
    options.insert(QVariantMap{
        {"config", "no"}, {"load-scripts", "no"}, {"terminal", "no"}, {"autoload-files", "no"},
        {"vid", "no"}, {"sid", "no"}, {"aid", cached ? QStringLiteral("1") : QString::number(request.audioId)},
        {"ao", "pcm"}, {"ao-pcm-file", pcm}, {"ao-pcm-waveheader", "no"},
        {"audio-samplerate", QString::number(request.sampleRate)}, {"audio-channels", "mono"}, {"audio-format", "float"},
        {"network-timeout", "8"}, {"cache", "no"}, {"hr-seek", "yes"},
        {"start", QString::number(cached ? 0.0 : request.start, 'f', 3)},
        {"length", QString::number(request.length, 'f', 3)}
    });
    for (auto it = options.cbegin(); it != options.cend(); ++it) {
        if (MpvOptionUtils::setOption(mpv.get(), it.key(), it.value()) < 0) {
            qWarning() << "[Player audio] Audio decoder rejected option" << it.key();
            return false;
        }
    }
    if (mpv_initialize(mpv.get()) < 0 || cancelled.load()) return false;
    const auto url = (cached ? request.bufferedClip : request.url).toUtf8();
    const char *args[] = {"loadfile", url.constData(), nullptr};
    if (mpv_command_async(mpv.get(), 1, args) < 0) return false;
    QElapsedTimer timeout;
    timeout.start();
    while (!cancelled.load() && timeout.elapsed() < 25000) {
        const auto *event = mpv_wait_event(mpv.get(), 0.10);
        if (event->event_id == MPV_EVENT_END_FILE) {
            const auto *end = static_cast<const mpv_event_end_file *>(event->data);
            if (end && end->error < 0)
                qWarning() << "[Player audio] Audio decode failed | mpv error" << end->error;
            return end && end->reason == MPV_END_FILE_REASON_EOF;
        }
        if (event->event_id == MPV_EVENT_SHUTDOWN ||
            (event->event_id == MPV_EVENT_COMMAND_REPLY && event->error < 0)) return false;
    }
    return false;
}

}

std::vector<float> PlayerAudioUtils::capture(const QEmbyPluginPlayback::AudioRequest &request,
                                             const std::atomic_bool &cancelled, bool &failed)
{
    failed = false;
    if (cancelled.load()) return {};
    QTemporaryDir scratch;
    QFile pcm(scratch.filePath(QStringLiteral("audio.f32")));
    if (!scratch.isValid() || !decodeAudio(request, cancelled, pcm.fileName()) || !pcm.open(QIODevice::ReadOnly)) {
        failed = !cancelled.load();
        return {};
    }
    
    const qint64 count = qMin(pcm.size() / static_cast<qint64>(sizeof(float)),
                             qRound64(request.length * request.sampleRate));
    if (count <= 0 || cancelled.load()) return {};
    std::vector<float> samples(static_cast<size_t>(count));
    const qint64 bytes = count * static_cast<qint64>(sizeof(float));
    if (pcm.read(reinterpret_cast<char *>(samples.data()), bytes) != bytes) {
        failed = true;
        return {};
    }
    return samples;
}
