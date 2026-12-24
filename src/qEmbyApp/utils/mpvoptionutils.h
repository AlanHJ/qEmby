#pragma once

#include <QVariant>
#include <mpv/client.h>

namespace MpvOptionUtils {
int setOption(mpv_handle *mpv, const QString &name, const QVariant &value);
}
