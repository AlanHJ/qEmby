#ifndef WINDOWUTILS_H
#define WINDOWUTILS_H

#include <QVariant>
#include <QWidget>

namespace WindowUtils {


enum class PlayerContext { Application, SharedDialog, Playback };

inline PlayerContext playerContext(const QWidget *widget)
{
    auto context = PlayerContext::Application;
    for (auto *parent = widget; parent; parent = parent->parentWidget()) {

        if (parent->inherits("PlayerView")) return PlayerContext::Playback;
        if (parent->property("playerDialogSurface").toBool()
            || parent->objectName() == QLatin1String("playerFileDialog")) {
            context = PlayerContext::SharedDialog;
        }
    }
    return context;
}

inline bool usesDarkPlayerContext(const QWidget *widget)
{
    return playerContext(widget) != PlayerContext::Application;
}



bool useNativeEmbeddedPlayer();



void preparePlayerComposition(QWidget *window);



void syncNativeMaximizeCapability(QWidget *window, bool enabled);



void suppressNativeFrameBorder(QWidget *window);

} 

#endif 
