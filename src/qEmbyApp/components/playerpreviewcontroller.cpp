#include "playerpreviewcontroller.h"
#include "playerpreviewworker.h"

#include <config/config_keys.h>
#include <config/configstore.h>
#include <QDebug>
#include <QThread>
#include <QUrl>
#include <cmath>

using MpvPreviewUtils::RequestKind;

namespace {
int nearCacheToleranceSec(double duration)
{
    return duration >= 600.0 ? 2 : (duration >= 180.0 ? 1 : 0);
}

bool frameCoversPosition(int requestedSec, double actualSec, int position, double duration,
                         double *distance = nullptr)
{
    if (requestedSec == position) {
        if (distance) *distance = 0.0;
        return true;
    }
    const int nearToleranceSec = nearCacheToleranceSec(duration);
    const double maxKeyframeSpanSec = duration >= 600.0 ? 12.0 : 8.0;
    const bool hasActual = std::isfinite(actualSec) && actualSec >= 0.0;


    const bool inKeyframeSpan = hasActual && requestedSec >= actualSec &&
        (requestedSec - actualSec) <= maxKeyframeSpanSec &&
        position >= static_cast<int>(std::floor(actualSec)) &&
        position <= requestedSec;
    const double reqDist = std::abs(position - requestedSec);
    const double actDist = hasActual ? std::abs(position - actualSec) : 1e9;
    const bool inNearWindow = nearToleranceSec > 0 &&
        (reqDist <= nearToleranceSec || actDist <= nearToleranceSec);
    if (!inKeyframeSpan && !inNearWindow) return false;
    if (distance) *distance = inKeyframeSpan ? actDist : qMin(reqDist, actDist);
    return true;
}
}

PlayerPreviewController::PlayerPreviewController(QObject *parent)
    : QObject(parent)
{
    m_clock.start();
    qRegisterMetaType<MpvPreviewUtils::Request>();
    qRegisterMetaType<MpvPreviewUtils::Result>();
    m_frameTimer.setSingleShot(true);
    connect(&m_frameTimer, &QTimer::timeout, this, &PlayerPreviewController::startRequest);
    m_warmupTimer.setSingleShot(true);
    connect(&m_warmupTimer, &QTimer::timeout, this, &PlayerPreviewController::startWarmup);
    m_recoveryTimer.setSingleShot(true);
    connect(&m_recoveryTimer, &QTimer::timeout, this, &PlayerPreviewController::updateScheduling);
    connect(ConfigStore::instance(), &ConfigStore::valueChanged, this,
            [this](const QString &key, const QVariant &) {
                if (key == QLatin1String(ConfigKeys::PlayerHoverPreviewMode)) applyMode();
            });
    applyMode();
}

PlayerPreviewController::~PlayerPreviewController()
{
    logSummary();
    
    
    if (m_cancelled) m_cancelled->store(true);
    if (m_previewThread) emit shutdownRequested();
}

void PlayerPreviewController::ensureWorker()
{
    if (m_previewThread) return;
    m_previewThread = new QThread;
    m_previewThread->setObjectName(QStringLiteral("PlayerPreview"));
    auto *worker = new PlayerPreviewWorker;
    worker->moveToThread(m_previewThread);
    connect(this, &PlayerPreviewController::decodeRequested,
            worker, &PlayerPreviewWorker::decode, Qt::QueuedConnection);
    connect(this, &PlayerPreviewController::sessionResetRequested,
            worker, &PlayerPreviewWorker::reset, Qt::QueuedConnection);
    connect(this, &PlayerPreviewController::pauseRequested,
            worker, &PlayerPreviewWorker::pause, Qt::QueuedConnection);
    connect(this, &PlayerPreviewController::shutdownRequested,
            worker, &PlayerPreviewWorker::shutdown, Qt::QueuedConnection);
    connect(worker, &PlayerPreviewWorker::completed,
            this, &PlayerPreviewController::onFrameCompleted, Qt::QueuedConnection);
    
    connect(worker, &PlayerPreviewWorker::stopped,
            m_previewThread, &QThread::quit, Qt::DirectConnection);
    connect(m_previewThread, &QThread::finished, worker, &QObject::deleteLater);
    connect(m_previewThread, &QThread::finished, m_previewThread, &QObject::deleteLater);
    m_previewThread->start();
}

