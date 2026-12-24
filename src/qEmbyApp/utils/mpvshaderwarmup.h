#pragma once

#include <QPromise>

class MpvController;
class QObject;
class QOffscreenSurface;

namespace MpvShaderWarmup {
QOffscreenSurface *createOpenGLSurface(QObject *owner);
void renderStartupFrame(MpvController &controller, const QPromise<void> &task, QOffscreenSurface *surface);
}
