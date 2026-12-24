#pragma once

#include <QRect>
#include <QString>

class QWidget;

namespace WindowUtils {

enum class WindowRole { Home, Embedded, Independent };

struct WindowPreferences {
    QString modeKey;
    QString widthKey;
    QString heightKey;
    QString mode;
    QSize customSize;
    QString customAspectKey;
    QSize customAspect;
    static constexpr int MaxDimension = 32768;
    static constexpr int MinScalePercent = 50;
    static constexpr int MaxScalePercent = 200;
    QString scalePercentKey;
    int scalePercent = 100;
    QString fullscreenScaleKey;
    QString fullscreenScale;
    QString resizeOnceKey;
    bool resizeOnce = true;

    qreal videoScale() const;
};

struct Placement {
    QRect geometry;
    bool maximized = false;
    bool fullscreen = false;
};

QSize minimumWindowSize(WindowRole role);
QSize boundedAspectSize(QSizeF desired, QSize minimum, QSize maximum);
QSize linkedWindowSize(QSize requested, QSize aspect, Qt::Orientation edited, QSize minimum);
void applyMinimumSize(QWidget *window, WindowRole role, QRect target = {});
Placement capture(QWidget *window);
void remember(WindowRole role, const Placement &placement);
WindowPreferences windowPreferences(WindowRole role);
Placement initialPlacement(QWidget *window, WindowRole role);
QRect fitToScreen(QWidget *window, QRect target, QSize minimum, bool preserveAspect = false);
QRect videoGeometry(QWidget *window, QSize chrome, QSize displaySize, const WindowPreferences &prefs);
void applyPlacement(QWidget *window, const Placement &placement);

} 
