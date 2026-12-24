#include "subtitlehistory.h"
#include "aisubtitleconfig.h"

#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <utility>

namespace {
QString historyDirectory()
{
    return QDir(AiSubtitleConfig::storage().dataDirectory()).filePath(QStringLiteral("ai-subtitle-history"));
}
}

SubtitleHistoryEvents &SubtitleHistoryEvents::instance()
{
    static SubtitleHistoryEvents events;
    return events;
}

QString SubtitleHistory::fingerprint(const QStringList &fields)
{
    const auto data = QJsonDocument(QJsonArray::fromStringList(fields)).toJson(QJsonDocument::Compact);
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

QList<SubtitleHistory::Media> SubtitleHistory::library(const QString &serverId)
{
    QList<Media> result;
    if (serverId.isEmpty()) return result;
    const auto serverKey = fingerprint({serverId});
    const QDir directory(historyDirectory());
    const QRegularExpression validKey(QStringLiteral("^[0-9a-f]{64}$"));
    for (const auto &key : directory.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDir::Time)) {
        if (!validKey.match(key).hasMatch()) continue;
        SubtitleHistory history;
        history.begin(key, true);
        QFile metadata(QDir(history.m_directory).filePath(QStringLiteral("media.json")));
        const auto data = metadata.open(QIODevice::ReadOnly)
            ? QJsonDocument::fromJson(metadata.readAll()).object() : QJsonObject{};
        if (data.value(QStringLiteral("server")).toString() != serverKey || history.tracks().isEmpty()) continue;
        result.append({key, data.value(QStringLiteral("title")).toString()});
    }
    return result;
}

void SubtitleHistory::begin(const QString &media, bool reuse, const QString &title, const QString &serverId)
{
    m_media = media;
    m_title = title;
    m_serverKey = serverId.isEmpty() ? QString() : fingerprint({serverId});
    m_directory.clear();
    if (!media.isEmpty()) {
        m_directory = QDir(historyDirectory()).filePath(media);
        if (!m_serverKey.isEmpty() && QDir(m_directory).exists()) saveMediaTitle();
    }
    m_track.clear();
    m_session.clear();
    m_reuse = reuse;
}

void SubtitleHistory::invalidate(const QString &track, double start, double end)
{
    if (track.isEmpty()) m_session.clear();
    else if (auto it = m_session.find(track); it != m_session.end()) erase(it.value(), start, end);
}

void SubtitleHistory::saveMediaTitle() const
{
    if (m_serverKey.isEmpty()) return;
    const auto path = QDir(m_directory).filePath(QStringLiteral("media.json"));
    QFile existing(path);
    const auto previous = existing.open(QIODevice::ReadOnly) ? existing.readAll() : QByteArray();
    existing.close();
    auto metadata = QJsonDocument::fromJson(previous).object();
    metadata.insert(QStringLiteral("server"), m_serverKey);
    if (!m_title.isEmpty()) metadata.insert(QStringLiteral("title"), m_title);
    const auto bytes = QJsonDocument(metadata).toJson(QJsonDocument::Compact);
    if (bytes == previous) return;
    QSaveFile output(path);
    if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size() || !output.commit())
        qWarning() << "[AI subtitles] Could not save the media name for subtitle history";
}

void SubtitleHistory::select(const QString &track, const QString &label)
{
    m_track = track;
    if (track.isEmpty()) return;
    if (!m_session.contains(track)) m_session.insert(track, m_reuse ? read(track) : Document{});
    m_session[track].label = label;
}

QString SubtitleHistory::filePath(const QString &track) const
{
    return QDir(m_directory).filePath(track + QStringLiteral(".json"));
}

QStringList SubtitleHistory::tracks() const
{
    QStringList result;
    if (!available()) return result;
    static const QRegularExpression name(QStringLiteral("^[0-9a-f]{64}\\.json$"));
    for (const auto &file : QDir(m_directory).entryList({QStringLiteral("*.json")}, QDir::Files | QDir::NoSymLinks)) {
        if (name.match(file).hasMatch()) result.append(file.chopped(5));
    }
    return result;
}

