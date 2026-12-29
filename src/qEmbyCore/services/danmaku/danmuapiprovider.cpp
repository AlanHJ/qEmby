#include "danmuapiprovider.h"

#include <QColor>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDebug>
#include <QPointer>
#include "danmakumatchpolicy.h"
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>
#include <cmath>
#include <exception>
#include <stdexcept>
#include <utility>

namespace {

constexpr int kDanmuApiRequestTimeoutMs = 20000;

NetworkRequestOptions requestOptions()
{
    NetworkRequestOptions options;
    options.timeoutMs = kDanmuApiRequestTimeoutMs;
    return options;
}

QMap<QString, QString> requestHeaders()
{
    return {{QStringLiteral("Accept"), QStringLiteral("application/json")},
            {QStringLiteral("User-Agent"),
             QStringLiteral("qEmby/1.0 (Danmaku)")}};
}

QString stringField(const QJsonObject &object,
                    std::initializer_list<const char *> keys)
{
    for (const char *key : keys) {
        const QString value =
            object.value(QLatin1String(key)).toVariant().toString().trimmed();
        if (!value.isEmpty()) {
            return value;
        }
    }
    return {};
}

int intField(const QJsonObject &object,
             std::initializer_list<const char *> keys,
             int fallback = -1)
{
    for (const char *key : keys) {
        const QJsonValue value = object.value(QLatin1String(key));
        if (!value.isUndefined() && !value.isNull()) {
            bool ok = false;
            const int parsed = value.toVariant().toString().toInt(&ok);
            if (ok) {
                return parsed;
            }
        }
    }
    return fallback;
}

void ensureSuccessfulResponse(const QJsonObject &response,
                              const QString &operation)
{
    if (!response.contains(QStringLiteral("success")) ||
        response.value(QStringLiteral("success")).toBool(true)) {
        return;
    }
    const QString message = stringField(
        response, {"errorMessage", "message", "error"});
    throw std::runtime_error(
        QStringLiteral("%1: %2")
            .arg(operation,
                 message.isEmpty() ? QStringLiteral("request rejected")
                                   : message)
            .toStdString());
}

QString buildUrl(const DanmakuProviderConfig &config,
                 const QString &apiPath,
                 const QList<QPair<QString, QString>> &queryItems = {})
{
    QUrl url = QUrl::fromUserInput(config.baseUrl.trimmed());
    QString path = url.path();
    while (path.endsWith('/') && path.size() > 1) {
        path.chop(1);
    }

    const QString token = config.accessToken.trimmed();
    if (!token.isEmpty()) {
        const QString lastSegment = path.section('/', -1);
        if (lastSegment != token) {
            if (!path.endsWith('/')) {
                path.append('/');
            }
            path.append(token);
        }
    }

    if (!path.endsWith('/')) {
        path.append('/');
    }
    path.append(apiPath.startsWith('/') ? apiPath.mid(1) : apiPath);
    url.setPath(path);

    QUrlQuery query;
    for (const auto &item : queryItems) {
        if (!item.second.trimmed().isEmpty()) {
            query.addQueryItem(item.first, item.second.trimmed());
        }
    }
    url.setQuery(query);
    return url.toString();
}

QList<DanmakuMatchCandidate> parseEpisodeSearchResponse(
    const QJsonObject &response,
    const DanmakuMediaContext &context,
    int requestedEpisode)
{
    QList<DanmakuMatchCandidate> candidates;
    const DanmakuMatchPolicy policy(context);
    const QJsonArray animes = response.value(QStringLiteral("animes")).toArray();
    for (const QJsonValue &animeValue : animes) {
        const QJsonObject anime = animeValue.toObject();
        const QString animeTitle =
            stringField(anime, {"animeTitle", "title", "name"});
        const int animeSeason = intField(anime, {"seasonNumber"});
        const QJsonArray episodes =
            anime.value(QStringLiteral("episodes")).toArray();
        for (const QJsonValue &episodeValue : episodes) {
            const QJsonObject episode = episodeValue.toObject();
            DanmakuMatchCandidate candidate;
            candidate.provider = QStringLiteral("danmu_api");
            candidate.targetId =
                stringField(episode, {"episodeId", "id", "episodeID"});
            candidate.title = stringField(
                episode, {"episodeTitle", "title", "name"});
            candidate.subtitle = animeTitle;
            candidate.seasonNumber = animeSeason;
            candidate.workId = stringField(anime, {"animeId", "bangumiId"});
            candidate.durationMs = intField(episode, {"durationMs"}, 0);
            candidate.commentCount = intField(episode, {"commentCount", "danmakuCount"}, 0);
            candidate.episodeNumber = intField(episode, {"episodeNumber", "episode"});
            if (context.isEpisode() && candidate.episodeNumber <= 0)
                candidate.episodeNumber = intField(episode, {"sort"});
            candidate.matchReason = QStringLiteral("search");
            policy.evaluate(candidate, episodes.size() == 1 ? requestedEpisode : -1);
            if (candidate.isValid()) {
                candidates.append(candidate);
            }
        }
    }
    return candidates;
}

QList<DanmakuMatchCandidate> parseMatchResponse(
    const QJsonObject &response,
    const DanmakuMediaContext &context)
{
    QList<DanmakuMatchCandidate> candidates;
    const DanmakuMatchPolicy policy(context);
    const bool matched = response.value(QStringLiteral("isMatched")).toBool();
    const QJsonArray matches = response.value(QStringLiteral("matches")).toArray();
    for (const QJsonValue &value : matches) {
        const QJsonObject match = value.toObject();
        DanmakuMatchCandidate candidate;
        candidate.provider = QStringLiteral("danmu_api");
        candidate.targetId =
            stringField(match, {"episodeId", "id", "episodeID"});
        candidate.title = stringField(
            match, {"episodeTitle", "title", "name"});
        candidate.subtitle = stringField(
            match, {"animeTitle", "animeName"});
        candidate.workId = stringField(match, {"animeId", "bangumiId"});
        candidate.seasonNumber = intField(match, {"seasonNumber"});
        candidate.episodeNumber = intField(match, {"episodeNumber", "episode"});
        if (context.isEpisode() && candidate.episodeNumber <= 0)
            candidate.episodeNumber = intField(match, {"sort"});
        candidate.durationMs = intField(match, {"durationMs"}, 0);
        candidate.commentCount = intField(match, {"commentCount", "danmakuCount"}, 0);
        candidate.matchReason = matched ? QStringLiteral("filename")
                                        : QStringLiteral("match-candidate");
        policy.evaluate(candidate);
        if (candidate.isValid()) {
            candidates.append(candidate);
        }
    }
    return candidates;
}

QList<DanmakuMatchCandidate> deduplicate(
    const QList<DanmakuMatchCandidate> &input)
{
    QHash<QString, DanmakuMatchCandidate> best;
    for (const DanmakuMatchCandidate &candidate : input) {
        const auto existing = best.constFind(candidate.targetId);
        if (existing == best.constEnd() || (candidate.plausible != existing->plausible ? candidate.plausible
                                                       : candidate.score > existing->score)) {
            best.insert(candidate.targetId, candidate);
        }
    }
    QList<DanmakuMatchCandidate> result = best.values();
    std::sort(result.begin(), result.end(),
              [](const DanmakuMatchCandidate &left,
                 const DanmakuMatchCandidate &right) {
                  return left.score > right.score;
              });
    return result;
}

QColor parseColor(const QString &value)
{
    bool ok = false;
    const uint rgb = value.toUInt(&ok, 10);
    if (ok) {
        return QColor::fromRgb(rgb);
    }
    const QColor color(value);
    return color.isValid() ? color : QColor(Qt::white);
}

QList<DanmakuComment> parseComments(const QJsonObject &response)
{
    QList<DanmakuComment> comments;
    const QJsonArray array = response.value(QStringLiteral("comments")).toArray();
    comments.reserve(array.size());
    for (const QJsonValue &value : array) {
        const QJsonObject object = value.toObject();
        DanmakuComment comment;
        comment.text = stringField(object, {"m", "text", "content"});
        const QString p = stringField(object, {"p"});
        if (!p.isEmpty()) {
            const QStringList parts = p.split(',', Qt::KeepEmptyParts);
            if (!parts.isEmpty()) {
                comment.timeMs =
                    static_cast<qint64>(parts.at(0).toDouble() * 1000.0);
            }
            if (parts.size() > 1) {
                comment.mode = parts.at(1).toInt();
            }
            if (parts.size() > 2) {
                comment.color = parseColor(parts.at(2));
            }
            if (parts.size() > 3) {
                comment.sender = parts.at(3).trimmed();
            }
        } else {
            const double rawTime =
                object.value(QStringLiteral("time")).toVariant().toDouble();
            if (rawTime > 0.0 && rawTime < 1000.0) {
                comment.timeMs = static_cast<qint64>(rawTime * 1000.0);
            } else {
                comment.timeMs = static_cast<qint64>(rawTime);
            }
            comment.mode = intField(object, {"mode", "positionType"}, 1);
            comment.color = parseColor(
                object.value(QStringLiteral("color")).toVariant().toString());
        }
        if (comment.isValid()) {
            comments.append(comment);
        }
    }
    return comments;
}

} 

