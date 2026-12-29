#include "danmakumatchpolicy.h"
#include "danmakutitlevariants.h"

#include <QDebug>
#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QStringView>
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

DanmakuTitle::DanmakuTitle(QString text, bool episodeTitle)
{
    using Re = QRegularExpression;
    text = text.normalized(QString::NormalizationForm_KC).trimmed();


    static const Re sourceSuffix(QStringLiteral(R"((?<=[】\]\)])\s*from\s+.+$)"), Re::CaseInsensitiveOption);
    text.remove(sourceSuffix);

    static const Re yearTag(QStringLiteral(R"((?:^.+?[\s._(-]|\[)((?:19|20)\d{2})(?=$|[\s.)_\]-]))"));
    const auto date = yearTag.match(text);
    if (date.hasMatch()) {
        year = date.captured(1).toInt();
        text.remove(date.capturedStart(1), 4);
    }
    const auto number = [](const QString &digits) {
        bool ok = false;
        const int value = digits.toInt(&ok);
        if (ok) return value;
        int total = 0, current = 0;
        for (QChar ch : digits) {
            const int digit = QStringLiteral("零一二三四五六七八九").indexOf(ch);
            if (digit >= 0) current = current * 10 + digit;
            else if (ch == QChar(0x5341) || ch == QChar(0x767e)) {
                total += std::max(1, current) * (ch == QChar(0x5341) ? 10 : 100);
                current = 0;
            }
        }
        return total + current;
    };
    static const Re combined(QStringLiteral(
        R"((?<![a-z0-9])(?:s\s*(\d{1,2})[\s._-]*e|(\d{1,2})x)\s*0*(\d{1,4})(?!\d))"), Re::CaseInsensitiveOption);
    static const Re special(QStringLiteral(
        R"((?<![a-z0-9])(?:sp(?:ecial)?|ova|oad|特别篇|特別篇)[\s._-]*(\d{1,4})?(?![a-z0-9]))"), Re::CaseInsensitiveOption);
    static const Re seasonTag(QStringLiteral(
        R"((?:第\s*([零一二三四五六七八九十百\d]+)\s*[季部]|(?<![a-z0-9])(?:season|s)[\s._-]*(\d{1,2})(?![a-z0-9])|(?<![a-z0-9])(\d{1,2})(?:st|nd|rd|th)?\s*(?:season|期)))"), Re::CaseInsensitiveOption);
    static const Re roman(QStringLiteral(R"(\s+(II|III|IV|V|VI|VII|VIII|IX|X)$)"));
    static const Re partTag(QStringLiteral(
        R"((?<![a-z0-9])(?:part|cour)[\s._-]*(\d{1,2})(?![a-z0-9])|([上下])篇\s*$)"), Re::CaseInsensitiveOption);
    static const Re episodeTag(QStringLiteral(
        R"((?:第\s*([零一二三四五六七八九十百\d]+)\s*[话話集期]|(?<![a-z0-9])(?:ep?|episode)[\s._-]*0*(\d{1,4})(?![a-z0-9])|[\[【](\d{1,4})[\]】]))"), Re::CaseInsensitiveOption);
    static const Re leading(QStringLiteral(
        R"(^\s*(?:【[^】]*】|\[[^\]]*\])?\s*0*(\d{1,4})(?=$|[\s._:-]))"));
    static const Re absoluteTag(QStringLiteral(R"((?:\s+-\s+|[\[【])0*(\d{1,4})(?:[\]】]|(?=\s*$)))"));
    const auto absolute = absoluteTag.match(text);
    if (absolute.hasMatch()) absoluteEpisode = absolute.captured(1).toInt();
    auto match = combined.match(text);
    if (match.hasMatch()) {
        season = match.captured(match.capturedStart(1) >= 0 ? 1 : 2).toInt();
        episode = match.captured(3).toInt();
        if (match.capturedStart() > 0 && !episodeTitle)
            text.truncate(match.capturedStart());
        else
            text.remove(match.capturedStart(), match.capturedLength());
    }
    match = special.match(text);
    if (match.hasMatch()) {
        season = 0;
        if (match.capturedStart(1) >= 0) episode = match.captured(1).toInt();
        text.remove(match.capturedStart(), match.capturedLength());
    }
    match = partTag.match(text);
    if (match.hasMatch()) {
        part = match.capturedStart(1) >= 0 ? match.captured(1).toInt()
            : (match.captured(2) == QStringLiteral("上") ? 1 : 2);
        text.remove(match.capturedStart(), match.capturedLength());
    }
    if (season < 0) {
        match = seasonTag.match(text);
        if (match.hasMatch()) {
            season = number(match.captured(1) + match.captured(2) + match.captured(3));
            text.remove(match.capturedStart(), match.capturedLength());
        } else if (const auto numeral = roman.match(text.trimmed()); numeral.hasMatch()) {
            static const QStringList names{QStringLiteral("II"), QStringLiteral("III"), QStringLiteral("IV"),
                QStringLiteral("V"), QStringLiteral("VI"), QStringLiteral("VII"), QStringLiteral("VIII"),
                QStringLiteral("IX"), QStringLiteral("X")};
            season = names.indexOf(numeral.captured(1)) + 2;
            text.truncate(numeral.capturedStart());
        }
    }
    if (episode < 0) {
        match = episodeTag.match(text);
        if (match.hasMatch()) {
            episode = number(match.captured(1) + match.captured(2) + match.captured(3));
            text.remove(match.capturedStart(), match.capturedLength());
        } else if (absoluteEpisode > 0) {
            episode = absoluteEpisode;
            text.remove(absoluteTag);
        } else if (episodeTitle) {
            match = leading.match(text);
            if (match.hasMatch()) episode = match.captured(1).toInt();
        }
    }
    static const Re brackets(QStringLiteral(R"(\[[^\]]*\]|【[^】]*】|\(\s*\))"));
    static const Re release(QStringLiteral(
        R"((?:\s+from\s+|[\s._-]+(?:2160p|1080[pi]|720p|bluray|web[- .]?dl|x26[45]|hevc)\b).*$)"), Re::CaseInsensitiveOption);
    static const Re separators(QStringLiteral(R"(^[\s._-]+|[\s._-]+$)"));
    text.remove(release);
    subject = text;
    subject.remove(brackets);
    if (subject.trimmed().isEmpty()) subject = text;
    subject.remove(separators);
    subject = subject.simplified();
    static const Re punctuation(QStringLiteral(R"([^\p{L}\p{N}]+)"));
    key = subject.toCaseFolded().remove(punctuation);

    static const auto variants = [] {
        QHash<QChar,QChar> table;
        constexpr QStringView pairs(DanmakuTitleData::variants);
        static_assert(pairs.size() % 2 == 0);
        table.reserve(pairs.size() / 2);
        for (qsizetype i = 0; i + 1 < pairs.size(); i += 2) table.insert(pairs.at(i), pairs.at(i + 1));
        return table;
    }();
    for (auto &ch : key)
        if (ch.unicode() >= 0x4e00 && ch.unicode() <= 0x9fff) ch = variants.value(ch, ch);
}