void PlayerPreviewController::onFrameCompleted(MpvPreviewUtils::Result result)
{
    m_requestActive = false;
    const bool wasWarmup = m_activeKind == RequestKind::Warmup;
    const bool wasAdvance = m_activeKind == RequestKind::Advance;
    const bool valid = m_enabled && m_activeGeneration == m_generation &&
                       m_cancelled && !m_cancelled->load();
    if (wasWarmup) {
        if (valid && result.error == 0) m_warmedUp = true;
        qDebug() << (valid && result.error == 0 ? "[PlayerPreview] Local session warmed up"
                                               : "[PlayerPreview] Warmup interrupted")
                 << "| generation:" << m_activeGeneration << "| cancelled:" << !valid
                 << "| stage:" << result.stage << "| error:" << result.error
                 << "| elapsedMs:" << m_requestClock.elapsed();
        if (!m_frameTimer.isActive() && m_requestedPosition >= 0) startRequest();
        else scheduleWarmupIfReady();
        return;
    }
    const bool current = valid && m_activePosition == m_requestedPosition;
    if (current && wasAdvance) {
        if (!result.image.isNull()) {
            emit frameChanged(result.image);
            m_frameTimer.start(0);
        } else {
            m_advance = false;
            emit pauseRequested();
            qDebug() << "[PlayerPreview] Motion stopped | stage:" << result.stage
                     << "| error:" << result.error;
        }
        return;
    }
    bool displayedFrame = false;
    if (valid && !wasAdvance) {
        if (result.image.isNull()) {
            m_workerPositionedAt = -1;
            m_failedRequests.insert(m_activePosition, new qint64(m_clock.elapsed() + 2000));
        } else {
            
            
            m_warmedUp = true;
            m_workerPositionedAt = m_activePosition;
            insertCachedFrame(m_activePosition, result.positionSeconds, result.image);
            m_failedRequests.remove(m_activePosition);
        }
        const bool displayable = !result.image.isNull() && m_requestedPosition >= 0 &&
            (current || frameCoversPosition(m_activePosition, result.positionSeconds,
                                            m_requestedPosition, m_mediaDuration));
        qDebug() << "[PlayerPreview] Frame completed | position:" << m_activePosition
                 << "| generation:" << m_activeGeneration
                 << "| available:" << !result.image.isNull() << "| error:" << result.error
                 << "| stage:" << result.stage << "| reusedSession:" << result.reusedSession
                 << "| actualPositionSec:" << result.positionSeconds
                 << "| displayed:" << displayable << "| exact:" << (current && displayable)
                 << "| elapsedMs:" << m_requestClock.elapsed();
        if (displayable) {
            displayedFrame = true;
            m_workerPositionedAt = m_requestedPosition;
            ++m_displayed;
            emit frameChanged(result.image);
            if (canAnimate()) {
                m_advance = true;
                m_frameTimer.start(300);
            }
        }
    } else {
        if (!wasAdvance && m_activeGeneration == m_generation) ++m_discarded;
        qDebug() << "[PlayerPreview] Discarded obsolete frame | position:" << m_activePosition
                 << "| motion:" << wasAdvance
                 << "| generation:" << m_activeGeneration
                 << "| elapsedMs:" << m_requestClock.elapsed();
    }
    if (!displayedFrame && !m_frameTimer.isActive() && m_requestedPosition >= 0) {
        if (!hasCachedFrame(m_requestedPosition)) {
            startRequest();
        } else if (canAnimate() && m_workerPositionedAt != m_requestedPosition) {
            m_frameTimer.start(250);
        }
    }
    scheduleWarmupIfReady();
}

void PlayerPreviewController::insertCachedFrame(int requestedSec, double actualSec, const QImage &image)
{
    for (int i = 0; i < m_frameCache.size(); ++i) {
        if (m_frameCache.at(i).requestedSec == requestedSec) {
            m_frameCache.removeAt(i);
            break;
        }
    }
    m_frameCache.append({image, requestedSec, actualSec});
    while (m_frameCache.size() > MaxCachedFrames) m_frameCache.removeFirst();
}

