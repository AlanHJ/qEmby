#include "subtitleappearance.h"
#include "aisubtitleconfig.h"

namespace {

QVariantMap loadProfiles()
{
    auto settings = AiSubtitleConfig::get<QVariantMap>(AiSubtitleConfig::SubtitleAppearance);
    if (settings.contains(QStringLiteral("embedded")) || settings.contains(QStringLiteral("window"))) return settings;

    
    const bool floating = settings.take(QStringLiteral("floating")).toBool();
    return {{QStringLiteral("floating"), floating}, {QStringLiteral("embedded"), settings},
            {QStringLiteral("window"), settings}};
}

}

SubtitleAppearance SubtitleAppearance::load()
{
    const auto profiles = loadProfiles();
    SubtitleAppearance result;
    result.floating = profiles.value(QStringLiteral("floating")).toBool();
    const auto values = profiles.value(result.floating ? QStringLiteral("window") : QStringLiteral("embedded")).toMap();
    result.fontFamily = values.value(QStringLiteral("font")).toString();
    result.size = qBound(12, values.value(QStringLiteral("size"), result.size).toInt(), 96);
    result.outline = qBound(0, values.value(QStringLiteral("outline"), result.outline).toInt(), 8);
    result.shadow = qBound(0, values.value(QStringLiteral("shadow"), result.shadow).toInt(), 8);
    result.vertical = qBound(5, values.value(QStringLiteral("vertical"), result.vertical).toInt(), 95);
    result.alignment = qBound(0, values.value(QStringLiteral("alignment"), result.alignment).toInt(), 2);
    result.backgroundOpacity = qBound(0, values.value(QStringLiteral("backgroundOpacity"), result.backgroundOpacity).toInt(), 100);
    const auto color = [&values](const QString &key, const QColor &fallback) {
        const QColor value(values.value(key).toString());
        return value.isValid() ? value : fallback;
    };
    result.textColor = color(QStringLiteral("textColor"), result.textColor);
    result.outlineColor = color(QStringLiteral("outlineColor"), result.outlineColor);
    result.shadowColor = color(QStringLiteral("shadowColor"), result.shadowColor);
    result.backgroundColor = color(QStringLiteral("backgroundColor"), result.backgroundColor);
    result.bold = values.value(QStringLiteral("bold"), result.bold).toBool();
    result.italic = values.value(QStringLiteral("italic"), result.italic).toBool();
    result.pinned = values.value(QStringLiteral("pinned"), result.pinned).toBool();
    result.locked = values.value(QStringLiteral("locked"), result.locked).toBool();
    return result;
}

void SubtitleAppearance::setFloatingMode(bool floating)
{
    auto profiles = loadProfiles();
    profiles.insert(QStringLiteral("floating"), floating);
    AiSubtitleConfig::set(AiSubtitleConfig::SubtitleAppearance, profiles);
}

void SubtitleAppearance::save() const
{
    auto profiles = loadProfiles();
    profiles.insert(floating ? QStringLiteral("window") : QStringLiteral("embedded"), QVariantMap{
        {QStringLiteral("font"), fontFamily}, {QStringLiteral("size"), size},
        {QStringLiteral("outline"), outline}, {QStringLiteral("vertical"), vertical},
        {QStringLiteral("shadow"), shadow}, {QStringLiteral("alignment"), alignment},
        {QStringLiteral("backgroundOpacity"), backgroundOpacity},
        {QStringLiteral("textColor"), textColor.name()}, {QStringLiteral("outlineColor"), outlineColor.name()},
        {QStringLiteral("shadowColor"), shadowColor.name()}, {QStringLiteral("backgroundColor"), backgroundColor.name()},
        {QStringLiteral("bold"), bold}, {QStringLiteral("italic"), italic},
        {QStringLiteral("pinned"), pinned},
        {QStringLiteral("locked"), locked}
    });
    AiSubtitleConfig::set(AiSubtitleConfig::SubtitleAppearance, profiles);
}

QString SubtitleAppearance::assText(const QString &text, const QString &source) const
{
    const auto escape = [](QString value) {
        value.remove('\r');
        value.replace("\\", QStringLiteral("\\") + QChar(0x2060));
        value.replace("{", "\\{");
        value.replace("}", "\\}");
        value.replace("\n", "\\N");
        return value;
    };
    QString content = escape(text);
    if (!source.isEmpty()) {
        if (!content.isEmpty()) content += QStringLiteral("\\N");
        content += QStringLiteral("{\\fs%1}").arg(bilingualSourceSize()) + escape(source);
    }

    auto family = fontFamily;
    family.remove('\\').remove('{').remove('}').remove('\r').remove('\n');
    const auto font = family.isEmpty() ? QString() : QStringLiteral("\\fn%1").arg(family);
    const auto assColor = [](const QColor &color) {
        return QStringLiteral("&H%1%2%3&").arg(color.blue(), 2, 16, QLatin1Char('0'))
            .arg(color.green(), 2, 16, QLatin1Char('0')).arg(color.red(), 2, 16, QLatin1Char('0'));
    };
    const int anchor = (vertical <= 30 ? 7 : vertical <= 70 ? 4 : 1) + alignment;
    const int horizontal = alignment == 0 ? 64 : alignment == 2 ? 1216 : 640;
    return QStringLiteral("{\\an%1\\pos(%2,%3)\\fs%4\\bord%5\\shad%6\\b%7")
        .arg(anchor).arg(horizontal).arg(vertical * 720 / 100).arg(size).arg(outline).arg(shadow).arg(bold ? 1 : 0)
        + QStringLiteral("\\i%1").arg(italic ? 1 : 0)
        + QStringLiteral("\\1c%1\\3c%2\\4c%3%4}").arg(assColor(textColor), assColor(outlineColor),
                                                            assColor(shadowColor), font) + content;
}
