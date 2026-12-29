#include "playeraisubtitlecontroller.h"
#include "aisubtitleconfig.h"
#include "localtranslationservice.h"
#include "../plugins/aisubtitlesplugin.h"
#include "subtitlefloatingwindow.h"
#include "subtitleplaybacksettings.h"
#include <QDateTime>
#include <QDebug>
#include <QDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QtConcurrentRun>
#include <QScreen>
#include <QScrollArea>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <utility>

PlayerAiSubtitleController::PlayerAiSubtitleController(QObject *parent, QEmbyPluginPlayback::Host host)
    : Session(parent), m_host(std::move(host)), m_appearance(SubtitleAppearance::load())
{
    m_refresh.setSingleShot(true);
    m_tick.setInterval(SpeechRecognitionUtils::SpectrumPreview::FrameMilliseconds);
    m_historyRefresh.setSingleShot(true);
    m_historyRefresh.setInterval(350);
    connect(&m_refresh, &QTimer::timeout, this, &PlayerAiSubtitleController::refresh);
    connect(&m_tick, &QTimer::timeout, this, &PlayerAiSubtitleController::tick);
    connect(&m_historyRefresh, &QTimer::timeout, this, &PlayerAiSubtitleController::refreshHistoryPanel);
    connect(&SubtitleHistoryEvents::instance(), &SubtitleHistoryEvents::deletedFromLibrary, this,
            [this](const QString &media, const QString &track, double from, double to) {
        if (media != m_history.mediaKey()) return;
        const auto activeTrack = m_history.activeTrack();
        const bool active = track.isEmpty() || track == activeTrack;
        if (active) {
            if (track.isEmpty()) {
                to = m_speech ? qMax(m_position, m_nextAudio) : m_position + LookaheadSeconds;
            }
            resetWork();
            m_regenerateRange.reset();
            if (m_deletedTrack != activeTrack) m_deletedRanges.clear();
            m_deletedTrack = activeTrack;
            if (to > from) m_deletedRanges.append(qMakePair(from, to));
        }
        m_history.invalidate(track, from, to);
        if (active && m_loaded) m_refresh.start(0);
        refreshHistoryPanel();
    });
    AiSubtitleConfig::storage().observe(this, [this](const QString &key) {
        if (key == QEmbyAiSubtitles::ServerContext) return;
        if (key == QString::fromLatin1(QEmbyAiSubtitles::ServerContext) + QStringLiteral("/leaving")) {
            m_loaded = false;
            m_refresh.stop();
            resetWork();
            m_history.begin({}, false);
            m_regenerateRange.reset();
            m_playbackId = 0;
            m_sourceServer.clear();
            m_mediaTitle.clear();
            m_url.clear();
            if (m_floatingSettings) m_floatingSettings->close();
            delete m_floatingWindow.data();
            refreshHistoryPanel();
            return;
        }
        if (key.startsWith(QStringLiteral("ai/ui/"))) return;
        if (key == AiSubtitleConfig::SubtitleAppearance) {
            const bool wasFloating = m_appearance.floating;
            m_appearance = SubtitleAppearance::load();
            if (m_appearance.floating && !wasFloating) m_videoOverlay = true;
            if (m_appearance.floating && m_floatingWindow) m_floatingWindow->apply(m_appearance);
            render(m_displayed, m_displayedSource, true);
            return;
        }
        if (key == AiSubtitleConfig::AiWhisperModelDirectory || key == AiSubtitleConfig::SubtitleWindowGeometry ||
            key == AiSubtitleConfig::RegenerateOnPlayback) return;
        if (key == AiSubtitleConfig::AiWhisperModel && m_onlineSpeech) return;
        if ((key == AiSubtitleConfig::AiSpeechOnline || key == AiSubtitleConfig::AiSpeechProvider ||
             key == AiSubtitleConfig::AiSpeechSettings || key == AiSubtitleConfig::AiWhisperModel) &&
            !m_textProperty.isEmpty()) return;
        if (key == QEmbyAiSubtitles::DisplayMode && m_tick.isActive()) {
            const auto mode = AiSubtitleConfig::get<QString>(key, QEmbyAiSubtitles::TranslationOnly);
            if (m_displayMode != QEmbyAiSubtitles::SourceOnly && mode != QEmbyAiSubtitles::SourceOnly) {
                m_displayMode = mode;
                renderCurrentCue();
                return;
            }
        }
        if (key.startsWith("ai/")) {
            if (key == AiSubtitleConfig::AiProfiles && m_profile == AiProviderUtils::activeProfile() &&
                (!m_onlineSpeech || m_speechConnection == SpeechProviderUtils::resolve(SpeechProviderUtils::load()))) return;
            resetWork();
            m_regenerateRange.reset();
            if (key == AiSubtitleConfig::AiWhisperModel || key == AiSubtitleConfig::AiSubtitles ||
                AiProviderUtils::activeId().isEmpty())
                m_recognizer.reset();
            m_reported.clear();
            refreshHistoryPanel();
            if (m_loaded) m_refresh.start(0);
        }
    });
    connect(&m_translator, &AiSubtitleTranslator::completed, this,
            [this](QNetworkReply *reply, const QString &translated, const QString &error) {
        const auto pending = m_pending.take(reply);
        const auto &text = pending.text;
        if (text.isEmpty() || !m_tick.isActive()) return;
        if (!error.isEmpty()) {
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (status == 401 || status == 403 || status == 404 || status == 400) {
                setProperty(QEmbyAiSubtitles::RecognitionStatus, QString());
                setProperty(QEmbyAiSubtitles::RecognitionRanges, QVariant());
                m_tick.stop();
                clearSpectrum();
                if (m_cancel) m_cancel->store(true);
                if (m_speechReply) m_speechReply->abort();
                render({});
            }
            m_retry.setRemainingTime(status == 429 ? 30000 : 5000);
            report(error);
            return;
        }
        m_translations.insert(text, new QString(translated));
        if (m_speech) m_history.rememberTranslation(m_translationProfile, text, translated);
        else saveSubtitleTranslation(pending.cues, translated);
        qInfo() << "[AI subtitles] Translation ready | characters" << translated.size()
                << "| current cue" << (text == m_current) << "| playback seconds" << m_position;
        if (text == m_current) {
            if (m_speech) tick();
            else requestCurrentText();
        }
    });
    connect(&m_speechClient, &OnlineSpeechClient::completed, this,
            [this](QNetworkReply *reply, const QString &text, const QString &error, bool retryable) {
        if (reply != m_speechReply.data()) return;
        m_speechReply.clear();
        if (!m_cancel || m_cancel->load() || !m_tick.isActive()) return;
        if (!error.isEmpty()) {
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            return speechError(error, retryable, status == 429 ? 30000 : 1500);
        }
        SpeechRecognitionUtils::Result result;
        result.duration = m_speechEnd - m_speechStart;
        if (!text.isEmpty()) result.cues.append({m_speechStart, m_speechEnd, text});
        acceptSpeechResult(result, m_speechStart, m_speechRequestedLength);
    });
}

