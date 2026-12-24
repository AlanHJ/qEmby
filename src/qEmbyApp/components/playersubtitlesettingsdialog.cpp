#include "playersubtitlesettingsdialog.h"

#include "asssubtitleoverridecombobox.h"
#include "moderncombobox.h"
#include "modernswitch.h"
#include "subtitleoptionslider.h"
#include "../utils/subtitleoptionutils.h"

#include <config/config_keys.h>
#include <config/configstore.h>

#include <QComboBox>
#include <QCoreApplication>
#include <QFont>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

namespace
{

ModernComboBox *createSubtitleFontComboBox(QWidget *surface, const QString &sample)
{
    auto *combo = new ModernComboBox(surface);
    combo->setObjectName("playerSubtitleFontCombo");
    combo->setPopupSurface(surface);
    combo->setFieldPopupFontPreview(sample);
    combo->setMaxVisibleItems(7);
    combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    combo->setMinimumWidth(80);
    combo->setMaxTextWidth(220);
    combo->addItem(QCoreApplication::translate("PlayerSubtitleSettingsDialog",
                                               "Auto"),
                   SubtitleOptionUtils::defaultFontFamily());

    const QStringList families = SubtitleOptionUtils::availableFontFamilies();
    for (const QString &family : families) {
        combo->addItem(family, family);
        QFont font;
        font.setFamily(family);
        combo->setItemData(combo->count() - 1, QVariant::fromValue(font), Qt::FontRole);
    }

    const QString currentFont = SubtitleOptionUtils::normalizeFontFamily(
        ConfigStore::instance()->get<QString>(
            ConfigKeys::PlayerSubtitleFont,
            SubtitleOptionUtils::defaultFontFamily()));
    if (combo->findData(currentFont) < 0) {
        combo->addItem(currentFont, currentFont);
    }

    const int currentIndex = combo->findData(currentFont);
    if (currentIndex >= 0) {
        combo->setCurrentIndex(currentIndex);
    }

    auto *store = ConfigStore::instance();
    QObject::connect(combo,
                     QOverload<int>::of(&QComboBox::currentIndexChanged), combo,
                     [combo, store](int index) {
                         store->set(ConfigKeys::PlayerSubtitleFont,
                                    combo->itemData(index).toString());
                     });
    QObject::connect(store, &ConfigStore::valueChanged, combo,
                     [combo](const QString &key, const QVariant &newValue) {
                         if (key != QLatin1String(ConfigKeys::PlayerSubtitleFont) ||
                             !combo) {
                             return;
                         }

                         const QString resolvedFont =
                             SubtitleOptionUtils::normalizeFontFamily(
                                 newValue.toString());
                         if (combo->findData(resolvedFont) < 0) {
                             combo->addItem(resolvedFont, resolvedFont);
                         }

                         QSignalBlocker blocker(combo);
                         const int index = combo->findData(resolvedFont);
                         if (index >= 0) {
                             combo->setCurrentIndex(index);
                         }
                     });

    return combo;
}

ModernSwitch *createAssOverrideSwitch(QWidget *surface)
{
    auto *toggle = new ModernSwitch(surface);
    toggle->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    auto *store = ConfigStore::instance();
    toggle->setChecked(
        store->get<bool>(ConfigKeys::PlayerSubtitleAssOverrideEnabled, false));

    QObject::connect(toggle, &ModernSwitch::toggled, toggle,
                     [store](bool checked) {
                         store->set(ConfigKeys::PlayerSubtitleAssOverrideEnabled,
                                    checked);
                     });
    QObject::connect(store, &ConfigStore::valueChanged, toggle,
                     [toggle](const QString &key, const QVariant &newValue) {
                         if (key !=
                                 QLatin1String(
                                     ConfigKeys::PlayerSubtitleAssOverrideEnabled) ||
                             !toggle) {
                             return;
                         }
                         QSignalBlocker blocker(toggle);
                         toggle->setChecked(newValue.toBool());
                     });
    return toggle;
}

} 

