#pragma once

#include "aisubtitletranslator.h"
#include "onlinespeechclient.h"
#include "speechrecognitionutils.h"
#include "subtitleappearance.h"
#include "subtitlehistory.h"
#include <QCache>
#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QPair>
#include <QPointer>
#include <QTimer>

class QDialog;
class SubtitleFloatingWindow;
class SubtitlePlaybackSettings;

class PlayerAiSubtitleController : public QEmbyPluginPlayback::Session
{
    Q_DECLARE_TR_FUNCTIONS(PlayerAiSubtitleController)
public:
    PlayerAiSubtitleController(QObject *parent, QEmbyPluginPlayback::Host host);
    ~PlayerAiSubtitleController() override;
    bool enabled() const override;
    void setEnabled(bool enabled) override;
    void setSource(const QEmbyPluginPlayback::Source &source) override;
    QEmbyPluginPlayback::SettingsView createSettings(QWidget *surface) override;
    void playbackEvent(QEmbyPluginPlayback::Event event) override;
    void positionChanged(double position) override { m_position = position; }
    void durationChanged(double duration) override { m_duration = duration; }
    void propertyChanged(const QString &name, const QVariant &value) override;
    void propertyRead(const QString &name, const QVariant &value) override;
    void commandCompleted(quint64 id, int error) override;
    void subtitleVisibilityChanged() override;
private:
    void resetWork();
    void refresh();
    void tick();
    void requestCurrentText();
    void setCurrentText(const QString &text);
    void renderCurrentCue();
    void rememberRecentLine(const QString &line);
    AiSubtitleTranslator::Context translationContext(const QString &text) const;
    void translate(const QString &text, const SpeechRecognitionUtils::Cue *cue = nullptr);
    void saveSubtitleTranslation(QList<SpeechRecognitionUtils::Cue> cues, const QString &translation);
    void render(const QString &text, const QString &source = {}, bool force = false);
    void updateSourceSubtitleVisibility(bool suppress);
    void updateFloatingWindow(const QString &text, const QString &source);
    void showFloatingSettings();
    void refreshHistoryPanel();
    bool regenerateInterval();
    bool deleteHistory(const std::optional<QList<SubtitleHistory::Range>> &ranges);
    QString exportHistorySrt(const QList<SubtitleHistory::Range> &ranges) const;
    void report(const QString &message);
    void scheduleSpeech();
    void setRecognitionStatus(const QString &stage);
    void clearSpectrum();
    void speechError(const QString &message, bool retryable, int retryDelay = 1500);
    void recognize(SpeechRecognitionUtils::Request request);
    void recognizeOnline(SpeechRecognitionUtils::Request request);
    void acceptSpeechResult(const SpeechRecognitionUtils::Result &result, double start, double requestedLength);
    void enqueueCues(const QList<SpeechRecognitionUtils::Cue> &cues, double delay = 0);

    const QEmbyPluginPlayback::Host m_host;
    SubtitleAppearance m_appearance;
    SubtitleHistory m_history;
    QPointer<SubtitlePlaybackSettings> m_settingsPanel;
    QPointer<QDialog> m_floatingSettings;
    QPointer<SubtitleFloatingWindow> m_floatingWindow;
    QString m_sourceServer;
    QString m_editionId;
    QString m_mediaTitle;
    QString m_translationProfile;
    quint64 m_playbackId = 0;
    std::optional<QPair<double, double>> m_regenerateRange;
    QList<QPair<double, double>> m_deletedRanges;
    QString m_deletedTrack;
    int m_transcodedAudioIndex = -1;
    bool m_videoOverlay = true;
    QString m_displayMode;
    QStringList m_contentVisibilityProperties;
    QHash<QString, QVariant> m_savedVisibility;
    bool m_previewingAppearance = false;
    AiSubtitleTranslator m_translator;
    OnlineSpeechClient m_speechClient;
    AiProviderUtils::Profile m_profile;
    SpeechProviderUtils::Connection m_speechConnection;
    QPointer<QNetworkReply> m_speechReply;
    QString m_language;
    QString m_url;
    QString m_externalAudio;
    QString m_textProperty;
    QString m_linesProperty;
    double m_nextLinesRead = 0;
    QString m_current;
    QStringList m_recentLines;
    QString m_displayed;
    QString m_displayedSource;
    QString m_reported;
    QString m_model;
    std::shared_ptr<SpeechRecognitionUtils::Recognizer> m_recognizer;
    QVariantMap m_options;
    QTimer m_refresh;
    QTimer m_tick;
    QTimer m_historyRefresh;
    bool m_loaded = false;
    bool m_seeking = false;
    bool m_useCache = false;
    bool m_live = false;
    bool m_speech = false;
    bool m_onlineSpeech = false;
    bool m_working = false;
    bool m_speechFailed = false;
    bool m_textReadPending = false;
    bool m_linesReadPending = false;
    int m_audioFailures = 0;
    int m_audioId = 0;
    int m_fileAudioId = 0;
    int m_subId = 0;
    double m_position = 0;
    double m_duration = 0;
    double m_nextAudio = 0;
    double m_speechStart = 0;
    double m_speechEnd = 0;
    double m_speechRequestedLength = 0;
    std::shared_ptr<std::atomic_bool> m_cancel;
    std::shared_ptr<SpeechRecognitionUtils::SpectrumPreview> m_spectrum;
    qsizetype m_spectrumFrame = 0;
    QHash<quint64, SpeechRecognitionUtils::Request> m_dumps;
    QCache<QString, QString> m_translations{256};
    struct PendingTranslation {
        QString text;
        QList<SpeechRecognitionUtils::Cue> cues;
    };
    QHash<QNetworkReply *, PendingTranslation> m_pending;
    QList<SpeechRecognitionUtils::Cue> m_cues;
    std::optional<SpeechRecognitionUtils::Cue> m_currentCue;
    QDeadlineTimer m_cueTimingRetry{0};
    QDeadlineTimer m_retry{0};
    QDeadlineTimer m_audioRetry{0};
    static constexpr int LookaheadSeconds = 30;
    static constexpr int MaxTranslations = 4;
    static constexpr quint64 TextObserver = 0xA1500001;
};
