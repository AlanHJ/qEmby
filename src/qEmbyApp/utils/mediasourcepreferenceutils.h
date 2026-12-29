#ifndef MEDIASOURCEPREFERENCEUTILS_H
#define MEDIASOURCEPREFERENCEUTILS_H

#include <QList>
#include <QString>
#include <QStringList>
#include <models/media/playbackinfo.h>

struct MediaItem;

namespace MediaSourcePreferenceUtils {

bool isReusableVideoSource(const MediaSourceInfo &source);
bool hasReadySingleSource(const QList<MediaSourceInfo> &sources);
bool hasAudioTracks(const MediaSourceInfo &source);
QString mappedDirectPlayVideoFile(const MediaItem &item,
                                  const MediaSourceInfo &source,
                                  const QString &mappingRules);
bool hasMappedSingleSource(const MediaItem &item, const QString &mappingRules);
bool completeAudioTracks(QList<MediaSourceInfo> &sources,
                         const QList<MediaSourceInfo> &fallback);

QStringList splitPreferredVersionRules(const QString &rawRules);

QList<int> preferredMediaSourceOrder(const QList<MediaSourceInfo> &mediaSources,
                                     const QString &rawRules);

int resolvePreferredMediaSourceIndex(const QList<MediaSourceInfo> &mediaSources,
                                     const QString &rawRules,
                                     const QString &rememberedSourceId = QString());

QString rememberedMediaSourceId(const QString &serverId, const QString &mediaId);
void rememberMediaSourceId(const QString &serverId, const QString &mediaId,
                           const QString &mediaSourceId);

} 

#endif 
