#include "whispermodelutils.h"

#include "aisubtitleconfig.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStringList>
#include <algorithm>

namespace WhisperModelUtils {
namespace {

bool matches(const QFileInfo &file, const Model &model)
{
    return file.isFile() && file.isReadable() && file.size() == model.bytes &&
           file.fileName() == QLatin1String(model.fileName);
}

QString previousInstallDirectory()
{
    QDir installDirectory(QCoreApplication::applicationDirPath());
#ifdef Q_OS_LINUX
    const QFileInfo appImage(qEnvironmentVariable("APPIMAGE"));
    if (appImage.isAbsolute() && appImage.isFile()) {
        installDirectory = appImage.absoluteDir();
    }
#elif defined(Q_OS_MACOS)
    
    if (installDirectory.dirName() == QStringLiteral("MacOS")) {
        QDir bundleParent = installDirectory;
        if (bundleParent.cdUp() && bundleParent.dirName() == QStringLiteral("Contents") &&
            bundleParent.cdUp() && bundleParent.dirName().endsWith(QStringLiteral(".app")) &&
            bundleParent.cdUp()) {
            installDirectory = bundleParent;
        }
    }
#endif
    return installDirectory.filePath(QStringLiteral("speech-models"));
}

QStringList managedDirectories(const QString &directory)
{
    QStringList directories{directory, defaultDirectory(), previousInstallDirectory()};
    directories.removeDuplicates();
    return directories;
}

}

const QList<Model> &catalog()
{
    
    
    static const QList<Model> models{
        {"Tiny", "ggml-tiny.bin", 77691713, "be07e048e1e599ad46341c8d2a135645097a538221678b7acdd1b1919c6e1b21",
         273, QT_TRANSLATE_NOOP("WhisperModelSettings", "Lightest model, prioritizes speed")},
        {"Base", "ggml-base.bin", 147951465, "60ed5bc3dd14eea856493d334349b405782ddcaf0028d4b5df4088345fba2efe",
         388, QT_TRANSLATE_NOOP("WhisperModelSettings", "Recommended starting model for playback")},
        {"Small", "ggml-small.bin", 487601967, "1be3a9b2063867b937e64e2ec7483364a79917e157fa98c5d94b5c1fffea987b",
         852, QT_TRANSLATE_NOOP("WhisperModelSettings", "Try when Base is inaccurate")},
        {"Medium", "ggml-medium.bin", 1533763059, "6c14d5adee5f86394037b4e4e8b59f1673b6cee10e3cf0b11bbdbee79c156208",
         2100, QT_TRANSLATE_NOOP("WhisperModelSettings", "Prioritizes accuracy and needs more processing time")},
        {"Large v3 Turbo", "ggml-large-v3-turbo.bin", 1624555275, "1fc70f774d38eb169993ac391eea357ef47c88757ef72ee5943879b7e8e2bc69",
         0, QT_TRANSLATE_NOOP("WhisperModelSettings", "Faster transcription than Large v3")},
        {"Large v3", "ggml-large-v3.bin", 3095033483LL, "64d182b440b98d5203c4f9bd541544d84c605196c4f7b845dfa11fb23594d1e2",
         3900, QT_TRANSLATE_NOOP("WhisperModelSettings", "For higher accuracy when slower subtitles are acceptable")},
    };
    return models;
}

QString defaultDirectory()
{
    return QDir(AiSubtitleConfig::storage().dataDirectory()).filePath(QStringLiteral("speech-models"));
}

QString downloadDirectory()
{
    const auto directory = AiSubtitleConfig::get<QString>(AiSubtitleConfig::AiWhisperModelDirectory);
    return directory.isEmpty() ? defaultDirectory() : directory;
}

QString filePath(const Model &model, const QString &directory)
{
    return QDir(directory).filePath(QString::fromLatin1(model.fileName));
}

QString installedPath(const Model &model, const QString &directory, const QString &activePath)
{
    
    if (matches(QFileInfo(activePath), model)) {
        return activePath;
    }
    
    for (const auto &candidate : managedDirectories(directory)) {
        const QFileInfo file(filePath(model, candidate));
        if (matches(file, model)) {
            return file.absoluteFilePath();
        }
    }
    return {};
}

bool canDelete(const Model &model, const QString &directory, const QString &path)
{
    const QFileInfo file(path);
    if (file.isSymLink() || !matches(file, model)) return false;
    const auto parent = file.dir().canonicalPath();
    if (parent.isEmpty()) return false;
    const auto directories = managedDirectories(directory);
    return std::any_of(directories.cbegin(), directories.cend(), [&parent](const QString &candidate) {
        return QDir(candidate).canonicalPath() == parent;
    });
}

QUrl downloadUrl(const Model &model)
{
    return QUrl(QStringLiteral("https://huggingface.co/ggerganov/whisper.cpp/resolve/"
                               "5359861c739e955e79d9a303bcbc70fb988958b1/%1")
                    .arg(QString::fromLatin1(model.fileName)));
}

}
