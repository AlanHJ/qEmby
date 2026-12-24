#include "windowsizesettings.h"
#include "moderncombobox.h"
#include "modernnumberinput.h"
#include "modernswitch.h"
#include "settingscard.h"
#include "settingssubpanel.h"
#include <config/config_keys.h>
#include <config/configstore.h>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <utility>

WindowSizeSettings::WindowSizeSettings(WindowUtils::WindowRole role, QWidget *parent)
    : QWidget(parent)
{
    const bool home = role == WindowUtils::WindowRole::Home;
    const bool embedded = role == WindowUtils::WindowRole::Embedded;
    const auto prefs = WindowUtils::windowPreferences(role);
    const QString icon = home ? ":/svg/dark/appearance-window-state.svg" : ":/svg/dark/window-player.svg";
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(16);

    auto *mode = new ModernComboBox(this);
    if (home) mode->addItem(tr("Default size"), "normal");
    if (embedded) mode->addItem(tr("Keep main window size"), "keep");
    mode->addItem(tr("Remember last state"), "remember");
    if (role == WindowUtils::WindowRole::Independent)
        mode->addItem(tr("Match main window size"), "keep");
    if (!home) mode->addItem(tr("Scale to video size"), "video");
    mode->addItem(tr("Custom size"), "custom");
    mode->addItem(tr("Maximized"), "maximized");
    mode->addItem(tr("Fullscreen"), "fullscreen");
    auto *group = new QVBoxLayout;
    group->setSpacing(0);
    layout->addLayout(group);
    const QString title = home ? tr("Startup Window State")
        : (embedded ? tr("Embedded Playback Window Size") : tr("Independent Playback Window Size"));
    const QString description = home ? tr("Choose how the main window opens after login")
        : (embedded ? tr("The main window returns to its previous size when playback ends")
                    : tr("Choose the size of the separate player window when it opens"));
    group->addWidget(new SettingsCard(icon, title, description, mode, prefs.modeKey, this, prefs.mode));

    auto *store = ConfigStore::instance();
    const auto addSubSettings = [layout, store](QVBoxLayout *parentLayout, const QString &key, const QString &choice) {
        auto *section = new SettingsSubPanel(parentLayout->parentWidget());
        parentLayout->addWidget(section);
        auto *fields = new QVBoxLayout;
        fields->setContentsMargins(0, 12, 0, 0);
        fields->setSpacing(layout->spacing());
        section->contentLayout()->addLayout(fields);
        connect(store, &ConfigStore::valueChanged, section,
                [section, key, choice](const QString &changed, const QVariant &value) {
                    if (changed == key) section->setExpanded(value.toString() == choice);
                });
        return std::make_pair(section, fields);
    };
    const auto addField = [](QVBoxLayout *fields, const QString &iconPath, const QString &name,
                             const QString &hint) {
        auto *panel = new SettingsSubPanel(iconPath, fields->parentWidget());
        auto *labels = new QVBoxLayout;
        labels->setSpacing(2);
        auto *titleLabel = new QLabel(name, panel);
        titleLabel->setObjectName("SettingsCardTitle");
        auto *hintLabel = new QLabel(hint, panel);
        hintLabel->setObjectName("SettingsCardDesc");
        hintLabel->setWordWrap(true);
        labels->addWidget(titleLabel);
        labels->addWidget(hintLabel);
        panel->contentLayout()->addLayout(labels, 1);
        fields->addWidget(panel);
        return panel;
    };
    const auto minimum = WindowUtils::minimumWindowSize(role);
    auto [customSection, dimensions] = addSubSettings(group, prefs.modeKey, QStringLiteral("custom"));
    ModernComboBox *aspect = nullptr;
    if (!home) {
        auto *panel = addField(dimensions, icon, tr("Playback window aspect ratio"),
                               tr("Link width and height when editing the custom size"));
        aspect = new ModernComboBox(panel);
        aspect->addItem(tr("Free"), QSize());
        aspect->addItem(tr("16:9"), QSize(16, 9));
        aspect->addItem(tr("16:10"), QSize(16, 10));
        aspect->addItem(tr("4:3"), QSize(4, 3));
        aspect->addItem(tr("21:9"), QSize(21, 9));
        aspect->addItem(tr("Lock current ratio"));
        panel->contentLayout()->addWidget(aspect, 0, Qt::AlignVCenter);
        const auto selectAspect = [aspect](QSize ratio) {
            const QSignalBlocker blocker(aspect);
            const int index = aspect->findData(ratio);
            aspect->setCurrentIndex(ratio.isEmpty() ? 0 : index >= 0 ? index : aspect->count() - 1);
        };
        selectAspect(prefs.customAspect);
        connect(store, &ConfigStore::valueChanged, aspect,
                [selectAspect, key = prefs.customAspectKey](const QString &changed, const QVariant &value) {
                    if (changed == key) selectAspect(value.toSize());
                });
        panel->initExpanded();
    }

    const auto addDimension = [fields = dimensions, addField, store](const QString &dimensionIcon,
                               const QString &title, const QString &description, const QString &configKey,
                               int initialValue, int lowerBound) {
        auto *panel = addField(fields, dimensionIcon, title, description);
        auto *input = new ModernNumberInput(panel);
        input->setRange(lowerBound, WindowUtils::WindowPreferences::MaxDimension);
        panel->contentLayout()->addWidget(input, 0, Qt::AlignVCenter);
        input->setValue(initialValue);
        connect(store, &ConfigStore::valueChanged, input,
                [input, configKey](const QString &changed, const QVariant &value) {
                    if (changed != configKey) return;
                    const QSignalBlocker blocker(input);
                    input->setValue(value.toInt());
                });
        panel->initExpanded();
        return input;
    };
    auto *width = addDimension(":/svg/dark/window-width.svg", tr("Window width"), tr("Width in logical pixels"),
                               prefs.widthKey, prefs.customSize.width(), minimum.width());
    auto *height = addDimension(":/svg/dark/window-height.svg", tr("Window height"), tr("Height in logical pixels"),
                                prefs.heightKey, prefs.customSize.height(), minimum.height());

    const auto saveSize = [width, height, minimum, store, widthKey = prefs.widthKey, heightKey = prefs.heightKey,
                           aspectKey = prefs.customAspectKey](Qt::Orientation edited) {
        const QSize ratio = aspectKey.isEmpty() ? QSize() : store->get<QSize>(aspectKey);
        const auto size = WindowUtils::linkedWindowSize({width->value(), height->value()}, ratio, edited, minimum);
        const QSignalBlocker blockWidth(width);
        const QSignalBlocker blockHeight(height);
        width->setValue(size.width());
        height->setValue(size.height());
        store->set(widthKey, size.width());
        store->set(heightKey, size.height());
    };
    connect(width, &QSpinBox::valueChanged, this, [saveSize](int) { saveSize(Qt::Horizontal); });
    connect(height, &QSpinBox::valueChanged, this, [saveSize](int) { saveSize(Qt::Vertical); });
    if (aspect) {
        connect(aspect, &QComboBox::currentIndexChanged, this,
                [aspect, width, height, saveSize, store, key = prefs.customAspectKey](int) {
                    const auto selected = aspect->currentData();
                    const QSize ratio = selected.isValid() ? selected.toSize() : QSize(width->value(), height->value());
                    store->set(key, ratio);
                    saveSize(Qt::Horizontal);
                });
    }
    if (mode->currentData().toString() == "custom") customSection->initExpanded();

    if (!home) {
        auto [section, fields] = addSubSettings(group, prefs.modeKey, QStringLiteral("video"));
        auto *panel = addField(fields, icon, tr("Window scale"),
                               tr("Scale the window to %1%–%2% of the video size. Minimum %3 × %4.")
                                   .arg(WindowUtils::WindowPreferences::MinScalePercent)
                                   .arg(WindowUtils::WindowPreferences::MaxScalePercent)
                                   .arg(minimum.width()).arg(minimum.height()));
        auto *preset = new ModernComboBox(panel);
        for (int value : {50, 100, 150, 200})
            preset->addItem(tr("%1%").arg(value), value);
        preset->addItem(tr("Custom"), 0);
        auto *percent = new ModernNumberInput(panel);
        percent->setRange(WindowUtils::WindowPreferences::MinScalePercent,
                          WindowUtils::WindowPreferences::MaxScalePercent);
        percent->setSuffix(tr("%"));
        percent->setToolTip(tr("Enter a percentage from %1% to %2%")
                                .arg(percent->minimum()).arg(percent->maximum()));
        panel->contentLayout()->addWidget(preset, 0, Qt::AlignVCenter);
        panel->contentLayout()->addWidget(percent, 0, Qt::AlignVCenter);

        const auto showPercent = [preset, percent](int value) {
            const QSignalBlocker blockPreset(preset);
            const QSignalBlocker blockInput(percent);
            percent->setValue(value);
            const int index = preset->findData(percent->value());
            preset->setCurrentIndex(index < 0 ? preset->findData(0) : index);
            percent->setVisible(index < 0);
        };
        showPercent(prefs.scalePercent);
        connect(preset, &QComboBox::currentIndexChanged, panel,
                [preset, percent, store, key = prefs.scalePercentKey](int) {
                    const int value = preset->currentData().toInt();
                    percent->setVisible(value == 0);
                    if (value == 0) {
                        percent->setFocus(Qt::OtherFocusReason);
                        percent->selectAll();
                    } else {
                        store->set(key, value);
                    }
                });
        connect(percent, &QSpinBox::valueChanged, panel,
                [store, key = prefs.scalePercentKey](int value) { store->set(key, value); });
        connect(store, &ConfigStore::valueChanged, panel,
                [showPercent, percent, key = prefs.scalePercentKey](const QString &changed, const QVariant &value) {
                    if (changed == key && percent->value() != value.toInt()) showPercent(value.toInt());
                });
        panel->initExpanded();
        if (mode->currentData().toString() == "video") section->initExpanded();

        auto [fullscreenSection, fullscreenFields] = addSubSettings(group, prefs.modeKey, QStringLiteral("fullscreen"));
        auto *fullscreenPanel = addField(fullscreenFields, icon, tr("Fullscreen picture"),
                                         tr("Choose how the picture fits the screen during fullscreen playback"));
        auto *picture = new ModernComboBox(fullscreenPanel);
        picture->addItem(tr("Use player setting"), "player");
        picture->addItem(tr("Keep aspect ratio"), "fit");
        picture->addItem(tr("Stretch to fill"), "stretch");
        picture->setCurrentIndex(qMax(0, picture->findData(prefs.fullscreenScale)));
        fullscreenPanel->contentLayout()->addWidget(picture, 0, Qt::AlignVCenter);
        connect(picture, &QComboBox::currentIndexChanged, picture,
                [picture, store, key = prefs.fullscreenScaleKey](int) { store->set(key, picture->currentData()); });
        connect(store, &ConfigStore::valueChanged, picture,
                [picture, key = prefs.fullscreenScaleKey](const QString &changed, const QVariant &value) {
                    if (changed != key) return;
                    const QSignalBlocker blocker(picture);
                    picture->setCurrentIndex(qMax(0, picture->findData(value)));
                });
        fullscreenPanel->initExpanded();
        if (mode->currentData().toString() == "fullscreen") fullscreenSection->initExpanded();

        auto *once = new SettingsCard(":/svg/dark/window-player.svg", tr("Resize only for the first video"),
            tr("Turn off to reapply the window settings when switching videos"),
            new ModernSwitch(this), prefs.resizeOnceKey, this, true);
        layout->addWidget(once);
        const auto updateOnceVisibility = [once, embedded](const QString &choice) {
            once->setVisible(choice != "remember" && !(embedded && choice == "keep"));
        };
        updateOnceVisibility(prefs.mode);
        connect(store, &ConfigStore::valueChanged, once,
                [updateOnceVisibility, key = prefs.modeKey](const QString &changed, const QVariant &value) {
                    if (changed == key) updateOnceVisibility(value.toString());
                });
    }

    if (embedded) return;
    layout->addWidget(new SettingsCard(":/svg/dark/window-position.svg", tr("Remember window position"),
        tr("Restore the last position when the display is available"), new ModernSwitch(this),
        home ? ConfigKeys::HomeRememberPosition : ConfigKeys::PlayerRememberPosition, this, true));
}
