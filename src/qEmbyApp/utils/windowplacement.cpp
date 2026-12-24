#include "windowplacement.h"
#include <config/config_keys.h>
#include <config/configstore.h>
#include <QDebug>
#include <QApplication>
#include <QMainWindow>
#include <QScreen>
#include <QWidget>

namespace WindowUtils {

qreal WindowPreferences::videoScale() const
{
    return mode == "video" ? scalePercent / 100.0 : 0.0;
}

QSize minimumWindowSize(WindowRole role)
{
    return role == WindowRole::Home ? QSize(900, 600) : QSize(960, 540);
}

void applyMinimumSize(QWidget *window, WindowRole role, QRect target)
{
    auto *screen = target.isValid() ? QGuiApplication::screenAt(target.center()) : nullptr;
    if (!screen) screen = window->screen();
    window->setMinimumSize(minimumWindowSize(role).boundedTo(screen->availableGeometry().size()));
}

Placement capture(QWidget *window)
{
    return {window->normalGeometry(), window->isMaximized(), window->isFullScreen()};
}

static const char *geometryKey(WindowRole role)
{
    if (role == WindowRole::Home) return ConfigKeys::HomeGeometry;
    if (role == WindowRole::Embedded) return ConfigKeys::EmbeddedPlayerGeometry;
    return ConfigKeys::PlayerGeometry;
}

static const char *playerStateKey(WindowRole role)
{
    return role == WindowRole::Embedded ? ConfigKeys::EmbeddedPlayerState : ConfigKeys::IndependentPlayerState;
}

void remember(WindowRole role, const Placement &placement)
{
    if (!placement.geometry.isValid()) return;
    auto *store = ConfigStore::instance();
    const bool home = role == WindowRole::Home;
    store->set(geometryKey(role), placement.geometry);
    if (home) {
        store->set(ConfigKeys::HomeMaximized, placement.maximized);
        store->set(ConfigKeys::HomeFullscreen, placement.fullscreen);
    } else {
        store->set(playerStateKey(role), placement.fullscreen ? QStringLiteral("fullscreen")
                   : placement.maximized ? QStringLiteral("maximized") : QStringLiteral("normal"));
    }
    qDebug() << "[Window] Saved normal size" << placement.geometry.size()
             << "role" << int(role) << "maximized" << placement.maximized << "fullscreen" << placement.fullscreen;
}


QSize boundedAspectSize(QSizeF desired, QSize minimum, QSize maximum)
{
    minimum = minimum.boundedTo(maximum);
    if (desired.isEmpty()) return minimum;
    const QSizeF lower = desired.scaled(minimum, Qt::KeepAspectRatioByExpanding);
    const QSizeF upper = desired.scaled(maximum, Qt::KeepAspectRatio);
    return desired.expandedTo(lower).boundedTo(upper).toSize().expandedTo(minimum);
}

QSize linkedWindowSize(QSize requested, QSize aspect, Qt::Orientation edited, QSize minimum)
{
    const QSize maximum(WindowPreferences::MaxDimension, WindowPreferences::MaxDimension);
    if (aspect.isEmpty()) return requested.expandedTo(minimum).boundedTo(maximum);
    const qreal factor = edited == Qt::Horizontal ? qreal(requested.width()) / aspect.width()
                                                 : qreal(requested.height()) / aspect.height();
    return boundedAspectSize(QSizeF(aspect) * factor, minimum, maximum);
}

QRect fitToScreen(QWidget *window, QRect target, QSize minimum, bool preserveAspect)
{
    auto *screen = QGuiApplication::screenAt(target.center());
    if (!screen) screen = window->screen();
    const QRect area = screen->availableGeometry();
    const QPoint center = target.center();
    target.setSize(preserveAspect ? boundedAspectSize(target.size(), minimum, area.size())
                                  : target.size().expandedTo(minimum).boundedTo(area.size()));
    target.moveCenter(area.contains(center) ? center : area.center());
    target.moveLeft(qBound(area.left(), target.left(), area.right() - target.width() + 1));
    target.moveTop(qBound(area.top(), target.top(), area.bottom() - target.height() + 1));
    return target;
}

WindowPreferences windowPreferences(WindowRole role)
{
    auto *store = ConfigStore::instance();
    const bool home = role == WindowRole::Home;
    const bool embedded = role == WindowRole::Embedded;
    WindowPreferences prefs;
    prefs.modeKey = home ? ConfigKeys::StartupWindowState
                         : (embedded ? ConfigKeys::EmbeddedPlayerMode : ConfigKeys::IndependentPlayerMode);
    prefs.widthKey = home ? ConfigKeys::HomeCustomWidth
                          : (embedded ? ConfigKeys::EmbeddedPlayerWidth : ConfigKeys::IndependentPlayerWidth);
    prefs.heightKey = home ? ConfigKeys::HomeCustomHeight
                           : (embedded ? ConfigKeys::EmbeddedPlayerHeight : ConfigKeys::IndependentPlayerHeight);

    
    QString fallback = embedded ? QStringLiteral("keep") : QStringLiteral("remember");
    QSize size(1280, home ? 800 : 720);
    if (!home) {
        prefs.customAspectKey = embedded ? ConfigKeys::EmbeddedPlayerCustomAspect
                                         : ConfigKeys::IndependentPlayerCustomAspect;
        prefs.customAspect = store->get<QSize>(prefs.customAspectKey);
        prefs.scalePercentKey = embedded ? ConfigKeys::EmbeddedPlayerScalePercent : ConfigKeys::IndependentPlayerScalePercent;
        prefs.scalePercent = qBound(WindowPreferences::MinScalePercent, store->get<int>(prefs.scalePercentKey, 100),
                                    WindowPreferences::MaxScalePercent);
        prefs.fullscreenScaleKey = embedded ? ConfigKeys::EmbeddedPlayerFullscreenScale
                                            : ConfigKeys::IndependentPlayerFullscreenScale;
        prefs.fullscreenScale = store->get<QString>(prefs.fullscreenScaleKey, QStringLiteral("player"));
        prefs.resizeOnceKey = embedded ? ConfigKeys::EmbeddedPlayerResizeOnce : ConfigKeys::IndependentPlayerResizeOnce;
        prefs.resizeOnce = store->get<bool>(prefs.resizeOnceKey, true);
        const auto legacy = store->get<QString>(ConfigKeys::LegacyPlayerWindowMode);
        if (legacy == "normal") {
            fallback = QStringLiteral("custom");
        } else {
            if (!legacy.isEmpty() && legacy != "auto") fallback = legacy;
            size.setWidth(store->get<int>(ConfigKeys::LegacyPlayerCustomWidth, size.width()));
            size.setHeight(store->get<int>(ConfigKeys::LegacyPlayerCustomHeight, size.height()));
        }
    }
    prefs.mode = store->get<QString>(prefs.modeKey, fallback);
    const QSize requested(store->get<int>(prefs.widthKey, size.width()),
                          store->get<int>(prefs.heightKey, size.height()));
    
    const QSize minimum = minimumWindowSize(role);
    const auto fromHeight = linkedWindowSize(requested, prefs.customAspect, Qt::Vertical, minimum);
    prefs.customSize = fromHeight == requested ? requested
        : linkedWindowSize(requested, prefs.customAspect, Qt::Horizontal, minimum);
    return prefs;
}

Placement initialPlacement(QWidget *window, WindowRole role)
{
    auto *store = ConfigStore::instance();
    const bool home = role == WindowRole::Home;
    const bool embedded = role == WindowRole::Embedded;
    const auto prefs = windowPreferences(role);
    const auto mode = prefs.mode;
    const QRect saved = store->get<QRect>(geometryKey(role));
    const bool restore = mode == "remember" && saved.isValid();
    const auto playerState = restore && !home ? store->get<QString>(playerStateKey(role)) : QString();
    QSize size(1280, home ? 800 : 720);
    if (restore) {
        size = saved.size();
    } else if (mode == "keep" && !home) {
        
        for (auto *host : QApplication::topLevelWidgets()) {
            if (qobject_cast<QMainWindow *>(host) && host->isVisible()) {
                size = host->size();
                break;
            }
        }
    } else if (mode == "custom") {
        size = prefs.customSize;
    } else if (embedded && (mode == "maximized" || mode == "fullscreen")) {
        size = window->normalGeometry().size();
    }

    
    const bool position = !embedded && store->get<bool>(home ? ConfigKeys::HomeRememberPosition
                                                           : ConfigKeys::PlayerRememberPosition, true);
    QRect target(QPoint(), size);
    target.moveCenter(window->isVisible() ? window->geometry().center() : window->screen()->availableGeometry().center());
    auto *savedScreen = saved.isValid() ? QGuiApplication::screenAt(saved.center()) : nullptr;
    if (position && savedScreen) {
        target.moveTopLeft(saved.topLeft());
        if (QGuiApplication::screenAt(target.center()) != savedScreen)
            target.moveCenter(saved.center());
    }
    const QSize minimum = minimumWindowSize(role);
    const bool fullscreen = mode == "fullscreen" || playerState == "fullscreen" ||
                            (home && restore && store->get<bool>(ConfigKeys::HomeFullscreen));
    const bool maximize = !fullscreen && (mode == "maximized" || playerState == "maximized" ||
                          (home && restore && store->get<bool>(ConfigKeys::HomeMaximized)));
    qDebug() << "[Window] Initial placement" << int(role) << mode << size
             << "maximize" << maximize << "fullscreen" << fullscreen;
    const bool preserveAspect = mode == "custom" && !prefs.customAspect.isEmpty();
    return {fitToScreen(window, target, minimum, preserveAspect), maximize, fullscreen};
}


QRect videoGeometry(QWidget *window, QSize chrome, QSize displaySize, const WindowPreferences &prefs)
{
    const QSize available = window->screen()->availableGeometry().size() - chrome;
    if (available.isEmpty() || displaySize.isEmpty()) return {};
    const QSize minimum = (window->minimumSize() - chrome).expandedTo(QSize(1, 1)).boundedTo(available);
    const QSizeF video(displaySize);
    const QSizeF desired = video * (prefs.videoScale() / window->devicePixelRatioF());
    const QSize content = boundedAspectSize(desired, minimum, available);
    QRect target(QPoint(), content + chrome);
    target.moveCenter(window->geometry().center());
    return fitToScreen(window, target, window->minimumSize());
}

void applyPlacement(QWidget *window, const Placement &placement)
{
    const auto current = capture(window);
    if (current.geometry == placement.geometry && current.maximized == placement.maximized &&
        current.fullscreen == placement.fullscreen) return;
    if (window->isMaximized() || window->isFullScreen() || window->isMinimized())
        window->showNormal();
    window->setGeometry(fitToScreen(window, placement.geometry, window->minimumSize()));
    if (placement.fullscreen) window->showFullScreen();
    else if (placement.maximized) window->showMaximized();
}

} 
