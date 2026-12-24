#include "anime4ksession.h"

#include "../plugins/pluginsettingsapi.h"
#include "anime4ksettings.h"

#include <QDebug>
#include <QDir>
#include <QFutureWatcher>
#include <QStringList>
#include <QtConcurrentRun>
#include <algorithm>
#include <utility>

namespace {

const auto shaderOption = QStringLiteral("options/glsl-shaders");
const auto renderPasses = QStringLiteral("vo-passes");
const auto droppedFrames = QStringLiteral("frame-drop-count");
const auto videoParameters = QStringLiteral("video-params");
const auto gpuDumbMode = QStringLiteral("options/gpu-dumb-mode");
const auto paused = QStringLiteral("pause");
const auto buffering = QStringLiteral("paused-for-cache");
const auto frameRate = QStringLiteral("container-fps");
const auto playbackSpeed = QStringLiteral("speed");
const QStringList initialProperties{videoParameters, gpuDumbMode};
const QStringList sampleProperties{
    paused, buffering, videoParameters, gpuDumbMode, renderPasses, droppedFrames, frameRate, playbackSpeed
};

constexpr int sampleIntervalMs = 1500;
constexpr int upgradeSamples = 6;
constexpr int untimedUpgradeSamples = 8;
constexpr double cnnEntryBudgetFraction = 0.15;
constexpr double upgradeBudgetFraction = 0.30;
constexpr double downgradeBudgetFraction = 0.65;

}

Anime4KSession::Anime4KSession(QObject *parent, QEmbyPluginPlayback::Host host)
    : Session(parent), m_host(std::move(host)), m_shaders(m_host.ui.storage), m_settings(m_shaders.settings())
{
    m_sampleTimer.setInterval(sampleIntervalMs);
    connect(&m_sampleTimer, &QTimer::timeout, this, &Anime4KSession::requestSample);
    m_host.ui.storage.observe(this, [this](const QString &key) {
        if (key != Anime4KShaderManager::settingsKey()) return;
        m_settings = m_shaders.settings();
        m_preparedPreset = {};
        m_suspensionReason.clear();
        m_tierCeiling = Quality;
        m_sampleTimer.stop();
        resetSample();
        restoreShaders();
        updateSampling();
    });
}

QEmbyPluginPlayback::SettingsView Anime4KSession::createSettings(QWidget *surface)
{
    auto *view = new Anime4KSettings(surface, m_host.ui);
    connect(this, &Anime4KSession::adaptiveTierChanged, view, &Anime4KSettings::setAdaptiveTier);
    view->setAdaptiveTier(m_settings.usesAdaptiveQuality() ? m_tier : NoShaders);
    return {view, nullptr};
}

Anime4KShaderManager::Preset Anime4KSession::preset() const
{
    return m_settings.preset;
}

void Anime4KSession::setPreset(Preset preset)
{
    auto settings = m_shaders.settings();
    settings.preset = preset;
    m_shaders.save(settings);
}

bool Anime4KSession::enabled() const
{
    return m_enabled;
}

void Anime4KSession::setEnabled(bool enabled)
{
    if (!enabled) m_coverage = Anime4KShaderManager::RevealSteps;
    if (m_enabled == enabled) return;
    m_enabled = enabled;
    m_suspensionReason.clear();
    m_tierCeiling = Quality;
    updateSampling();
}

void Anime4KSession::setCoverage(double fraction)
{
    constexpr int steps = Anime4KShaderManager::RevealSteps;
    const int coverage = qRound(qBound(0.0, fraction, 1.0) * steps);
    if (coverage == m_coverage) return;
    m_coverage = coverage;
    if (m_revealFiles.isEmpty() && !m_preparingReveal && coverage == 0 && !m_enabled) {
        m_preparingReveal = true;
        auto *watcher = new QFutureWatcher<QStringList>(this);
        connect(watcher, &QFutureWatcher<QStringList>::finished, this, [this, watcher] {
            m_revealFiles = watcher->result();
            watcher->deleteLater();
            m_preparingReveal = false;
            if (m_revealFiles.isEmpty()) qWarning() << "[Anime4K] Cannot prepare wave shaders";
            updateSampling();
        });
        watcher->setFuture(QtConcurrent::run([manager = m_shaders] { return manager.prepareReveal(); }));
    }
    applyCoverage();
}