int PlayerPreviewController::findCachedFrameIndex(int position, double duration, bool *exactMatch) const
{
    if (exactMatch) *exactMatch = false;
    for (int i = m_frameCache.size() - 1; i >= 0; --i) {
        if (m_frameCache.at(i).requestedSec == position) {
            if (exactMatch) *exactMatch = true;
            return i;
        }
    }
    int bestIndex = -1;
    double bestDistance = 1e9;
    for (int i = m_frameCache.size() - 1; i >= 0; --i) {
        const auto &entry = m_frameCache.at(i);
        double dist = 1e9;
        if (!frameCoversPosition(entry.requestedSec, entry.actualSec, position, duration, &dist))
            continue;
        if (dist < bestDistance) {
            bestDistance = dist;
            bestIndex = i;
        }
    }
    return bestIndex;
}

const PlayerPreviewController::CachedFrame *PlayerPreviewController::findCachedFrame(
    int position, double duration, bool *exactMatch)
{
    const int index = findCachedFrameIndex(position, duration, exactMatch);
    if (index < 0) return nullptr;
    if (index != m_frameCache.size() - 1) m_frameCache.move(index, m_frameCache.size() - 1);
    return &m_frameCache.last();
}

bool PlayerPreviewController::hasCachedFrame(int position) const
{
    return findCachedFrameIndex(position, m_mediaDuration) >= 0;
}

void PlayerPreviewController::logSummary() const
{
    if (!m_hoverCount && !m_warmupAttempts) return;
    qInfo() << "[PlayerPreview] Session summary | generation:" << m_generation
            << "| hovers:" << m_hoverCount << "| cacheHits:" << m_cacheHits
            << "| hitPercent:" << (m_hoverCount ? 100.0 * m_cacheHits / m_hoverCount : 0.0)
            << "| anchors:" << m_anchorRequests << "| displayed:" << m_displayed
            << "| discarded:" << m_discarded << "| warmups:" << m_warmupAttempts;
}

void PlayerPreviewController::applyMode()
{
    const bool enabled = ConfigStore::instance()->get<QString>(
        ConfigKeys::PlayerHoverPreviewMode, QStringLiteral("time")) == QStringLiteral("preview");
    if (m_enabled == enabled) return;
    m_enabled = enabled;
    m_warmupTimer.stop();
    cancel();
    if (!enabled) {
        m_warmupAttempts = 0;
        m_healthyBuffer = m_lowBuffer = false;
        m_recoveryTimer.stop();
        m_warmedUp = false;
        m_workerPositionedAt = -1;
        m_frameCache.clear();
        m_failedRequests.clear();
        emit sessionResetRequested();
    } else {
        scheduleWarmupIfReady();
    }
    qDebug() << "[PlayerPreview] Mode changed | imagePreview:" << enabled;
    emit modeChanged();
}

void PlayerPreviewController::setSource(const QString &url, const QVariantMap &networkOptions)
{
    logSummary();
    m_hoverCount = m_cacheHits = m_anchorRequests = m_displayed = m_discarded = 0;
    m_recoveryTimer.stop();
    m_healthyBuffer = m_lowBuffer = m_relayThrottled = false;
    m_warmupAttempts = 0;
    m_warmupTimer.stop();
    m_warmupAllowed = false;
    m_warmedUp = false;
    interruptDecoding();
    m_requestedPosition = -1;
    m_workerPositionedAt = -1;
    m_mediaDuration = 0.0;
    emit frameChanged(QImage());
    ++m_generation;
    m_frameCache.clear();
    m_failedRequests.clear();
    emit sessionResetRequested();
    m_url = url;
    m_networkOptions = networkOptions;
    qDebug() << "[PlayerPreview] Source reset | generation:" << m_generation
             << "| available:" << !m_url.isEmpty();
}

void PlayerPreviewController::warmupLocalSource()
{
    m_warmupAllowed = true;
    scheduleWarmupIfReady();
}

