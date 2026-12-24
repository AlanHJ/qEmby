#pragma once

#include <QByteArray>
#include <QString>
#include <cstdint>
#include <optional>
#include <whisper.h>

namespace OfficialWhisper {

enum class Backend { Cpu, Cuda };
enum class RemoveResult { Removed, InUse, Failed };

struct Package {
    const char *build;
    const char *archive;
    std::int64_t size;
    const char *publishedAt;
};

struct Functions {
    decltype(&whisper_context_default_params) contextParams;
    decltype(&whisper_init_from_file_with_params) init;
    decltype(&whisper_free) freeContext;
    decltype(&whisper_full_default_params) fullParams;
    decltype(&whisper_full) full;
    decltype(&whisper_full_n_segments) segments;
    decltype(&whisper_full_get_segment_t0) start;
    decltype(&whisper_full_get_segment_t1) end;
    decltype(&whisper_full_get_segment_text) text;
    bool gpu;
};

const Functions *load(const char *runtimeRoot);
bool available(const char *runtimeRoot);
const Package *package(Backend backend);
Backend recommended();
bool installed(Backend backend, const char *runtimeRoot);

std::int64_t installedSize(Backend backend, const char *runtimeRoot);
bool install(Backend backend, const char *runtimeRoot, const char *archivePath);
RemoveResult removeRuntime(Backend backend, const char *runtimeRoot);
std::optional<QString> newerRelease(const QByteArray &response, const Package &package);

}
