#ifndef MEDIAITEMUTILS_H
#define MEDIAITEMUTILS_H

#include <QString>
#include <QCoreApplication>

#include <models/media/mediaitem.h>

class MediaItemUtils
{
    Q_DECLARE_TR_FUNCTIONS(MediaItemUtils)
public:
    static QString releaseDateText(const MediaItem& item);
    
    static QString recoveredPathText(const QString &text, const QList<MediaSourceInfo> &sources);
    static QStringList displayTags(const MediaItem& item);
    static QString loadedSearchText(const MediaItem& item);
    static MediaItem withMissingDisplayMetadata(MediaItem item, const MediaItem& detail);
    static QStringList personBiographicalDetails(const MediaItem& item);
    static QString effectiveSeriesTitle(
        const MediaItem &item,
        const QString &fallbackSeriesName = QString());
    static QString episodeCode(const MediaItem &item, bool zeroPad = true);
    static QString playbackTitle(
        const MediaItem &item,
        const QString &fallbackSeriesName = QString());
    static MediaItem withResumeContext(
        MediaItem displayItem,
        const MediaItem &resumeItem);
    static bool isCompletedWatchingItem(const MediaItem &item);
    static bool hasResumeProgress(const MediaItem &item);
    static double playbackProgressPercentage(const MediaItem &item);
    static bool canRemoveFromResume(const MediaItem &item);
    static QString resumeActionItemId(const MediaItem &item);
};

#endif 
