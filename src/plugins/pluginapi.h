#pragma once

#include <cstdint>

#if defined(_WIN32)
#define QEMBY_PLUGIN_EXPORT __declspec(dllexport)
#else
#define QEMBY_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

namespace QEmbyPlugin {

inline constexpr std::uint32_t AbiVersion = 1;
inline constexpr char EntryPoint[] = "qemby_plugin_v1";





struct Descriptor {
    std::uint32_t abiVersion;
    const char *id;
    const void *(*queryInterface)(const char *interfaceId, std::uint32_t version);
};

using Entry = const Descriptor *(*)();

}
