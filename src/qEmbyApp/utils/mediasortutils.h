#ifndef MEDIASORTUTILS_H
#define MEDIASORTUTILS_H

#include <models/media/mediaitem.h>

namespace MediaSortUtils {

void sortItems(QList<MediaItem>& items, const QString& sortKey, bool descending);
}

#endif
