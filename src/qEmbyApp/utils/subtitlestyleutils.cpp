#include "subtitlestyleutils.h"

#include "../components/mpvcontroller.h"
#include "subtitleoptionutils.h"

#include <QDebug>
#include <QMetaType>
#include <config/config_keys.h>
#include <config/configstore.h>

namespace SubtitleStyleUtils {

namespace {

using Kind = SubtitleOptionUtils::SliderKind;

int sliderValue(Kind kind, const char *key)
{
    const int fallback = SubtitleOptionUtils::sliderSpec(kind).defaultValue;
    const QVariant value = ConfigStore::instance()->get<QVariant>(QLatin1String(key), fallback);
    bool ok = false;
    const int number = value.toInt(&ok);
    return SubtitleOptionUtils::clampSliderValue(kind, ok ? number : fallback);
}

void applyOption(MpvController *controller, const QString &option, const QVariant &value)
{
    if (!controller->supportsOption(option) || controller->isOptionLockedByMpvConf(option)) {
        return;
    }

    const QVariant current = controller->getProperty(option);
    const bool sameFloat = current.typeId() == QMetaType::Double &&
        value.typeId() == QMetaType::Double && current.toFloat() == value.toFloat();
    if (current != value && !sameFloat) {
        controller->setProperty(option, value);
    }
}

} 

bool isSubtitleStyleKey(const QString &key)
{
    return key == QLatin1String(ConfigKeys::PlayerSubtitleFont) ||
           key == QLatin1String(ConfigKeys::PlayerSubtitleDelayMs) ||
           key == QLatin1String(ConfigKeys::PlayerSubtitleFontSize) ||
           key == QLatin1String(ConfigKeys::PlayerSubtitlePosition) ||
           key == QLatin1String(ConfigKeys::PlayerSubtitleOutlineSize) ||
           key == QLatin1String(ConfigKeys::PlayerSubtitleShadowOffset) ||
           key == QLatin1String(ConfigKeys::PlayerSubtitleScale) ||
           key == QLatin1String(ConfigKeys::PlayerSubtitleAssOverrideEnabled) ||
           key == QLatin1String(ConfigKeys::PlayerSubtitleAssOverrideMode);
}

bool matchesSelection(const QVariantList &tracks, int primaryId, int secondaryId)
{
    int selected = 0;
    bool primary = false, secondary = false;
    for (const auto &value : tracks) {
        const auto track = value.toMap();
        if (track.value(QStringLiteral("type")).toString() != QLatin1String("sub")) continue;
        if (!track.value(QStringLiteral("selected")).toBool()) continue;
        ++selected;
        const int id = track.value(QStringLiteral("id")).toInt();


        const int order = track.value(QStringLiteral("main-selection"), secondaryId > 0 ? -1 : 0).toInt();
        if (order == 0 && id > 0 && id == primaryId) primary = true;
        else if (order == 1 && id > 0 && id == secondaryId) secondary = true;
        else return false;
    }
    return primary == (primaryId > 0) && secondary == (secondaryId > 0) &&
           selected == int(primary) + int(secondary);
}

bool isAssTrack(const QVariantList &tracks, int trackId)
{
    if (trackId <= 0) {
        return false;
    }
    for (const QVariant &entry : tracks) {
        const QVariantMap track = entry.toMap();
        if (track.value(QStringLiteral("type")).toString() == QLatin1String("sub") &&
            track.value(QStringLiteral("id")).toInt() == trackId) {
            const QString codec = track.value(QStringLiteral("codec")).toString();
            return codec == QLatin1String("ass") || codec == QLatin1String("ssa");
        }
    }
    return false;
}

const QVariantMap &danmakuPrimarySubtitleOptions()
{
    static const QVariantMap options{
        {QStringLiteral("sub-ass-override"), QStringLiteral("no")},
        {QStringLiteral("sub-pos"), 100},
        {QStringLiteral("sub-delay"), 0.0}
    };
    return options;
}

void applyToController(MpvController *controller, bool danmakuOnPrimary, bool contentIsAss)
{
    if (!controller) {
        return;
    }

    auto *store = ConfigStore::instance();
    const QString font = SubtitleOptionUtils::normalizeFontFamily(
        store->get<QString>(ConfigKeys::PlayerSubtitleFont, SubtitleOptionUtils::defaultFontFamily()));
    const int size = sliderValue(Kind::FontSize, ConfigKeys::PlayerSubtitleFontSize);
    const double outline = sliderValue(Kind::OutlineSize, ConfigKeys::PlayerSubtitleOutlineSize) / 10.0;
    const double shadow = sliderValue(Kind::ShadowOffset, ConfigKeys::PlayerSubtitleShadowOffset) / 10.0;
    const double scale = sliderValue(Kind::ScalePercent, ConfigKeys::PlayerSubtitleScale) / 100.0;
    const int position = sliderValue(Kind::Position, ConfigKeys::PlayerSubtitlePosition);
    const double delay = sliderValue(Kind::DelayMs, ConfigKeys::PlayerSubtitleDelayMs) / 1000.0;

    const QString primaryModeOption = QStringLiteral("sub-ass-override");
    const QString secondaryModeOption = QStringLiteral("secondary-sub-ass-override");
    const QString contentModeOption = danmakuOnPrimary ? secondaryModeOption : primaryModeOption;
    const QString styleOverridesOption =
        controller->supportsOption(QStringLiteral("sub-ass-style-overrides"))
            ? QStringLiteral("sub-ass-style-overrides")
            : QStringLiteral("sub-ass-force-style");
    const bool confAssStyle = controller->isOptionLockedByMpvConf(styleOverridesOption) ||
        controller->isOptionLockedByMpvConf(QStringLiteral("sub-ass-styles"));

    const QString configuredModeOption =
        danmakuOnPrimary && controller->isOptionLockedByMpvConf(secondaryModeOption)
            ? secondaryModeOption : primaryModeOption;
    const bool confMode = controller->isOptionLockedByMpvConf(configuredModeOption);
    const QString uiMode = SubtitleOptionUtils::effectiveAssOverrideValue(
        store->get<bool>(ConfigKeys::PlayerSubtitleAssOverrideEnabled, false),
        store->get<QString>(ConfigKeys::PlayerSubtitleAssOverrideMode,
                            SubtitleOptionUtils::defaultAssOverrideMode()));
    QString contentMode = uiMode;
    if (confMode) {
        contentMode = controller->subtitleOptionBeforeDanmaku(configuredModeOption).toString();
    } else if (confAssStyle) {
        contentMode = QStringLiteral("yes");
    }

    
    
    const QString outlineOption = controller->supportsOption(QStringLiteral("sub-outline-size"))
        ? QStringLiteral("sub-outline-size") : QStringLiteral("sub-border-size");
    applyOption(controller, QStringLiteral("sub-font"), font);
    applyOption(controller, QStringLiteral("sub-font-size"), size);
    applyOption(controller, outlineOption, outline);
    applyOption(controller, QStringLiteral("sub-shadow-offset"), shadow);

    if (!danmakuOnPrimary) {
        controller->leaveDanmakuPrimarySubtitleProtection();
    }

    const auto applyTrackOption = [controller, danmakuOnPrimary](
        const QString &primary, const QString &secondary, const QVariant &value) {
        if (danmakuOnPrimary && controller->supportsOption(secondary)) {
            const QVariant effectiveValue = controller->isOptionLockedByMpvConf(primary)
                ? controller->subtitleOptionBeforeDanmaku(primary) : value;
            applyOption(controller, secondary, effectiveValue);
        } else if (!danmakuOnPrimary || primary == QLatin1String("sub-scale")) {
            applyOption(controller, primary, value);
        }
    };

    QVariantList overrides;
    if (contentIsAss && contentMode == QLatin1String("yes") && !confMode && !confAssStyle) {
        
        
        const auto addOverride = [&overrides](const QString &name, const QVariant &value) {
            overrides.append(QStringLiteral("%1=%2").arg(name, value.toString()));
        };
        const auto addStyleOverride = [controller, &addOverride](const QString &name, const QString &option,
                                                                const QVariant &value) {
            addOverride(name, controller->isOptionLockedByMpvConf(option)
                ? controller->getProperty(option) : value);
        };
        if (font != SubtitleOptionUtils::defaultFontFamily() ||
            controller->isOptionLockedByMpvConf(QStringLiteral("sub-font"))) {
            addStyleOverride(QStringLiteral("FontName"), QStringLiteral("sub-font"), font);
        }
        addStyleOverride(QStringLiteral("FontSize"), QStringLiteral("sub-font-size"), size);
        addStyleOverride(QStringLiteral("Outline"), outlineOption, outline);
        addStyleOverride(QStringLiteral("Shadow"), QStringLiteral("sub-shadow-offset"), shadow);
    }

    if (danmakuOnPrimary) {
        controller->enterDanmakuPrimarySubtitleProtection();
    }
    applyOption(controller, styleOverridesOption, overrides);
    applyOption(controller, contentModeOption, contentMode);
    applyTrackOption(QStringLiteral("sub-scale"), QStringLiteral("secondary-sub-scale"), scale);
    applyTrackOption(QStringLiteral("sub-pos"), QStringLiteral("secondary-sub-pos"),
                     contentIsAss && (contentMode == QLatin1String("scale") ||
                                      contentMode == QLatin1String("yes")) ? 100 : position);
    applyTrackOption(QStringLiteral("sub-delay"), QStringLiteral("secondary-sub-delay"), delay);

    qDebug() << "[Subtitle][Player] Apply style | ASS:" << contentIsAss
             << "| mode:" << contentMode << "| modeFromMpvConf:" << (confMode || confAssStyle)
             << "| danmakuOnPrimary:" << danmakuOnPrimary << "| scale:" << scale
             << "| delay:" << delay;
}

} 
