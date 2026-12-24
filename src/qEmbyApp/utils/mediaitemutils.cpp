#include "mediaitemutils.h"

#include <QChar>
#include <QCoreApplication>
#include <QDate>
#include <QDebug>
#include <QStringView>
#include <QTextDocument>
#include <QTextDocumentFragment>
#include <QUrl>

namespace
{

bool hasResumeProgressData(const MediaUserDataInfo &userData)
{
    return userData.playbackPositionTicks > 0 || (userData.playedPercentage > 0.0 && userData.playedPercentage < 100.0);
}

double calculatePlaybackProgressPercentage(const MediaUserDataInfo &userData,
                                           long long runTimeTicks)
{
    if (userData.playedPercentage > 0.0 && userData.playedPercentage < 100.0)
    {
        return userData.playedPercentage;
    }

    if (userData.playbackPositionTicks > 0 && runTimeTicks > userData.playbackPositionTicks)
    {
        return 100.0 * static_cast<double>(userData.playbackPositionTicks) /
               static_cast<double>(runTimeTicks);
    }

    return 0.0;
}

void copyResumeContext(MediaItem &target, const MediaItem &source)
{
    target.hasResumeContext = true;
    target.resumeItemId = source.id.trimmed();
    target.resumeUserData = source.userData;
    const double progressPercentage =
        calculatePlaybackProgressPercentage(source.userData, source.runTimeTicks);
    if (progressPercentage > 0.0)
    {
        target.resumeUserData.playedPercentage = progressPercentage;
    }
}


void recoverPathLine(QString &line, const QStringList &sourcePaths)
{
    const qsizetype start = line.indexOf(QChar::ReplacementCharacter);
    if (start < 0)
        return;
    qsizetype end = start + 1;
    while (end < line.size() && line.at(end) == QChar::ReplacementCharacter)
        ++end;
    if (end - start > 4 || line.indexOf(QChar::ReplacementCharacter, end) >= 0)
        return;

    const QString path = line.trimmed().replace(u'\\', u'/');
    if (!path.contains(u'/') || path.contains(QStringLiteral("://")) ||
        path.contains(u'?') || path.contains(u'#'))
        return;

    const bool isStrm = path.endsWith(QStringLiteral(".strm"), Qt::CaseInsensitive);
    const qsizetype gap = path.indexOf(QChar::ReplacementCharacter);
    QString prefix = path.left(gap);
    QString suffix = path.mid(gap + end - start);
    if (isStrm) {
        
        suffix.chop(5);
        const qsizetype slash = prefix.lastIndexOf(u'/');
        if (slash > 0)
            prefix = prefix.mid(prefix.lastIndexOf(u'/', slash - 1) + 1);
    }
    if (!prefix.startsWith(u'/'))
        prefix.prepend(u'/');
    if (prefix.indexOf(u'/', 1) < 0 && !suffix.contains(u'/'))
        return;

    QString replacement;
    for (const QString &sourcePath : sourcePaths) {
        QStringView source(sourcePath);
        if (isStrm) {
            const qsizetype dot = source.lastIndexOf(u'.');
            if (dot <= source.lastIndexOf(u'/') + 1)
                continue;
            source = source.left(dot);
        }
        if (!source.endsWith(suffix))
            continue;
        const qsizetype right = source.size() - suffix.size();
        if (right <= prefix.size())
            continue;
        const qsizetype length = source.at(right - 1).isLowSurrogate() ? 2 : 1;
        const qsizetype left = right - length;
        if (left < prefix.size() || !source.left(left).endsWith(prefix))
            continue;
        const QString candidate = source.sliced(left, length).toString();
        if (!candidate.isValidUtf16() || candidate.at(0).unicode() < 0x80 ||
            !QChar::isPrint(candidate.toUcs4().first()))
            continue;
        if (!replacement.isEmpty() && replacement != candidate) {
            qDebug() << "[MediaItemUtils] Path recovery skipped: conflicting sources";
            return;
        }
        replacement = candidate;
    }
    if (!replacement.isEmpty()) {
        line.replace(start, end - start, replacement);
        qDebug() << "[MediaItemUtils] Recovered display character"
                 << "replacementCount=" << end - start << "strm=" << isStrm;
    }
}

} 

