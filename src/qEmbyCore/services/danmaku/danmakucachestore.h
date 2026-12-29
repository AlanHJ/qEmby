#ifndef DANMAKUCACHESTORE_H
#define DANMAKUCACHESTORE_H

#include "../../models/danmaku/danmakumodels.h"

#include <QJsonArray>
#include <QString>

class DanmakuCacheStore
{
public:
    static constexpr int CurrentMatchAlgorithmVersion = 4;
    static constexpr int AutomaticMatchMaxAgeHours = 24 * 30;

    DanmakuCacheStore() = default;

    bool loadMatch(const DanmakuMediaContext &context,
                   DanmakuMatchCandidate *candidate,
                   bool *manualOverride,
                   int automaticMaxAgeHours = AutomaticMatchMaxAgeHours) const;
    void saveMatch(const DanmakuMediaContext &context,
                   const DanmakuMatchCandidate &candidate,
                   bool manualOverride) const;
    void removeMatch(const DanmakuMediaContext &context) const;

    bool loadFingerprint(const DanmakuMediaContext &context,
                         QString *fileHash,
                         int maxAgeHours = 24 * 30) const;
    void saveFingerprint(const DanmakuMediaContext &context,
                         const QString &fileHash) const;

    void applyCommentHint(DanmakuMatchCandidate &candidate, const QString &scope,
                          int maxAgeHours, bool readCount) const;
    QList<DanmakuComment> loadComments(const QString &provider,
                                       const QString &cacheScope,
                                       const QString &targetId,
                                       int maxAgeHours) const;
    void saveComments(const QString &provider,
                      const QString &cacheScope,
                      const QString &targetId,
                      const QString &sourceTitle,
                      const QList<DanmakuComment> &comments) const;

    bool loadAssPath(const QString &assKey,
                     QString *path,
                     int maxAgeHours) const;
    QString saveAssFile(const QString &assKey, const QString &content) const;

    bool loadSeriesMatch(const DanmakuMediaContext &context, DanmakuMatchCandidate *work,
                         int *offset, bool *manual) const;
    void saveSeriesMatch(const DanmakuMediaContext &context, const DanmakuMatchCandidate &candidate,
                         bool manual) const;
    void clearAll() const;

private:
    QString seriesFilePath(const DanmakuMediaContext &context) const;
    QString baseDirPath() const;
    QString matchesFilePath(const QString &serverId) const;
    QString matchEntryFilePath(const DanmakuMediaContext &context) const;
    QString fingerprintEntryFilePath(const DanmakuMediaContext &context) const;
    QJsonArray readComments(const QString &path, int maxAgeHours) const;
    QString commentsFilePath(const QString &provider,
                             const QString &cacheScope,
                             const QString &targetId) const;
    QString assFilePath(const QString &assKey) const;
};

#endif 
