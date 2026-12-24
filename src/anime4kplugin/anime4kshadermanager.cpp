#include "anime4kshadermanager.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSaveFile>
#include <QVariantMap>
#include <algorithm>

namespace {
const auto resourceRoot = QStringLiteral(":/plugins/anime4k/v4.0.1/");
const auto bundledPrefix = QStringLiteral("bundled/");
const auto customPrefix = QStringLiteral("custom/");

QString shaderName(const QString &id, const QString &prefix)
{
    if (!id.startsWith(prefix)) return {};
    const auto name = id.mid(prefix.size());
    if (name.contains(QLatin1Char('/')) || name.contains(QLatin1Char('\\')) ||
        !name.endsWith(QLatin1String(".glsl"), Qt::CaseInsensitive)) return {};
    return name;
}

bool writeShader(const QString &path, const QByteArray &data)
{
    if (data.isEmpty()) return false;
    QFile existing(path);
    if (existing.open(QIODevice::ReadOnly) && existing.readAll() == data) return true;
    existing.close();
    QSaveFile output(path);
    return output.open(QIODevice::WriteOnly) && output.write(data) == data.size() && output.commit();
}
QString readableShaderName(const QString &path) {
    QString name = QFileInfo(path).completeBaseName();
    name.replace(QLatin1Char('_'), QLatin1Char(' '));
    name.replace(QLatin1Char('-'), QLatin1Char(' '));
    return name;
}



int variantRank(const QString &fileName) {
    static const struct {
        const char *suffix;
        int rank;
    } kVariants[] = {
        {"_UL", 4}, {"_VL", 3}, {"_L", 2}, {"_M", 1}, {"_S", 0},
        {"VeryFast", 0}, {"Fast", 1}, {"HQ", 2},
    };
    const QString baseName = QFileInfo(fileName).completeBaseName();
    for (const auto &variant : kVariants) {
        if (baseName.endsWith(QLatin1String(variant.suffix))) {
            return variant.rank;
        }
    }
    return 9;
}





struct BundledOrder {
    int group = 9;
    int sub = 0;
    int variant = 9;
    QString fileName;

    bool operator<(const BundledOrder &other) const {
        if (group != other.group) {
            return group < other.group;
        }
        if (sub != other.sub) {
            return sub < other.sub;
        }
        if (variant != other.variant) {
            return variant < other.variant;
        }
        return fileName < other.fileName;
    }
};

BundledOrder bundledOrder(const QString &fileName) {
    BundledOrder order;
    order.fileName = fileName;
    if (fileName == QLatin1String("Anime4K_Clamp_Highlights.glsl")) {
        order.group = 0;
        return order;
    }
    if (fileName.startsWith(QLatin1String("Anime4K_Restore_CNN_Soft_"))) {
        order.group = 1;
        order.sub = 1;
    } else if (fileName.startsWith(QLatin1String("Anime4K_Restore_CNN_"))) {
        order.group = 1;
    } else if (fileName.startsWith(QLatin1String("Anime4K_Denoise_"))) {
        order.group = 2;
    } else if (fileName.startsWith(QLatin1String("Anime4K_Deblur_DoG"))) {
        order.group = 3;
    } else if (fileName.startsWith(QLatin1String("Anime4K_Deblur_"))) {
        order.group = 3;
        order.sub = 1;
    } else if (fileName.startsWith(QLatin1String("Anime4K_Thin_"))) {
        order.group = 4;
    } else if (fileName.startsWith(QLatin1String("Anime4K_Upscale_CNN_x2_"))) {
        order.group = 5;
    } else if (fileName.startsWith(
                   QLatin1String("Anime4K_Upscale_Denoise_CNN_x2_"))) {
        order.group = 5;
        order.sub = 1;
    } else if (fileName.startsWith(
                   QLatin1String("Anime4K_Upscale_Deblur_DoG_x2"))) {
        order.group = 5;
        order.sub = 2;
    } else if (fileName.startsWith(
                   QLatin1String("Anime4K_Upscale_Deblur_Original_x2"))) {
        order.group = 5;
        order.sub = 3;
    } else if (fileName.startsWith(QLatin1String("Anime4K_Upscale_DoG_x2"))) {
        order.group = 5;
        order.sub = 4;
    } else if (fileName.startsWith(QLatin1String("Anime4K_Upscale_DTD_x2"))) {
        order.group = 5;
        order.sub = 5;
    } else if (fileName.startsWith(
                   QLatin1String("Anime4K_Upscale_Original_x2"))) {
        order.group = 5;
        order.sub = 6;
    } else if (fileName.startsWith(QLatin1String("Anime4K_Darken_"))) {
        order.group = 6;
    } else if (fileName.startsWith(QLatin1String("Anime4K_AutoDownscalePre_"))) {
        order.group = 7;
    }
    if (order.variant == 9) {
        order.variant = variantRank(fileName);
    }
    return order;
}
}