DanmakuTitle::Edition DanmakuTitle::filmEdition(const DanmakuTitle &other) const
{


    const QString marker = QStringLiteral("剧场版");
    const auto pos = key.lastIndexOf(marker);
    const auto otherPos = other.key.lastIndexOf(marker);
    if (pos < 2 || otherPos < 2) return Edition::Unrelated;
    const auto series = QStringView(key).left(pos);
    const auto otherSeries = QStringView(other.key).left(otherPos);
    if (!series.endsWith(otherSeries) && !otherSeries.endsWith(series)) return Edition::Unrelated;
    const auto chapter = QStringView(key).mid(pos + marker.size());
    const auto otherChapter = QStringView(other.key).mid(otherPos + marker.size());
    if (chapter.isEmpty() || otherChapter.isEmpty()) return Edition::Unrelated;
    return chapter == otherChapter ? Edition::Same : Edition::Different;
}

double DanmakuTitle::similarity(const DanmakuTitle &other) const
{
    if (key.isEmpty() || other.key.isEmpty()) return 0;
    if (key == other.key) return 1;
    const auto &shorter = key.size() < other.key.size() ? key : other.key;
    const auto &longer = key.size() < other.key.size() ? other.key : key;
    if (shorter.size() < 2) return 0;
    if (longer.contains(shorter)) {
        const double ratio = double(shorter.size()) / longer.size();
        return (longer.startsWith(shorter) ? 0.56 : 0.38) + 0.4 * ratio;
    }
    const auto pairs = [](const QString &value) {
        QSet<quint32> result;
        for (qsizetype i = 1; i < value.size(); ++i)
            result.insert((quint32(value.at(i-1).unicode()) << 16) | value.at(i).unicode());
        return result;
    };
    auto a = pairs(key);
    const auto b = pairs(other.key);
    const auto total = a.size() + b.size();
    return 2.0 * a.intersect(b).size() / total;
}

