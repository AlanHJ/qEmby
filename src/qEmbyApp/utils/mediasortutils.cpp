#include "mediasortutils.h"

#include <QCollator>
#include <QDateTime>
#include <QDebug>
#include <algorithm>
#include <utility>

namespace {
QDateTime parseDateTime(const QString& value)
{
    QDateTime result = QDateTime::fromString(value, Qt::ISODateWithMs);
    if (!result.isValid()) result = QDateTime::fromString(value, Qt::ISODate);
    return result;
}

struct SortEntry {
    qsizetype index;
    bool valid = false;
    qint64 number = 0;
    QString title;
};
}

void MediaSortUtils::sortItems(QList<MediaItem>& items, const QString& sortKey, bool descending)
{
    const bool byTitle = sortKey == QLatin1String("SortName");
    if (!byTitle && sortKey != QLatin1String("DateCreated")
        && sortKey != QLatin1String("DatePlayed") && sortKey != QLatin1String("Runtime")
        && sortKey != QLatin1String("PremiereDate")) {
        qWarning() << "[MediaSortUtils] Unsupported sort key:" << sortKey;
        return;
    }

    QList<SortEntry> entries;
    entries.reserve(items.size());
    qsizetype missing = 0;
    for (qsizetype i = 0; i < items.size(); ++i) {
        const MediaItem& item = items.at(i);
        SortEntry entry{i};
        if (byTitle) {
            entry.title = item.sortName.trimmed();
            if (entry.title.isEmpty()) entry.title = item.name.trimmed();
            entry.valid = !entry.title.isEmpty();
        } else if (sortKey == QLatin1String("Runtime")) {
            entry.number = item.runTimeTicks;
            entry.valid = entry.number > 0;
        } else if (sortKey == QLatin1String("PremiereDate")) {
            const QDate date = QDate::fromString(item.premiereDate.left(10), Qt::ISODate);
            entry.valid = date.isValid();
            entry.number = date.toJulianDay();
        } else {
            
            const QDateTime date = parseDateTime(sortKey == QLatin1String("DateCreated")
                ? item.dateCreatedRaw : item.userData.lastPlayedDate);
            entry.valid = date.isValid();
            entry.number = date.toMSecsSinceEpoch();
        }
        if (!entry.valid) ++missing;
        entries.append(std::move(entry));
    }

    QCollator collator;
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    collator.setNumericMode(true);
    std::stable_sort(entries.begin(), entries.end(), [&](const SortEntry& left, const SortEntry& right) {
        if (left.valid != right.valid) return left.valid;
        if (!left.valid) return false;
        const int comparison = byTitle ? collator.compare(left.title, right.title)
            : (left.number < right.number ? -1 : left.number > right.number ? 1 : 0);
        return descending ? comparison > 0 : comparison < 0;
    });

    QList<MediaItem> sorted;
    sorted.reserve(items.size());
    for (const SortEntry& entry : entries) sorted.append(items.at(entry.index));
    items.swap(sorted);
    qDebug() << "[MediaSortUtils] Local sort | key:" << sortKey
             << "| descending:" << descending << "| count:" << items.size()
             << "| missingValues:" << missing;
}