Anime4KShaderManager::Anime4KShaderManager(const QEmbyPluginStorage::Store &store) : m_store(store)
{
}

QString Anime4KShaderManager::settingsKey()
{
    return QStringLiteral("plugins/org.qemby.anime4k/settings");
}

Anime4KShaderManager::Settings Anime4KShaderManager::settings() const
{
    const auto stored = m_store.value(settingsKey(), {}).toMap();
    const int preset = stored.value(QStringLiteral("preset"), Automatic).toInt();
    Settings result;
    result.preset = preset >= Automatic && preset <= Custom ? static_cast<Preset>(preset) : Automatic;
    result.animationOnly = stored.value(QStringLiteral("animationOnly"), true).toBool();
    result.customChain = normalizeChain({
        stored.value(QStringLiteral("customChain")).toStringList(),
        stored.value(QStringLiteral("disabledRows")).toList()
    });

    const auto overrides = stored.value(QStringLiteral("presetOverrides")).toMap();
    for (const auto builtIn : {Automatic, Fast, Balanced, Quality}) {
        const auto entry = overrides.value(QString::number(builtIn)).toMap();
        if (!entry.contains(QStringLiteral("shaders"))) continue;
        const auto chain = normalizeChain({entry.value(QStringLiteral("shaders")).toStringList(),
                                           entry.value(QStringLiteral("disabledRows")).toList()});
        if (chain != defaultChain(builtIn)) result.presetOverrides.insert(builtIn, chain);
    }
    return result;
}

void Anime4KShaderManager::save(const Settings &settings) const
{
    const auto custom = normalizeChain(settings.customChain);
    QVariantMap overrides;
    for (auto it = settings.presetOverrides.cbegin(); it != settings.presetOverrides.cend(); ++it) {
        const auto chain = normalizeChain(it.value());
        if (chain == defaultChain(it.key())) continue;
        overrides.insert(QString::number(it.key()), QVariantMap{
            {QStringLiteral("shaders"), chain.ids},
            {QStringLiteral("disabledRows"), chain.disabledRows}
        });
    }
    m_store.setValue(settingsKey(), QVariantMap{
        {QStringLiteral("preset"), static_cast<int>(settings.preset)},
        {QStringLiteral("animationOnly"), settings.animationOnly},
        {QStringLiteral("customChain"), custom.ids},
        {QStringLiteral("disabledRows"), custom.disabledRows},
        {QStringLiteral("presetOverrides"), overrides}
    });
}