DanmuApiProvider::DanmuApiProvider(NetworkManager *networkManager)
    : m_networkManager(networkManager)
{
}

void DanmuApiProvider::clearSearchCache()
{

    m_searchCache = QSharedPointer<SearchCache>::create(8);
}

QCoro::Task<QList<DanmakuMatchCandidate>> DanmuApiProvider::searchCandidates(
    DanmakuMediaContext context,
    DanmakuProviderConfig config,
    QString manualKeyword) const
{
    QPointer<NetworkManager> network(m_networkManager);
    const auto searches = m_searchCache;
    const bool cancellable = !config.searchLifetime.isNull();
    const auto stopped = [network, cancellable, lifetime = config.searchLifetime] {
        return !network || (cancellable && !lifetime);
    };
    QList<DanmakuMatchCandidate> allCandidates;
    if (!network || config.baseUrl.trimmed().isEmpty()) {
        co_return allCandidates;
    }

    const bool manual = !manualKeyword.trimmed().isEmpty();
    const auto searchContext = DanmakuMatchPolicy(context).searchContext(manualKeyword);
    QString fileName = context.fileName.trimmed();
    if (fileName.isEmpty() && !context.path.trimmed().isEmpty()) {
        fileName = QFileInfo(context.path.trimmed()).completeBaseName().trimmed();
    }
    if (!manual && !fileName.isEmpty()) {
        try {
            const QString path = QStringLiteral("/api/v2/match");
            const QString url = buildUrl(config, path);
            const QMap<QString, QString> headers = requestHeaders();
            const QJsonObject payload{
                {QStringLiteral("fileName"), fileName}};
            auto options = requestOptions();
            options.cancellationContext = config.searchLifetime;
            if (stopped()) co_return allCandidates;
            const QJsonObject response = co_await network->post(
                url, headers, payload, options);
            ensureSuccessfulResponse(response, QStringLiteral("match"));
            const QList<DanmakuMatchCandidate> matchCandidates =
                parseMatchResponse(response, context);
            allCandidates.append(matchCandidates);
            qDebug().noquote()
                << "[Danmaku][DanmuApi] Filename match"
                << "| endpointId:" << config.endpointId
                << "| mediaId:" << context.mediaId
                << "| matched:"
                << response.value(QStringLiteral("isMatched")).toBool()
                << "| count:" << matchCandidates.size();
            if (response.value(QStringLiteral("isMatched")).toBool() &&
                !DanmakuMatchPreferences(context.serverId).mostComments &&
                DanmakuMatchPolicy(context).select(matchCandidates).isValid()) {
                co_return deduplicate(allCandidates);
            }
        } catch (const std::exception &e) {
            if (stopped()) co_return allCandidates;
            qWarning().noquote()
                << "[Danmaku][DanmuApi] Filename match failed"
                << "| endpointId:" << config.endpointId
                << "| mediaId:" << context.mediaId
                << "| error:" << e.what();
        }
    }

    QString querySubject = context.seriesLookup ? context.seriesName :
        (searchContext.isEpisode() ? searchContext.seriesName : searchContext.title);
    if (searchContext.isEpisode() && searchContext.partNumber > 0 && DanmakuTitle(querySubject).part < 0)
        querySubject += QStringLiteral(" Part %1").arg(searchContext.partNumber);
    if (searchContext.isEpisode() &&
        (searchContext.seasonNumber == 0 || searchContext.seasonNumber > 1) &&
        DanmakuTitle(querySubject).season < 0) {
        querySubject += QStringLiteral(" S%1").arg(searchContext.seasonNumber, 2, 10,
                                                   QChar('0'));
    }
    QString episodeParameter;
    if (searchContext.isEpisode() && searchContext.episodeNumber > 0) {
        episodeParameter = QString::number(searchContext.episodeNumber);
    } else if (!searchContext.isEpisode()) {
        episodeParameter = QStringLiteral("movie");
    }

    const QString path = QStringLiteral("/api/v2/search/episodes");
    QJsonObject response;
    try {
        const QList<QPair<QString, QString>> queryItems{
            {QStringLiteral("anime"), querySubject},
            {QStringLiteral("episode"), episodeParameter}};
        const QString url = buildUrl(config, path, queryItems);
        const QMap<QString, QString> headers = requestHeaders();
        auto options = requestOptions();
        options.cancellationContext = config.searchLifetime;
        if (context.seriesLookup) options.timeoutMs = context.seriesLookupTimeoutMs;
        if (stopped()) co_return allCandidates;


        const bool cacheable = config.cacheHours > 0 && !context.seriesLookup;
        const auto key = QCryptographicHash::hash(url.toUtf8(), QCryptographicHash::Sha256);
        if (const auto *entry = searches->object(key); cacheable && entry && !entry->expires.hasExpired()) {
            response = entry->response;
            qDebug() << "[Danmaku][DanmuApi] Reusing recent episode search";
        } else {
            response = co_await network->get(url, headers, options);
            if (stopped()) co_return allCandidates;
            ensureSuccessfulResponse(response, QStringLiteral("episode search"));
            if (cacheable && !response.value(QStringLiteral("animes")).toArray().isEmpty())
                searches->insert(key, new SearchEntry{response, QDeadlineTimer(30000)});
        }
    } catch (const std::exception &e) {
        if (allCandidates.isEmpty()) {
            throw;
        }
        qWarning().noquote()
            << "[Danmaku][DanmuApi] Metadata search failed, keeping filename candidates"
            << "| endpointId:" << config.endpointId
            << "| mediaId:" << context.mediaId
            << "| error:" << e.what();
        co_return deduplicate(allCandidates);
    }
    QList<DanmakuMatchCandidate> searchCandidates = parseEpisodeSearchResponse(
        response, searchContext, searchContext.episodeNumber);
    allCandidates.append(searchCandidates);
    if (!manual && context.isEpisode() && context.absoluteEpisodeNumber > 0 &&
        !DanmakuMatchPolicy(context).select(allCandidates).isValid() && !stopped()) {
        try {
            const QList<QPair<QString, QString>> absoluteQuery{
                {QStringLiteral("anime"), context.seriesName},
                {QStringLiteral("episode"), QString::number(context.absoluteEpisodeNumber)}};
            auto options = requestOptions();
            options.cancellationContext = config.searchLifetime;
            const auto extra = co_await network->get(buildUrl(config, path, absoluteQuery), requestHeaders(), options);
            ensureSuccessfulResponse(extra, QStringLiteral("absolute episode search"));
            allCandidates.append(parseEpisodeSearchResponse(extra, context, context.absoluteEpisodeNumber));
        } catch (const std::exception &) {
            if (!stopped()) qDebug() << "[Danmaku][DanmuApi] Absolute episode lookup unavailable";
        }
    }

    qDebug().noquote()
        << "[Danmaku][DanmuApi] Metadata search"
        << "| endpointId:" << config.endpointId
        << "| mediaId:" << context.mediaId
        << "| season:" << searchContext.seasonNumber
        << "| episode:" << searchContext.episodeNumber
        << "| movieMode:" << !searchContext.isEpisode()
        << "| count:" << searchCandidates.size();
    co_return deduplicate(allCandidates);
}