PlayerAiSubtitleController::~PlayerAiSubtitleController()
{
    disconnect(&m_translator, nullptr, this, nullptr);
    resetWork();
    delete m_settingsPanel.data();
    delete m_floatingSettings.data();
    delete m_floatingWindow.data();
}

bool PlayerAiSubtitleController::enabled() const
{
    return AiSubtitleConfig::get<bool>(AiSubtitleConfig::AiSubtitles, false);
}

void PlayerAiSubtitleController::setEnabled(bool enabled)
{
    AiSubtitleConfig::set(AiSubtitleConfig::AiSubtitles, enabled);
}

void PlayerAiSubtitleController::playbackEvent(QEmbyPluginPlayback::Event event)
{
    using QEmbyPluginPlayback::Event;
    switch (event) {
    case Event::Loaded:
        m_loaded = true;
        m_seeking = false;
        m_refresh.start(0);
        break;
    case Event::Starting:
    case Event::Stopped:
        m_loaded = false;
        resetWork();
        m_recognizer.reset();
        m_reported.clear();
        refreshHistoryPanel();
        break;
    case Event::Seeked:
        if (!m_loaded) return;
        resetWork();
        m_regenerateRange.reset();
        m_deletedRanges.clear();
        m_seeking = true;
        break;
    case Event::Restarted:
        if (!m_seeking) return;
        m_seeking = false;
        m_refresh.start(0);
        break;
    }
}

void PlayerAiSubtitleController::propertyChanged(const QString &name, const QVariant &value)
{
    if (m_loaded && (name == "track-list" || name == "aid" || name == "sid" || name == "secondary-sid"))
        m_refresh.start(0);
    if (m_tick.isActive() && name == m_textProperty && !m_refresh.isActive())
        setCurrentText(value.toString());
}

void PlayerAiSubtitleController::propertyRead(const QString &name, const QVariant &value)
{
    if (name == m_textProperty) m_textReadPending = false;
    const bool linesRead = m_linesReadPending && name == m_linesProperty;
    if (linesRead) m_linesReadPending = false;
    if (!m_tick.isActive() || m_textProperty.isEmpty() || m_refresh.isActive()) return;
    if (name == m_textProperty) {
        setCurrentText(value.toString());
    } else if (linesRead) {
        
        if (!value.isValid()) {
            m_linesProperty.clear();
            return;
        }
        m_cues.clear();
        for (const auto &line : value.toList()) {
            const auto map = line.toMap();
            bool hasStart = false;
            bool hasEnd = false;
            const double start = map.value("start").toDouble(&hasStart);
            const double end = map.value("end").toDouble(&hasEnd);
            const auto text = map.value("text").toString().trimmed();
            if (!hasStart || !std::isfinite(start) || text.isEmpty()) continue;
            m_cues.append({start, hasEnd && std::isfinite(end) ? end : start, text});
        }
        std::sort(m_cues.begin(), m_cues.end(), [](const auto &a, const auto &b) { return a.start < b.start; });
    }
}

void PlayerAiSubtitleController::commandCompleted(quint64 id, int error)
{
    auto it = m_dumps.find(id);
    if (it == m_dumps.end()) return;
    auto request = it.value();
    m_dumps.erase(it);
    if (request.cancelled->load()) return;
    if (error < 0) {
        speechError(tr("The player could not capture buffered audio for recognition."), true);
        return;
    }
    recognize(request);
}

void PlayerAiSubtitleController::subtitleVisibilityChanged()
{
    resetWork();
    m_recognizer.reset();
    m_reported.clear();
    if (m_loaded) m_refresh.start(0);
}

void PlayerAiSubtitleController::setSource(const QEmbyPluginPlayback::Source &source)
{
    if (!source.accountId.isEmpty() &&
        source.accountId != AiSubtitleConfig::get<QString>(QEmbyAiSubtitles::ServerContext)) return;
    resetWork();
    m_regenerateRange.reset();
    if (source.playbackId != m_playbackId || source.accountId != m_sourceServer) {
        m_sourceServer = source.accountId;
        if (m_floatingSettings) m_floatingSettings->close();
        m_playbackId = source.playbackId;
        m_deletedRanges.clear();
        const auto media = source.live || source.accountId.isEmpty() || source.mediaId.isEmpty()
            ? QString() : SubtitleHistory::fingerprint({source.accountId, source.userId, source.mediaId});
        m_history.begin(media, !AiSubtitleConfig::get<bool>(AiSubtitleConfig::RegenerateOnPlayback), source.title, source.accountId);
    }
    if (source.url.isEmpty()) {
        m_loaded = false;
        m_recognizer.reset();
    }
    m_url = source.url;
    m_options = source.options;
    m_useCache = source.usePlaybackCache;
    m_live = source.live;
    m_editionId = source.editionId;
    m_transcodedAudioIndex = source.transcodedAudioIndex;
    m_mediaTitle = source.title;
    refreshHistoryPanel();
    if (m_loaded) m_refresh.start(0);
}

