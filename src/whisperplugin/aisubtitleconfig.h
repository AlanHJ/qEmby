#pragma once

#include "../plugins/pluginstorageapi.h"

namespace AiSubtitleConfig {

inline constexpr char PlaybackSettingsTab[] = "ai/ui/playback_settings_tab";
inline constexpr char RuntimePackage[] = "ai/ui/runtime_package";
inline constexpr char RuntimeDirectory[] = "speech-runtimes";
inline constexpr char AiSubtitles[] = "ai/subtitles";
inline constexpr char AiProvider[] = "ai/provider";
inline constexpr char AiProfiles[] = "ai/profiles";
inline constexpr char AiLanguage[] = "ai/language";
inline constexpr char AiWhisperModel[] = "ai/whisper_model";
inline constexpr char AiWhisperModelDirectory[] = "ai/whisper_model_directory";
inline constexpr char AiSpeechOnline[] = "ai/speech_online";
inline constexpr char AiSpeechProvider[] = "ai/speech_provider";
inline constexpr char AiSpeechSettings[] = "ai/speech_settings";
inline constexpr char SubtitleAppearance[] = "ai/subtitle_appearance";
inline constexpr char SubtitleWindowGeometry[] = "ai/subtitle_window_geometry";
inline constexpr char RegenerateOnPlayback[] = "ai/regenerate_on_playback";
inline constexpr char KeepSourceSubtitles[] = "ai/keep_source_subtitles";

void bind(const QEmbyPluginStorage::Store &storage);
const QEmbyPluginStorage::Store &storage();

template<class T>
T get(const QString &key, const T &fallback = T())
{
    return storage().value(key, QVariant::fromValue(fallback)).template value<T>();
}

inline void set(const QString &key, const QVariant &value) { storage().setValue(key, value); }

}