QString MediaItemUtils::recoveredPathText(const QString &text, const QList<MediaSourceInfo> &sources)
{
    if (!text.contains(QChar::ReplacementCharacter) || sources.isEmpty())
        return text;

    QStringList paths;
    for (const auto &source : sources) {
        
        const QUrl url(source.path);
        if (!url.isValid())
            continue;
        QString path = url.path(QUrl::FullyDecoded).replace(u'\\', u'/');
        if (path.isEmpty() || path.contains(QChar::ReplacementCharacter))
            continue;
        if (!path.startsWith(u'/'))
            path.prepend(u'/');
        paths.append(path);
    }
    if (paths.isEmpty())
        return text;

    QStringList lines = text.split(u'\n');
    for (QString &line : lines)
        recoverPathLine(line, paths);
    return lines.join(u'\n');
}

QString MediaItemUtils::releaseDateText(const MediaItem& item)
{
    QString dateText = item.premiereDate.trimmed();
    if (!dateText.isEmpty()) {
        const int timeSeparator = dateText.indexOf(QLatin1Char('T'));
        if (timeSeparator > 0) dateText = dateText.left(timeSeparator);
        const QString dateOnly = dateText.left(qMin(dateText.length(), qsizetype(10)));
        const QDate date = QDate::fromString(dateOnly, Qt::ISODate);
        return date.isValid() ? date.toString(QStringLiteral("yyyy-MM-dd")) : dateOnly;
    }
    return item.productionYear > 0 ? QString::number(item.productionYear) : QString();
}

QStringList MediaItemUtils::displayTags(const MediaItem& item)
{
    QStringList tags;
    for (const QStringList* values : {&item.genres, &item.tags}) {
        for (const QString& value : *values) {
            const QString tag = value.trimmed();
            if (!tag.isEmpty() && !tags.contains(tag, Qt::CaseInsensitive))
                tags.append(tag);
        }
    }
    return tags;
}

QString MediaItemUtils::loadedSearchText(const MediaItem& item)
{
    QStringList fields{
        item.name, item.originalTitle, item.sortName, item.seriesName,
        item.collectionName, item.album, item.albumArtist, item.type,
        item.mediaType, item.collectionType, item.officialRating, item.container,
        item.path, item.premiereDate, item.endDate, item.dateCreated,
        item.dateCreatedRaw, item.userData.lastPlayedDate, episodeCode(item),
        Qt::mightBeRichText(item.overview)
            ? QTextDocumentFragment::fromHtml(item.overview).toPlainText()
            : item.overview
    };
    fields.append(item.artists);
    fields.append(item.genres);
    fields.append(item.tags);
    fields.append(item.taglines);
    fields.append(item.productionLocations);
    for (const auto& person : item.people)
        fields.append({person.name, person.role, person.type});
    for (const auto& studio : item.studios)
        fields.append(studio.name);
    for (const auto& link : item.externalUrls)
        fields.append(link.name);
    for (auto it = item.providerIds.cbegin(); it != item.providerIds.cend(); ++it)
        fields.append({it.key(), it.value().toString()});

    for (const auto& source : item.mediaSources) {
        fields.append({source.name, source.container, source.path});
        for (const auto& stream : source.mediaStreams) {
            fields.append({stream.title, stream.displayTitle, stream.type, stream.codec,
                           stream.codecTag, stream.profile, stream.displayLanguage, stream.language,
                           stream.channelLayout, stream.aspectRatio, stream.pixelFormat,
                           stream.extendedVideoType, stream.extendedVideoSubType});
        }
    }
    for (const int value : {item.productionYear, item.criticRating, item.width, item.height,
                            item.childCount, item.recursiveItemCount, item.userData.playCount}) {
        if (value > 0)
            fields.append(QString::number(value));
    }
    for (const auto value : {item.size, item.bitrate}) {
        if (value > 0)
            fields.append(QString::number(value));
    }
    if (item.width > 0 && item.height > 0)
        fields.append(QStringLiteral("%1x%2").arg(item.width).arg(item.height));
    if (item.communityRating > 0)
        fields.append(QString::number(item.communityRating));
    if (item.runTimeTicks >= 600000000)
        fields.append(QString::number(item.runTimeTicks / 600000000));

    return fields.join(QChar(0x001f)).normalized(QString::NormalizationForm_KC).toCaseFolded();
}

MediaItem MediaItemUtils::withMissingDisplayMetadata(MediaItem item, const MediaItem& detail)
{
    if (item.id != detail.id || (!detail.type.isEmpty() && detail.type != item.type))
        return item;
    
    if (item.overview.trimmed().isEmpty()) item.overview = detail.overview;
    if (item.premiereDate.trimmed().isEmpty()) item.premiereDate = detail.premiereDate;
    if (item.productionYear <= 0) item.productionYear = detail.productionYear;
    if (item.communityRating <= 0) item.communityRating = detail.communityRating;
    if (item.officialRating.trimmed().isEmpty()) item.officialRating = detail.officialRating;
    if (item.genres.isEmpty()) item.genres = detail.genres;
    if (item.tags.isEmpty()) item.tags = detail.tags;
    if (item.runTimeTicks <= 0) item.runTimeTicks = detail.runTimeTicks;
    return item;
}

