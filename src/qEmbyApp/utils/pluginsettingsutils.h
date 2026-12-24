#pragma once

class QWidget;
namespace QEmbyPluginSettings { struct Ui; }

namespace PluginSettingsUtils {
const QEmbyPluginSettings::Ui &widgets();
QWidget *create(const char *pluginId, QWidget *parent);
}