QVariantList Anime4KSession::coveredShaders(QVariantList files) const
{
    if (!files.isEmpty() && !m_revealFiles.isEmpty() && m_coverage < Anime4KShaderManager::RevealSteps) {
        files.prepend(m_revealFiles.first());
        files.append(m_revealFiles.at(m_coverage + 1));
    }
    return files;
}

void Anime4KSession::applyCoverage()
{
    
    
    if (m_write || m_waitingForShaderList || m_resolvingShaders || m_requestedTier != m_tier ||
        m_addedShaders.isEmpty() || m_revealFiles.isEmpty() || !m_host.ready()) return;
    const bool wrapped = m_addedShaders.first().toString() == m_revealFiles.first();
    if (m_coverage == Anime4KShaderManager::RevealSteps) {
        if (!wrapped) return;
    } else if (wrapped && m_addedShaders.last().toString() == m_revealFiles.at(m_coverage + 1)) {
        return;
    }
    m_waitingForShaderList = true;
    m_host.requestProperty(shaderOption);
}

void Anime4KSession::setSource(const QEmbyPluginPlayback::Source &source)
{
    if (m_playbackId != source.playbackId || source.url.isEmpty()) {
        m_loaded = false;
        m_seeking = false;
        m_suspensionReason.clear();
        m_compatibilityMode = false;
    }
    m_playbackId = source.playbackId;
    m_hasVideoSource = !source.url.isEmpty() && !source.live;
    updateSampling();
}

void Anime4KSession::setAnimation(bool animation)
{
    if (m_animation == animation) return;
    m_animation = animation;
    qDebug() << "[Anime4K] Animation classification" << animation;
    updateSampling();
}

void Anime4KSession::playbackEvent(QEmbyPluginPlayback::Event event)
{
    using QEmbyPluginPlayback::Event;
    switch (event) {
    case Event::Starting:
    case Event::Stopped:
        m_loaded = false;
        m_seeking = false;
        m_suspensionReason.clear();
        m_compatibilityMode = false;
        m_tierCeiling = Quality;
        break;
    case Event::Loaded:
        m_loaded = true;
        if (m_host.ready()) m_host.requestProperty(gpuDumbMode);
        break;
    case Event::Seeked:
        m_seeking = true;
        resetSample();
        return;
    case Event::Restarted:
        m_seeking = false;
        resetSample();
        break;
    }
    updateSampling();
}

QString Anime4KSession::unavailableReason() const
{
    if (!m_loaded) return tr("Anime4K requires a loaded video.");
    if (!m_hasVideoSource) return tr("Anime4K is unavailable for live streams.");
    if (m_compatibilityMode) return tr("Anime4K is unavailable in mpv compatibility mode.");
    if (m_settings.animationOnly && !m_animation) return tr("Anime4K is set to animation only.");
    if (!m_suspensionReason.isEmpty()) return m_suspensionReason;
    const auto chain = m_shaders.presetChain(m_settings, m_settings.preset);
    if (chain.ids.size() == chain.disabledRows.size()) return tr("No Anime4K shaders are enabled.");
    return {};
}

void Anime4KSession::updateSampling()
{
    const auto reason = unavailableReason();
    if (m_lastReason != reason) {
        m_lastReason = reason;
        emit availabilityChanged(reason);
    }
    
    
    if (!m_loaded || !m_hasVideoSource) {
        m_preparedPreset = {};
    } else if (!m_preparedPreset.isValid() && (!m_settings.animationOnly || m_animation) &&
               m_settings.preset != Preset::Custom && !m_settings.presetOverrides.contains(m_settings.preset)) {
        m_preparedPreset = resolveTier(m_settings.preset);
    }
    if (!m_enabled || !reason.isEmpty()) {
        m_sampleTimer.stop();
        resetSample();
        restoreShaders();
    } else if (!m_preparingReveal && !m_sampleTimer.isActive() && (m_tier == NoShaders || m_settings.usesAdaptiveQuality())) {
        m_sampleTimer.start();
        requestSample();
    }
}

void Anime4KSession::resetSample()
{
    m_transitionInSample = false;
    m_presentationClock.invalidate();
    m_continuousHz = 0.0;
    m_presentedFrames = 0;
    m_pendingProperties.clear();
    m_sample.clear();
    m_lastDropCount = -1;
    m_headroomSamples = 0;
    m_overloadSamples = 0;
}