void PlayerAiSubtitleController::resetWork()
{
    clearSpectrum();
    setProperty(QEmbyAiSubtitles::RecognitionStatus, QString());
    setProperty(QEmbyAiSubtitles::RecognitionRanges, QVariant());
    m_tick.stop();
    if (m_cancel) m_cancel->store(true);
    m_cancel.reset();
    const auto dumps = m_dumps.keys();
    m_dumps.clear();
    if (m_host.ready()) {
        if (!m_textProperty.isEmpty()) m_host.unobserve(TextObserver);
        for (auto id : dumps) m_host.abortCommand(id);
    }
    auto *speechReply = m_speechReply.data();
    m_speechReply.clear();
    if (speechReply) speechReply->abort();
    m_onlineSpeech = false;
    m_speechConnection = {};
    const auto replies = m_pending.keys();
    m_pending.clear(); 
    for (auto *reply : replies) reply->abort();
    m_retry.setRemainingTime(0);
    m_audioRetry.setRemainingTime(0);
    m_audioFailures = 0;
    m_working = m_speech = m_speechFailed = false;
    m_textReadPending = false;
    m_linesReadPending = false;
    m_subId = m_audioId = 0;
    m_current.clear();
    m_recentLines.clear();
    m_externalAudio.clear();
    m_textProperty.clear();
    m_linesProperty.clear();
    m_translations.clear();
    m_cues.clear();
    m_currentCue.reset();
    m_cueTimingRetry.setRemainingTime(0);
    m_previewingAppearance = false;
    render({}, {}, true);
}

void PlayerAiSubtitleController::refresh()
{
    if (m_sourceServer != AiSubtitleConfig::get<QString>(QEmbyAiSubtitles::ServerContext)) return;
    if (!m_loaded || m_seeking || !m_host.ready() || m_url.isEmpty() ||
        !enabled() || m_host.subtitlesHidden())
        return;

    const int primary = m_host.property("sid").toInt();
    const int secondary = m_host.property("secondary-sid").toInt();
    const int audio = m_host.property("aid").toInt();
    QString property;
    QVariantMap subtitleTrack;
    int sub = 0;
    const auto mode = AiSubtitleConfig::get<QString>(QEmbyAiSubtitles::DisplayMode, QEmbyAiSubtitles::TranslationOnly);
    QStringList visibility;
    for (const auto &track : m_host.subtitleTracks()) {
        const int id = track.value("id").toInt();
        if (id != primary && id != secondary) continue;
        visibility.append(id == primary ? QStringLiteral("sub-visibility") : QStringLiteral("secondary-sub-visibility"));
        if (sub == primary && sub > 0) continue;
        const auto codec = track.value("codec").toString().toLower();
        if (codec.contains("pgs") || codec.contains("dvd_sub") || codec.contains("dvb_sub") ||
            codec.contains("xsub") || codec.contains("vobsub") || codec.contains("hdmv")) continue;
        property = id == primary ? "sub-text" : "secondary-sub-text";
        subtitleTrack = track;
        sub = id;
    }
    
    
    if (mode == QEmbyAiSubtitles::SourceOnly && audio > 0) {
        property.clear();
        sub = 0;
    }
    if (m_cancel && m_subId == sub && m_audioId == audio && property == m_textProperty &&
        m_contentVisibilityProperties == visibility && m_displayMode == mode) {
        requestCurrentText();
        return;
    }
    if (m_cancel) m_regenerateRange.reset();
    resetWork();
    m_displayMode = mode;
    m_contentVisibilityProperties = visibility;
    m_profile = AiProviderUtils::activeProfile();
    if (mode != QEmbyAiSubtitles::SourceOnly && m_profile.id.isEmpty()) return report(tr("Enable a translation provider under Settings → Plugins → AI subtitles."));
    m_language = AiProviderUtils::targetLanguage();
    QStringList translationIdentity{m_profile.id, m_profile.type, m_profile.baseUrl, m_profile.model, m_language};
    if (mode != QEmbyAiSubtitles::SourceOnly && m_profile.id == LocalTranslationService::ProfileId) {
        auto &service = LocalTranslationService::instance();
        service.start(false);
        const QFileInfo file(service.model());
        translationIdentity << file.absoluteFilePath() << QString::number(file.size())
                            << QString::number(file.lastModified().toMSecsSinceEpoch());
    }
    m_translationProfile = SubtitleHistory::fingerprint(translationIdentity);
    const auto error = m_profile.validationError();
    if (mode != QEmbyAiSubtitles::SourceOnly && !error.isEmpty()) return report(error);
    m_textProperty = property;
    m_subId = sub;
    m_audioId = audio;
    m_position = m_host.property("time-pos").toDouble();
    m_duration = m_host.property("duration").toDouble();
    m_nextAudio = qMax(0.0, m_position);
    m_speech = property.isEmpty() && audio > 0;
    m_history.select({}, {});
    if (m_speech) {
        m_onlineSpeech = AiSubtitleConfig::get<bool>(AiSubtitleConfig::AiSpeechOnline, false);
        if (m_onlineSpeech) {
            m_recognizer.reset();
            m_speechConnection = SpeechProviderUtils::resolve(SpeechProviderUtils::load());
            if (!m_speechConnection.error.isEmpty()) return report(m_speechConnection.error);
        } else {
            if (!SpeechRecognitionUtils::isAvailable())
                return report(tr("Open Settings → Plugins → AI subtitles to install Whisper or select Online."));
            const QString model = AiSubtitleConfig::get<QString>(AiSubtitleConfig::AiWhisperModel);
            if (!QFileInfo(model).isFile())
                return report(tr("Download or select a Whisper model under Settings → Plugins → AI subtitles."));
            if (!m_recognizer || m_model != model) {
                m_model = model;
                m_recognizer = std::make_shared<SpeechRecognitionUtils::Recognizer>(model);
            }
        }
        const auto seekable = m_host.property("seekable");
        const auto format = m_host.property("file-format").toString();
        m_useCache |= (seekable.isValid() && !seekable.toBool()) || format.contains("hls") || format.contains("dash");
        
        
        QHash<QString, int> audioCount;
        int streamIndex = m_transcodedAudioIndex;
        m_fileAudioId = audio;
        const auto tracks = m_host.property("track-list").toList();
        for (const auto &entry : tracks) {
            const auto track = entry.toMap();
            if (track.value("type").toString() != "audio") continue;
            const auto source = track.value("external-filename").toString();
            const int fileId = ++audioCount[source];
            if (track.value("id").toInt() == audio) {
                m_fileAudioId = fileId;
                m_externalAudio = source;
                if (streamIndex < 0) streamIndex = track.value("ff-index", -1).toInt();
                break;
            }
        }
        if (!m_live && m_history.available() && !m_editionId.isEmpty()) {
            const QFileInfo sidecar(m_externalAudio);
            if (m_externalAudio.isEmpty() || sidecar.isFile()) {
                const QFileInfo model(m_model);
                const auto trackIdentity = m_externalAudio.isEmpty() && streamIndex >= 0
                    ? QStringLiteral("index-%1").arg(streamIndex) : QStringLiteral("ordinal-%1").arg(m_fileAudioId);
                QStringList identity{m_editionId, trackIdentity, sidecar.canonicalFilePath(),
                    QString::number(sidecar.size()), QString::number(sidecar.lastModified().toMSecsSinceEpoch())};
                QString profile;
                if (m_onlineSpeech) {
                    identity << QStringLiteral("online") << m_speechConnection.endpoint.toString() << m_speechConnection.model;
                    profile = tr("Audio %1 · Online %2").arg(m_fileAudioId).arg(m_speechConnection.model);
                } else {
                    identity << QStringLiteral("local") << model.canonicalFilePath() << QString::number(model.size())
                             << QString::number(model.lastModified().toMSecsSinceEpoch());
                    profile = tr("Audio %1 · Whisper %2").arg(m_fileAudioId).arg(model.fileName());
                }
                m_history.select(SubtitleHistory::fingerprint(identity), profile);
            }
        }
    } else {
        m_recognizer.reset();
        if (property.isEmpty()) return;
        if (mode != QEmbyAiSubtitles::SourceOnly && m_history.available() && !m_editionId.isEmpty()) {
            const QString external = subtitleTrack.value("external-filename").toString();
            const QUrl url(external);
            const QFileInfo file(url.isLocalFile() ? url.toLocalFile() : external);
            QStringList identity{QStringLiteral("subtitle-translation"), m_editionId, m_translationProfile};
            const int stream = subtitleTrack.value("ff-index", -1).toInt();
            if (!external.isEmpty()) {
                if (file.isFile())
                    identity << file.canonicalFilePath() << QString::number(file.size())
                             << QString::number(file.lastModified().toMSecsSinceEpoch());
                else
                    identity << url.path(QUrl::FullyEncoded);
                identity << QString::number(stream);
            } else {
                identity << (stream >= 0 ? QStringLiteral("index-%1").arg(stream)
                                         : QStringLiteral("track-%1").arg(sub));
            }
            const auto language = subtitleTrack.value("lang").toString();
            const auto title = subtitleTrack.value("title").toString();
            identity << language << title << subtitleTrack.value("codec").toString();
            const auto trackName = title.isEmpty() ? language : title;
            QString label = tr("Subtitle %1 · Translate to %2").arg(sub).arg(m_language);
            if (!trackName.isEmpty()) label += QStringLiteral(" · ") + trackName;
            if (!m_profile.name.isEmpty()) label += QStringLiteral(" · ") + m_profile.name;
            m_history.select(SubtitleHistory::fingerprint(identity), label);
        }
    }
    m_cancel = std::make_shared<std::atomic_bool>(false);
    qInfo() << "[AI subtitles] Playback mode" << (m_speech ? "speech" : "text")
            << "| subtitle" << sub << "| audio" << audio << "| translation provider" << m_profile.id
            << "| online speech" << m_onlineSpeech;
    if (!property.isEmpty()) {
        m_host.observeText(property, TextObserver);
        if (mode != QEmbyAiSubtitles::SourceOnly) {
            m_linesProperty = property == "sub-text" ? QStringLiteral("sub-lines") : QStringLiteral("secondary-sub-lines");
            m_nextLinesRead = m_position;
        }
    }
    if (m_speech) {
        if (!m_live) setProperty(QEmbyAiSubtitles::RecognitionRanges, QVariant::fromValue(m_history.activeCoverage()));
        setRecognitionStatus(tr("Waiting for audio"));
    } else {
        setProperty(QEmbyAiSubtitles::RecognitionStatus, mode == QEmbyAiSubtitles::SourceOnly
                    ? tr("Original subtitle text") : tr("AI subtitle translation"));
    }
    m_tick.start();
    render(m_displayed, m_displayedSource, true);
    refreshHistoryPanel();
    tick();
}