PlayerSubtitleSettingsDialog::PlayerSubtitleSettingsDialog(QWidget *parent)
    : PlayerOverlayDialog(parent, true)
{
    setSurfaceObjectName("playerSubtitleSettingsDialog");
    setTitle(tr("Subtitle Settings"));
    showAutoSaveHint();

    auto *body = contentLayout();
    body->setContentsMargins(20, 12, 20, 8);
    body->setSpacing(8);
    auto *form = new QGridLayout;
    form->setContentsMargins(0, 0, 0, 0);
    form->setHorizontalSpacing(12);
    form->setVerticalSpacing(6);
    form->setColumnStretch(1, 1);
    body->addLayout(form);

    const auto addSection = [form](const QString &text) {
        const int row = form->rowCount();
        auto *heading = new QLabel(text);
        heading->setObjectName("playerInspectorHeading");
        auto *rule = new QFrame;
        rule->setObjectName("playerInspectorRule");
        rule->setFixedHeight(1);
        auto *line = new QHBoxLayout;
        line->setSpacing(10);
        line->addWidget(heading);
        line->addWidget(rule, 1);
        form->addLayout(line, row, 0, 1, 3);
    };
    const auto addControl = [this, form](const QString &text, QWidget *control) {
        const int row = form->rowCount();
        auto *label = new QLabel(text);
        label->setObjectName("playerInspectorLabel");
        label->setBuddy(control);
        control->setAccessibleName(text);
        if (auto *slider = control->focusProxy()) slider->setAccessibleName(text);
        form->addWidget(label, row, 0);
        form->addWidget(control, row, 1);
        auto *resetButton = createSettingResetButton(text, form->parentWidget());
        form->addWidget(resetButton, row, 2, Qt::AlignVCenter);
        form->setRowMinimumHeight(row, 29);
        return resetButton;
    };
    using Kind = SubtitleOptionUtils::SliderKind;
    const auto addSlider = [this, &addControl](const QString &text, Kind kind, const QString &key) {
        auto *slider = new SubtitleOptionSlider(
            kind, key, contentLayout()->parentWidget(), SubtitleOptionSlider::Presentation::Inline);
        connect(addControl(text, slider), &QToolButton::clicked, slider, &SubtitleOptionSlider::resetToDefault);
    };

    addSection(tr("ASS Subtitles"));
    auto *assOverrideRow = new QWidget(surfaceWidget());
    auto *assOverrideLayout = new QHBoxLayout(assOverrideRow);
    assOverrideLayout->setContentsMargins(0, 0, 0, 0);
    assOverrideLayout->setSpacing(10);
    auto *assOverrideSwitch = createAssOverrideSwitch(assOverrideRow);
    auto *assOverrideMode = new AssSubtitleOverrideComboBox(assOverrideRow);
    assOverrideMode->setObjectName("assSubtitleOverrideModeCombo");
    assOverrideMode->setPopupSurface(surfaceWidget());
    assOverrideMode->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    assOverrideMode->setMinimumWidth(80);
    assOverrideMode->setMaxTextWidth(220);
    assOverrideMode->setEnabled(assOverrideSwitch->isChecked());
    assOverrideLayout->addWidget(assOverrideSwitch, 0, Qt::AlignVCenter);
    assOverrideLayout->addWidget(assOverrideMode, 1, Qt::AlignVCenter);
    auto *store = ConfigStore::instance();
    connect(store, &ConfigStore::valueChanged, assOverrideMode,
            [assOverrideMode](const QString &key, const QVariant &value) {
                if (key == QLatin1String(ConfigKeys::PlayerSubtitleAssOverrideEnabled)) {
                    assOverrideMode->setEnabled(value.toBool());
                }
            });
    connect(addControl(tr("Override ASS Styles"), assOverrideRow),
            &QToolButton::clicked, assOverrideRow, [store]() {
                store->set(ConfigKeys::PlayerSubtitleAssOverrideEnabled, false);
                store->set(ConfigKeys::PlayerSubtitleAssOverrideMode,
                           SubtitleOptionUtils::defaultAssOverrideMode());
            });
    auto *assOverrideHint = new QLabel(
        tr("The selected mode controls which styles apply. mpv.conf takes priority."),
        surfaceWidget());
    assOverrideHint->setObjectName("playerDialogTitleHint");
    assOverrideHint->setWordWrap(true);
    form->addWidget(assOverrideHint, form->rowCount(), 0, 1, 3);

    addSection(tr("Appearance"));
    auto *font = createSubtitleFontComboBox(surfaceWidget(), tr("ABC · 中文字符"));
    connect(addControl(tr("Font"), font), &QToolButton::clicked, font, [font]() {
        font->setCurrentIndex(font->findData(SubtitleOptionUtils::defaultFontFamily()));
    });
    addSlider(tr("Size"), Kind::FontSize, ConfigKeys::PlayerSubtitleFontSize);
    addSlider(tr("Scale"), Kind::ScalePercent, ConfigKeys::PlayerSubtitleScale);
    addSlider(tr("Outline"), Kind::OutlineSize, ConfigKeys::PlayerSubtitleOutlineSize);
    addSlider(tr("Shadow"), Kind::ShadowOffset, ConfigKeys::PlayerSubtitleShadowOffset);
    addSection(tr("Timing and placement"));
    addSlider(tr("Delay"), Kind::DelayMs, ConfigKeys::PlayerSubtitleDelayMs);
    addSlider(tr("Position"), Kind::Position, ConfigKeys::PlayerSubtitlePosition);

    setSurfacePreferredWidth(510);
}
