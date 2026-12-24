#pragma once

#include <QStringList>
#include <cstdint>
#include <functional>

class QObject;
namespace QEmbyPluginPlaybackHud { struct Provider; }

namespace PluginHost {

enum class InterfaceScope { Enabled, Installed };



const void *findInterface(const char *interfaceId, std::uint32_t version, const char *pluginId = nullptr,
                          InterfaceScope scope = InterfaceScope::Enabled);
const QEmbyPluginPlaybackHud::Provider *playbackHud(const char *pluginId);
bool isInstalled(const char *pluginId);
QStringList installedPluginIds();
bool isEnabled(const QString &pluginId);
void setEnabled(const QString &pluginId, bool enabled);
void observeEnabled(const QString &pluginId, QObject *context, std::function<void(bool)> changed);

}
