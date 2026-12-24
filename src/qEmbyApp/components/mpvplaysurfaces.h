#pragma once

#include <QOpenGLWidget>
#if defined(QEMBY_MPV_D3D11_RENDER)
#include <QRhiWidget>
#endif

class MpvWidget;

class MpvOpenGLSurface final : public QOpenGLWidget
{
public:
    explicit MpvOpenGLSurface(MpvWidget *player);

protected:
    void initializeGL() override;
    void paintGL() override;
    void resizeEvent(QResizeEvent *event) override;
    void resizeGL(int width, int height) override;

private:
    MpvWidget *m_player;
};

#if defined(QEMBY_MPV_D3D11_RENDER)
class MpvD3D11Surface final : public QRhiWidget
{
    friend class MpvWidget;

public:
    explicit MpvD3D11Surface(MpvWidget *player);

protected:
    void initialize(QRhiCommandBuffer *commands) override;
    void render(QRhiCommandBuffer *commands) override;
    void releaseResources() override;

private:
    MpvWidget *m_player;
};
#endif
