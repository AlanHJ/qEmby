#pragma once

class QWidget;
namespace QEmbyPluginSettings { struct Ui; }

namespace PluginSettingsUtils {
const QEmbyPluginSettings::Ui &widgets();
const QEmbyPluginSettings::Ui &playbackWidgets();
QWidget *create(const char *pluginId, QWidget *parent);
}
