#ifndef DETAILACTIONWIDGET_H
#define DETAILACTIONWIDGET_H

#include <QWidget>
#include <QPoint>
#include "models/media/mediaitem.h"
#include <optional>

class QPushButton;
class QProgressBar;
class QLabel;
class ModernMenuButton;
class SplitPlayerButton;

class DetailActionWidget : public QWidget {
    Q_OBJECT
public:
    explicit DetailActionWidget(QWidget* parent = nullptr);

    void setupNormalMode(const MediaItem& item);
    void setupSeriesMode(const MediaItem& nextUpItem, const QString& epTag);
    void setSeriesLoadingMode();

    void setFavoriteState(bool isFavorite);
    void setPlayedState(bool played);
    void setSources(const QList<MediaSourceInfo>& sources, int currentIndex = -1);
    void setStreams(const MediaSourceInfo& source,
                    std::optional<int> rememberedAudioIndex = std::nullopt,
                    std::optional<int> rememberedSubtitleIndex = std::nullopt);
    void clear();

    int currentSourceIndex() const;
    int currentAudioIndex() const;
    int currentSubtitleIndex() const;

    
    void refreshExtPlayerButton();

signals:
    void playRequested();
    void resumeRequested();
    void favoriteRequested();
    void playedToggleRequested();
    void moreMenuRequested(const QPoint &globalPos);
    void sourceVersionChanged(int index);
    void audioStreamChanged(int streamIndex);
    void subtitleStreamChanged(int streamIndex);
    void externalPlayRequested(const QString &playerPath);

private:
    void updatePlaybackControls(const MediaItem *resumeItem, const QString &episodeTag = {});
    void reserveStreamRow(bool reserve);
    QString formatRunTime(long long ticks);

    QPushButton* m_resumeBtn;
    QPushButton* m_playBtn;
    QPushButton* m_favBtn;
    QPushButton* m_playedBtn;
    QPushButton* m_moreBtn;

    QWidget* m_progressWidget;
    QProgressBar* m_progressBar;
    QLabel* m_remainingTimeLabel;

    ModernMenuButton* m_versionComboBox;
    ModernMenuButton* m_audioComboBox;
    ModernMenuButton* m_subtitleComboBox;
    struct VersionOption {
        QString title;
        QString videoInfo;
        QString sourceId;
        bool operator==(const VersionOption &) const = default;
    };
    QList<VersionOption> m_versionOptions;
    QList<int> m_sourceIndexes;

    
    SplitPlayerButton* m_extPlayerBtn;
};

#endif 
