#pragma once

#include "../../plugins/pluginplaybackapi.h"

class MpvController;
class PlayerDanmakuController;

namespace PlaybackPluginUtils {
QEmbyPluginPlayback::Session *create(const QEmbyPluginPlayback::Provider &provider, const char *pluginId,
                                    MpvController *mpv, PlayerDanmakuController *danmaku, QObject *parent,
                                    std::function<void(const QString &)> notice);
}