Anime4KShaderManager::ShaderChain Anime4KShaderManager::normalizeChain(const ShaderChain &chain,
                                                                     const QSet<QString> &removed) const
{
    ShaderChain result;
    QHash<QString, qsizetype> firstRows;
    for (qsizetype row = 0; row < chain.ids.size(); ++row) {
        const auto &id = chain.ids.at(row);
        if (removed.contains(id)) continue;

        const bool disabled = chain.disabledRows.contains(QVariant::fromValue(row));
        const auto first = firstRows.constFind(id);
        if (first != firstRows.cend()) {
            if (!disabled) result.disabledRows.removeAll(QVariant::fromValue(*first));
            continue;
        }

        firstRows.insert(id, result.ids.size());
        if (disabled) result.disabledRows.append(QVariant::fromValue(result.ids.size()));
        result.ids.append(id);
    }
    return result;
}

Anime4KShaderManager::ShaderChain Anime4KShaderManager::defaultChain(Preset preset) const
{
    if (preset < Automatic || preset > Quality) return {};
    
    
    if (preset == Automatic)
        return {{bundledPrefix + QStringLiteral("Anime4K_Deblur_DoG.glsl")}, {}};
    const auto size = QStringLiteral("SML").at(preset - Fast);
    return {{
        bundledPrefix + QStringLiteral("Anime4K_Clamp_Highlights.glsl"),
        bundledPrefix + QStringLiteral("Anime4K_Restore_CNN_%1.glsl").arg(size),
        bundledPrefix + QStringLiteral("Anime4K_Upscale_CNN_x2_%1.glsl").arg(size)
    }, {}};
}

Anime4KShaderManager::ShaderChain Anime4KShaderManager::presetChain(const Settings &settings, Preset preset) const
{
    if (preset == Custom) return settings.customChain;
    const auto configured = settings.presetOverrides.constFind(preset);
    return configured == settings.presetOverrides.cend() ? defaultChain(preset) : configured.value();
}

std::optional<QStringList> Anime4KShaderManager::resolvedChain(const Settings &settings, Preset preset) const
{
    const auto chain = settings.usesAdaptiveQuality() ? defaultChain(preset) : presetChain(settings, preset);
    QStringList files;
    for (qsizetype row = 0; row < chain.ids.size(); ++row) {
        if (chain.disabledRows.contains(QVariant::fromValue(row))) continue;
        const QString file = resolve(chain.ids.at(row));
        if (file.isEmpty()) return std::nullopt;
        files.append(file);
    }
    return files;
}

void Anime4KShaderManager::setPresetChain(Settings &settings, const ShaderChain &chain) const
{
    if (settings.usesAdaptiveQuality()) return;
    const auto normalized = normalizeChain(chain);
    if (settings.preset == Custom) {
        settings.customChain = normalized;
    } else if (normalized == defaultChain(settings.preset)) {
        settings.presetOverrides.remove(settings.preset);
    } else {
        settings.presetOverrides.insert(settings.preset, normalized);
    }
}

QList<Anime4KShaderManager::Shader> Anime4KShaderManager::catalog() const
{
    auto bundled = QDir(resourceRoot).entryList({QStringLiteral("*.glsl")}, QDir::Files);
    std::sort(bundled.begin(), bundled.end(), [](const QString &left, const QString &right) {
        return bundledOrder(left) < bundledOrder(right);
    });
    const QDir custom(m_store.dataDirectory() + QStringLiteral("/plugins/org.qemby.anime4k/shaders/custom"));
    QList<Shader> shaders;
    for (const auto &name : bundled) shaders.append({bundledPrefix + name, readableShaderName(name), false});
    for (const auto &name : custom.entryList({QStringLiteral("*.glsl")}, QDir::Files | QDir::NoSymLinks))
        shaders.append({customPrefix + name, readableShaderName(name), true});
    return shaders;
}