DanmakuMatchPolicy::DanmakuMatchPolicy(DanmakuMediaContext media)
    : context(std::move(media)),
      m_work(context.isEpisode() ? context.seriesName : context.title),
      m_original(context.isEpisode() ? context.seriesOriginalTitle : context.originalTitle),
      m_file(context.fileName), m_episode(context.title, true)
{
    if (!context.isEpisode()) return;
    if (context.seriesName.trimmed().isEmpty()) {
        m_work = m_file;
        context.seriesName = m_work.subject;
    }
    if (context.seasonNumber < 0)
        context.seasonNumber = m_file.season >= 0 ? m_file.season : m_work.season;
    if (context.partNumber < 0)
        context.partNumber = m_work.part >= 0 ? m_work.part : m_file.part;
    if (context.episodeNumber <= 0)
        context.episodeNumber = m_file.episode > 0 ? m_file.episode : m_episode.episode;

    if (context.seasonNumber > 1 && context.episodeNumber > 0) {
        const int alternate = m_file.absoluteEpisode > 0 ? m_file.absoluteEpisode :
                              m_file.season < 0 ? m_file.episode : -1;
        if (alternate > context.episodeNumber) context.absoluteEpisodeNumber = alternate;
    }
}

double DanmakuMatchPolicy::relevance(const DanmakuTitle &work) const
{
    return std::max(m_work.similarity(work), m_original.similarity(work));
}

DanmakuMediaContext DanmakuMatchPolicy::searchContext(QString query) const
{
    if (query.trimmed().isEmpty() || context.seriesLookup) return context;
    auto media = context;
    const DanmakuTitle parsed(query);
    if (parsed.season >= 0) media.seasonNumber = parsed.season;
    if (parsed.year > 0 && !media.isEpisode()) media.productionYear = parsed.year;
    if (parsed.episode > 0) media.episodeNumber = parsed.episode;
    if (parsed.part > 0) media.partNumber = parsed.part;
    if (!parsed.subject.isEmpty()) {
        if (media.isEpisode()) {

            const auto raw = query.trimmed();
            media.seriesName = raw.normalized(QString::NormalizationForm_KC).simplified() == parsed.subject
                ? raw : parsed.subject;
        } else {
            media.title = query.trimmed();
        }
        const bool otherYear = !media.isEpisode() && parsed.year > 0 && parsed.year != context.productionYear;
        if (otherYear || relevance(parsed) < 0.98) {
            media.seriesTmdbId.clear();
            media.providerIds.clear();
            media.seriesOriginalTitle.clear();
            media.originalTitle.clear();
            media.absoluteEpisodeNumber = -1;
        }
    }
    return media;
}

