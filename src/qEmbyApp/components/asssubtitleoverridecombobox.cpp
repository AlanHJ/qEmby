#include "asssubtitleoverridecombobox.h"

#include "../utils/subtitleoptionutils.h"

#include <QSignalBlocker>
#include <config/config_keys.h>
#include <config/configstore.h>

AssSubtitleOverrideComboBox::AssSubtitleOverrideComboBox(QWidget *parent)
    : ModernComboBox(parent)
{
    addItem(tr("Scale only (scale)"), QStringLiteral("scale"));
    addItem(tr("Base styles, keep effects (yes)"), QStringLiteral("yes"));
    addItem(tr("Force custom styles (force)"), QStringLiteral("force"));

    auto *store = ConfigStore::instance();
    selectStoredMode(store->get<QString>(ConfigKeys::PlayerSubtitleAssOverrideMode,
                                         SubtitleOptionUtils::defaultAssOverrideMode()));
    connect(this, &QComboBox::currentIndexChanged, this, [this, store](int index) {
        if (index >= 0) {
            store->set(ConfigKeys::PlayerSubtitleAssOverrideMode, itemData(index).toString());
        }
    });
    connect(store, &ConfigStore::valueChanged, this,
            [this](const QString &key, const QVariant &value) {
                if (key == QLatin1String(ConfigKeys::PlayerSubtitleAssOverrideMode)) {
                    selectStoredMode(value.toString());
                }
            });
}

void AssSubtitleOverrideComboBox::selectStoredMode(const QString &mode)
{
    const QSignalBlocker blocker(this);
    setCurrentIndex(findData(SubtitleOptionUtils::normalizeAssOverrideMode(mode)));
}
