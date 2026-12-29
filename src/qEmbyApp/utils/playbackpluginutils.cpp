#include "playbackpluginutils.h"

#include "../components/mpvcontroller.h"
#include "../components/playerdanmakucontroller.h"
#include "playeraudioutils.h"
#include "pluginsettingsutils.h"
#include <config/config_keys.h>
#include <config/configstore.h>
#include <QDebug>
#include <QHash>
#include <QPointer>
#include <QSet>
#include <algorithm>
#include <memory>
#include <utility>

namespace {

class SessionRequests
{
public:
    explicit SessionRequests(MpvController *controller)
        : scope(controller->reserveRequestId()), m_player(controller) {}

    void observe(const QString &name, quint64 id)
    {
        if (!m_player) return;
        const auto observerId = m_player->reserveRequestId();
        const int error = m_player->observeProperty(name, MPV_FORMAT_STRING, observerId);
        if (error < 0) {
            qDebug() << "[Plugins] Cannot observe playback property | name" << name << "| error" << error;
            return;
        }
        unobserve(id);
        observers.insert(id, observerId);
    }

    void unobserve(quint64 id)
    {
        const auto observerId = observers.take(id);
        if (observerId && m_player && m_player->mpv())
            mpv_unobserve_property(m_player->mpv(), observerId);
    }

    bool ownsObserver(quint64 observerId) const
    {
        return std::find(observers.cbegin(), observers.cend(), observerId) != observers.cend();
    }

    quint64 command(const QVariantList &params)
    {
        const auto id = m_player ? m_player->commandAsync(params) : quint64{0};
        if (id) m_commands.insert(id);
        return id;
    }

    bool complete(quint64 id)
    {
        return m_commands.remove(id);
    }

    void abort(quint64 id)
    {
        if (m_commands.remove(id) && m_player && m_player->mpv())
            mpv_abort_async_command(m_player->mpv(), id);
    }

    void clear()
    {
        if (m_player) {
            m_player->discardPropertyRequests(scope);
            if (auto *handle = m_player->mpv()) {
                for (const auto observerId : std::as_const(observers))
                    mpv_unobserve_property(handle, observerId);
                for (const auto id : std::as_const(m_commands))
                    mpv_abort_async_command(handle, id);
            }
        }
        observers.clear();
        m_commands.clear();
    }

    const quint64 scope;

private:
    const QPointer<MpvController> m_player;
    QHash<quint64, quint64> observers;
    QSet<quint64> m_commands;
};

}

QEmbyPluginPlayback::Session *PlaybackPluginUtils::create(const QEmbyPluginPlayback::Provider &provider,
                                                        const char *pluginId, MpvController *mpv,
                                                        PlayerDanmakuController *danmaku, QObject *parent,
                                                        std::function<void(const QString &)> notice)
{
    using namespace QEmbyPluginPlayback;
    if (!provider.create || !mpv || !danmaku) return nullptr;

    const QPointer<MpvController> player(mpv);
    const QPointer<PlayerDanmakuController> tracks(danmaku);
    const auto requests = std::make_shared<SessionRequests>(mpv);
    Host host{
        [player] { return player && player->mpv(); },
        [player](const QString &name) { return player ? player->getProperty(name) : QVariant(); },
        [player](const QString &name, const QVariant &value) {
            return player ? player->setProperty(name, value) : MPV_ERROR_UNINITIALIZED;
        },
        [player, scope = requests->scope](const QString &name) {
            if (player) player->requestProperty(name, scope);
        },
        [requests](const QString &name, quint64 id) { requests->observe(name, id); },
        [requests](quint64 id) { requests->unobserve(id); },
        [player](const QVariantMap &params) { return player ? player->command(params, nullptr) : MPV_ERROR_UNINITIALIZED; },
        [requests](const QVariantList &params) { return requests->command(params); },
        [requests](quint64 id) { requests->abort(id); },
        [tracks] { return tracks ? tracks->contentSubtitleTracks() : QList<QVariantMap>(); },
        [] { return ConfigStore::instance()->get<bool>(ConfigKeys::PlayerHideSubtitles, false); },
        std::move(notice),
        PlayerAudioUtils::capture,
        PluginSettingsUtils::playbackWidgets()
    };
    Session *session = nullptr;
    try {
        session = provider.create(parent, std::move(host));
    } catch (...) {
        requests->clear();
        qWarning() << "[Plugins] Playback factory threw an exception | plugin" << pluginId;
        return nullptr;
    }
    if (!session) {
        requests->clear();
        qWarning() << "[Plugins] Playback session creation failed | plugin" << pluginId;
        return nullptr;
    }

    QObject::connect(session, &QObject::destroyed, [requests] { requests->clear(); });
    QObject::connect(mpv, &MpvController::fileLoaded, session, [session] { session->playbackEvent(Event::Loaded); });
    QObject::connect(mpv, &MpvController::playbackStarting, session, [session] { session->playbackEvent(Event::Starting); });
    QObject::connect(mpv, &MpvController::playbackStopped, session, [session] { session->playbackEvent(Event::Stopped); });
    QObject::connect(mpv, &MpvController::playbackSeeked, session, [session] { session->playbackEvent(Event::Seeked); });
    QObject::connect(mpv, &MpvController::playbackRestarted, session, [session] { session->playbackEvent(Event::Restarted); });
    QObject::connect(mpv, &MpvController::positionChanged, session, &Session::positionChanged);
    QObject::connect(mpv, &MpvController::durationChanged, session, &Session::durationChanged);
    QObject::connect(mpv, &MpvController::propertyChanged, session, &Session::propertyChanged);
    QObject::connect(mpv, &MpvController::observedPropertyChanged, session,
                     [requests, session](quint64 id, const QString &name, const QVariant &value) {
        if (requests->ownsObserver(id)) session->propertyChanged(name, value);
    });
    QObject::connect(mpv, &MpvController::scopedPropertyRead, session,
                     [scope = requests->scope, session](quint64 replyScope, const QString &name, const QVariant &value) {
        if (scope == replyScope) session->propertyRead(name, value);
    });
    QObject::connect(mpv, &MpvController::commandCompleted, session,
                     [requests, session](quint64 id, int error) {
        if (requests->complete(id)) session->commandCompleted(id, error);
    });
    QObject::connect(ConfigStore::instance(), &ConfigStore::valueChanged, session, [session](const QString &key) {
        if (key == ConfigKeys::PlayerHideSubtitles) session->subtitleVisibilityChanged();
    });
    return session;
}
