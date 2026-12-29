#include "pluginsettingsutils.h"

#include "../components/elidedlabel.h"
#include "../components/moderncombobox.h"
#include "../components/moderndialogbase.h"
#include "../components/modernmessagebox.h"
#include "../components/modernslider.h"
#include "../components/modernswitch.h"
#include "../components/moderntoast.h"
#include "../components/playerfloatingdialog.h"
#include "../components/playeroverlaydialog.h"
#include "../components/settingscard.h"
#include "../components/settingssubpanel.h"
#include "../components/subtitlefontcombobox.h"
#include "../managers/pluginhost.h"
#include "../managers/thememanager.h"
#include "../../plugins/pluginsettingsapi.h"
#include <config/configstore.h>
#include <utils/securesecretbox.h>
#include <QFileInfo>
#include <QIcon>
#include <QPushButton>
#include <QToolButton>
#include <utility>

const QEmbyPluginSettings::Ui &PluginSettingsUtils::widgets()
{
    using namespace QEmbyPluginSettings;
    static const QEmbyPluginStorage::Store storage{
        [](const QString &key, const QVariant &fallback) { return ConfigStore::instance()->get<QVariant>(key, fallback); },
        [](const QString &key, const QVariant &value) { ConfigStore::instance()->set(key, value); },
        [] { return QFileInfo(ConfigStore::instance()->filePath()).absolutePath(); },
        [](QObject *context, std::function<void(const QString &)> changed) {
            QObject::connect(ConfigStore::instance(), &ConfigStore::valueChanged, context,
                             [changed = std::move(changed)](const QString &key) { changed(key); });
        },
        SecureSecretBox::encryptLocalSecret,
        SecureSecretBox::decryptLocalSecret
    };
    static const Ui ui{
        [](QWidget *parent, const QString &icon, const QString &title, const QString &description,
           QWidget *control, const QString &configKey, const QVariant &fallback) -> QWidget * {
            return new SettingsCard(icon, title, description, control, configKey, parent, fallback);
        },
        [](QWidget *parent, const QString &icon, QHBoxLayout **layout) -> QWidget * {
            auto *row = new SettingsSubPanel(icon, parent);
            *layout = row->contentLayout();
            return row;
        },
        [](QWidget *row) { static_cast<SettingsSubPanel *>(row)->initExpanded(); },
        [](QWidget *row, const QString &icon) { static_cast<SettingsSubPanel *>(row)->setIconPath(icon); },
        [](QWidget *parent) -> QComboBox * { return new ModernComboBox(parent); },
        [](QComboBox *combo, int index, const QString &icon) { static_cast<ModernComboBox *>(combo)->setItemIconPath(index, icon); },
        [](QComboBox *combo, QWidget *surface) { static_cast<ModernComboBox *>(combo)->setPopupSurface(surface); },
        [](QComboBox *combo, int width) { static_cast<ModernComboBox *>(combo)->setMaxTextWidth(width); },
        [](QWidget *parent) -> QAbstractButton * { return new ModernSwitch(parent); },
        [](QWidget *parent, bool title) -> QLabel * {
            auto *label = new ElidedLabel(parent);
            label->setTextFormat(Qt::PlainText);
            label->setObjectName(title ? QStringLiteral("SettingsCardTitle") : QStringLiteral("SettingsCardDesc"));
            return label;
        },
        [](QLabel *label, const QString &text) { static_cast<ElidedLabel *>(label)->setFullText(text); },
        [](QWidget *parent, const QString &text) {
            auto *button = new QPushButton(text, parent);
            button->setObjectName(QStringLiteral("SettingsCardButton"));
            return button;
        },
        [](QWidget *parent, const QString &title, QVBoxLayout **content) -> QDialog * {
            auto *dialog = new ModernDialogBase(parent);
            dialog->setTitle(title);
            *content = dialog->contentLayout();
            return dialog;
        },
        [](const QString &path) { return ThemeManager::getAdaptiveIcon(path); },
        [](QObject *context, void (*refresh)(void *), void *data) {
            QObject::connect(ThemeManager::instance(), &ThemeManager::themeChanged, context, [refresh, data] { refresh(data); });
        },
        [](QWidget *parent, const QString &title, const QString &message, const QString &accept, const QString &cancel) {
            return ModernMessageBox::question(parent, title, message, accept, cancel, ModernMessageBox::Danger);
        },
        [](const QString &message, int duration) { ModernToast::showMessage(message, duration); },
        [](QWidget *parent) -> QSlider * { return new ModernSlider(Qt::Horizontal, parent); },
        [](QWidget *surface, const QString &automaticLabel, const QString &previewText) -> QComboBox * {
            return new SubtitleFontComboBox(surface, automaticLabel, QString(), previewText, surface);
        },
        storage,
        [](const QString &settingName, QWidget *parent) -> QAbstractButton * {
            return PlayerOverlayDialog::createSettingResetButton(settingName, parent);
        }
    };
    return ui;
}

const QEmbyPluginSettings::Ui &PluginSettingsUtils::playbackWidgets()
{


    static const auto ui = [] {
        auto playback = widgets();
        playback.createDialog = [](QWidget *parent, const QString &title, QVBoxLayout **content) -> QDialog * {
            auto *dialog = new PlayerFloatingDialog(parent);
            dialog->setTitle(title);
            dialog->showAutoSaveHint();
            *content = dialog->contentLayout();
            return dialog;
        };
        playback.showMessage = [](const QString &message, int duration) {
            ModernToast::showMessage(message, duration, ModernToast::Appearance::Player);
        };
        return playback;
    }();
    return ui;
}

QWidget *PluginSettingsUtils::create(const char *pluginId, QWidget *parent)
{
    using namespace QEmbyPluginSettings;
    const auto *provider = static_cast<const Provider *>(PluginHost::findInterface(InterfaceId, InterfaceVersion, pluginId));
    if (!provider || !provider->create) return nullptr;
    const auto &ui = widgets();
    return provider->create(parent, ui, ui.storage.dataDirectory());
}
