#pragma once

#include "../plugins/pluginstorageapi.h"

#include <QList>
#include <QMap>
#include <QSet>
#include <QStringList>
#include <optional>

class Anime4KShaderManager
{
public:
    enum Preset { Automatic, Fast, Balanced, Quality, Custom };
    struct ShaderChain {
        QStringList ids;
        QVariantList disabledRows;
        bool operator==(const ShaderChain &) const = default;
    };
    struct Settings {
        Preset preset = Automatic;
        bool animationOnly = true;
        ShaderChain customChain;
        QMap<Preset, ShaderChain> presetOverrides;

        bool usesAdaptiveQuality() const
        {
            return preset == Automatic && !presetOverrides.contains(Automatic);
        }
    };
    struct Shader {
        QString id;
        QString name;
        bool imported;
    };

    explicit Anime4KShaderManager(const QEmbyPluginStorage::Store &store);
    static QString settingsKey();
    Settings settings() const;
    void save(const Settings &settings) const;
    ShaderChain defaultChain(Preset preset) const;
    ShaderChain presetChain(const Settings &settings, Preset preset) const;
    std::optional<QStringList> resolvedChain(const Settings &settings, Preset preset) const;
    void setPresetChain(Settings &settings, const ShaderChain &chain) const;
    QList<Shader> catalog() const;
    QString resolve(const QString &id) const;
    static constexpr int RevealSteps = 128;
    QStringList prepareReveal() const;
    QString importShader(const QString &source) const;
    qsizetype removeImportedShaders(const QStringList &ids) const;

private:
    ShaderChain normalizeChain(const ShaderChain &chain, const QSet<QString> &removed = {}) const;

    const QEmbyPluginStorage::Store &m_store;
};
