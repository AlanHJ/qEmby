#include "httprangecache.h"
#include "../utils/httprangeutils.h"

#include <QDebug>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>
#include <utility>

namespace {
constexpr int maxUpstreamRequests = 3;
constexpr int maxReadAheadBlocks = 2; 
constexpr qint64 previewFairWaitMs = 750;
}

HttpRangeCache::HttpRangeCache(QNetworkAccessManager *network, QObject *parent)
    : QObject(parent), m_network(network)
{
    m_clock.start();
    m_previewDelay = new QTimer(this);
    m_previewDelay->setSingleShot(true);
    connect(m_previewDelay, &QTimer::timeout, this, &HttpRangeCache::schedule);
}

HttpRangeCache::~HttpRangeCache()
{
    clear();
}

std::shared_ptr<const HttpRangeCache::Block> HttpRangeCache::block(const QString &key)
{
    const auto job = m_jobs.value(key);
    if (job) return job->block;
    if (auto cached = m_blocks.object(key)) {
        if ((*cached)->expiresAt > m_clock.elapsed()) return *cached;
    }
    return {};
}

void HttpRangeCache::acquire(const QString &key, QNetworkRequest request, qint64 first,
                            QObject *consumer, bool preview, bool allowUnvalidatedStaticRange)
{
    if (consumer && !preview && m_pendingSeekDemand) {
        m_pendingSeekDemand = false;



        if (!m_alternating) {
            constexpr qint64 staleRegionBytes = 4 * HttpRangeUtils::BlockBytes;
            const auto keys = m_jobs.keys();
            for (const auto &other : keys) {
                const auto pending = m_jobs.value(other);
                if (other != key && pending && pending->consumers.isEmpty() &&
                    (pending->prefetch || pending->preview) &&
                    qAbs(pending->block->first - first) >= staleRegionBytes)
                    cancelDetachedFill(other);
            }
        }
    }
    auto job = m_jobs.value(key);
    if (job) {
        if (consumer && !preview && job->preview) {
            ++m_previewPromotions;
            if (!job->reply) job->request = request;
            qDebug() << "[HttpRangeCache] Preview promoted | offset:" << first
                     << "| inFlight:" << bool(job->reply) << "| received:" << job->block->data.size()
                     << "| ageMs:" << m_clock.elapsed() - job->queuedAtMs;
        }
        if (job->consumers.isEmpty() || !preview) job->preview = preview;
        job->consumers.insert(consumer, preview);
        if (!preview) job->discardOnRelease = false;
        if (!preview && job->prefetch) {
            ++m_prefetchJoins;
            job->prefetch = false;
        }
        ++m_joined;
    } else if (HttpRangeUtils::freshnessSeconds(request.rawHeader("Cache-Control"), {}) > 0 && block(key)) {
        ++m_hits;
        return;
    } else {
        job = std::make_shared<Job>();
        job->request = request;
        job->preview = preview;
        job->allowUnvalidatedStaticRange = allowUnvalidatedStaticRange;
        job->sequence = ++m_sequence;
        job->queuedAtMs = m_clock.elapsed();
        job->prefetch = !consumer;
        if (consumer) job->consumers.insert(consumer, preview);
        job->block = std::make_shared<Block>();
        job->block->first = first;
        job->block->data.reserve(HttpRangeUtils::BlockBytes);
        if (auto cached = m_blocks.object(key); cached && !(*cached)->validator.isEmpty()) {
            job->staleBlock = *cached;
        }
        m_jobs.insert(key, job);
    }
    schedule();
}

void HttpRangeCache::prefetch(QString key, QNetworkRequest request, qint64 first, qint64 end)
{
    
    while (first <= end && !m_jobs.contains(key)) {
        const auto cached = block(key);
        if (!cached) break;
        if (cached->last >= end) return;
        first = cached->last + 1;
        key = HttpRangeUtils::blockKey(request, first);
    }
    if (first > end) return;
    const auto existing = m_jobs.value(key);
    if (existing && !existing->previewOnly()) {
        existing->prefetchEnd = qMax(existing->prefetchEnd, end);
        return;
    }
    int readAheadBlocks = 0;
    for (const auto &job : m_jobs) {
        if (job->prefetch) ++readAheadBlocks;
    }
    if (readAheadBlocks >= maxReadAheadBlocks) return;
    if (existing) {
        
        existing->prefetch = true;
        existing->prefetchEnd = end;
        schedule();
    } else {
        acquire(key, request, first, nullptr, false, true);
        if (const auto job = m_jobs.value(key)) job->prefetchEnd = end;
    }
}

