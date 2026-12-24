#pragma once

#include "pluginplaybackapi.h"

#include <QList>
#include <QStringList>

namespace QEmbyPluginStorage { struct Store; }

namespace QEmbyPluginPlaybackHud {

inline constexpr char InterfaceId[] = "org.qemby.plugin-playback-hud";
inline constexpr std::uint32_t InterfaceVersion = 1;



struct Provider {
    
    const char *toggleLabel;
    
    void (*setAnimation)(QEmbyPluginPlayback::Session *session, bool animation);
};

inline constexpr char OptionsInterfaceId[] = "org.qemby.plugin-playback-hud-options";
inline constexpr std::uint32_t OptionsInterfaceVersion = 1;

struct Choice {
    QString label;
    QVariant value;
    bool selected;
};

struct Options {
    
    const char *settingsLabel;
    const char *choicesLabel;
    QList<Choice> (*choices)(QEmbyPluginPlayback::Session *session);
    void (*select)(QEmbyPluginPlayback::Session *session, const QVariant &value);
};

inline constexpr char QuickToggleInterfaceId[] = "org.qemby.plugin-playback-hud-quick-toggle";
inline constexpr std::uint32_t QuickToggleInterfaceVersion = 2;

enum class QuickToggleState { Applied, Removed, Rejected };


struct QuickToggle {
    const char *icon;
    const char *activeIcon;
    void (*observeState)(QEmbyPluginPlayback::Session *session, QObject *context,
                         std::function<void(QuickToggleState)> changed);
};

inline constexpr char AvailabilityInterfaceId[] = "org.qemby.plugin-playback-availability";
inline constexpr std::uint32_t AvailabilityInterfaceVersion = 1;

struct Availability {
    
    void (*observe)(QEmbyPluginPlayback::Session *session, QObject *context,
                    std::function<void(const QString &)> changed);
};

inline constexpr char RevealInterfaceId[] = "org.qemby.plugin-playback-reveal";
inline constexpr std::uint32_t RevealInterfaceVersion = 1;


struct Reveal {
    void (*setCoverage)(QEmbyPluginPlayback::Session *session, double fraction);
};

inline constexpr char ShaderWarmupInterfaceId[] = "org.qemby.plugin-playback-shader-warmup";
inline constexpr std::uint32_t ShaderWarmupInterfaceVersion = 1;


struct ShaderWarmup {
    QStringList (*initialShaderFiles)(const QEmbyPluginStorage::Store &store);
};

inline constexpr char PresentationInterfaceId[] = "org.qemby.plugin-playback-presentation";
inline constexpr std::uint32_t PresentationInterfaceVersion = 1;


inline constexpr double TransitionActiveHz = -1.0;


struct Presentation {
    void (*framePresented)(QEmbyPluginPlayback::Session *session, double continuousHz);
};

}