void DanmakuMatchPolicy::evaluate(DanmakuMatchCandidate &c, int filteredEpisode) const
{
    const bool episode = context.isEpisode();
    const bool local = c.provider == QLatin1String("local-file");
    const DanmakuTitle work(c.subtitle.isEmpty() ? c.title : c.subtitle, c.subtitle.isEmpty() && episode && !local);
    const DanmakuTitle item = local || c.subtitle.isEmpty() ? work : DanmakuTitle(c.title, episode);
    c.workKey = work.key;
    c.workYear = work.year;
    if (c.seasonNumber < 0) c.seasonNumber = work.season >= 0 ? work.season : item.season;
    if (c.partNumber < 0) c.partNumber = work.part >= 0 ? work.part : item.part;
    if (c.episodeNumber <= 0) c.episodeNumber = item.episode;
    if (c.episodeNumber <= 0 && filteredEpisode > 0) {
        c.episodeNumber = filteredEpisode;
        c.inferredEpisode = true;
    }
    if (c.workId == QLatin1String("0")) c.workId.clear();
    const bool hash = c.isHashMatch();
    const bool linked = c.isSeriesMatch() || c.isProviderIdMatch();
    const bool absolute = context.absoluteEpisodeNumber > 0 && c.episodeNumber == context.absoluteEpisodeNumber;
    const bool exactEpisode = context.episodeNumber > 0 && c.episodeNumber == context.episodeNumber;
    const bool exactSeason = context.seasonNumber >= 0 && c.seasonNumber == context.seasonNumber;
    const bool fileMatch = c.matchReason == QLatin1String("filename") ||
                           (local && !m_file.key.isEmpty() && work.key == m_file.key);
    const int year = episode ? context.seriesProductionYear : context.productionYear;
    const int yearGap = year > 0 && work.year > 0 ? std::abs(year - work.year) : -1;
    const qint64 durationGap = context.durationMs > 0 && c.durationMs > 0
        ? std::abs(context.durationMs - c.durationMs) : -1;
    const bool wrongDuration = durationGap > std::max<qint64>(episode ? 90000 : 300000,
                                                            context.durationMs * 18 / 100);
    const bool wrongPart = context.partNumber > 0 && c.partNumber > 0 && context.partNumber != c.partNumber;
    const bool wrongSeason = episode && context.seasonNumber >= 0 && c.seasonNumber >= 0 && !exactSeason;
    const bool wrongEpisode = episode && context.episodeNumber > 0 && c.episodeNumber > 0 &&
                              !exactEpisode && !absolute;
    const bool conflictingSpecial = episode && item.season == 0 && context.seasonNumber > 0;
    const bool conflictingLabels = episode && ((item.season >= 0 && item.season != c.seasonNumber) ||
        (work.season >= 0 && work.season != c.seasonNumber) ||
        (item.episode > 0 && item.episode != c.episodeNumber && item.episode != context.absoluteEpisodeNumber));
    const double primaryTitle = m_work.similarity(work);
    const double originalTitle = m_original.similarity(work);
    double title = std::max(primaryTitle, originalTitle);
    bool movieConflict = false;
    if (!episode) {
        const auto edition = m_work.filmEdition(work);
        const auto originalEdition = m_original.filmEdition(work);
        if (edition == DanmakuTitle::Edition::Same || originalEdition == DanmakuTitle::Edition::Same) {
            title = std::max(title, 0.96);
            c.workKey = edition == DanmakuTitle::Edition::Same ? m_work.key : m_original.key;
        } else if (!hash && title < 1.0 && (edition == DanmakuTitle::Edition::Different ||
                                           originalEdition == DanmakuTitle::Edition::Different)) {
            title = std::min(title, 0.35);
            movieConflict = true;
        }

        static const QRegularExpression extra(QStringLiteral(
            R"(^\s*(?:(?:s|sp|pv|cm|op|ed)\s*\d+(?!\d)|(?:trailer|teaser|making[ -]of|special)\b|预告|預告|花絮|特典|幕后|幕後))"),
            QRegularExpression::CaseInsensitiveOption);
        if (!hash && c.provider == QLatin1String("dandanplay") && !c.subtitle.isEmpty() &&
            extra.match(c.title.normalized(QString::NormalizationForm_KC)).hasMatch()) {
            movieConflict = true;
            title *= 0.5;
        }
    }
    c.titleSimilarity = title;
    c.plausible = c.isValid() && !movieConflict && !wrongSeason && !wrongEpisode && !wrongDuration && !wrongPart && !conflictingSpecial &&
                  !conflictingLabels &&
                  (episode || yearGap <= 1) && (hash || linked || title >= (episode ? 0.60 : 0.72));
    if (!episode && !hash && !linked && (local || c.provider == QLatin1String("danmu_api")) &&
        (work.episode > 0 || c.episodeNumber > 1)) c.plausible = false;
    if (!episode && c.provider == QLatin1String("danmu_api")) {

        static const QRegularExpression seriesCategory(QStringLiteral(
            R"([【\[][^】\]]*(?:电视剧|電視劇|连续剧|連續劇|剧集|劇集|TV剧|TV劇|美剧|美劇)[^】\]]*[】\]])"),
            QRegularExpression::CaseInsensitiveOption);
        if (seriesCategory.match(c.subtitle).hasMatch()) c.plausible = false;
    }
    if (episode && !hash) {

        if (!exactEpisode && !absolute) c.plausible = false;
        if (!c.isSeriesMatch() && (context.partNumber > 0 || c.partNumber > 0) &&
            context.partNumber != c.partNumber) c.plausible = false;
        if (context.seasonNumber == 0 && !exactSeason && !c.isSeriesMatch()) c.plausible = false;
        if (context.seasonNumber < 0 && c.seasonNumber >= 0 && !c.isSeriesMatch()) c.plausible = false;
        if (context.seasonNumber > 1 && !exactSeason && !absolute && !c.isSeriesMatch() &&
            !(c.provider == QLatin1String("danmu_api") && c.matchReason == QLatin1String("search") &&
              title >= 0.98 && !c.inferredEpisode)) c.plausible = false;
    }

    if (!episode && !hash && !linked) {
        static const QRegularExpression sequel(QStringLiteral(R"((\d{1,2})$)"));
        const auto &expected = originalTitle > primaryTitle ? m_original : m_work;
        if (expected.season != work.season || expected.part != work.part ||
            sequel.match(expected.key).captured(1) != sequel.match(work.key).captured(1))
            c.plausible = false;
    }
    double score = title * (episode ? 35.0 : 70.0);
    if (episode) {
        if (exactEpisode || absolute) score += c.inferredEpisode ? 20 : 25;
        if (exactSeason) score += 20;
        else if (c.seasonNumber < 0) score += context.seasonNumber <= 1 || absolute ? 14 : 9;
        if (m_episode.key != m_work.key && !m_episode.key.isEmpty()) {
            if (item.episode <= 0) score += 5 * m_episode.similarity(item);
            else if (exactEpisode && m_episode.key.size() >= 2 &&
                     (item.key == m_episode.key || item.key == work.key + m_episode.key))
                score += 5;
        }
        if (context.partNumber > 0 && c.partNumber == context.partNumber) score += 5;
    }
    if (durationGap >= 0) score += durationGap <= 30000 ? 10 : durationGap <= 90000 ? 5 : 0;
    if (yearGap >= 0) score += yearGap == 0 ? 7 : yearGap == 1 ? 3 : 0;
    if (fileMatch) score += 3;
    if (hash) score = 200;
    else if (linked && !movieConflict) score = std::min(190.0, score + 100.0);
    c.score = score;
}