QCoro::Task<QList<DanmakuComment>> DanmuApiProvider::fetchComments(
    DanmakuMatchCandidate candidate,
    DanmakuProviderConfig config) const
{
    if (!m_networkManager || !candidate.isValid()) {
        co_return QList<DanmakuComment>{};
    }

    const QString path =
        QStringLiteral("/api/v2/comment/%1").arg(candidate.targetId);
    const QList<QPair<QString, QString>> queryItems{
        {QStringLiteral("format"), QStringLiteral("json")},
        {QStringLiteral("duration"), QStringLiteral("true")}};
    const QString url = buildUrl(config, path, queryItems);
    const QMap<QString, QString> headers = requestHeaders();
    const NetworkRequestOptions options = requestOptions();
    const QJsonObject response = co_await m_networkManager->get(
        url, headers, options);
    ensureSuccessfulResponse(response, QStringLiteral("comments"));
    const QList<DanmakuComment> comments = parseComments(response);
    qDebug().noquote()
        << "[Danmaku][DanmuApi] Comments fetched"
        << "| endpointId:" << config.endpointId
        << "| targetId:" << candidate.targetId
        << "| videoDuration:"
        << response.value(QStringLiteral("videoDuration")).toVariant().toLongLong()
        << "| count:" << comments.size();
    co_return comments;
}