SubtitleHistory::Document SubtitleHistory::read(const QString &track) const
{
    QFile file(filePath(track));
    if (!available() || !file.open(QIODevice::ReadOnly)) return {};
    const auto root = QJsonDocument::fromJson(file.readAll()).object();
    if (root.value(QStringLiteral("version")).toInt() != 1) return {};
    Document document{root.value(QStringLiteral("label")).toString(), {},
                      root.value(QStringLiteral("translations")).toObject(),
                      root.value(QStringLiteral("subtitleTranslationProfile")).toString()};
    for (const auto &value : root.value(QStringLiteral("segments")).toArray()) {
        const auto item = value.toObject();
        Segment segment{item.value(QStringLiteral("start")).toDouble(-1),
                        item.value(QStringLiteral("end")).toDouble(-1), {}};
        if (segment.start < 0 || segment.end <= segment.start) continue;
        for (const auto &rawCue : item.value(QStringLiteral("cues")).toArray()) {
            const auto cue = rawCue.toArray();
            if (cue.size() != 3) continue;
            const double start = qMax(segment.start, cue.at(0).toDouble(-1));
            const double end = qMin(segment.end, cue.at(1).toDouble(-1));
            const auto text = cue.at(2).toString();
            if (end > start && !text.isEmpty()) segment.cues.append({start, end, text});
        }
        document.segments.append(std::move(segment));
    }
    std::sort(document.segments.begin(), document.segments.end(),
              [](const Segment &a, const Segment &b) { return a.start < b.start; });
    return document;
}

bool SubtitleHistory::update(const QString &track, const std::function<void(Document &)> &change)
{
    if (!available()) return true;
    if (!QDir().mkpath(m_directory)) return false;
    QLockFile lock(QDir(m_directory).filePath(QStringLiteral(".lock")));
    if (!lock.tryLock()) return false;
    auto document = read(track);
    change(document);

    const auto path = filePath(track);
    if (document.segments.isEmpty()) return !QFile::exists(path) || QFile::remove(path);
    QJsonArray segments;
    for (const auto &segment : document.segments) {
        QJsonArray cues;
        for (const auto &cue : segment.cues) cues.append(QJsonArray{cue.start, cue.end, cue.text});
        segments.append(QJsonObject{{QStringLiteral("start"), segment.start}, {QStringLiteral("end"), segment.end},
            {QStringLiteral("cues"), cues}});
    }
    QJsonObject root{{QStringLiteral("version"), 1}, {QStringLiteral("label"), document.label},
                     {QStringLiteral("segments"), segments}, {QStringLiteral("translations"), document.translations}};
    if (!document.subtitleTranslationProfile.isEmpty())
        root.insert(QStringLiteral("subtitleTranslationProfile"), document.subtitleTranslationProfile);
    const auto bytes = QJsonDocument(root).toJson(QJsonDocument::Compact);
    QSaveFile file(path);
    const bool saved = file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
    if (saved) saveMediaTitle();
    return saved;
}

std::optional<SubtitleHistory::Segment> SubtitleHistory::covering(double position) const
{
    const auto index = m_session.constFind(m_track);
    if (index == m_session.cend()) return std::nullopt;
    for (const auto &segment : index->segments) {
        if (segment.start > position) break;
        if (segment.end > position) return segment;
    }
    return std::nullopt;
}

std::optional<double> SubtitleHistory::nextStart(double position) const
{
    const auto index = m_session.constFind(m_track);
    if (index == m_session.cend()) return std::nullopt;
    for (const auto &segment : index->segments) {
        if (segment.start > position) return segment.start;
    }
    return std::nullopt;
}

void SubtitleHistory::erase(Document &document, double start, double end)
{
    QList<Segment> kept;
    QSet<QString> removedTexts;
    const auto appendPart = [&kept](const Segment &segment, double from, double to) {
        if (to <= from) return;
        Segment part{from, to, {}};
        for (const auto &cue : segment.cues) {
            const double start = qMax(cue.start, from);
            const double end = qMin(cue.end, to);
            if (end > start) part.cues.append({start, end, cue.text});
        }
        kept.append(std::move(part));
    };
    for (const auto &segment : document.segments) {
        if (segment.end <= start || segment.start >= end) {
            kept.append(segment);
            continue;
        }
        for (const auto &cue : segment.cues)
            if (cue.end > start && cue.start < end) removedTexts.insert(cue.text);
        appendPart(segment, segment.start, start);
        appendPart(segment, end, segment.end);
    }
    for (const auto &segment : std::as_const(kept))
        for (const auto &cue : segment.cues) removedTexts.remove(cue.text);
    for (const auto &text : std::as_const(removedTexts))
        document.translations.remove(fingerprint({text}));
    document.segments = std::move(kept);
}

void SubtitleHistory::replace(Document &document, const Segment &segment)
{
    erase(document, segment.start, segment.end);
    auto &segments = document.segments;
    const auto position = std::lower_bound(segments.cbegin(), segments.cend(), segment.start,
        [](const Segment &item, double start) { return item.start < start; });
    segments.insert(position, segment);
}