void Anime4KSession::framePresented(double continuousHz)
{
    if (!m_sampleTimer.isActive() || m_tier == NoShaders || m_seeking) return;
    if (continuousHz == QEmbyPluginPlaybackHud::TransitionActiveHz) {
        m_transitionInSample = true;
        return;
    }
    if (!m_presentationClock.isValid() || m_continuousHz != continuousHz) {
        m_continuousHz = continuousHz;
        m_presentationClock.start();
        m_presentedFrames = 0;
    } else {
        ++m_presentedFrames;
    }
}

void Anime4KSession::requestSample()
{
    if (m_seeking || m_resolvingShaders || m_waitingForShaderList || m_write || !m_host.ready()) return;
    m_sample.clear();
    const auto &properties = m_tier == NoShaders ? initialProperties : sampleProperties;
    m_pendingProperties = QSet<QString>(properties.cbegin(), properties.cend());
    for (const auto &property : properties) m_host.requestProperty(property);
}

void Anime4KSession::propertyRead(const QString &name, const QVariant &value)
{
    if (name == gpuDumbMode && m_loaded) {
        
        const bool forced = value.metaType().id() == QMetaType::Bool
            ? value.toBool() : value.toString() == QLatin1String("yes");
        if (m_compatibilityMode != forced) {
            m_compatibilityMode = forced;
            if (forced && m_enabled) {
                setEnabled(false);
                emit shaderToggleStateChanged(QEmbyPluginPlaybackHud::QuickToggleState::Rejected);
                m_host.notice(unavailableReason());
            } else {
                updateSampling();
            }
            return;
        }
    }
    if (name == shaderOption) {
        if (!m_waitingForShaderList) return;
        m_waitingForShaderList = false;
        writeRequestedTier(value);
        return;
    }
    if (!m_pendingProperties.remove(name)) return;
    m_sample.insert(name, value);
    if (m_pendingProperties.isEmpty()) adjustQuality();
}

void Anime4KSession::adjustQuality()
{
    const auto video = m_sample.value(videoParameters).toMap();
    if (video.value(QStringLiteral("w")).toInt() <= 0 ||
        video.value(QStringLiteral("h")).toInt() <= 0) {
        resetSample();
        restoreShaders();
        return;
    }

    if (m_tier == NoShaders) {
        const bool adaptive = m_settings.usesAdaptiveQuality();
        if (!adaptive) m_sampleTimer.stop();
        qInfo() << "[Anime4K] Initial shader selection | preset:" << int(m_settings.preset)
                << "| adaptive:" << adaptive << "| video:" << video.value(QStringLiteral("w")).toInt()
                << "x" << video.value(QStringLiteral("h")).toInt();
        requestTier(m_settings.preset);
        return;
    }
    if (!m_settings.usesAdaptiveQuality()) {
        m_sampleTimer.stop();
        return;
    }
    if (m_transitionInSample || m_sample.value(paused).toBool() || m_sample.value(buffering).toBool()) {
        if (m_transitionInSample) qDebug() << "[Anime4K] Adaptive sample skipped during HUD transition";
        resetSample();
        return;
    }

    qint64 renderTimeNs = 0;
    const auto passes = m_sample.value(renderPasses).toMap().value(QStringLiteral("fresh")).toList();
    for (const auto &pass : passes) {
        renderTimeNs += pass.toMap().value(QStringLiteral("avg")).toLongLong();
    }
    const double fps = m_sample.value(frameRate).toDouble() * m_sample.value(playbackSpeed).toDouble();
    const double usage = renderTimeNs > 0 && fps > 0 ? renderTimeNs * fps / 1e9 : 0.0;
    bool hasDropCount = false;
    const auto dropCount = m_sample.value(droppedFrames).toLongLong(&hasDropCount);
    const auto drops = hasDropCount && m_lastDropCount >= 0 && dropCount >= m_lastDropCount
        ? dropCount - m_lastDropCount : -1;
    m_lastDropCount = hasDropCount ? dropCount : -1;

    
    
    const qint64 elapsed = m_presentationClock.isValid() ? m_presentationClock.elapsed() : 0;
    const double presented = elapsed >= sampleIntervalMs / 2 && m_presentedFrames > 0
        ? 1000.0 * m_presentedFrames / elapsed : 0.0;
    const double target = m_continuousHz > 0 ? m_continuousHz : std::min(60.0, fps);
    const double cadence = presented > 0 && target > 0 ? presented / target : 0.0;
    if (m_presentationClock.isValid()) m_presentationClock.restart();
    m_presentedFrames = 0;
    const bool dropped = drops >= 2;
    const bool slowSurface = cadence > 0 && cadence < 0.80;
    
    
    const bool overloaded = dropped || usage >= downgradeBudgetFraction ||
                            (m_tier > Lightweight && slowSurface);
    m_overloadSamples = overloaded ? m_overloadSamples + 1 : 0;
    const double upgradeLimit = m_tier == Lightweight ? cnnEntryBudgetFraction : upgradeBudgetFraction;
    
    
    const bool timed = usage > 0;
    if (m_headroomTimed != timed) m_headroomSamples = 0;
    m_headroomTimed = timed;
    const bool headroom = m_tier < m_tierCeiling && drops == 0 && fps > 0 &&
                          (timed ? usage <= upgradeLimit && cadence >= 0.95
                                 : renderTimeNs == 0 && cadence >= 0.98);
    m_headroomSamples = headroom ? m_headroomSamples + 1 : 0;
    qDebug() << "[Anime4K] Adaptive sample | tier:" << m_tier << "| presentedHz:" << presented
             << "| targetHz:" << target << "| budgetUsage:" << usage << "| outputDropsDelta:" << drops
             << "| gpuTiming:" << timed
             << "| overloadSamples:" << m_overloadSamples << "| headroomSamples:" << m_headroomSamples;
    if (m_overloadSamples >= 2) {
        qInfo() << "[Anime4K] Reducing shader cost" << "| tier" << m_tier
                << "| frame budget usage" << usage << "| dropping" << dropped;
        m_tierCeiling = m_tier - 1;
        if (m_tierCeiling < Lightweight) {
            m_suspensionReason = tr("Anime4K paused due to high rendering load.");
            updateSampling();
            m_host.notice(m_suspensionReason);
        } else {
            requestTier(m_tierCeiling);
        }
    } else if (m_headroomSamples >= (timed ? upgradeSamples : untimedUpgradeSamples)) {
        requestTier(m_tier + 1);
    }
}

