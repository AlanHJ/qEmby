#include "../plugins/aisubtitlesplugin.h"
#include "../plugins/pluginapi.h"
#include "../plugins/speechrecognitionapi.h"
#include "aisubtitlesettings.h"
#include "aisubtitleconfig.h"
#include "playeraisubtitlecontroller.h"

#include <whisper.h>
#include <cstring>
#include <utility>
#ifdef QEMBY_OFFICIAL_WHISPER
#include "officialruntime.h"
#include <QDebug>
#include <string>
#else
namespace {
bool bundledAvailable(const char *) { return true; }
}
#endif

namespace {

static_assert(WHISPER_SAMPLE_RATE == QEmbySpeechRecognition::SampleRate);

#ifdef QEMBY_OFFICIAL_WHISPER
struct Recognizer {
    const OfficialWhisper::Functions &runtime;
    whisper_context *context;
    std::string model;
    bool gpu;
};

whisper_context *openModel(const OfficialWhisper::Functions &runtime, const char *path, bool gpu)
{
    auto options = runtime.contextParams();
    options.use_gpu = gpu;
    return runtime.init(path, options);
}

void *create(const char *modelPathUtf8, const char *runtimeRoot)
{
    const auto *runtime = OfficialWhisper::load(runtimeRoot);
    if (!runtime) return nullptr;
    bool gpu = runtime->gpu;
    auto *context = openModel(*runtime, modelPathUtf8, gpu);
    if (!context && gpu) {
        qWarning() << "[Whisper runtime] GPU model initialization failed, trying CPU";
        gpu = false;
        context = openModel(*runtime, modelPathUtf8, false);
    }
    if (!context) return nullptr;
    qInfo() << "[Whisper runtime] Model initialized | GPU" << gpu;
    return new Recognizer{*runtime, context, modelPathUtf8, gpu};
}

void destroy(void *recognizer)
{
    auto *session = static_cast<Recognizer *>(recognizer);
    if (session->context) session->runtime.freeContext(session->context);
    delete session;
}
#else
void *create(const char *modelPathUtf8, const char *)
{
    auto options = whisper_context_default_params();
    options.use_gpu = false;
    return whisper_init_from_file_with_params(modelPathUtf8, options);
}

void destroy(void *recognizer)
{
    whisper_free(static_cast<whisper_context *>(recognizer));
}
#endif

int transcribe(void *recognizer, const QEmbySpeechRecognition::Inference *inference)
{
#ifdef QEMBY_OFFICIAL_WHISPER
    auto &session = *static_cast<Recognizer *>(recognizer);
    const auto &runtime = session.runtime;
#else
    const struct {
        decltype(&whisper_full_default_params) fullParams = whisper_full_default_params;
        decltype(&whisper_full) full = whisper_full;
        decltype(&whisper_full_n_segments) segments = whisper_full_n_segments;
        decltype(&whisper_full_get_segment_t0) start = whisper_full_get_segment_t0;
        decltype(&whisper_full_get_segment_t1) end = whisper_full_get_segment_t1;
        decltype(&whisper_full_get_segment_text) text = whisper_full_get_segment_text;
    } runtime;
    auto *context = static_cast<whisper_context *>(recognizer);
#endif
    auto params = runtime.fullParams(WHISPER_SAMPLING_BEAM_SEARCH);
    params.beam_search.beam_size = 3;
    params.n_threads = inference->threads;
    params.language = "auto";
    params.no_context = true;
    params.translate = false;
    params.token_timestamps = true;
    params.split_on_word = true;
    params.print_progress = false;
    params.print_realtime = false;
    params.print_timestamps = false;
    params.print_special = false;
    params.abort_callback = inference->cancelled;
    params.abort_callback_user_data = inference->cancelToken;
#ifdef QEMBY_OFFICIAL_WHISPER
    if (!session.context) return -1;
    int status = runtime.full(session.context, params, inference->samples, inference->sampleCount);
    if (status != 0 && session.gpu && !inference->cancelled(inference->cancelToken)) {
        qWarning() << "[Whisper runtime] GPU inference failed, trying CPU | status" << status;
        runtime.freeContext(session.context);
        session.gpu = false;
        session.context = openModel(runtime, session.model.c_str(), false);
        if (!session.context || inference->cancelled(inference->cancelToken)) return status;
        status = runtime.full(session.context, params, inference->samples, inference->sampleCount);
    }
    auto *context = session.context;
#else
    const int status = runtime.full(context, params, inference->samples, inference->sampleCount);
#endif
    if (status != 0 || inference->cancelled(inference->cancelToken)) return status;

    const int segments = runtime.segments(context);
    for (int i = 0; i < segments; ++i) {
        inference->segment(inference->segmentData, runtime.start(context, i), runtime.end(context, i), runtime.text(context, i));
    }
    return status;
}

const void *queryInterface(const char *id, std::uint32_t version)
{
    if (version == QEmbyPluginSettings::InterfaceVersion && std::strcmp(id, QEmbyPluginSettings::InterfaceId) == 0) {
        static const QEmbyPluginSettings::Provider settings{
            [](QWidget *parent, const QEmbyPluginSettings::Ui &ui, const QString &configDirectory) -> QWidget * {
                AiSubtitleConfig::bind(ui.storage);
                return new AiSubtitleSettings(parent, ui, configDirectory);
            }
        };
        return &settings;
    }
    if (version == QEmbyPluginPlayback::InterfaceVersion && std::strcmp(id, QEmbyPluginPlayback::InterfaceId) == 0) {
        static const QEmbyPluginPlayback::Provider playback{
            [](QObject *parent, QEmbyPluginPlayback::Host host) -> QEmbyPluginPlayback::Session * {
                AiSubtitleConfig::bind(host.ui.storage);
                return new PlayerAiSubtitleController(parent, std::move(host));
            }
        };
        return &playback;
    }
    if (version != QEmbySpeechRecognition::InterfaceVersion ||
        std::strcmp(id, QEmbySpeechRecognition::InterfaceId) != 0) return nullptr;
    return &SpeechRecognitionUtils::recognitionApi();
}

}

const QEmbySpeechRecognition::Api &SpeechRecognitionUtils::recognitionApi()
{
#ifdef QEMBY_OFFICIAL_WHISPER
    static const QEmbySpeechRecognition::Api api{OfficialWhisper::available, create, destroy, transcribe};
#else
    static const QEmbySpeechRecognition::Api api{bundledAvailable, create, destroy, transcribe};
#endif
    return api;
}

extern "C" QEMBY_PLUGIN_EXPORT const QEmbyPlugin::Descriptor *qemby_plugin_v1()
{
    static const QEmbyPlugin::Descriptor plugin{QEmbyPlugin::AbiVersion, QEmbyAiSubtitles::PluginId, queryInterface};
    return &plugin;
}