void SubtitleHistory::record(const Segment &segment)
{
    if (m_track.isEmpty() || !std::isfinite(segment.start) || !std::isfinite(segment.end) ||
        segment.start < 0 || segment.end <= segment.start) return;
    auto &document = m_session[m_track];
    replace(document, segment);
    if (!update(m_track, [&](Document &saved) {
            saved.label = document.label;
            replace(saved, segment);
        })) qWarning() << "[AI subtitles] Could not persist a generated interval";
}

std::optional<QString> SubtitleHistory::translation(const QString &profile, const QString &text) const
{
    const auto document = m_session.constFind(m_track);
    if (document == m_session.cend()) return std::nullopt;
    const auto value = document->translations.value(fingerprint({text})).toObject().value(profile);
    if (!value.isString()) return std::nullopt;
    return value.toString();
}

void SubtitleHistory::insertTranslation(Document &document, const QString &profile, const QString &text,
                                         const QString &translation)
{
    const auto key = fingerprint({text});
    auto variants = document.translations.value(key).toObject();
    variants.insert(profile, translation);
    document.translations.insert(key, variants);
}

void SubtitleHistory::rememberTranslation(const QString &profile, const QString &text, const QString &translation)
{
    if (m_track.isEmpty()) return;
    insertTranslation(m_session[m_track], profile, text, translation);
    if (!update(m_track, [&](Document &saved) {
            insertTranslation(saved, profile, text, translation);
        })) qWarning() << "[AI subtitles] Could not persist a translation";
}

bool SubtitleHistory::appendSubtitleCue(Document &document, const SpeechRecognitionUtils::Cue &cue)
{
    auto &segments = document.segments;
    auto it = std::partition_point(segments.cbegin(), segments.cend(),
        [&cue](const Segment &segment) { return segment.end <= cue.start; });
    Segment combined{cue.start, cue.end, {cue}};
    const auto first = it;
    while (it != segments.cend() && it->start < combined.end) {
        const bool duplicate = std::any_of(it->cues.cbegin(), it->cues.cend(), [&cue](const auto &existing) {
            return existing.start == cue.start && existing.end == cue.end && existing.text == cue.text;
        });
        if (duplicate) return false;
        combined.start = qMin(combined.start, it->start);
        combined.end = qMax(combined.end, it->end);
        combined.cues.append(it->cues);
        ++it;
    }
    const auto position = segments.erase(first, it);
    segments.insert(position, std::move(combined));
    return true;
}

bool SubtitleHistory::recordSubtitleTranslation(const QList<SpeechRecognitionUtils::Cue> &cues,
                                                const QString &profile, const QString &translation)
{
    if (m_track.isEmpty() || cues.isEmpty() || translation.trimmed().isEmpty()) return false;
    auto &session = m_session[m_track];
    const auto apply = [&](Document &document) {
        bool changed = false;
        for (const auto &cue : cues) {
            if (!std::isfinite(cue.start) || !std::isfinite(cue.end) ||
                cue.start < 0 || cue.end <= cue.start || cue.text.isEmpty()) continue;
            const auto previous = document.translations.value(fingerprint({cue.text})).toObject().value(profile);
            if (appendSubtitleCue(document, cue) || previous.toString() != translation) {
                insertTranslation(document, profile, cue.text, translation);
                changed = true;
            }
        }
        document.label = session.label;
        document.subtitleTranslationProfile = profile;
        return changed;
    };
    auto updated = session;
    if (!apply(updated)) return false;
    if (!update(m_track, [&](Document &saved) { apply(saved); })) {
        qWarning() << "[AI subtitles] Could not persist translated subtitle cues";
        return false;
    }
    session = std::move(updated);
    return true;
}

QList<QPointF> SubtitleHistory::activeCoverage() const
{
    QList<QPointF> result;
    const auto document = m_session.constFind(m_track);
    if (document == m_session.cend()) return result;
    for (const auto &segment : document->segments) {
        if (!result.isEmpty() && segment.start <= result.last().y() + 0.001)
            result.last().setY(qMax(result.last().y(), segment.end));
        else
            result.append(QPointF(segment.start, segment.end));
    }
    return result;
}