void PlayerAiSubtitleController::report(const QString &message)
{
    if (m_reported == message) return;
    m_reported = message;
    m_host.notice(message);
}

void PlayerAiSubtitleController::tick()
{
    if (!m_host.ready() || m_refresh.isActive() || !m_tick.isActive()) return;
    if (m_speech) {
        scheduleSpeech();
        if (m_spectrum && m_spectrum->ready.load(std::memory_order_acquire) && !m_spectrum->frames.isEmpty()) {
            setProperty(QEmbyAiSubtitles::RecognitionSpectrum, m_spectrum->frames.at(m_spectrumFrame));
            m_spectrumFrame = (m_spectrumFrame + 1) % m_spectrum->frames.size();
        }
        const QString previous = m_current;
        m_current.clear();
        while (!m_cues.isEmpty() && m_cues.first().end <= m_position) {
            rememberRecentLine(m_cues.first().text);
            m_cues.removeFirst();
        }
        if (!m_cues.isEmpty() && m_cues.first().start <= m_position) m_current = m_cues.first().text;
        if (!previous.isEmpty() && previous != m_current) rememberRecentLine(previous);
        renderCurrentCue();
    } else {
        
        if (!m_linesProperty.isEmpty() && !m_linesReadPending && m_position >= m_nextLinesRead &&
            (m_cues.isEmpty() || m_cues.last().start < m_position + LookaheadSeconds)) {
            m_nextLinesRead = m_position + 5;
            m_linesReadPending = true;
            m_host.requestProperty(m_linesProperty);
        }
        requestCurrentText();
    }
    if (m_displayMode == QEmbyAiSubtitles::SourceOnly) return;
    
    auto it = std::lower_bound(m_cues.cbegin(), m_cues.cend(), m_position,
                               [](const auto &cue, double time) { return cue.start < time; });
    for (; it != m_cues.cend() && it->start <= m_position + LookaheadSeconds &&
           m_pending.size() < MaxTranslations - 1; ++it)
        translate(it->text, m_speech ? nullptr : &*it);
}

void PlayerAiSubtitleController::requestCurrentText()
{
    
    
    if (!m_host.ready() || !m_tick.isActive() || m_textProperty.isEmpty() || m_textReadPending) return;
    m_textReadPending = true;
    m_host.requestProperty(m_textProperty);
}

