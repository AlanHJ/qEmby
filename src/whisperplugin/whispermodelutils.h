#pragma once

#include <QList>
#include <QString>
#include <QUrl>

namespace WhisperModelUtils {

struct Model {
    const char *name;
    const char *fileName;
    qint64 bytes;
    const char *sha256;
    int memoryMb;
    const char *recommendation;
};

const QList<Model> &catalog();
QString defaultDirectory();
QString downloadDirectory();
QString filePath(const Model &model, const QString &directory);
QString installedPath(const Model &model, const QString &directory, const QString &activePath);
bool canDelete(const Model &model, const QString &directory, const QString &path);
QUrl downloadUrl(const Model &model);

}