void HttpRangeCache::schedule()
{
    if (m_scheduled) return;
    m_scheduled = true;
    QTimer::singleShot(0, this, [this]() { m_scheduled = false; dispatch(); });
}

void HttpRangeCache::dispatch()
{
    int active = 0, playbackDemands = 0, previews = 0;
    for (const auto &job : m_jobs) {
        if (!job->reply) continue;
        ++active;
        if (job->hasPlaybackDemand()) ++playbackDemands;
        if (job->previewOnly()) ++previews;
    }
    
    
    
    const qint64 now = m_clock.elapsed();
    while (true) {
        QString key;
        std::shared_ptr<Job> next;
        int nextPriority = 3;
        for (auto it = m_jobs.cbegin(); it != m_jobs.cend(); ++it) {
            const auto &job = it.value();
            if (job->reply || (job->previewOnly() &&
                (m_seeking || previews >= 1 || m_previewDelay->isActive()))) continue;
            if (!job->hasPlaybackDemand() &&
                (active >= maxUpstreamRequests || active - playbackDemands >= maxUpstreamRequests - 1))
                continue;
            const bool agedPreview = job->previewOnly() && now - job->queuedAtMs >= previewFairWaitMs;
            const int priority = job->hasPlaybackDemand() ? 0 : ((job->prefetch || agedPreview) ? 1 : 2);
            if (!next || priority < nextPriority ||
                (priority == nextPriority && job->sequence < next->sequence)) {
                next = job;
                key = it.key();
                nextPriority = priority;
            }
        }
        if (!next) break;
        if (active >= maxUpstreamRequests) {
            const auto detached = oldestDetachedFill();
            if (detached.isEmpty()) break;
            removeJob(detached);
            --active;
            ++m_demandReclaims;
        }
        auto request = next->request;
        request.setRawHeader("Range", "bytes=" + QByteArray::number(next->block->first) + "-" +
                             QByteArray::number(next->block->first + HttpRangeUtils::BlockBytes - 1));
        if (next->staleBlock) {
            request.setRawHeader("If-Range", QByteArray());
            const auto validator = next->staleBlock->validator;
            request.setRawHeader(validator.startsWith('"') ? "If-None-Match" : "If-Modified-Since", validator);
        }
        request.setPriority(next->hasPlaybackDemand() ? QNetworkRequest::HighPriority :
                            (next->prefetch ? QNetworkRequest::NormalPriority : QNetworkRequest::LowPriority));
        request.setTransferTimeout(15000);
        
        request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
        request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
        next->startedAtMs = m_clock.elapsed();
        next->reply = m_network->get(request);
        next->reply->setReadBufferSize(256 * 1024);
        connect(next->reply, &QNetworkReply::metaDataChanged, this, [this, key]() { receive(key, false); });
        connect(next->reply, &QNetworkReply::readyRead, this, [this, key]() { receive(key, false); });
        connect(next->reply, &QNetworkReply::finished, this, [this, key]() { receive(key, true); });
        ++m_fetches;
        if (next->prefetch) ++m_prefetches;
        qDebug() << "[HttpRangeCache] Fetch | offset:" << next->block->first << "| preview:" << next->preview
                 << "| prefetch:" << next->prefetch << "| queuedMs:" << next->startedAtMs - next->queuedAtMs;
        ++active;
        if (next->hasPlaybackDemand()) ++playbackDemands;
        if (next->previewOnly()) ++previews;
    }
}