void PlayerAiSubtitleController::setCurrentText(const QString &text)
{
    const QString next = text.trimmed();
    if (m_current != next) {
        rememberRecentLine(m_current);
        m_currentCue.reset();
        m_cueTimingRetry.setRemainingTime(0);
    }
    m_current = next;
    if (!next.isEmpty() && !m_history.activeTrack().isEmpty() &&
        (!m_currentCue || m_position >= m_currentCue->end) && m_cueTimingRetry.hasExpired()) {
        m_currentCue.reset();
        m_cueTimingRetry.setRemainingTime(250);
        const auto line = std::find_if(m_cues.cbegin(), m_cues.cend(), [this, &next](const auto &cue) {
            return cue.text == next && cue.start <= m_position && cue.end > m_position;
        });
        if (line != m_cues.cend()) {
            m_currentCue = *line;
        } else {
            
            const QString prefix = m_textProperty == "sub-text" ? QStringLiteral("sub-")
                                                               : QStringLiteral("secondary-sub-");
            bool hasStart = false;
            bool hasEnd = false;
            const double start = m_host.property(prefix + QStringLiteral("start")).toDouble(&hasStart);
            const double end = m_host.property(prefix + QStringLiteral("end")).toDouble(&hasEnd);
            if (hasStart && hasEnd && std::isfinite(start) && std::isfinite(end) && end > qMax(0.0, start) &&
                m_host.property(m_textProperty).toString().trimmed() == next) {
                m_currentCue = SpeechRecognitionUtils::Cue{qMax(0.0, start), end, next};
            }
        }
    }
    renderCurrentCue();
}

void PlayerAiSubtitleController::renderCurrentCue()
{
    if (m_displayMode == QEmbyAiSubtitles::SourceOnly) return render(m_current);
    translate(m_current, m_currentCue ? &*m_currentCue : nullptr);
    const auto *cached = m_translations.object(m_current);
    if (!cached || cached->isEmpty()) return render({});
    const QString &translated = *cached;
    if (m_displayMode == QEmbyAiSubtitles::Bilingual && translated != m_current) {
        const auto comparisonText = [](const QString &line) {
            QString text = line.normalized(QString::NormalizationForm_KC).simplified();
            
            
            if (text.size() > 1 && text.at(text.size() - 2).isLetterOrNumber() &&
                (text.endsWith(QLatin1Char('.')) || text.endsWith(QChar(0x3002))))
                text.chop(1);
            return text;
        };
        if (comparisonText(translated).compare(comparisonText(m_current), Qt::CaseInsensitive) != 0)
            return render(translated, m_current.simplified());
    }
    render(translated);
}

void PlayerAiSubtitleController::rememberRecentLine(const QString &line)
{
    const QString trimmed = line.trimmed();
    if (trimmed.isEmpty()) return;
    if (!m_recentLines.isEmpty() && m_recentLines.last() == trimmed) return;
    m_recentLines.append(trimmed);
    while (m_recentLines.size() > 3) m_recentLines.removeFirst();
}

AiSubtitleTranslator::Context PlayerAiSubtitleController::translationContext(const QString &text) const
{
    AiSubtitleTranslator::Context context;
    context.mediaTitle = m_mediaTitle;
    const QString target = text.trimmed();
    QStringList lines = m_recentLines;
    if (m_speech) {
        for (const auto &cue : m_cues) {
            const QString cueText = cue.text.trimmed();
            if (cueText == target) break;
            if (!cueText.isEmpty() && (lines.isEmpty() || lines.last() != cueText)) {
                lines.append(cueText);
            }
        }
    }
    lines.removeAll(target);
    while (lines.size() > 3) lines.removeFirst();
    context.recentLines = std::move(lines);
    return context;
}

void PlayerAiSubtitleController::translate(const QString &text, const SpeechRecognitionUtils::Cue *cue)
{
    if (text.isEmpty()) return;
    if (const auto *cached = m_translations.object(text)) {
        if (cue) saveSubtitleTranslation({*cue}, *cached);
        return;
    }
    if (const auto cached = m_history.translation(m_translationProfile, text)) {
        m_translations.insert(text, new QString(*cached));
        if (cue) saveSubtitleTranslation({*cue}, *cached);
        return;
    }
    const auto pending = std::find_if(m_pending.begin(), m_pending.end(), [&text](const auto &item) {
        return item.text == text;
    });
    if (pending != m_pending.end()) {
        if (cue && std::none_of(pending->cues.cbegin(), pending->cues.cend(), [cue](const auto &item) {
            return item.start == cue->start && item.end == cue->end;
        })) {
            pending->cues.append(*cue);
        }
        return;
    }
    if (m_pending.size() >= MaxTranslations || !m_retry.hasExpired()) return;
    if (m_profile.id == LocalTranslationService::ProfileId) {
        auto &service = LocalTranslationService::instance();
        if (!service.ready()) {
            if (!service.running()) report(service.status());
            return;
        }
    }
    const auto context = translationContext(text);
    m_pending.insert(m_translator.translate(m_profile, m_language, text, context),
                     PendingTranslation{text, cue ? QList<SpeechRecognitionUtils::Cue>{*cue}
                                                  : QList<SpeechRecognitionUtils::Cue>{}});
    qDebug() << "[AI subtitles] Translation requested | characters" << text.size()
             << "| context lines" << context.recentLines.size()
             << "| current cue" << (text == m_current) << "| playback seconds" << m_position;
}

void PlayerAiSubtitleController::saveSubtitleTranslation(QList<SpeechRecognitionUtils::Cue> cues,
                                                         const QString &translation)
{
    if (m_deletedTrack == m_history.activeTrack()) {
        cues.removeIf([this](const auto &cue) {
            return std::any_of(m_deletedRanges.cbegin(), m_deletedRanges.cend(), [&cue](const auto &range) {
                return cue.start < range.second && cue.end > range.first;
            });
        });
    }
    if (!m_history.recordSubtitleTranslation(cues, m_translationProfile, translation)) return;
    qDebug() << "[AI subtitles] Saved translated subtitle cues | track" << m_subId
             << "| candidates" << cues.size();
    if (m_settingsPanel && !m_historyRefresh.isActive()) m_historyRefresh.start();
}

