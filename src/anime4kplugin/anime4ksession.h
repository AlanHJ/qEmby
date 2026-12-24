#pragma once

#include "../plugins/pluginplaybackhudapi.h"
#include "anime4kshadermanager.h"

#include <QTimer>
#include <QElapsedTimer>
#include <QFuture>
#include <QSet>

class Anime4KSession final : public QEmbyPluginPlayback::Session
{
    Q_OBJECT
public:
    Anime4KSession(QObject *parent, QEmbyPluginPlayback::Host host);

    bool enabled() const override;
    void setEnabled(bool enabled) override;
    void setCoverage(double fraction);
    QString unavailableReason() const;
    void setSource(const QEmbyPluginPlayback::Source &source) override;
    void setAnimation(bool animation);
    QEmbyPluginPlayback::SettingsView createSettings(QWidget *surface) override;
    Anime4KShaderManager::Preset preset() const;
    void setPreset(Anime4KShaderManager::Preset preset);
    void playbackEvent(QEmbyPluginPlayback::Event event) override;
    void framePresented(double continuousHz);
    void propertyRead(const QString &name, const QVariant &value) override;
    void positionChanged(double) override {}
    void durationChanged(double) override {}
    void propertyChanged(const QString &, const QVariant &) override {}
    void commandCompleted(quint64 id, int error) override;
    void subtitleVisibilityChanged() override {}

signals:
    void adaptiveTierChanged(int tier);
    void availabilityChanged(const QString &reason);
    void shaderToggleStateChanged(QEmbyPluginPlaybackHud::QuickToggleState state);

private:
    using Preset = Anime4KShaderManager::Preset;
    enum Tier { NoShaders = -1, Lightweight = Preset::Automatic, Quality = Preset::Quality };

    void updateSampling();
    void requestSample();
    void adjustQuality();
    void resetSample();
    QFuture<std::optional<QStringList>> resolveTier(int tier) const;
    void requestTier(int tier);
    void writeRequestedTier(const QVariant &current);
    void tierFailed(int tier);
    void restoreShaders();
    void updateAppliedState(bool applied);
    void applyCoverage();
    QVariantList coveredShaders(QVariantList files) const;

    QEmbyPluginPlayback::Host m_host;
    Anime4KShaderManager m_shaders;
    Anime4KShaderManager::Settings m_settings;
    QTimer m_sampleTimer;
    QElapsedTimer m_presentationClock;
    double m_continuousHz = 0.0;
    int m_presentedFrames = 0;
    bool m_transitionInSample = false;
    QVariantMap m_sample;
    QVariantList m_addedShaders;
    QStringList m_revealFiles;
    bool m_preparingReveal = false;
    int m_coverage = Anime4KShaderManager::RevealSteps;
    QVariantList m_appliedChain;
    struct ShaderWrite {
        int tier;
        quint64 generation;
        QVariantList chain;
        QVariantList added;
        quint64 id = 0;
    };
    std::optional<ShaderWrite> m_write;
    int m_requestedTier = NoShaders;
    quint64 m_tierGeneration = 0;
    bool m_waitingForShaderList = false;
    bool m_resolvingShaders = false;
    QFuture<std::optional<QStringList>> m_preparedPreset;
    QStringList m_requestedFiles;
    QElapsedTimer m_tierClock;
    quint64 m_playbackId = 0;
    QSet<QString> m_pendingProperties;
    qlonglong m_lastDropCount = -1;
    int m_tier = NoShaders;
    int m_tierCeiling = Quality;
    int m_headroomSamples = 0;
    bool m_headroomTimed = false;
    int m_overloadSamples = 0;
    bool m_enabled = false;
    bool m_animation = false;
    bool m_hasVideoSource = false;
    bool m_compatibilityMode = false;
    QString m_lastReason;
    bool m_loaded = false;
    bool m_seeking = false;
    QString m_suspensionReason;
    bool m_shadersApplied = false;
};