bool PlayerPreviewController::needsBufferSample() const
{
    return m_enabled && !m_url.isEmpty() && (m_requestedPosition >= 0 ||
        (m_warmupAllowed && !m_warmedUp && m_warmupAttempts < 2 && QUrl(m_url).isLocalFile()));
}

bool PlayerPreviewController::canAnimate() const
{
    return m_enabled && !m_playbackBusy && !m_relayThrottled && !m_recoveryTimer.isActive() &&
           m_healthyBuffer;
}

bool PlayerPreviewController::canWarmup() const
{
    return m_enabled && !m_playbackBusy && !m_lowBuffer && !m_recoveryTimer.isActive() &&
           m_warmupAllowed && !m_warmedUp && m_warmupAttempts < 2 &&
           !m_requestActive && m_requestedPosition < 0 && QUrl(m_url).isLocalFile();
}

int PlayerPreviewController::requestDebounceMs(bool cached) const
{
    const int base = (m_relayThrottled || m_lowBuffer) ? 180 : 90;
    return cached ? qMax(250, base) : base;
}

void PlayerPreviewController::scheduleWarmupIfReady()
{
    if (canWarmup() && !m_warmupTimer.isActive())
        m_warmupTimer.start(m_warmupAttempts ? 1500 : 300);
}

void PlayerPreviewController::interruptDecoding()
{
    m_frameTimer.stop();
    m_advance = false;
    if (m_cancelled) m_cancelled->store(true);
    if (m_previewThread) emit pauseRequested();
}

void PlayerPreviewController::cancel()
{
    m_requestedPosition = -1;

    if (!m_enabled || !m_requestActive || m_activeKind != RequestKind::Warmup)
        interruptDecoding();
    emit frameChanged(QImage());
    scheduleWarmupIfReady();
}

void PlayerPreviewController::setPlaybackBusy(bool busy)
{
    if (m_playbackBusy == busy) return;
    m_playbackBusy = busy;
    if (busy) {
        m_healthyBuffer = m_lowBuffer = false;
        m_warmupTimer.stop();
        interruptDecoding();
    } else {
        updateScheduling();
    }
}

void PlayerPreviewController::setBufferSeconds(double seconds, bool fullyBuffered)
{
    if (m_playbackBusy || !m_enabled || m_url.isEmpty()) return;
    const bool healthy = fullyBuffered || seconds >= 2.0;
    const bool low = !fullyBuffered && seconds >= 0.0 && seconds < 1.0;
    if (healthy == m_healthyBuffer && low == m_lowBuffer) return;
    m_healthyBuffer = healthy;
    m_lowBuffer = low;
    qDebug() << "[PlayerPreview] Buffer policy | seconds:" << seconds
             << "| low:" << low << "| healthy:" << healthy << "| eof:" << fullyBuffered;
    updateScheduling();
}

void PlayerPreviewController::setRelayThrottled(bool throttled)
{
    if (m_relayThrottled == throttled || QUrl(m_url).isLocalFile()) return;
    m_relayThrottled = throttled;
    qDebug() << "[PlayerPreview] Relay throttled:" << throttled;
    updateScheduling();
}

void PlayerPreviewController::onCacheUnderrun(bool repeated)
{
    if (!m_enabled || m_url.isEmpty()) return;
    m_recoveryTimer.start(repeated ? 3000 : 1200);
    interruptDecoding();
    m_warmupTimer.stop();
    qDebug() << "[PlayerPreview] Yield after underrun | delayMs:" << m_recoveryTimer.interval();
}

void PlayerPreviewController::updateScheduling()
{
    if (!m_enabled || m_url.isEmpty() || m_playbackBusy || m_recoveryTimer.isActive()) return;
    if (!canAnimate() && m_advance) interruptDecoding();
    if (!canWarmup()) {
        m_warmupTimer.stop();
        if (m_requestActive && m_activeKind == RequestKind::Warmup)
            interruptDecoding();
    }
    if (m_requestedPosition < 0) {
        scheduleWarmupIfReady();
        return;
    }
    if (m_requestActive || m_frameTimer.isActive() || m_advance) return;
    if (m_workerPositionedAt == m_requestedPosition) {


        if (canAnimate()) {
            m_advance = true;
            m_frameTimer.start(300);
        }
        return;
    }
    const bool cached = hasCachedFrame(m_requestedPosition);
    if (cached && !canAnimate()) return;
    m_frameTimer.start(requestDebounceMs(cached));
}

