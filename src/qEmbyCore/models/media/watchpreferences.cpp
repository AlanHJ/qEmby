#include "watchpreferences.h"

#include <QDebug>
#include <QRandomGenerator>
#include <algorithm>
#include <random>
#include <utility>

void WatchPreferences::Frequencies::add(const QStringList &values, double weight)
{
    QSet<QString> seen;
    for (const QString &value : values) {
        const QString key = value.trimmed().toCaseFolded();
        if (key.isEmpty() || seen.contains(key)) continue;
        seen.insert(key);
        double &count = counts[key];
        count += weight;
        peak = std::max(peak, count);
    }
}

double WatchPreferences::Frequencies::affinity(const QStringList &values) const
{
    if (peak == 0.0) return 0.0;
    double strongest = 0.0;
    for (const QString &value : values)
        strongest = std::max(strongest, counts.value(value.trimmed().toCaseFolded()));
    return strongest / peak;
}

void WatchPreferences::record(const MediaItem &playback, const MediaItem &metadata)
{
    const QString workId = playback.type == QStringLiteral("Episode")
                               ? playback.seriesId : playback.id;
    if (workId.isEmpty() || m_watchedWorks.contains(workId)) return;

    
    const double recency = 12.0 / (12.0 + m_watchedWorks.size());
    m_watchedWorks.insert(workId);
    m_genres.add(metadata.genres.isEmpty() ? playback.genres : metadata.genres, recency);
    m_tags.add(metadata.tags.isEmpty() ? playback.tags : metadata.tags, recency);
}

void WatchPreferences::orderCandidates(QList<MediaItem> &items) const
{
    qDebug() << "[WatchPreferences] Ordering recommendations"
             << "| works=" << m_watchedWorks.size() << "| genres=" << m_genres.counts.size()
             << "| tags=" << m_tags.counts.size() << "| candidates=" << items.size();
    if (m_genres.counts.isEmpty() && m_tags.counts.isEmpty()) return;

    struct Draw {
        double key;
        qsizetype index;
    };
    QList<Draw> draws;
    draws.reserve(items.size());
    auto &random = *QRandomGenerator::global();
    for (qsizetype i = 0; i < items.size(); ++i) {
        const MediaItem &item = items.at(i);
        
        
        double weight = 1.0 + 5.0 * m_genres.affinity(item.genres)
                            + 2.0 * m_tags.affinity(item.tags);
        if (m_watchedWorks.contains(item.id) || item.userData.played ||
            item.userData.playbackPositionTicks > 0)
            weight *= 0.15;
        
        draws.append(Draw{std::exponential_distribution<double>(weight)(random), i});
    }
    std::sort(draws.begin(), draws.end(),
              [](const Draw &a, const Draw &b) { return a.key < b.key; });
    QList<MediaItem> ordered;
    ordered.reserve(items.size());
    for (const Draw &draw : std::as_const(draws))
        ordered.append(std::move(items[draw.index]));
    items = std::move(ordered);
}
