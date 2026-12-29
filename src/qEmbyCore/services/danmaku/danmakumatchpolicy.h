#pragma once

#include "danmakusettings.h"


class DanmakuTitle final
{
public:
    explicit DanmakuTitle(QString text, bool episodeTitle = false);
    double similarity(const DanmakuTitle &other) const;
    enum class Edition { Unrelated, Same, Different };
    Edition filmEdition(const DanmakuTitle &other) const;
    QString subject;
    QString key;
    int year = 0;
    int season = -1;
    int episode = -1;
    int absoluteEpisode = -1;
    int part = -1;
};

class DanmakuMatchPolicy final
{
public:
    explicit DanmakuMatchPolicy(DanmakuMediaContext context);
    void evaluate(DanmakuMatchCandidate &candidate, int filteredEpisode = -1) const;
    bool eligible(const DanmakuMatchCandidate &candidate) const;
    bool sameDanmuApiRelease(const DanmakuMatchCandidate &a, const DanmakuMatchCandidate &b) const;
    DanmakuMatchCandidate select(const QList<DanmakuMatchCandidate> &candidates,
                                const DanmakuMatchPreferences &preferences = {}) const;
    void prepareForDisplay(QList<DanmakuMatchCandidate> &candidates, const QString &query,
                           bool partial = false) const;
    DanmakuMediaContext searchContext(QString query) const;
    DanmakuMediaContext context;

private:
    DanmakuTitle m_work;
    DanmakuTitle m_original;
    DanmakuTitle m_file;
    DanmakuTitle m_episode;
    double relevance(const DanmakuTitle &work) const;
};