QEmbyPluginPlayback::SettingsView PlayerAiSubtitleController::createSettings(QWidget *surface)
{
    auto *panel = new SubtitlePlaybackSettings(surface, m_host.ui, {
        [this] {
            m_previewingAppearance = true;
            render(m_displayed, m_displayedSource, true);
        },
        [this] { return regenerateInterval(); },
        [this](const QList<SubtitleHistory::Range> &ranges) { return deleteHistory(ranges); },
        [this] { return deleteHistory(std::nullopt); },
        [this](const QList<SubtitleHistory::Range> &ranges) { return exportHistorySrt(ranges); }
    });
    m_settingsPanel = panel;
    connect(panel, &SubtitlePlaybackSettings::dismissed, this, [this, panel] {
        if (m_settingsPanel != panel) return;
        m_previewingAppearance = false;
        render(m_displayed, m_displayedSource, true);
    });
    refreshHistoryPanel();
    return {panel, panel->titleActions()};
}

void PlayerAiSubtitleController::refreshHistoryPanel()
{
    if (m_settingsPanel) m_settingsPanel->refreshHistory(m_history.available() ? m_mediaTitle : QString(),
        m_history.ranges(), m_loaded && !m_seeking && m_speech && m_tick.isActive() && !m_live);
}

bool PlayerAiSubtitleController::regenerateInterval()
{
    if (!m_loaded || m_seeking || !m_speech || !m_tick.isActive() || m_live) return false;
    const auto known = m_history.covering(m_position);
    const double start = known ? known->start : qMax(0.0, m_position);
    const double end = known ? known->end : start + (m_onlineSpeech ? 5.0 : 12.0);
    resetWork();
    m_regenerateRange = qMakePair(start, end);
    m_deletedRanges.clear();
    m_reported.clear();
    m_refresh.start(0);
    return true;
}

bool PlayerAiSubtitleController::deleteHistory(const std::optional<QList<SubtitleHistory::Range>> &ranges)
{
    if (ranges && ranges->isEmpty()) return false;
    bool active = !ranges;
    if (ranges) {
        for (const auto &range : *ranges) {
            if (range.track == m_history.activeTrack()) {
                active = true;
                break;
            }
        }
    }
    const double clearedThrough = m_speech ? qMax(m_position, m_nextAudio) : m_position + LookaheadSeconds;
    if (active) {
        resetWork();
        m_regenerateRange.reset();
    }
    bool removed = false;
    if (!ranges) {
        removed = m_history.clear();
        if (removed && active) {
            const double end = clearedThrough;
            if (end > 0.0) {
                if (m_deletedTrack != m_history.activeTrack()) m_deletedRanges.clear();
                m_deletedTrack = m_history.activeTrack();
                m_deletedRanges.append(qMakePair(0.0, end));
            }
        }
    } else {
        removed = true;
        for (const auto &range : *ranges) {
            if (!m_history.remove(range.track, range.start, range.end)) {
                removed = false;
                continue;
            }
            if (range.track == m_history.activeTrack() && range.end > range.start) {
                if (m_deletedTrack != m_history.activeTrack()) m_deletedRanges.clear();
                m_deletedTrack = m_history.activeTrack();
                m_deletedRanges.append(qMakePair(range.start, range.end));
            }
        }
    }
    if (active && m_loaded) m_refresh.start(0);
    refreshHistoryPanel();
    return removed;
}

QString PlayerAiSubtitleController::exportHistorySrt(const QList<SubtitleHistory::Range> &ranges) const
{
    return m_history.exportSrt(ranges, m_translationProfile);
}

void PlayerAiSubtitleController::updateFloatingWindow(const QString &text, const QString &source)
{
    const bool keepAvailable = m_tick.isActive() && !m_appearance.locked;
    if (text.isEmpty() && source.isEmpty() && !keepAvailable && !m_floatingWindow) return;
    if (!m_floatingWindow) {
        m_floatingWindow = new SubtitleFloatingWindow(qobject_cast<QWidget *>(parent()), m_host.ui);
        connect(m_floatingWindow.data(), &SubtitleFloatingWindow::appearanceSettingsRequested,
                this, &PlayerAiSubtitleController::showFloatingSettings);
        m_floatingWindow->apply(m_appearance);
    }
    m_floatingWindow->showSubtitle(text, source, keepAvailable);
}

