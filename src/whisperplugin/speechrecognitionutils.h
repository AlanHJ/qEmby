#pragma once

#include "../plugins/pluginplaybackapi.h"
#include "../plugins/speechrecognitionapi.h"
#include <QByteArray>
#include <QVariantMap>
#include <QMutex>
#include <QTemporaryDir>
#include <atomic>
#include <memory>

namespace SpeechRecognitionUtils {
const QEmbySpeechRecognition::Api &recognitionApi();
bool isAvailable();

struct Cue {
    double start;
    double end;
    QString text;
};

struct SpectrumPreview {
    static constexpr int FrameMilliseconds = 80;
    void analyze(const std::vector<float> &samples);
    QList<QString> frames;
    std::atomic_bool ready{false};
};

struct Request {
    QString url;
    QVariantMap networkOptions;
    int audioId;
    double start;
    double length;
    std::shared_ptr<std::atomic_bool> cancelled;
    
    std::shared_ptr<QTemporaryDir> cachedClip;
    QEmbyPluginPlayback::CaptureAudio captureAudio;
    std::shared_ptr<SpectrumPreview> spectrum{};
};

struct Result {
    QList<Cue> cues;
    QString error;
    bool retryable = false;
    double duration = 0;
};

struct Wave {
    QByteArray data;
    QString error;
    double duration = 0;
};

Wave captureWave(const Request &request);

class Recognizer {
public:
    explicit Recognizer(QString modelPath);
    ~Recognizer();
    Result transcribe(const Request &request);
private:
    QString m_modelPath;
    QMutex m_mutex;
    void *m_context = nullptr;
};
}