QString Anime4KShaderManager::resolve(const QString &id) const
{
    const QDir root(m_store.dataDirectory() + QStringLiteral("/plugins/org.qemby.anime4k/shaders"));
    const auto custom = shaderName(id, customPrefix);
    if (!custom.isEmpty()) {
        const QFileInfo file(root.filePath(customPrefix + custom));
        return file.isFile() && !file.isSymLink() ? file.absoluteFilePath() : QString();
    }
    const auto name = shaderName(id, bundledPrefix);
    if (name.isEmpty()) return {};
    QFile resource(resourceRoot + name);
    const auto target = root.absoluteFilePath(QStringLiteral("4.0.1/") + name);
    if (resource.open(QIODevice::ReadOnly) && root.mkpath(QStringLiteral("4.0.1")) &&
        writeShader(target, resource.readAll())) return target;
    qWarning() << "[Anime4K] Cannot extract bundled shader" << name;
    return {};
}

QStringList Anime4KShaderManager::prepareReveal() const
{
    const QDir dir(m_store.dataDirectory() + QStringLiteral("/plugins/org.qemby.anime4k/shaders/reveal-v1"));
    if (!dir.mkpath(QStringLiteral("."))) return {};
    const auto original = dir.absoluteFilePath(QStringLiteral("original.glsl"));
    if (!writeShader(original, R"(//!HOOK MAIN
//!BIND HOOKED
//!SAVE QEMBY_ORIGINAL
vec4 hook() { return HOOKED_tex(HOOKED_pos); }
)")) return {};

    
    
    QStringList paths{original};
    for (int step = 0; step < RevealSteps; ++step) {
        const auto path = dir.absoluteFilePath(QStringLiteral("edge-%1.glsl").arg(step));
        const auto shader = QByteArray(R"(//!HOOK MAIN
//!BIND HOOKED
//!SAVE QEMBY_EDGE
//!WIDTH %1
//!HEIGHT 1
vec4 hook() { return vec4(0.0); }

//!HOOK MAIN
//!BIND HOOKED
//!BIND QEMBY_ORIGINAL
//!BIND QEMBY_EDGE
vec4 hook() {
    float edge = (QEMBY_EDGE_size.x - 1.0) / %2.0;
    float x = HOOKED_pos.x;
    float original = smoothstep(edge - 0.006, edge + 0.006, x);
    if (edge <= 0.0) original = 1.0;
    return mix(HOOKED_tex(HOOKED_pos), QEMBY_ORIGINAL_tex(QEMBY_ORIGINAL_pos), original);
}
)").replace("%1", QByteArray::number(step + 1)).replace("%2", QByteArray::number(RevealSteps));
        if (!writeShader(path, shader)) return {};
        paths.append(path);
    }
    return paths;
}

QString Anime4KShaderManager::importShader(const QString &source) const
{
    const QFileInfo info(source);
    if (!info.isFile() || info.suffix().compare(QStringLiteral("glsl"), Qt::CaseInsensitive) != 0) return {};
    QFile input(source);
    if (!input.open(QIODevice::ReadOnly)) return {};
    const QDir custom(m_store.dataDirectory() + QStringLiteral("/plugins/org.qemby.anime4k/shaders/custom"));
    if (!QDir().mkpath(custom.absolutePath())) return {};
    const auto base = info.completeBaseName();
    QString name = base + QStringLiteral(".glsl");
    for (int suffix = 1; custom.exists(name); ++suffix)
        name = QStringLiteral("%1_%2.glsl").arg(base).arg(suffix);
    return writeShader(custom.absoluteFilePath(name), input.readAll()) ? customPrefix + name : QString();
}

qsizetype Anime4KShaderManager::removeImportedShaders(const QStringList &ids) const
{
    QSet<QString> removed;
    for (const auto &id : ids) {
        if (!id.startsWith(customPrefix)) continue;
        const auto path = resolve(id);
        if (!path.isEmpty() && QFile::remove(path)) removed.insert(id);
    }
    if (removed.isEmpty()) return 0;

    const auto current = settings();
    auto updated = current;
    updated.customChain = normalizeChain(current.customChain, removed);
    for (auto &chain : updated.presetOverrides) chain = normalizeChain(chain, removed);
    if (updated.customChain != current.customChain || updated.presetOverrides != current.presetOverrides)
        save(updated);
    return removed.size();
}
