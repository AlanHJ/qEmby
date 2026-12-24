#pragma once

#include <QObject>
#include <QString>
#include <QVariantMap>
#include <atomic>
#include <cstdint>
#include <functional>
#include <vector>

class QWidget;
namespace QEmbyPluginSettings { struct Ui; }

namespace QEmbyPluginPlayback {

inline constexpr char InterfaceId[] = "org.qemby.plugin-playback";
inline constexpr std::uint32_t InterfaceVersion = 6;

enum class Event { Loaded, Starting, Stopped, Seeked, Restarted };

struct Source {
    QString url;
    QVariantMap options;
    bool usePlaybackCache = false;
    bool live = false;
    
    QString accountId;
    QString userId;
    QString mediaId;
    QString editionId;
    QString title;
    quint64 playbackId = 0;
    int transcodedAudioIndex = -1;
};

struct AudioRequest {
    QString url;
    QVariantMap networkOptions;
    QString bufferedClip;
    int audioId;
    int sampleRate;
    double start;
    double length;
};


using CaptureAudio = std::vector<float> (*)(const AudioRequest &, const std::atomic_bool &cancelled, bool &failed);

struct SettingsView {
    QWidget *content = nullptr;
    QWidget *titleActions = nullptr;
};

struct Host {
    
    std::function<bool()> ready;
    std::function<QVariant(const QString &)> property;
    std::function<int(const QString &, const QVariant &)> setProperty;
    
    std::function<void(const QString &)> requestProperty;
    
    std::function<void(const QString &, quint64)> observeText;
    std::function<void(quint64)> unobserve;
    std::function<int(const QVariantMap &)> command;
    std::function<quint64(const QVariantList &)> commandAsync;
    
    std::function<void(quint64)> abortCommand;
    std::function<QList<QVariantMap>()> subtitleTracks;
    std::function<bool()> subtitlesHidden;
    std::function<void(const QString &)> notice;
    CaptureAudio captureAudio;
    const QEmbyPluginSettings::Ui &ui;
};

class Session : public QObject
{
public:
    explicit Session(QObject *parent) : QObject(parent) {}
    virtual bool enabled() const = 0;
    virtual void setEnabled(bool enabled) = 0;
    virtual void setSource(const Source &source) = 0;
    
    
    virtual SettingsView createSettings(QWidget *surface) = 0;
    virtual void playbackEvent(Event event) = 0;
    virtual void positionChanged(double position) = 0;
    virtual void durationChanged(double duration) = 0;
    virtual void propertyChanged(const QString &name, const QVariant &value) = 0;
    virtual void propertyRead(const QString &name, const QVariant &value) = 0;
    virtual void commandCompleted(quint64 id, int error) = 0;
    virtual void subtitleVisibilityChanged() = 0;
};

struct Provider {
    
    
    
    
    Session *(*create)(QObject *parent, Host host);
};

}