QStringList MediaItemUtils::personBiographicalDetails(const MediaItem& item)
{
    QStringList details;
    if (item.type != QStringLiteral("Person")) return details;
    if (!item.premiereDate.trimmed().isEmpty())
        details.append(tr("Born: %1").arg(item.premiereDate));
    if (!item.productionLocations.isEmpty())
        details.append(tr("Birthplace: %1").arg(item.productionLocations.join(QStringLiteral(", "))));
    if (!item.endDate.trimmed().isEmpty())
        details.append(tr("Died: %1").arg(item.endDate));
    return details;
}

QString MediaItemUtils::effectiveSeriesTitle(const MediaItem &item, const QString &fallbackSeriesName)
{
    const QString seriesTitle = item.seriesName.trimmed();
    if (!seriesTitle.isEmpty())
    {
        return seriesTitle;
    }

    return fallbackSeriesName.trimmed();
}

QString MediaItemUtils::episodeCode(const MediaItem &item, bool zeroPad)
{
    if (item.parentIndexNumber < 0 || item.indexNumber < 0)
    {
        return QString();
    }

    if (zeroPad)
    {
        return QStringLiteral("S%1E%2")
            .arg(item.parentIndexNumber, 2, 10, QChar('0'))
            .arg(item.indexNumber, 2, 10, QChar('0'));
    }

    return QStringLiteral("S%1E%2").arg(item.parentIndexNumber).arg(item.indexNumber);
}

QString MediaItemUtils::playbackTitle(const MediaItem &item, const QString &fallbackSeriesName)
{
    const QString itemTitle = item.name.trimmed();
    const bool isEpisode =
        item.type == QStringLiteral("Episode") || (!item.seriesId.trimmed().isEmpty() && item.indexNumber >= 0);

    if (!isEpisode)
    {
        return itemTitle.isEmpty() ? item.name : itemTitle;
    }

    const QString seriesTitle = effectiveSeriesTitle(item, fallbackSeriesName);
    const QString code = episodeCode(item);

    if (!seriesTitle.isEmpty() && !code.isEmpty() && !itemTitle.isEmpty())
    {
        return QCoreApplication::translate("MediaItemUtils", "%1 - %2 - %3").arg(seriesTitle, code, itemTitle);
    }

    if (!seriesTitle.isEmpty() && !itemTitle.isEmpty())
    {
        return QCoreApplication::translate("MediaItemUtils", "%1 - %2").arg(seriesTitle, itemTitle);
    }

    if (!code.isEmpty() && !itemTitle.isEmpty())
    {
        return QCoreApplication::translate("MediaItemUtils", "%1 - %2").arg(code, itemTitle);
    }

    return itemTitle.isEmpty() ? item.name : itemTitle;
}

MediaItem MediaItemUtils::withResumeContext(MediaItem displayItem, const MediaItem &resumeItem)
{
    copyResumeContext(displayItem, resumeItem);
    return displayItem;
}

bool MediaItemUtils::isCompletedWatchingItem(const MediaItem &item)
{
    const QString itemId = item.id.trimmed();
    return !itemId.isEmpty() && item.userData.played &&
           (item.type == QStringLiteral("Movie") ||
            item.type == QStringLiteral("Series"));
}

bool MediaItemUtils::hasResumeProgress(const MediaItem &item)
{
    const MediaUserDataInfo &userData = item.hasResumeContext ? item.resumeUserData : item.userData;
    return hasResumeProgressData(userData);
}

double MediaItemUtils::playbackProgressPercentage(const MediaItem &item)
{
    const MediaUserDataInfo &userData = item.hasResumeContext ? item.resumeUserData : item.userData;
    return calculatePlaybackProgressPercentage(userData, item.runTimeTicks);
}

bool MediaItemUtils::canRemoveFromResume(const MediaItem &item)
{
    if (item.hasResumeContext)
    {
        return !item.resumeItemId.trimmed().isEmpty() && hasResumeProgressData(item.resumeUserData);
    }

    return hasResumeProgressData(item.userData);
}

QString MediaItemUtils::resumeActionItemId(const MediaItem &item)
{
    if (item.hasResumeContext && !item.resumeItemId.trimmed().isEmpty())
    {
        return item.resumeItemId.trimmed();
    }

    return item.id.trimmed();
}
