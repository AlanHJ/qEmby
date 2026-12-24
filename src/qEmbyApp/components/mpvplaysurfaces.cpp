#include "mpvplaysurfaces.h"
#include "mpvwidget.h"

#include <QSurfaceFormat>
#include <QResizeEvent>

MpvOpenGLSurface::MpvOpenGLSurface(MpvWidget *player)
    : QOpenGLWidget(player), m_player(player)
{
    auto surfaceFormat = format();
    surfaceFormat.setSwapInterval(1);
    setFormat(surfaceFormat);
}

void MpvOpenGLSurface::initializeGL()
{
    m_player->initializeGL();
}

void MpvOpenGLSurface::paintGL()
{
    m_player->paintGL();
}

void MpvOpenGLSurface::resizeGL(int width, int height)
{
    m_player->resizeGL(width, height);
}

void MpvOpenGLSurface::resizeEvent(QResizeEvent *event)
{
    m_player->beginGlResize(event->oldSize(), event->size());
    QOpenGLWidget::resizeEvent(event);
}

#if defined(QEMBY_MPV_D3D11_RENDER)
MpvD3D11Surface::MpvD3D11Surface(MpvWidget *player)
    : QRhiWidget(player), m_player(player)
{
    setApi(Api::Direct3D11);
}

void MpvD3D11Surface::initialize(QRhiCommandBuffer *commands)
{
    m_player->initialize(commands);
}

void MpvD3D11Surface::render(QRhiCommandBuffer *commands)
{
    m_player->render(commands);
}

void MpvD3D11Surface::releaseResources()
{
    m_player->releaseResources();
}
#endif
