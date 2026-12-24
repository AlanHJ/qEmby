#pragma once

#include "speechrecognitionutils.h"
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointF>
#include <QStringList>
#include <functional>
#include <optional>

class SubtitleHistory
{
public:
    struct Segment {
        double start;
        double end;
        QList<SpeechRecognitionUtils::Cue> cues;
    };

    struct Range {
        QString track;
        QString label;
        double start;
        double end;
    };
    struct Media {
        QString key;
        QString title;
    };

    static QString fingerprint(const QStringList &fields);
    static QList<Media> library(const QString &serverId);
    void begin(const QString &media, bool reuse, const QString &title = {}, const QString &serverId = {});
    void select(const QString &track, const QString &label);
    QString activeTrack() const { return m_track; }
    QString mediaKey() const { return m_media; }
    void invalidate(const QString &track, double start, double end);
    bool available() const { return !m_directory.isEmpty(); }

    std::optional<Segment> covering(double position) const;
    std::optional<double> nextStart(double position) const;
    void record(const Segment &segment);
    std::optional<QString> translation(const QString &profile, const QString &text) const;
    void rememberTranslation(const QString &profile, const QString &text, const QString &translation);
    bool recordSubtitleTranslation(const QList<SpeechRecognitionUtils::Cue> &cues,
                                   const QString &profile, const QString &translation);

    QList<QPointF> activeCoverage() const;
    QList<Range> ranges() const;
    QString exportSrt(const QList<Range> &ranges, const QString &translationProfile = {}) const;
    bool remove(const QString &track, double start, double end);
    bool clear();

private:
    struct Document {
        QString label;
        QList<Segment> segments;
        QJsonObject translations;
        QString subtitleTranslationProfile;
    };

    QString filePath(const QString &track) const;
    QStringList tracks() const;
    void saveMediaTitle() const;
    Document read(const QString &track) const;
    bool update(const QString &track, const std::function<void(Document &)> &change);
    static void erase(Document &document, double start, double end);
    static void replace(Document &document, const Segment &segment);
    static bool appendSubtitleCue(Document &document, const SpeechRecognitionUtils::Cue &cue);
    static void insertTranslation(Document &document, const QString &profile, const QString &text,
                                  const QString &translation);

    QString m_directory;
    QString m_media;
    QString m_title;
    QString m_serverKey;
    QString m_track;
    QHash<QString, Document> m_session;
    bool m_reuse = true;
};

class SubtitleHistoryEvents : public QObject
{
    Q_OBJECT
public:
    static SubtitleHistoryEvents &instance();

signals:
    void deletedFromLibrary(const QString &media, const QString &track, double start, double end);
};