void HttpRangeCache::receive(const QString &key, bool finished)
{
    const auto job = m_jobs.value(key);
    if (!job || !job->reply) return;
    auto *reply = job->reply.data();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 0 && !finished) return;
    if (status == 0) { fail(key, false, QStringLiteral("network-error")); return; }
    
    
    if (status >= 400) { fail(key, true, QStringLiteral("request-rejected")); return; }
    if (status == 304 && job->staleBlock) {
        if (!finished) return;
        auto cached = job->staleBlock;
        const auto returnedValidator = cached->validator.startsWith('"') ?
            reply->rawHeader("ETag") : reply->rawHeader("Last-Modified");
        if (reply->error() != QNetworkReply::NoError ||
            (!returnedValidator.isEmpty() && returnedValidator != cached->validator) ||
            HttpRangeUtils::forbidsCaching(reply->rawHeader("Cache-Control")) ||
            reply->rawHeader("Vary").contains('*') || reply->hasRawHeader("Set-Cookie")) {
            fail(key, true, QStringLiteral("invalid-revalidation"));
            return;
        }
        if (reply->hasRawHeader("Cache-Control")) cached->cacheControl = reply->rawHeader("Cache-Control");
        cached->expiresAt = m_clock.elapsed() + 1000 * HttpRangeUtils::freshnessSeconds(
            cached->cacheControl, reply->rawHeader("Age"));
        
        
        *job->block = *cached;
        qDebug() << "[HttpRangeCache] Revalidated | offset:" << cached->first;
        publishCompleted(key, job);
        return;
    }
    if (status >= 300 && status < 400 && !finished) return; 
    auto &data = *job->block;
    if (data.total < 0 && data.first == 0) {
        if (reply->bytesAvailable() < 7 && !finished) return;
        if (reply->peek(64).trimmed().startsWith("#EXTM3U")) {
            fail(key, true, QStringLiteral("playlist"));
            return;
        }
    }
    if (data.total < 0) {
        const auto type = reply->rawHeader("Content-Type");
        if (HttpRangeUtils::isPlaylist(reply->url(), type)) { fail(key, true, QStringLiteral("playlist")); return; }
        const auto range = HttpRangeUtils::contentRange(reply->rawHeader("Content-Range"));
        const auto encoding = reply->rawHeader("Content-Encoding").toLower();
        const auto etag = reply->rawHeader("ETag");
        const auto lastModified = reply->rawHeader("Last-Modified");
        const auto validator = HttpRangeUtils::strongValidator(etag, lastModified, reply->rawHeader("Date"));
        const auto cacheControl = reply->rawHeader("Cache-Control");
        const int freshness = HttpRangeUtils::freshnessSeconds(cacheControl, reply->rawHeader("Age"));
        
        
        
        const bool sessionOnly = validator.isEmpty() && job->allowUnvalidatedStaticRange &&
            freshness > 0 && !cacheControl.toLower().contains("must-revalidate") &&
            HttpRangeUtils::freshnessSeconds(job->request.rawHeader("Cache-Control"), {}) > 0 &&
            !job->request.hasRawHeader("If-Range");
        if (status != 206 || !range || range->first != data.first ||
            range->last != qMin(data.first + HttpRangeUtils::BlockBytes - 1, range->total - 1) ||
            (!encoding.isEmpty() && encoding != "identity") || (validator.isEmpty() && !sessionOnly) ||
            HttpRangeUtils::forbidsCaching(cacheControl) ||
            reply->rawHeader("Vary").contains('*') || reply->hasRawHeader("Set-Cookie") ||
            type.toLower().startsWith("text/") || type.toLower().contains("json")) {
            qInfo() << "[HttpRangeCache] Bypass | status:" << status << "| rangeValid:" << bool(range)
                    << "| validatorAvailable:" << !validator.isEmpty()
                    << "| staticSessionAllowed:" << job->allowUnvalidatedStaticRange
                    << "| freshnessSec:" << freshness
                    << "| noStore:" << HttpRangeUtils::forbidsCaching(cacheControl)
                    << "| setsCookie:" << reply->hasRawHeader("Set-Cookie");
            fail(key, true, QStringLiteral("unsupported-response"));
            return;
        }
        data.total = range->total;
        data.last = range->last;
        data.validator = validator;
        if (sessionOnly) data.versionHint = etag.isEmpty() ? lastModified : etag;
        data.contentType = type;
        data.cacheControl = cacheControl;
        data.expiresAt = m_clock.elapsed() + freshness * 1000;
        if (sessionOnly) {
            qDebug() << "[HttpRangeCache] Static session block | offset:" << data.first
                     << "| versionHintAvailable:" << !data.versionHint.isEmpty();
        }
    }
    const auto chunk = reply->readAll();
    if (!chunk.isEmpty()) {
        if (data.data.isEmpty() && job->allowUnvalidatedStaticRange && !job->previewOnly())
            recordResponseTime(m_clock.elapsed() - job->startedAtMs);
        emit upstreamBytes(chunk.size());
        if (data.data.size() + chunk.size() > data.last - data.first + 1) {
            fail(key, true, QStringLiteral("invalid-body-length"));
            return;
        }
        data.data.append(chunk);
    }
    if (finished) {
        if (reply->error() != QNetworkReply::NoError || data.data.size() != data.last - data.first + 1) {
            qWarning() << "[HttpRangeCache] Incomplete block | offset:" << data.first << "| error:" << reply->error();
            fail(key, false, QStringLiteral("incomplete-block"));
            return;
        }
        data.complete = true;
        ++m_completed;
        publishCompleted(key, job);
        return;
    }
    emit blockChanged(key);
}

