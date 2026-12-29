#include "mediapathutils.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QUrl>

namespace {
struct PathRule {
    QString source;
    QString target;
};

QList<PathRule> parseRules(const QString &text)
{
    QList<PathRule> rules;
    const auto lines = text.split(u'\n', Qt::SkipEmptyParts);
    for (const QString &line : lines) {
        const auto separator = line.indexOf(QStringLiteral("=>"));
        if (separator <= 0)
            continue;
        const auto source = line.left(separator).trimmed();
        if (!source.isEmpty())
            rules.append(PathRule{source, line.mid(separator + 2).trimmed()});
    }
    return rules;
}

QString mapDirectory(QString path, const QList<PathRule> &rules)
{
    path = path.trimmed();
    path.replace(u'\\', u'/');
    if (path.isEmpty())
        return {};


    if (path.contains(QStringLiteral("://")))
        path = path.section(u'?', 0, 0).section(u'#', 0, 0);

    bool matched = false;
    for (const auto &rule : rules) {
        if (rule.target.isEmpty())
            continue;
        QString prefix = rule.source;
        prefix.replace(u'\\', u'/');
        if (prefix.endsWith(u'/') && path == prefix.chopped(1))
            prefix.chop(1);
        if (!path.startsWith(prefix))
            continue;
        QString suffix = path.mid(prefix.size());

        if (!suffix.isEmpty() && !prefix.endsWith(u'/') && !suffix.startsWith(u'/') &&
            !suffix.startsWith(QStringLiteral("%2F"), Qt::CaseInsensitive) &&
            !suffix.startsWith(QStringLiteral("%5C"), Qt::CaseInsensitive))
            continue;

        path = rule.target;
        path.replace(u'\\', u'/');
        if (path.endsWith(u'/') && suffix.startsWith(u'/'))
            suffix.remove(0, 1);
        else if (!path.endsWith(u'/') && !suffix.isEmpty() && !suffix.startsWith(u'/'))
            path += u'/';
        path += suffix;
        matched = true;
    }
    if (!matched)
        return {};

    if (path.startsWith(QStringLiteral("file://"), Qt::CaseInsensitive)) {
        const QUrl url(path);
        if (!url.isValid() || !url.userInfo().isEmpty())
            return {};
        path = url.toLocalFile();
    } else if (path.contains(QStringLiteral("://"))) {
        return {};
    } else if (path.contains(u'%')) {
        path = QUrl::fromPercentEncoding(path.toUtf8());
    }

    path.replace(u'\\', u'/');
#ifdef Q_OS_WIN
    if (path.size() == 2 && path.at(0).isLetter() && path.endsWith(u':'))
        path += u'/';
#endif
    if (!QDir::isAbsolutePath(path) || path.startsWith(u':') ||
        path.contains(u'\0') || path.contains(u'\n') || path.contains(u'\r') ||
        path.split(u'/').contains(QStringLiteral("..")))
        return {};
    return QDir::cleanPath(path);
}
}

namespace MediaPathUtils {
QString replacePlaybackUrl(QString url, const QString &rules)
{
    const auto replacements = parseRules(rules);
    for (const auto &rule : replacements) {
        if (!url.contains(rule.source))
            continue;
        url.replace(rule.source, rule.target);
        if (!url.contains(QStringLiteral("://")))
            url = QUrl::fromPercentEncoding(url.toUtf8());
    }
    return url;
}

QString mappedLocalPath(const QStringList &candidates, const QString &rules)
{
    const auto replacements = parseRules(rules);
    if (replacements.isEmpty())
        return {};
    for (const auto &candidate : candidates) {
        const auto path = mapDirectory(candidate, replacements);
        if (!path.isEmpty())
            return path;
    }
    return {};
}

QString mappedVideoFile(const QStringList &candidates, const QString &rules)
{
    const auto replacements = parseRules(rules);
    if (replacements.isEmpty())
        return {};


    static const QStringList videoExtensions{
        QStringLiteral("mp4"), QStringLiteral("m4v"), QStringLiteral("mov"),
        QStringLiteral("mkv"), QStringLiteral("webm"), QStringLiteral("avi"),
        QStringLiteral("ts"), QStringLiteral("m2ts"), QStringLiteral("mts"),
        QStringLiteral("wmv"), QStringLiteral("flv"), QStringLiteral("mpeg"),
        QStringLiteral("mpg"), QStringLiteral("vob"), QStringLiteral("rmvb")
    };
    for (const auto &candidate : candidates) {
        const auto path = mapDirectory(candidate, replacements);
        if (path.isEmpty() || !videoExtensions.contains(QFileInfo(path).suffix(), Qt::CaseInsensitive))
            continue;
#ifdef Q_OS_WIN

        if (path.startsWith(QStringLiteral("//?/")) || path.startsWith(QStringLiteral("//./")) ||
            path.indexOf(u':', 2) >= 0)
            continue;
#endif
        return path;
    }
    return {};
}

bool openContainingFolder(const QFileInfo &info)
{
    if (info.filePath().trimmed().isEmpty())
        return false;
    const QString directory = info.isDir() ? info.absoluteFilePath() : info.absolutePath();
    if (directory.isEmpty())
        return false;

#if defined(Q_OS_WIN)
    if (info.isFile() && QProcess::startDetached(
            QStringLiteral("explorer.exe"),
            {QStringLiteral("/select,"), QDir::toNativeSeparators(info.absoluteFilePath())}))
        return true;
#elif defined(Q_OS_MACOS)
    if (info.isFile() && QProcess::startDetached(
            QStringLiteral("open"), {QStringLiteral("-R"), info.absoluteFilePath()}))
        return true;
#endif
    return QDesktopServices::openUrl(QUrl::fromLocalFile(directory));
}
}
