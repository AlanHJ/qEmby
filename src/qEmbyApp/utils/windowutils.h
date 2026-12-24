#ifndef WINDOWUTILS_H
#define WINDOWUTILS_H

#include <QVariant>
#include <QWidget>

namespace WindowUtils {


inline bool usesDarkPlayerContext(const QWidget *widget)
{
    for (auto *parent = widget; parent; parent = parent->parentWidget()) {
        if (parent->property("playerDialogSurface").toBool()
            || parent->objectName() == QLatin1String("playerFileDialog")) {
            return true;
        }
    }
    return false;
}



bool useNativeEmbeddedPlayer();



void preparePlayerComposition(QWidget *window);



void syncNativeMaximizeCapability(QWidget *window, bool enabled);



void suppressNativeFrameBorder(QWidget *window);

} 

#endif 