void HttpRangeCache::publishCompleted(const QString &key, const std::shared_ptr<Job> &job)
{
    const auto &data = *job->block;
    const qint64 elapsed = m_clock.elapsed() - job->startedAtMs;
    if (elapsed >= 1000)
        qDebug() << "[HttpRangeCache] Slow block | offset:" << data.first << "| transferMs:" << elapsed;
    m_blocks.insert(key, new std::shared_ptr<Block>(job->block));
    
    emit blockChanged(key);
    if (m_jobs.value(key) != job) return;
    removeJob(key);
    if (data.last < job->prefetchEnd && data.last < data.total - 1 &&
        data.expiresAt > m_clock.elapsed()) {
        auto request = job->request;
        if (!data.validator.isEmpty()) request.setRawHeader("If-Range", data.validator);
        const qint64 next = data.last + 1;
        prefetch(HttpRangeUtils::blockKey(request, next), request, next,
                 qMin(job->prefetchEnd, data.total - 1));
    }
    schedule();
}

void HttpRangeCache::removeJob(const QString &key)
{
    const auto job = m_jobs.take(key);
    if (!job || !job->reply) return;
    auto *reply = job->reply.data();
    disconnect(reply, nullptr, this, nullptr);
    if (!reply->isFinished()) {
        ++m_aborted;
        reply->abort();
    }
    reply->deleteLater();
}

void HttpRangeCache::fail(const QString &key, bool fallback, const QString &reason)
{
    const auto job = m_jobs.value(key);
    const bool hasConsumers = job && !job->consumers.isEmpty();
    removeJob(key);
    schedule();
    if (hasConsumers) emit blockFailed(key, fallback, reason);
}

void HttpRangeCache::recordPlaybackOffset(qint64 offset)
{


    constexpr qint64 regionBytes = 4 * HttpRangeUtils::BlockBytes;
    if (m_lastOffset >= 0 && qAbs(offset - m_lastOffset) >= regionBytes) {
        const bool alternating = m_otherOffset >= 0 && qAbs(offset - m_otherOffset) < regionBytes;
        m_otherOffset = m_lastOffset;
        if (alternating != m_alternating) {
            m_alternating = alternating;
            updatePreviewPolicy();
            qDebug() << "[HttpRangeCache] Alternating reads:" << m_alternating
                     << "| highLatency:" << m_highLatency;
        }
    }
    m_lastOffset = offset;
}

void HttpRangeCache::recordResponseTime(qint64 firstByteMs)
{
    
    
    m_slowSamples = firstByteMs >= 400 ? qMin(2, m_slowSamples + 1) : 0;
    m_fastSamples = firstByteMs <= 200 ? qMin(3, m_fastSamples + 1) : 0;
    const bool previous = m_highLatency;
    if (m_slowSamples >= 2) m_highLatency = true;
    if (m_fastSamples >= 3) m_highLatency = false;
    updatePreviewPolicy();
    if (previous != m_highLatency)
        qInfo() << "[HttpRangeCache] Read strategy changed | continuous:" << prefersContinuousRead()
                << "| firstByteMs:" << firstByteMs;
}

