#pragma once

#include "../../plugins/pluginplaybackapi.h"

namespace PlayerAudioUtils {
std::vector<float> capture(const QEmbyPluginPlayback::AudioRequest &request, const std::atomic_bool &cancelled,
                           bool &failed);
}
