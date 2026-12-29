#ifndef MEDIAPATHUTILS_H
#define MEDIAPATHUTILS_H

#include <QStringList>

class QFileInfo;

namespace MediaPathUtils {


QString replacePlaybackUrl(QString url, const QString &rules);


QString mappedLocalPath(const QStringList &candidates, const QString &rules);

QString mappedVideoFile(const QStringList &candidates, const QString &rules);
bool openContainingFolder(const QFileInfo &info);

}

#endif