void HttpRangeCache::updatePreviewPolicy()
{
    const bool throttled = prefersContinuousRead();
    if (throttled == m_previewThrottled) return;
    m_previewThrottled = throttled;
    emit previewThrottledChanged(throttled);
}

void HttpRangeCache::setSeeking(bool seeking)
{
    if (m_seeking == seeking) return;
    m_seeking = seeking;
    m_pendingSeekDemand = seeking;


    if (seeking) {


        for (const auto &job : std::as_const(m_jobs))
            job->prefetchEnd = -1;
    } else {
        schedule();
    }
}

void HttpRangeCache::prioritizeSeek()
{
    
    
    m_previewDelay->start(5000);
    const auto keys = m_jobs.keys();
    for (const auto &key : keys) {
        const auto job = m_jobs.value(key);
        if (!job) continue;
        job->prefetchEnd = -1;
        if (job->consumers.isEmpty()) {
            cancelDetachedFill(key);
        } else {


            job->discardOnRelease = true;
            if (job->preview) job->prefetch = false;
        }
    }
}

void HttpRangeCache::cancelDetachedFill(const QString &key)
{
    const auto job = m_jobs.value(key);
    if (!job || !job->consumers.isEmpty() || job->block->complete) return;
    qDebug() << "[HttpRangeCache] Cancel detached fill | offset:" << job->block->first
             << "| received:" << job->block->data.size();
    removeJob(key);
    schedule();
}

void HttpRangeCache::release(QObject *consumer)
{
    const auto keys = m_jobs.keys();
    for (const auto &key : keys) {
        const auto job = m_jobs.value(key);
        if (!job || !job->consumers.remove(consumer)) continue;
        if (!job->consumers.isEmpty()) {
            job->preview = !job->consumers.values().contains(false);
            continue;
        }
        if (job->discardOnRelease || job->previewOnly() ||
            (!job->reply && !job->prefetch) || job->block->complete ||
            (job->block->total < 0 && !job->allowUnvalidatedStaticRange)) {
            removeJob(key);
        }
    }
    
    
    
    int detachedCount = 0;
    for (auto oldest = oldestDetachedFill(&detachedCount); detachedCount > maxReadAheadBlocks;
         oldest = oldestDetachedFill(&detachedCount)) {
        removeJob(oldest);
    }
    schedule();
}

QString HttpRangeCache::oldestDetachedFill(int *count) const
{
    QString oldestKey;
    quint64 oldestSequence = 0;
    bool oldestIsPrefetch = false;
    int detachedCount = 0;
    for (auto it = m_jobs.cbegin(); it != m_jobs.cend(); ++it) {
        const auto &job = it.value();
        if (!job->reply || !job->consumers.isEmpty()) continue;


        if (count && job->block->first == 0 && !job->prefetch) continue;
        ++detachedCount;
        if (oldestKey.isEmpty() || (job->prefetch && !oldestIsPrefetch) ||
            (job->prefetch == oldestIsPrefetch && job->sequence < oldestSequence)) {
            oldestKey = it.key();
            oldestSequence = job->sequence;
            oldestIsPrefetch = job->prefetch;
        }
    }
    if (count) *count = detachedCount;
    return oldestKey;
}

void HttpRangeCache::clear()
{
    m_previewDelay->stop();
    m_seeking = false;
    m_pendingSeekDemand = false;
    m_highLatency = false;
    m_lastOffset = m_otherOffset = -1;
    m_alternating = false;
    updatePreviewPolicy();
    m_slowSamples = m_fastSamples = 0;
    const auto keys = m_jobs.keys();
    for (const auto &key : keys) removeJob(key);
    m_blocks.clear();
    if (m_fetches || m_hits) {
        qInfo() << "[HttpRangeCache] Session summary | hits:" << m_hits
                << "| joined:" << m_joined << "| fetches:" << m_fetches
                << "| prefetches:" << m_prefetches << "| completed:" << m_completed
                << "| playbackJoinsOnReadAhead:" << m_prefetchJoins << "| demandReclaims:" << m_demandReclaims
                << "| previewPromotions:" << m_previewPromotions << "| aborted:" << m_aborted;
    }
    m_hits = m_joined = m_fetches = m_prefetches = m_completed = m_aborted = 0;
    m_prefetchJoins = m_demandReclaims = m_previewPromotions = 0;
}