bool DanmakuMatchPolicy::eligible(const DanmakuMatchCandidate &c) const
{
    return c.plausible && c.score >= (context.isEpisode() ? 68.0 : 62.0);
}

bool DanmakuMatchPolicy::sameDanmuApiRelease(const DanmakuMatchCandidate &a,
                                            const DanmakuMatchCandidate &b) const
{


    const bool sameRelease = a.provider == QLatin1String("danmu_api") && a.provider == b.provider &&
        !a.workKey.isEmpty() && a.workKey == b.workKey && a.workYear > 0 && a.workYear == b.workYear &&
        a.seasonNumber == b.seasonNumber && a.partNumber == b.partNumber;
    if (!sameRelease || !context.isEpisode()) return sameRelease;

    return context.seasonNumber > 0 && a.seasonNumber == context.seasonNumber &&
           context.episodeNumber > 0 && a.episodeNumber == context.episodeNumber &&
           b.episodeNumber == context.episodeNumber && !a.inferredEpisode && !b.inferredEpisode &&
           (a.workKey == m_work.key || a.workKey == m_original.key);
}

DanmakuMatchCandidate DanmakuMatchPolicy::select(const QList<DanmakuMatchCandidate> &candidates,
                                                  const DanmakuMatchPreferences &preferences) const
{
    const DanmakuMatchCandidate *best = nullptr;
    const auto better = [](const auto &a, const auto &b) {
        if (a.score != b.score) return a.score > b.score;
        if (a.confirmedEmpty != b.confirmedEmpty) return !a.confirmedEmpty;
        if (a.commentsCached != b.commentsCached) return a.commentsCached;
        if (a.commentCount != b.commentCount) return a.commentCount > b.commentCount;
        if (a.endpointId != b.endpointId) return a.endpointId < b.endpointId;
        return a.targetId < b.targetId;
    };
    for (const auto &c : candidates) {
        if (eligible(c) && (!best || better(c, *best))) best = &c;
    }
    if (!best) return {};
    const auto *anchor = best;
    const auto sameWork = [this, anchor](const DanmakuMatchCandidate &item) {
        if (item.workYear && anchor->workYear && item.workYear != anchor->workYear) return false;
        if (item.endpointId == anchor->endpointId && item.provider == anchor->provider &&
            !item.workId.isEmpty() && !anchor->workId.isEmpty())
            return item.workId == anchor->workId || sameDanmuApiRelease(item, *anchor);

        return (!item.workKey.isEmpty() && item.workKey == anchor->workKey) ||
               (item.titleSimilarity == 1.0 && anchor->titleSimilarity == 1.0);
    };
    for (const auto &c : candidates) {
        if (&c == best || !eligible(c) || best->score - c.score >= 5.0) continue;
        const bool differentSeason = c.seasonNumber != best->seasonNumber &&
            (c.seasonNumber > 1 || best->seasonNumber > 1);
        const bool uncertainEpisode = context.isEpisode() && c.endpointId == best->endpointId &&
            c.targetId != best->targetId && (c.inferredEpisode || best->inferredEpisode);
        if (!sameWork(c) || differentSeason || uncertainEpisode || (c.partNumber > 0 && best->partNumber > 0 && c.partNumber != best->partNumber)) {
            qDebug() << "[Danmaku][Match] Ambiguous works | scores:" << best->score << c.score
                     << "| sameTitle:" << (c.workKey == best->workKey)
                     << "| years:" << best->workYear << c.workYear
                     << "| seasons:" << best->seasonNumber << c.seasonNumber
                     << "| episodes:" << best->episodeNumber << c.episodeNumber
                     << "| inferred:" << (c.inferredEpisode || best->inferredEpisode);
            return {};
        }
    }


    if (preferences.compareSources() || anchor->confirmedEmpty) {
        const auto preferred = [&preferences](const DanmakuMatchCandidate &item) {
            return !preferences.preferredEndpoint.isEmpty() && item.endpointId == preferences.preferredEndpoint;
        };
        for (const auto &item : candidates) {
            if (!eligible(item) || &item == anchor || item.confirmedEmpty) continue;
            if (!sameWork(item) || item.partNumber != anchor->partNumber) continue;
            if (context.isEpisode() && (item.episodeNumber != anchor->episodeNumber ||
                item.inferredEpisode || (item.seasonNumber != anchor->seasonNumber &&
                (context.seasonNumber != 1 || item.seasonNumber == 0 || anchor->seasonNumber == 0)))) continue;
            if (best->confirmedEmpty) best = &item;
            else if (preferred(item) != preferred(*best)) {
                if (preferred(item)) best = &item;
            } else if (preferences.mostComments && item.commentCount != best->commentCount) {
                if (item.commentCount > best->commentCount) best = &item;
            } else if (better(item, *best)) best = &item;
        }
    }
    if (best->confirmedEmpty) return {};
    auto selected = *best;
    selected.selectionKey = preferences.cacheKey();
    return selected;
}