QFuture<std::optional<QStringList>> Anime4KSession::resolveTier(int tier) const
{
    return QtConcurrent::run([manager = m_shaders, settings = m_settings, tier] {
        return manager.resolvedChain(settings, static_cast<Preset>(tier));
    });
}

void Anime4KSession::requestTier(int tier)
{
    const quint64 generation = ++m_tierGeneration;
    m_requestedTier = tier;
    m_resolvingShaders = false;
    m_waitingForShaderList = false;
    m_requestedFiles.clear();
    if (m_write || !m_host.ready()) return;
    if (tier == NoShaders && m_addedShaders.isEmpty()) {
        m_tier = NoShaders;
        return;
    }
    m_tierClock.start();
    if (tier == NoShaders) {
        m_waitingForShaderList = true;
        m_host.requestProperty(shaderOption);
        return;
    }
    const bool prepared = tier == m_settings.preset && m_preparedPreset.isValid() &&
        !m_preparedPreset.isCanceled();
    if (prepared && m_preparedPreset.isFinished()) {
        const auto files = m_preparedPreset.result();
        if (files) {
            m_requestedFiles = *files;
            m_waitingForShaderList = true;
            qDebug() << "[Anime4K] Using prefetched shader chain | tier:" << tier;
            m_host.requestProperty(shaderOption);
            return;
        }
        m_preparedPreset = {};
    }
    m_resolvingShaders = true;
    using Files = std::optional<QStringList>;
    auto *watcher = new QFutureWatcher<Files>(this);
    connect(watcher, &QFutureWatcher<Files>::finished, this, [this, watcher, generation, tier] {
        watcher->deleteLater();
        if (generation != m_tierGeneration) return;
        m_resolvingShaders = false;
        const auto files = watcher->result();
        if (!files) {
            tierFailed(tier);
            return;
        }
        m_requestedFiles = *files;
        m_waitingForShaderList = true;
        m_host.requestProperty(shaderOption);
    });
    watcher->setFuture(prepared && m_preparedPreset.isValid() ? m_preparedPreset : resolveTier(tier));
}

