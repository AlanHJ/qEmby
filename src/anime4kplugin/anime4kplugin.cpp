#include "../plugins/pluginapi.h"
#include "../plugins/pluginplaybackhudapi.h"
#include "../plugins/pluginsettingsapi.h"
#include "anime4ksession.h"
#include "anime4ksettings.h"

#include <QCoreApplication>
#include <cstring>
#include <utility>

namespace {

const void *queryInterface(const char *id, std::uint32_t version)
{
    if (version == QEmbyPluginPlaybackHud::AvailabilityInterfaceVersion &&
        std::strcmp(id, QEmbyPluginPlaybackHud::AvailabilityInterfaceId) == 0) {
        static const QEmbyPluginPlaybackHud::Availability availability{
            [](QEmbyPluginPlayback::Session *session, QObject *context,
               std::function<void(const QString &)> changed) {
                auto *anime = static_cast<Anime4KSession *>(session);
                changed(anime->unavailableReason());
                QObject::connect(anime, &Anime4KSession::availabilityChanged, context, std::move(changed));
            }
        };
        return &availability;
    }
    if (version == QEmbyPluginPlaybackHud::RevealInterfaceVersion &&
        std::strcmp(id, QEmbyPluginPlaybackHud::RevealInterfaceId) == 0) {
        static const QEmbyPluginPlaybackHud::Reveal reveal{
            [](QEmbyPluginPlayback::Session *session, double fraction) {
                static_cast<Anime4KSession *>(session)->setCoverage(fraction);
            }
        };
        return &reveal;
    }
    if (version == QEmbyPluginPlaybackHud::PresentationInterfaceVersion &&
        std::strcmp(id, QEmbyPluginPlaybackHud::PresentationInterfaceId) == 0) {
        static const QEmbyPluginPlaybackHud::Presentation presentation{
            [](QEmbyPluginPlayback::Session *session, double continuousHz) {
                static_cast<Anime4KSession *>(session)->framePresented(continuousHz);
            }
        };
        return &presentation;
    }
    if (version == QEmbyPluginPlaybackHud::ShaderWarmupInterfaceVersion &&
        std::strcmp(id, QEmbyPluginPlaybackHud::ShaderWarmupInterfaceId) == 0) {
        static const QEmbyPluginPlaybackHud::ShaderWarmup warmup{
            [](const QEmbyPluginStorage::Store &store) {
                Anime4KShaderManager manager(store);
                const auto settings = manager.settings();
                return manager.resolvedChain(settings, settings.preset).value_or(QStringList{});
            }
        };
        return &warmup;
    }
    if (version == QEmbyPluginSettings::InterfaceVersion && std::strcmp(id, QEmbyPluginSettings::InterfaceId) == 0) {
        static const QEmbyPluginSettings::Provider settings{
            [](QWidget *parent, const QEmbyPluginSettings::Ui &ui, const QString &) -> QWidget * {
                return new Anime4KSettings(parent, ui);
            }
        };
        return &settings;
    }
    if (version == QEmbyPluginPlayback::InterfaceVersion &&
        std::strcmp(id, QEmbyPluginPlayback::InterfaceId) == 0) {
        static const QEmbyPluginPlayback::Provider playback{
            [](QObject *parent, QEmbyPluginPlayback::Host host) -> QEmbyPluginPlayback::Session * {
                return new Anime4KSession(parent, std::move(host));
            }
        };
        return &playback;
    }
    if (version == QEmbyPluginPlaybackHud::InterfaceVersion &&
        std::strcmp(id, QEmbyPluginPlaybackHud::InterfaceId) == 0) {
        static const QEmbyPluginPlaybackHud::Provider hud{
            QT_TRANSLATE_NOOP("PlaybackPlugin", "Anime4K"),
            [](QEmbyPluginPlayback::Session *session, bool animation) {
                static_cast<Anime4KSession *>(session)->setAnimation(animation);
            }
        };
        return &hud;
    }
    if (version == QEmbyPluginPlaybackHud::OptionsInterfaceVersion &&
        std::strcmp(id, QEmbyPluginPlaybackHud::OptionsInterfaceId) == 0) {
        using Preset = Anime4KShaderManager::Preset;
        static const QEmbyPluginPlaybackHud::Options options{
            QT_TRANSLATE_NOOP("PlaybackPlugin", "Anime4K Settings"),
            QT_TRANSLATE_NOOP("PlaybackPlugin", "Anime4K Preset"),
            [](QEmbyPluginPlayback::Session *session) {
                QList<QEmbyPluginPlaybackHud::Choice> choices;
                const auto current = static_cast<Anime4KSession *>(session)->preset();
                for (const auto preset : {Preset::Automatic, Preset::Fast, Preset::Balanced, Preset::Quality, Preset::Custom})
                    choices.append({Anime4KSettings::presetName(preset), static_cast<int>(preset), current == preset});
                return choices;
            },
            [](QEmbyPluginPlayback::Session *session, const QVariant &value) {
                const int preset = value.toInt();
                if (preset >= Preset::Automatic && preset <= Preset::Custom)
                    static_cast<Anime4KSession *>(session)->setPreset(static_cast<Preset>(preset));
            }
        };
        return &options;
    }
    if (version == QEmbyPluginPlaybackHud::QuickToggleInterfaceVersion &&
        std::strcmp(id, QEmbyPluginPlaybackHud::QuickToggleInterfaceId) == 0) {
        static const QEmbyPluginPlaybackHud::QuickToggle quickToggle{
            ":/svg/player/anime4k.svg",
            ":/svg/player/anime4k-active.svg",
            [](QEmbyPluginPlayback::Session *session, QObject *context,
               std::function<void(QEmbyPluginPlaybackHud::QuickToggleState)> changed) {
                QObject::connect(static_cast<Anime4KSession *>(session), &Anime4KSession::shaderToggleStateChanged,
                                 context, std::move(changed));
            }
        };
        return &quickToggle;
    }
    return nullptr;
}

}

extern "C" QEMBY_PLUGIN_EXPORT const QEmbyPlugin::Descriptor *qemby_plugin_v1()
{
    static const QEmbyPlugin::Descriptor plugin{
        QEmbyPlugin::AbiVersion, "org.qemby.anime4k", queryInterface
    };
    return &plugin;
}