QList<SubtitleHistory::Range> SubtitleHistory::ranges() const
{
    QList<Range> result;
    for (const auto &track : tracks()) {
        const auto document = read(track);
        const double gap = document.subtitleTranslationProfile.isEmpty() ? 0.001 : 5.0;
        for (const auto &segment : document.segments) {
            if (!result.isEmpty() && result.last().track == track && segment.start <= result.last().end + gap)
                result.last().end = qMax(result.last().end, segment.end);
            else
                result.append({track, document.label, segment.start, segment.end});
        }
    }
    return result;
}

QString SubtitleHistory::exportSrt(const QList<Range> &ranges, const QString &translationProfile) const
{
    if (!available() || ranges.isEmpty()) return {};
    QHash<QString, Document> loaded;
    QList<SpeechRecognitionUtils::Cue> cues;
    for (const auto &range : ranges) {
        if (range.track.isEmpty() || range.end <= range.start) continue;
        auto it = loaded.find(range.track);
        if (it == loaded.end()) it = loaded.insert(range.track, read(range.track));
        const auto &document = it.value();
        const auto &profile = document.subtitleTranslationProfile.isEmpty()
            ? translationProfile : document.subtitleTranslationProfile;
        for (const auto &segment : document.segments) {
            if (segment.end <= range.start || segment.start >= range.end) continue;
            for (const auto &cue : segment.cues) {
                const double start = qMax(cue.start, range.start);
                const double end = qMin(cue.end, range.end);
                if (end <= start) continue;
                QString text = cue.text;
                const auto variants = document.translations.value(fingerprint({cue.text})).toObject();
                if (!profile.isEmpty()) {
                    const auto preferred = variants.value(profile).toString().trimmed();
                    if (preferred.isEmpty() && !document.subtitleTranslationProfile.isEmpty()) continue;
                    if (!preferred.isEmpty()) text = preferred;
                } else {
                    for (auto vit = variants.constBegin(); vit != variants.constEnd(); ++vit) {
                        const auto candidate = vit.value().toString().trimmed();
                        if (!candidate.isEmpty()) {
                            text = candidate;
                            break;
                        }
                    }
                }
                if (!text.trimmed().isEmpty()) cues.append({start, end, text.trimmed()});
            }
        }
    }
    if (cues.isEmpty()) return {};
    std::sort(cues.begin(), cues.end(), [](const auto &a, const auto &b) {
        if (!qFuzzyCompare(a.start + 1.0, b.start + 1.0)) return a.start < b.start;
        return a.end < b.end;
    });
    const auto formatSrtTime = [](double seconds) {
        const auto totalMs = qMax<qint64>(0, qRound64(seconds * 1000.0));
        const auto hours = totalMs / 3600000;
        const auto minutes = (totalMs / 60000) % 60;
        const auto secs = (totalMs / 1000) % 60;
        const auto ms = totalMs % 1000;
        return QStringLiteral("%1:%2:%3,%4")
            .arg(hours, 2, 10, QLatin1Char('0'))
            .arg(minutes, 2, 10, QLatin1Char('0'))
            .arg(secs, 2, 10, QLatin1Char('0'))
            .arg(ms, 3, 10, QLatin1Char('0'));
    };
    QStringList blocks;
    int index = 0;
    std::optional<SpeechRecognitionUtils::Cue> lastCue;
    for (const auto &cue : cues) {
        if (lastCue && qAbs(cue.start - lastCue->start) < 0.001 && qAbs(cue.end - lastCue->end) < 0.001 &&
            cue.text == lastCue->text) {
            continue;
        }
        lastCue = cue;
        ++index;
        blocks.append(QStringLiteral("%1\n%2 --> %3\n%4")
            .arg(index)
            .arg(formatSrtTime(cue.start), formatSrtTime(cue.end), cue.text));
    }
    return blocks.join(QStringLiteral("\n\n")) + QLatin1Char('\n');
}

bool SubtitleHistory::remove(const QString &track, double start, double end)
{
    if (track.isEmpty() || end <= start) return false;
    const auto change = [&](Document &document) { erase(document, start, end); };
    if (!update(track, change)) return false;
    if (auto it = m_session.find(track); it != m_session.end()) change(it.value());
    return true;
}

bool SubtitleHistory::clear()
{
    if (!available() || !QDir(m_directory).exists()) {
        m_session.clear();
        return true;
    }
    QLockFile lock(QDir(m_directory).filePath(QStringLiteral(".lock")));
    if (!lock.tryLock()) return false;
    bool complete = true;
    for (const auto &track : tracks()) {
        if (QFile::remove(filePath(track))) m_session.remove(track);
        else complete = false;
    }
    if (complete) m_session.clear();
    return complete;
}
