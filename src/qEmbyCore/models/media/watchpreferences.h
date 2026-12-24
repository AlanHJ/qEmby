#pragma once

#include "mediaitem.h"
#include <QHash>
#include <QSet>


class WatchPreferences
{
public:
    
    void record(const MediaItem &playback, const MediaItem &metadata);
    void orderCandidates(QList<MediaItem> &items) const;

private:
    struct Frequencies {
        void add(const QStringList &values, double weight);
        double affinity(const QStringList &values) const;

        QHash<QString, double> counts;
        double peak = 0.0;
    };

    QSet<QString> m_watchedWorks;
    Frequencies m_genres;
    Frequencies m_tags;
};
