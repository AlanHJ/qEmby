#include "speechrecognitionutils.h"
#include "aisubtitleconfig.h"
#include <QCoreApplication>
#include <QDataStream>
#include <QDebug>
#include <QElapsedTimer>
#include <QDir>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QThread>
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

namespace SpeechRecognitionUtils {
namespace {
QByteArray runtimeRootPath()
{
    return QDir(AiSubtitleConfig::storage().dataDirectory()).filePath(QString::fromLatin1(AiSubtitleConfig::RuntimeDirectory)).toUtf8();
}

struct FrameEnergy {
    static constexpr int kFrameSamples = QEmbySpeechRecognition::SampleRate / 50; 
    std::vector<double> rms;
    double noiseFloor = 0.0;

    static FrameEnergy analyze(const std::vector<float> &samples)
    {
        FrameEnergy result;
        const size_t frameCount = samples.size() / kFrameSamples;
        if (frameCount == 0) return result;
        result.rms.resize(frameCount);
        for (size_t i = 0; i < frameCount; ++i) {
            double sum = 0.0;
            const size_t base = i * kFrameSamples;
            for (int j = 0; j < kFrameSamples; ++j) {
                const float v = samples[base + j];
                if (std::isfinite(v)) sum += static_cast<double>(v) * static_cast<double>(v);
            }
            result.rms[i] = std::sqrt(sum / kFrameSamples);
        }
        auto sorted = result.rms;
        const size_t p20 = sorted.size() / 5;
        std::nth_element(sorted.begin(), sorted.begin() + p20, sorted.end());
        result.noiseFloor = sorted[p20];
        return result;
    }