void Anime4KSession::writeRequestedTier(const QVariant &current)
{
    const int tier = m_requestedTier;
    if (m_write || (tier == NoShaders && m_addedShaders.isEmpty())) return;
    if (!current.isValid()) {
        qWarning() << "[Anime4K] mpv shader list is unavailable";
        tierFailed(tier);
        return;
    }
    QVariantList chain = current.toList();
    if (tier != NoShaders && !m_appliedChain.isEmpty() && chain != m_appliedChain) {
        qInfo() << "[Anime4K] Shader list changed outside the plugin";
        tierFailed(tier);
        return;
    }
    for (const auto &shader : std::as_const(m_addedShaders)) {
        const auto index = chain.lastIndexOf(shader);
        if (index >= 0) chain.removeAt(index);
    }

    QVariantList added;
    for (const auto &path : std::as_const(m_requestedFiles)) added.append(path);
    added = coveredShaders(added);
    chain.append(added);
    m_write = ShaderWrite{tier, m_tierGeneration, chain, added};
    if (tier != m_tier)
        qDebug() << "[Anime4K] Shader chain ready | tier:" << tier << "| shaders:" << added.size()
                 << "| prepareMs:" << m_tierClock.elapsed();
    if (chain == current.toList()) {
        commandCompleted(0, 0);
        return;
    }
    
    const QChar separator = QDir::listSeparator();
    QStringList paths;
    for (const auto &file : chain)
        paths.append(file.toString().replace(separator, QString(QLatin1Char('\\')) + separator));
    const auto operation = paths.isEmpty() ? QStringLiteral("clr") : QStringLiteral("set");
    m_write->id = m_host.commandAsync({QStringLiteral("no-osd"), QStringLiteral("change-list"),
                                       QStringLiteral("glsl-shaders"), operation, paths.join(separator)});
    if (!m_write->id) commandCompleted(0, -1);
}

void Anime4KSession::commandCompleted(quint64 id, int error)
{
    if (!m_write || id != m_write->id) return;
    auto write = std::move(*m_write);
    m_write.reset();
    if (error >= 0) {
        const bool coverageUpdate = m_tier == write.tier && write.tier != NoShaders &&
            write.generation == m_tierGeneration && m_shadersApplied && !write.added.isEmpty();
        m_tier = write.tier;
        m_addedShaders = std::move(write.added);
        m_appliedChain = m_addedShaders.isEmpty() ? QVariantList{} : std::move(write.chain);
        if (coverageUpdate) {
            if (m_coverage == Anime4KShaderManager::RevealSteps && !m_revealFiles.isEmpty() &&
                m_addedShaders.first().toString() != m_revealFiles.first())
                qDebug() << "[Anime4K] Wave finished | restored shader count:" << m_addedShaders.size();
            applyCoverage();
            return;
        }
        resetSample();
        if (m_tier != NoShaders) {
            if (!m_settings.usesAdaptiveQuality()) m_sampleTimer.stop();
            else if (m_sampleTimer.isActive()) m_sampleTimer.start();
        }
        qInfo() << "[Anime4K] Shader change completed | tier:" << m_tier << "| shaders:" << m_addedShaders.size()
                << "| elapsed (ms):" << m_tierClock.elapsed();
        emit adaptiveTierChanged(m_settings.usesAdaptiveQuality() && write.generation == m_tierGeneration
                                     ? m_tier : NoShaders);
        updateAppliedState(!m_addedShaders.isEmpty());
        if (m_enabled && write.generation == m_tierGeneration) applyCoverage();
    } else {
        qWarning() << "[Anime4K] Shader change failed | tier:" << write.tier << "| mpv error:" << error;
    }
    if (write.tier != m_requestedTier || (write.tier != NoShaders && write.generation != m_tierGeneration))
        requestTier(m_requestedTier);
    else if (error < 0) tierFailed(write.tier);
    else if (m_tier == NoShaders) {
        
        
        if (m_sampleTimer.isActive()) requestSample();
        else updateSampling();
    }
}

void Anime4KSession::tierFailed(int tier)
{
    if (tier == NoShaders) return;
    if (m_tier != NoShaders && tier > m_tier) {
        m_tierCeiling = m_tier;
        resetSample();
    } else {
        m_suspensionReason = tr("Anime4K shaders could not be applied.");
        updateSampling();
        m_host.notice(m_suspensionReason);
    }
}

void Anime4KSession::updateAppliedState(bool applied)
{
    if (m_shadersApplied == applied) return;
    m_shadersApplied = applied;
    using QEmbyPluginPlaybackHud::QuickToggleState;
    emit shaderToggleStateChanged(applied ? QuickToggleState::Applied : QuickToggleState::Removed);
}

void Anime4KSession::restoreShaders()
{
    requestTier(NoShaders);
}
