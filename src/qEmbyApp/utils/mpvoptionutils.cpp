#include "mpvoptionutils.h"

#include <QStringList>
#include <vector>

namespace MpvOptionUtils {
int setOption(mpv_handle *mpv, const QString &name, const QVariant &value)
{
    const QByteArray key = name.toUtf8();
    if (value.metaType().id() == QMetaType::Bool) {
        int flag = value.toBool();
        return mpv_set_option(mpv, key.constData(), MPV_FORMAT_FLAG, &flag);
    }
    if (value.metaType().id() == QMetaType::QStringList ||
        value.metaType().id() == QMetaType::QVariantList) {
        const QStringList strings = value.toStringList();
        std::vector<QByteArray> bytes;
        std::vector<mpv_node> nodes(strings.size());
        bytes.reserve(strings.size());
        for (const QString &string : strings) bytes.push_back(string.toUtf8());
        for (size_t i = 0; i < bytes.size(); ++i) {
            nodes[i].format = MPV_FORMAT_STRING;
            nodes[i].u.string = bytes[i].data();
        }
        mpv_node_list list{};
        list.num = static_cast<int>(nodes.size());
        list.values = nodes.data();
        mpv_node node{};
        node.format = MPV_FORMAT_NODE_ARRAY;
        node.u.list = &list;
        return mpv_set_option(mpv, key.constData(), MPV_FORMAT_NODE, &node);
    }
    const QByteArray text = value.toString().toUtf8();
    return mpv_set_option_string(mpv, key.constData(), text.constData());
}
}