void PlayerAiSubtitleController::showFloatingSettings()
{
    if (m_floatingSettings) {
        m_floatingSettings->show();
        m_floatingSettings->raise();
        m_floatingSettings->activateWindow();
        return;
    }
    if (!m_floatingWindow) return;

    QVBoxLayout *content = nullptr;
    auto *dialog = m_host.ui.createDialog(qobject_cast<QWidget *>(parent()), tr("Floating subtitle settings"), &content);
    m_floatingSettings = dialog;
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(QStringLiteral("playerSubtitleSettingsDialog"));
    dialog->setProperty("playerDialogSurface", true);
    dialog->setWindowFlag(Qt::WindowStaysOnTopHint, true);
    auto *scroll = new QScrollArea(dialog);
    scroll->setObjectName(QStringLiteral("playerDialogScroll"));
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setSizeAdjustPolicy(QAbstractScrollArea::AdjustToContents);
    scroll->viewport()->setObjectName(QStringLiteral("playerDialogViewport"));
    scroll->viewport()->setAutoFillBackground(false);
    auto *body = new QWidget(scroll->viewport());
    body->setObjectName(QStringLiteral("playerDialogBody"));
    body->setAutoFillBackground(false);
    auto *layout = new QVBoxLayout(body);
    layout->setContentsMargins(0, 0, 0, 0);
    SubtitlePlaybackSettings::Actions actions;
    actions.preview = [this] {
        m_previewingAppearance = true;
        render(m_displayed, m_displayedSource, true);
    };
    layout->addWidget(new SubtitlePlaybackSettings(dialog, m_host.ui, std::move(actions),
                                                   SubtitlePlaybackSettings::Pages::Appearance));
    scroll->setWidget(body);
    content->addWidget(scroll);
    connect(dialog, &QDialog::finished, this, [this] {
        m_previewingAppearance = false;
        render(m_displayed, m_displayedSource, true);
    });
    if (auto *screen = m_floatingWindow->screen()) {
        const auto area = screen->availableGeometry();
        const QMargins frameMargins = dialog->contentsMargins();
        dialog->ensurePolished();
        const int targetWidth = qMin(570 + frameMargins.left() + frameMargins.right(), area.width());
        const int targetHeight = qMin(dialog->sizeHint().height(), area.height());
        dialog->resize(targetWidth, targetHeight);
        const auto floating = m_floatingWindow->frameGeometry();
        const int x = qBound(area.left(),
                             floating.right() - dialog->width() + frameMargins.right() + 1,
                             qMax(area.left(), area.right() - dialog->width() + 1));
        const int y = qBound(area.top(),
                             floating.top() - dialog->height() + frameMargins.bottom() - 8,
                             qMax(area.top(), area.bottom() - dialog->height() + 1));
        dialog->move(x, y);
    }
    m_previewingAppearance = true;
    render(m_displayed, m_displayedSource, true);
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

void PlayerAiSubtitleController::updateSourceSubtitleVisibility(bool suppress)
{
    if (!m_host.ready()) return;
    if (!suppress) {
        for (auto it = m_savedVisibility.begin(); it != m_savedVisibility.end();) {
            if (!it.value().toBool() || m_host.setProperty(it.key(), it.value()) >= 0) it = m_savedVisibility.erase(it);
            else ++it;
        }
        return;
    }
    for (const auto &name : m_contentVisibilityProperties) {
        if (m_savedVisibility.contains(name)) continue;
        const auto previous = m_host.property(name);
        if (previous.isValid() && (!previous.toBool() || m_host.setProperty(name, false) >= 0))
            m_savedVisibility.insert(name, previous);
    }
}

void PlayerAiSubtitleController::render(const QString &text, const QString &source, bool force)
{
    updateSourceSubtitleVisibility(m_tick.isActive());
    if (text == m_displayed && source == m_displayedSource && !force && !(m_appearance.floating && m_videoOverlay)) return;
    m_displayed = text;
    m_displayedSource = source;
    const auto visibleText = m_previewingAppearance && text.isEmpty() && source.isEmpty()
        ? (m_appearance.floating ? tr("Drag this window to position AI subtitles") : tr("AI subtitle preview")) : text;
    
    constexpr int id = 37;
    QVariantMap overlay{{"name", QStringLiteral("osd-overlay")}, {"id", id}};
    if (m_appearance.floating || (visibleText.isEmpty() && source.isEmpty())) {
        if (m_videoOverlay && m_host.ready()) {
            overlay.insert("format", QStringLiteral("none"));
            
            overlay.insert("data", QStringLiteral(""));
            const int status = m_host.command(overlay);
            if (status >= 0) m_videoOverlay = false;
            qDebug() << "[AI subtitles] Overlay cleared | mpv status" << status;
        }
        if (m_appearance.floating) updateFloatingWindow(visibleText, source);
        else if (m_floatingWindow) m_floatingWindow->hide();
        return;
    }
    if (m_floatingWindow) m_floatingWindow->hide();
    if (!m_host.ready()) return;
    overlay.insert("format", QStringLiteral("ass-events"));
    overlay.insert("data", m_appearance.assText(visibleText, source));
    overlay.insert("res_x", 1280);
    overlay.insert("res_y", 720);
    const int status = m_host.command(overlay);
    if (status >= 0) m_videoOverlay = true;
    qInfo() << "[AI subtitles] Overlay update | mpv status" << status << "| characters" << text.size()
            << "| source fallback" << (m_speech && !m_translations.contains(m_current))
            << "| playback seconds" << m_position;
}

void PlayerAiSubtitleController::setRecognitionStatus(const QString &stage)
{
    const QString engine = m_onlineSpeech ? tr("Online") : tr("Whisper");
    setProperty(QEmbyAiSubtitles::RecognitionStatus, tr("AI speech transcription · %1 · %2").arg(engine, stage));
}

void PlayerAiSubtitleController::scheduleSpeech()
{
    const int horizon = m_live ? 12 : LookaheadSeconds;
    if (m_working || (!m_regenerateRange && m_nextAudio > m_position + horizon)) return;
    const bool captureCache = m_useCache && m_externalAudio.isEmpty();
    const double start = m_regenerateRange ? m_regenerateRange->first
        : qMax(m_nextAudio, m_position - (captureCache ? 6.0 : 0.0));
    double length = m_regenerateRange ? m_regenerateRange->second - start : (m_live || m_onlineSpeech) ? 5.0 : 12.0;
    if (!m_regenerateRange) {
        if (m_deletedTrack == m_history.activeTrack()) {
            for (const auto &[from, to] : std::as_const(m_deletedRanges)) {
                if (start >= from && start < to) {
                    m_nextAudio = to;
                    return;
                }
                if (from > start) length = qMin(length, from - start);
            }
        }
        if (const auto cached = m_history.covering(start)) {
            m_nextAudio = cached->end;
            enqueueCues(cached->cues);
            setRecognitionStatus(tr("Cached through %1 s").arg(cached->end, 0, 'f', 1));
            qDebug() << "[AI subtitles] Reused generated interval | begin" << start << "| end" << cached->end;
            return;
        }
        if (const auto next = m_history.nextStart(start)) {
            length = qMin(length, *next - start);
            if (length < 0.1) {
                m_nextAudio = *next;
                return;
            }
        }
    }
    if (m_speechFailed || !m_audioRetry.hasExpired()) return;
    if (!m_live && m_duration > 0) length = qMin(length, m_duration - start);
    if (length < 0.1) {
        if (!m_regenerateRange && length > 0.0) m_nextAudio = start + length;
        m_regenerateRange.reset();
        return;
    }
    
    
    SpeechRecognitionUtils::Request request{m_externalAudio.isEmpty() ? m_url : m_externalAudio,
            m_externalAudio.isEmpty() ? m_options : QVariantMap(), m_fileAudioId,
            start, length, m_cancel, {}, m_host.captureAudio};
    if (captureCache) {
        
        
        const double buffered = qMax(m_position, m_host.property("demuxer-cache-time").toDouble());
        if (buffered + 0.05 < start + qMin(4.0, length)) return;
        length = qMin(length, buffered - start);
        if (length < 0.1) return;
        request.length = length;
        request.cachedClip = std::make_shared<QTemporaryDir>();
        if (request.cachedClip->isValid()) {
            const auto id = m_host.commandAsync({"dump-cache", QString::number(start, 'f', 3),
                    QString::number(start + length, 'f', 3), request.cachedClip->filePath("clip.mkv")});
            if (id) {
                request.networkOptions.clear();
                setRecognitionStatus(tr("Capturing %1–%2 s").arg(start, 0, 'f', 1).arg(start + length, 0, 'f', 1));
                m_dumps.insert(id, request);
                m_working = true;
                m_nextAudio = start + length;
                return;
            }
        }
        return speechError(tr("The player could not capture buffered audio for recognition."), true);
    }
    m_nextAudio = start + length;
    m_working = true;
    recognize(request);
}

void PlayerAiSubtitleController::speechError(const QString &message, bool retryable, int retryDelay)
{
    clearSpectrum();
    m_working = false;
    if (retryable && ++m_audioFailures <= 2) {
        qWarning() << "[AI subtitles] Retrying speech recognition | attempt" << m_audioFailures;
        m_nextAudio = qMax(0.0, m_position);
        setRecognitionStatus(tr("Retry %1 of 2").arg(m_audioFailures));
        m_audioRetry.setRemainingTime(retryDelay * m_audioFailures);
        return;
    }
    setRecognitionStatus(tr("Recognition failed"));
    m_speechFailed = true;
    m_regenerateRange.reset();
    report(message);
}

void PlayerAiSubtitleController::recognize(SpeechRecognitionUtils::Request request)
{
    m_spectrumFrame = 0;
    request.spectrum = m_spectrum = std::make_shared<SpeechRecognitionUtils::SpectrumPreview>();
    setRecognitionStatus(tr("Recognizing %1–%2 s").arg(request.start, 0, 'f', 1)
                         .arg(request.start + request.length, 0, 'f', 1));
    if (m_onlineSpeech) return recognizeOnline(std::move(request));
    auto *watcher = new QFutureWatcher<SpeechRecognitionUtils::Result>(this);
    connect(watcher, &QFutureWatcherBase::finished, this,
            [this, watcher, token = request.cancelled, start = request.start, length = request.length] {
        watcher->deleteLater();
        if (token->load() || token != m_cancel) return;
        acceptSpeechResult(watcher->result(), start, length);
    });
    watcher->setFuture(QtConcurrent::run([request, recognizer = m_recognizer] { return recognizer->transcribe(request); }));
}

void PlayerAiSubtitleController::recognizeOnline(SpeechRecognitionUtils::Request request)
{
    auto *watcher = new QFutureWatcher<SpeechRecognitionUtils::Wave>(this);
    connect(watcher, &QFutureWatcherBase::finished, this,
            [this, watcher, token = request.cancelled, start = request.start, length = request.length] {
        watcher->deleteLater();
        if (token->load() || token != m_cancel) return;
        const auto wave = watcher->result();
        if (!wave.error.isEmpty()) return speechError(wave.error, true);
        if (wave.data.isEmpty()) return acceptSpeechResult({{}, {}, false, wave.duration}, start, length);
        m_speechRequestedLength = length;
        m_speechStart = start;
        m_speechEnd = start + wave.duration;
        m_speechReply = m_speechClient.transcribe(m_speechConnection, wave.data);
    });
    watcher->setFuture(QtConcurrent::run([request] { return SpeechRecognitionUtils::captureWave(request); }));
}

void PlayerAiSubtitleController::acceptSpeechResult(const SpeechRecognitionUtils::Result &result,
                                                    double start, double requestedLength)
{
    clearSpectrum();
    m_working = false;
    if (!result.error.isEmpty()) return speechError(result.error, result.retryable);
    if (m_regenerateRange && result.duration <= 0)
        return speechError(tr("The player could not capture buffered audio for recognition."), true);
    m_regenerateRange.reset();
    m_audioFailures = 0;
    if (result.duration > 0) {
        const double coverage = result.duration + 0.05 >= requestedLength ? requestedLength : result.duration;
        setRecognitionStatus(tr("Processed through %1 s").arg(start + coverage, 0, 'f', 1));
        m_history.record({start, start + coverage, result.cues});
        if (!m_live) {
            QList<QPointF> ranges;
            if (!m_history.activeTrack().isEmpty()) {
                ranges = m_history.activeCoverage();
            } else {
                ranges = property(QEmbyAiSubtitles::RecognitionRanges).value<QList<QPointF>>();
                if (!ranges.isEmpty() && start >= ranges.last().x() && start <= ranges.last().y() + 0.001)
                    ranges.last().setY(qMax(ranges.last().y(), start + coverage));
                else
                    ranges.append(QPointF(start, start + coverage));
            }
            setProperty(QEmbyAiSubtitles::RecognitionRanges, QVariant::fromValue(ranges));
        }
        if (coverage >= 0.1 && coverage < requestedLength) m_nextAudio = start + coverage;
        refreshHistoryPanel();
    } else {
        setRecognitionStatus(tr("Waiting for audio"));
    }
    double delay = 0;
    
    if (m_live && !result.cues.isEmpty())
        delay = qMax(0.0, qMax(m_position + 1.0, m_cues.isEmpty() ? 0.0 : m_cues.last().end) - result.cues.first().start);
    enqueueCues(result.cues, delay);
    qDebug() << "[AI subtitles] Recognized segments" << result.cues.size();
    tick();
}

void PlayerAiSubtitleController::clearSpectrum()
{
    m_spectrum.reset();
    setProperty(QEmbyAiSubtitles::RecognitionSpectrum, QVariant());
}

void PlayerAiSubtitleController::enqueueCues(const QList<SpeechRecognitionUtils::Cue> &cues, double delay)
{
    for (auto cue : cues) {
        cue.start += delay;
        cue.end += delay;
        if (cue.end <= m_position) continue;
        if (!m_cues.isEmpty()) {
            if (m_live) {
                cue.start = qMax(cue.start, m_cues.last().end);
            } else if (m_cues.last().end > cue.start) {
                m_cues.last().end = qMax(m_cues.last().start + 0.05, cue.start);
                if (m_cues.last().end > cue.start) cue.start = m_cues.last().end;
            }
        }
        if (cue.end > cue.start) m_cues.append(cue);
    }
}
