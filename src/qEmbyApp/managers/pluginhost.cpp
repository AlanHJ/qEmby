#include "pluginhost.h"

#include "../../plugins/pluginapi.h"
#include "../../plugins/pluginplaybackhudapi.h"
#include <config/configstore.h>
#include <QByteArray>
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QLibrary>
#include <QList>
#include <QSet>
#include <cstring>
#include <utility>

namespace PluginHost {
namespace {

const QString enabledPluginsKey = QStringLiteral("pluginHost/enabledIds");

const QList<const QEmbyPlugin::Descriptor *> &installedPlugins()
{
    static const auto plugins = [] {
        const QDir appDir(QCoreApplication::applicationDirPath());
#ifdef Q_OS_MACOS
        const QDir directory(appDir.absoluteFilePath(QStringLiteral("../PlugIns/qemby")));
#else
        const QDir directory(appDir.absoluteFilePath(QStringLiteral("plugins/qemby")));
#endif
        QList<const QEmbyPlugin::Descriptor *> loaded;
        QSet<QByteArray> ids;
        const auto files = directory.entryInfoList(QDir::Files | QDir::Readable | QDir::NoSymLinks, QDir::Name);
        for (const auto &file : files) {
            const auto path = file.absoluteFilePath();
            if (!QLibrary::isLibrary(path)) continue;
            QLibrary library(path);
            library.setLoadHints(QLibrary::ResolveAllSymbolsHint);
            if (!library.load()) {
                qWarning() << "[Plugins] Load failed" << file.fileName() << library.errorString();
                continue;
            }
            const auto entry = reinterpret_cast<QEmbyPlugin::Entry>(library.resolve(QEmbyPlugin::EntryPoint));
            const QEmbyPlugin::Descriptor *plugin = nullptr;
            if (entry) {
                try {
                    plugin = entry();
                } catch (...) {
                    qWarning() << "[Plugins] Entry point threw an exception" << file.fileName();
                }
            }
            if (!plugin || plugin->abiVersion != QEmbyPlugin::AbiVersion ||
                !plugin->id || !*plugin->id || !plugin->queryInterface) {
                qWarning() << "[Plugins] Incompatible plugin" << file.fileName()
                           << "| entry found" << bool(entry)
                           << "| descriptor ABI" << (plugin ? plugin->abiVersion : 0)
                           << "| expected ABI" << QEmbyPlugin::AbiVersion;
                library.unload();
                continue;
            }
            const QByteArray id(plugin->id);
            if (ids.contains(id)) {
                qWarning() << "[Plugins] Duplicate plugin ID" << id << file.fileName();
                library.unload();
                continue;
            }
            ids.insert(id);
            loaded.append(plugin);
            
            qInfo() << "[Plugins] Loaded" << id << file.fileName();
        }
        return loaded;
    }();
    return plugins;
}

}

const void *findInterface(const char *interfaceId, std::uint32_t version, const char *pluginId, InterfaceScope scope)
{
    for (const auto *plugin : installedPlugins()) {
        if (pluginId && std::strcmp(pluginId, plugin->id) != 0) continue;
        if (scope == InterfaceScope::Enabled && !isEnabled(QString::fromUtf8(plugin->id))) continue;
        try {
            if (const auto *api = plugin->queryInterface(interfaceId, version)) return api;
        } catch (...) {
            qWarning() << "[Plugins] Interface query threw an exception | plugin" << plugin->id
                       << "| interface" << interfaceId << "| version" << version;
        }
    }
    return nullptr;
}

const QEmbyPluginPlaybackHud::Provider *playbackHud(const char *pluginId)
{
    using namespace QEmbyPluginPlaybackHud;
    const auto *provider = static_cast<const Provider *>(
        findInterface(InterfaceId, InterfaceVersion, pluginId, InterfaceScope::Installed));
    return provider && provider->toggleLabel && *provider->toggleLabel ? provider : nullptr;
}

bool isInstalled(const char *pluginId)
{
    for (const auto *plugin : installedPlugins()) {
        if (std::strcmp(plugin->id, pluginId) == 0) return true;
    }
    return false;
}

bool isEnabled(const QString &pluginId)
{
    return ConfigStore::instance()->get<QStringList>(enabledPluginsKey).contains(pluginId);
}

void setEnabled(const QString &pluginId, bool enabled)
{
    auto *store = ConfigStore::instance();
    auto ids = store->get<QStringList>(enabledPluginsKey);
    if (ids.contains(pluginId) == enabled) return;
    if (enabled) ids.append(pluginId);
    else ids.removeAll(pluginId);
    store->set(enabledPluginsKey, ids);
    qInfo() << "[Plugins] Enabled state changed" << pluginId << enabled;
}

QStringList installedPluginIds()
{
    QStringList ids;
    for (const auto *plugin : installedPlugins()) ids.append(QString::fromUtf8(plugin->id));
    return ids;
}

void observeEnabled(const QString &pluginId, QObject *context, std::function<void(bool)> changed)
{
    QObject::connect(ConfigStore::instance(), &ConfigStore::valueChanged, context,
                     [pluginId, changed = std::move(changed)](const QString &key) {
        if (key == enabledPluginsKey) changed(isEnabled(pluginId));
    });
}

}