    void tighten(double &from, double &to, double maxLength) const
    {
        if (rms.empty() || to <= from) return;
        constexpr double frameSec = 0.02;
        const int startIdx = qBound(0, static_cast<int>(std::floor(from / frameSec)), static_cast<int>(rms.size()) - 1);
        const int endIdx = qBound(startIdx, static_cast<int>(std::ceil(to / frameSec)) - 1, static_cast<int>(rms.size()) - 1);
        double cuePeak = 0.0;
        for (int i = startIdx; i <= endIdx; ++i) cuePeak = qMax(cuePeak, rms[i]);
        if (cuePeak < 0.004) return;

        const double threshold = qMax(0.006, qMin(cuePeak * 0.22, qMax(noiseFloor * 2.5, cuePeak * 0.12)));
        int firstActive = -1;
        int lastActive = -1;
        for (int i = startIdx; i <= endIdx; ++i) {
            if (rms[i] >= threshold) {
                if (firstActive < 0) firstActive = i;
                lastActive = i;
            }
        }
        if (firstActive < 0 || lastActive < firstActive) return;

        const double trimmedFrom = qMax(from, firstActive * frameSec - 0.10);
        const double trimmedTo = qMin(qMin(to, maxLength), (lastActive + 1) * frameSec + 0.25);
        if (trimmedTo - trimmedFrom >= 0.25) {
            from = trimmedFrom;
            to = trimmedTo;
        }
    }
};

std::vector<float> captureSamples(const Request &request, QString &error, bool &silent)
{
    const QString clip = request.cachedClip ? request.cachedClip->filePath(QStringLiteral("clip.mkv")) : QString();
    bool failed = false;
    auto samples = request.captureAudio({request.url, request.networkOptions, clip, request.audioId,
        QEmbySpeechRecognition::SampleRate, request.start, request.length}, *request.cancelled, failed);
    if (failed) {
        error = QCoreApplication::translate("SpeechRecognition", "Could not read the selected audio track for speech recognition.");
    }
    if (samples.empty()) return samples;
    double peak = 0;
    double energy = 0;
    qsizetype finiteSamples = 0;
    for (float &sample : samples) {
        if (!std::isfinite(sample)) {
            sample = 0;
            continue;
        }
        const double magnitude = std::abs(static_cast<double>(sample));
        peak = qMax(peak, magnitude);
        energy += magnitude * magnitude;
        ++finiteSamples;
    }
    
    silent = peak < 0.5 / 32767.0;
    if (request.spectrum && !request.cancelled->load()) request.spectrum->analyze(samples);
    const double rms = finiteSamples > 0 ? std::sqrt(energy / finiteSamples) : 0;
    qInfo() << "[AI subtitles] Captured audio | start" << request.start
            << "| requested seconds" << request.length
            << "| samples" << static_cast<qsizetype>(samples.size()) << "| finite samples" << finiteSamples
            << "| audio track" << (request.cachedClip ? 1 : request.audioId)
            << "| playback cache" << bool(request.cachedClip)
            << "| peak" << peak << "| RMS" << rms;
    return samples;
}
}

void SpectrumPreview::analyze(const std::vector<float> &samples)
{
    constexpr size_t stride = QEmbySpeechRecognition::SampleRate * FrameMilliseconds / 1000;
    constexpr size_t window = 256;
    for (size_t offset = 0; offset < samples.size(); offset += stride) {
        std::array<double, 8> energy{};
        const size_t count = std::min(stride, samples.size() - offset);
        for (size_t block = 0; block < count; block += window) {
            std::array<double, window> values{};
            std::copy_n(samples.begin() + offset + block, std::min(window, count - block), values.begin());
            
            size_t length = window;
            for (auto &band : energy) {
                for (size_t i = 0; i < length; i += 2) {
                    const double a = values[i], b = values[i + 1];
                    const double detail = (a - b) * 0.5;
                    band += detail * detail * (2 * window / length);
                    values[i / 2] = (a + b) * 0.5;
                }
                length /= 2;
            }
        }
        QString bars;
        for (auto it = energy.crbegin(); it != energy.crend(); ++it) {
            const double db = 10 * std::log10(std::max(*it / count, 1e-12));
            const int level = qBound(0, qRound((db + 60) / 7.0), 7);
            bars.append(QChar(static_cast<char16_t>(0x2581 + level)));
        }
        frames.append(bars);
    }
    ready.store(true, std::memory_order_release);
}

bool isAvailable()
{
    return recognitionApi().available(runtimeRootPath().constData());
}

Wave captureWave(const Request &request)
{
    Wave wave;
    bool silent = false;
    const auto samples = captureSamples(request, wave.error, silent);
    if (samples.empty() || request.cancelled->load()) return wave;

    wave.duration = static_cast<double>(samples.size()) / QEmbySpeechRecognition::SampleRate;
    if (silent) return wave;

    
    constexpr quint16 bytesPerSample = sizeof(qint16);
    const auto dataBytes = static_cast<quint32>(samples.size() * bytesPerSample);
    wave.data.reserve(44 + static_cast<qsizetype>(dataBytes));
    QDataStream stream(&wave.data, QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream.writeRawData("RIFF", 4);
    stream << quint32(36 + dataBytes);
    stream.writeRawData("WAVEfmt ", 8);
    stream << quint32(16) << quint16(1) << quint16(1) << quint32(QEmbySpeechRecognition::SampleRate)
           << quint32(QEmbySpeechRecognition::SampleRate * bytesPerSample) << bytesPerSample << quint16(16);
    stream.writeRawData("data", 4);
    stream << dataBytes;
    for (const float sample : samples) {
        const float bounded = std::isfinite(sample) ? qBound(-1.0f, sample, 1.0f) : 0.0f;
        stream << static_cast<qint16>(qRound(bounded * 32767.0f));
    }
    return wave;
}

Recognizer::Recognizer(QString modelPath) : m_modelPath(std::move(modelPath)) {}

Recognizer::~Recognizer()
{
    if (m_context) recognitionApi().destroy(m_context);
}

Result Recognizer::transcribe(const Request &request)
{
    const auto &api = recognitionApi();
    QString error;
    bool silent = false;
    const auto samples = captureSamples(request, error, silent);
    if (!error.isEmpty()) return {{}, error, true};
    if (samples.empty() || request.cancelled->load()) return {};

    if (silent) return {{}, {}, false, static_cast<double>(samples.size()) / QEmbySpeechRecognition::SampleRate};

    
    QMutexLocker lock(&m_mutex);
    if (request.cancelled->load()) return {};
    if (!m_context) {
        m_context = api.create(m_modelPath.toUtf8().constData(), runtimeRootPath().constData());
        if (!m_context)
            return {{}, QCoreApplication::translate("SpeechRecognition", "Could not load the Whisper model. Select a compatible GGML model under Settings → Plugins → AI subtitles.")};
        qInfo() << "[AI subtitles] Whisper model loaded";
    }
    if (request.cancelled->load()) return {};
    const double actualLength = static_cast<double>(samples.size()) / QEmbySpeechRecognition::SampleRate;
    const FrameEnergy energy = FrameEnergy::analyze(samples);
    struct Transcript {
        double start;
        double length;
        const FrameEnergy *energy;
        QList<Cue> cues;
    } transcript{request.start, qMin(request.length, actualLength), &energy, {}};
    const int availableCpuThreads = QThread::idealThreadCount();
    
    constexpr int maxInferenceThreads = 16;
    const int inferenceThreads = qBound(1, availableCpuThreads / 2, maxInferenceThreads);
    const QEmbySpeechRecognition::Inference inference{
        samples.data(), static_cast<int>(samples.size()), inferenceThreads,
        [](void *token) { return static_cast<std::atomic_bool *>(token)->load(); },
        request.cancelled.get(),
        [](void *data, std::int64_t startCs, std::int64_t endCs, const char *text) {
            auto &transcript = *static_cast<Transcript *>(data);
            double from = qBound(0.0, startCs * 0.01, transcript.length);
            double to = qBound(from, endCs * 0.01, transcript.length);
            const QString line = QString::fromUtf8(text).trimmed();
            if (to > from && !line.isEmpty()) {
                if (transcript.energy) transcript.energy->tighten(from, to, transcript.length);
                transcript.cues.append({transcript.start + from, transcript.start + to, line});
            }
        },
        &transcript
    };
    qInfo() << "[AI subtitles] Starting Whisper inference | threads" << inferenceThreads
            << "| available logical CPUs" << availableCpuThreads;
    QElapsedTimer inferenceTimer;
    inferenceTimer.start();
    const int status = api.transcribe(m_context, &inference);
    const bool cancelled = request.cancelled->load();
    qInfo() << "[AI subtitles] Whisper inference finished | elapsed ms" << inferenceTimer.elapsed()
            << "| status" << status << "| cancelled" << cancelled;
    if (cancelled) return {};
    if (status != 0) {
        qWarning() << "[AI subtitles] Whisper inference failed | status" << status;
        return {{}, QCoreApplication::translate("SpeechRecognition", "The local speech recognizer could not transcribe this audio.")};
    }
    return {std::move(transcript.cues), {}, false,
            static_cast<double>(samples.size()) / QEmbySpeechRecognition::SampleRate};
}
}