void PlayerPreviewController::requestFrame(int position, double duration)
{
    if (!m_enabled || m_url.isEmpty() || !std::isfinite(duration) || duration <= 0.0) return;
    position = qMax(0, position);
    if (position == m_requestedPosition) return;
    m_mediaDuration = duration;
    ++m_hoverCount;
    m_warmupTimer.stop();
    if (m_advance) interruptDecoding();
    m_requestedPosition = position;
    m_targetSeconds = qBound(0.0, static_cast<double>(position), qMax(0.0, duration - 0.1));
    bool exactHit = false;
    const auto *cached = findCachedFrame(position, duration, &exactHit);
    if (cached) {
        ++m_cacheHits;
        qDebug() << "[PlayerPreview] Cache hit | position:" << position
                 << "| exact:" << exactHit << "| cachedSec:" << cached->requestedSec
                 << "| actualSec:" << cached->actualSec;
        emit frameChanged(cached->image);
    } else {
        emit frameChanged(QImage());
    }
    m_frameTimer.stop();
    if (m_playbackBusy || m_recoveryTimer.isActive() || isFailureCoolingDown(position) ||
        (cached && !canAnimate())) return;
    if (cached && m_workerPositionedAt == position && canAnimate()) {
        m_advance = true;
        m_frameTimer.start(300);
        return;
    }
    m_frameTimer.start(requestDebounceMs(cached != nullptr));
}

bool PlayerPreviewController::isFailureCoolingDown(int position) const
{
    const qint64 *retryAfter = m_failedRequests.object(position);
    return retryAfter && m_clock.elapsed() < *retryAfter;
}

void PlayerPreviewController::startWarmup()
{
    if (!canWarmup()) return;
    ++m_warmupAttempts;
    qDebug() << "[PlayerPreview] Local warmup started | generation:" << m_generation
             << "| attempt:" << m_warmupAttempts;
    dispatch(RequestKind::Warmup);
}

void PlayerPreviewController::startRequest()
{
    if (m_playbackBusy || m_recoveryTimer.isActive() || !m_enabled || m_url.isEmpty() ||
        m_requestedPosition < 0 || isFailureCoolingDown(m_requestedPosition)) return;
    if (m_requestActive) {
        if (m_activeKind == RequestKind::Warmup) {
            m_cancelled->store(true);
            return;
        }
        if (m_activeKind == RequestKind::Anchor) {
            if (std::abs(m_activePosition - m_requestedPosition) > nearCacheToleranceSec(m_mediaDuration))
                m_cancelled->store(true);
            return;
        }
        if (m_activePosition != m_requestedPosition)
            m_cancelled->store(true);
        return;
    }
    if (m_advance && !canAnimate()) {
        interruptDecoding();
        return;
    }
    if (!m_advance) {
        ++m_anchorRequests;
        qDebug() << "[PlayerPreview] Request frame | generation:" << m_generation
                 << "| position:" << m_requestedPosition;
    }
    dispatch(m_advance ? RequestKind::Advance : RequestKind::Anchor);
}

void PlayerPreviewController::dispatch(RequestKind kind)
{
    m_requestActive = true;
    if (kind != RequestKind::Warmup) m_workerPositionedAt = -1;
    ensureWorker();
    m_requestClock.start();
    m_activePosition = m_requestedPosition;
    m_activeGeneration = m_generation;
    m_cancelled = std::make_shared<std::atomic_bool>(false);
    m_activeKind = kind;
    const MpvPreviewUtils::Request request{m_url, m_networkOptions,
        kind == RequestKind::Warmup ? 0.0 : m_targetSeconds, m_cancelled, kind};
    emit decodeRequested(request);
}