void DanmakuMatchPolicy::prepareForDisplay(QList<DanmakuMatchCandidate> &candidates, const QString &query,
                                            bool partial) const
{
    struct Ranking {
        qsizetype index;
        double similarity;
        QString key;
        int season;
        int episode;
    };
    QList<Ranking> ranks;
    QHash<QString, double> best;
    const bool browsing = !query.trimmed().isEmpty();
    const DanmakuTitle term(query);



    if (context.isEpisode() && term.key.size() >= 2 &&
        (partial || std::any_of(candidates.cbegin(), candidates.cend(), [this](const auto &item) {
            return eligible(item) && item.titleSimilarity == 1.0;
        }))) {
        const auto removed = candidates.removeIf([](const DanmakuMatchCandidate &item) {
            return item.provider == QLatin1String("dandanplay") && item.matchReason == QLatin1String("search") &&
                   !item.workKey.isEmpty() && item.titleSimilarity == 0;
        });
        if (removed) qDebug() << "[Danmaku][Match] Unrelated episode results omitted:" << removed;
    }
    ranks.reserve(candidates.size());
    for (qsizetype index = 0; index < candidates.size(); ++index) {
        const auto &c = candidates.at(index);

        best[c.workKey] = std::max(best.value(c.workKey), c.score);
        ranks.append(Ranking{index, c.titleSimilarity, c.workKey,
            c.seasonNumber < 0 ? 1 : c.seasonNumber,
            c.episodeNumber <= 0 ? std::numeric_limits<int>::max() : c.episodeNumber});
    }
    std::stable_sort(ranks.begin(), ranks.end(), [&](const Ranking &a, const Ranking &b) {
        const auto &left = candidates.at(a.index);
        const auto &right = candidates.at(b.index);
        if (!browsing && left.score != right.score) return left.score > right.score;
        if (a.similarity != b.similarity) return a.similarity > b.similarity;
        if (left.plausible != right.plausible) return left.plausible;
        if (a.key != b.key) {
            if (best.value(a.key) != best.value(b.key)) return best.value(a.key) > best.value(b.key);
            return a.key < b.key;
        }

        if (!context.isEpisode() || left.plausible) {
            if (left.score != right.score) return left.score > right.score;
            if (left.confirmedEmpty != right.confirmedEmpty) return !left.confirmedEmpty;
            if (left.commentsCached != right.commentsCached) return left.commentsCached;
        }
        if (a.season != b.season) return a.season < b.season;
        if (a.episode != b.episode) return a.episode < b.episode;
        if (left.score != right.score) return left.score > right.score;
        if (left.commentCount != right.commentCount) return left.commentCount > right.commentCount;
        if (left.endpointId != right.endpointId) return left.endpointId < right.endpointId;
        return left.targetId < right.targetId;
    });
    QList<DanmakuMatchCandidate> sorted;
    sorted.reserve(candidates.size());
    for (const auto &rank : std::as_const(ranks)) sorted.append(candidates.at(rank.index));
    candidates.swap(sorted);
}
