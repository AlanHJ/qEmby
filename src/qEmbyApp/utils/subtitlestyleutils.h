#ifndef SUBTITLESTYLEUTILS_H
#define SUBTITLESTYLEUTILS_H

#include <QString>
#include <QVariant>

class MpvController;

namespace SubtitleStyleUtils {

bool isSubtitleStyleKey(const QString &key);
bool isAssTrack(const QVariantList &tracks, int trackId);
bool matchesSelection(const QVariantList &tracks, int primaryId, int secondaryId = 0);
const QVariantMap &danmakuPrimarySubtitleOptions();
void applyToController(MpvController *controller,
                       bool danmakuOnPrimary = false,
                       bool contentIsAss = false);

} 

#endif 
