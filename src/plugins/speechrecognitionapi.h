#pragma once

#include <cstdint>

namespace QEmbySpeechRecognition {

inline constexpr int SampleRate = 16000;
inline constexpr char InterfaceId[] = "org.qemby.local-speech-recognition";
inline constexpr std::uint32_t InterfaceVersion = 2;



struct Inference {
    const float *samples;
    int sampleCount;
    int threads;
    bool (*cancelled)(void *);
    void *cancelToken;
    void (*segment)(void *, std::int64_t startCs, std::int64_t endCs, const char *text);
    void *segmentData;
};


struct Api {
    bool (*available)(const char *runtimeRootUtf8);
    void *(*create)(const char *modelPathUtf8, const char *runtimeRootUtf8);
    void (*destroy)(void *recognizer);
    int (*transcribe)(void *recognizer, const Inference *inference);
};

}
