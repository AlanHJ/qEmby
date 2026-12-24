#pragma once

#include <QByteArray>
#include <QString>
#include <QVariant>
#include <functional>
#include <optional>

class QObject;

namespace QEmbyPluginStorage {


struct Store {
    QVariant (*value)(const QString &key, const QVariant &fallback);
    void (*setValue)(const QString &key, const QVariant &value);
    QString (*dataDirectory)();
    void (*observe)(QObject *context, std::function<void(const QString &)> changed);
    QByteArray (*sealSecret)(const QByteArray &plain);
    std::optional<QByteArray> (*openSecret)(const QByteArray &cipher);
};

}
