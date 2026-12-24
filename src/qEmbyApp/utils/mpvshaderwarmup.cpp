#include "mpvshaderwarmup.h"
#ifdef Q_OS_WIN
#include "pluginsettingsutils.h"
#include "../components/mpvcontroller.h"
#include "../managers/pluginhost.h"
#include "../../plugins/pluginplaybackhudapi.h"
#include "../../plugins/pluginsettingsapi.h"

#include <QDebug>
#include <QDir>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QScopeGuard>
#include <mpv/render_gl.h>
#if defined(QEMBY_MPV_D3D11_RENDER)
#include <memory>
#include <mpv/render_d3d11.h>
#include <rhi/qrhi.h>
#endif

QOffscreenSurface *MpvShaderWarmup::createOpenGLSurface(QObject *owner)
{
    if (!PluginHost::isEnabled(QStringLiteral("org.qemby.anime4k"))) return nullptr;
    if (!QOpenGLContext::supportsThreadedOpenGL()) {
        qInfo() << "[MpvShaderWarmup] Skipping OpenGL warmup: threaded rendering unavailable";
        return nullptr;
    }
    auto *surface = new QOffscreenSurface(nullptr, owner);
    surface->setFormat(QSurfaceFormat::defaultFormat());
    surface->create();
    if (surface->isValid()) return surface;
    qWarning() << "[MpvShaderWarmup] OpenGL offscreen surface creation failed";
    delete surface;
    return nullptr;
}

namespace {
bool renderSample(mpv_handle *mpv, const QPromise<void> &task, mpv_render_param *setup,
                  mpv_render_param target, int flipY, mpv_render_param *windowTarget,
                  mpv_render_param *nativeTarget)
{
    mpv_render_context *context = nullptr;
    int status = mpv_render_context_create(&context, mpv, setup);
    if (status < 0) {
        qWarning() << "[MpvShaderWarmup] Render context creation failed" << mpv_error_string(status);
        return false;
    }
    const auto releaseContext = qScopeGuard([context] { mpv_render_context_free(context); });

    QByteArray sample("memory://YUV4MPEG2 W320 H180 F24:1 Ip A1:1 C420jpeg\nFRAME\n");
    sample.append(QByteArray(320 * 180 * 3 / 2, 'p'));
    const char *load[] = {"loadfile", sample.constData(), nullptr};
    status = mpv_command_async(mpv, 0, load);
    if (status < 0) {
        qWarning() << "[MpvShaderWarmup] Sample submission failed" << mpv_error_string(status);
        return false;
    }

    int block = 0;
    mpv_render_param draw[]{
        target,
        {MPV_RENDER_PARAM_FLIP_Y, &flipY},
        {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &block},
        {MPV_RENDER_PARAM_INVALID, nullptr}
    };
    QElapsedTimer wait;
    wait.start();
    bool loaded = false;
    bool rendered = false;
    while (!task.isCanceled() && wait.elapsed() < 5000) {
        if (mpv_render_context_update(context) & MPV_RENDER_UPDATE_FRAME) {
            mpv_render_frame_info info{};
            mpv_render_context_get_info(context, {MPV_RENDER_PARAM_NEXT_FRAME_INFO, &info});
            status = mpv_render_context_render(context, draw);
            if (status < 0) {
                qWarning() << "[MpvShaderWarmup] Sample render failed" << mpv_error_string(status);
                return false;
            }
            if ((info.flags & MPV_RENDER_FRAME_INFO_PRESENT) &&
                !(info.flags & (MPV_RENDER_FRAME_INFO_REDRAW | MPV_RENDER_FRAME_INFO_REPEAT))) {
                rendered = true;
            }
        }
        if (loaded && rendered) {
            
            
            for (auto *extra : {windowTarget, nativeTarget}) {
                if (!extra || task.isCanceled()) continue;
                draw[0] = *extra;
                const auto start = wait.elapsed();
                const int redraw = mpv_render_context_render(context, draw);
                qInfo() << "[MpvShaderWarmup] OpenGL" << (extra == windowTarget ? "downscale" : "1:1")
                        << "redraw | result:" << redraw
                        << "| elapsed (ms):" << wait.elapsed() - start;
            }
            return !task.isCanceled();
        }
        const auto *event = mpv_wait_event(mpv, 0.010);
        if (event->event_id == MPV_EVENT_FILE_LOADED) loaded = true;
        if (event->event_id == MPV_EVENT_END_FILE || event->event_id == MPV_EVENT_SHUTDOWN ||
            (event->event_id == MPV_EVENT_COMMAND_REPLY && event->error < 0)) {
            qWarning() << "[MpvShaderWarmup] Sample ended before a video frame | event:"
                       << mpv_event_name(event->event_id) << "| status:" << event->error;
            return false;
        }
    }
    if (!task.isCanceled()) qWarning() << "[MpvShaderWarmup] Timed out waiting for a decoded frame";
    return false;
}
}

void MpvShaderWarmup::renderStartupFrame(MpvController &controller, const QPromise<void> &task,
                                         QOffscreenSurface *surface)
{
    using namespace QEmbyPluginPlaybackHud;
    const auto *provider = static_cast<const ShaderWarmup *>(PluginHost::findInterface(
        ShaderWarmupInterfaceId, ShaderWarmupInterfaceVersion, "org.qemby.anime4k"));
    if (!provider || !provider->initialShaderFiles || task.isCanceled()) return;
    const auto files = provider->initialShaderFiles(PluginSettingsUtils::widgets().storage);
    if (files.isEmpty()) return;
    QVariantList shaders;
    for (const auto &file : files) shaders.append(file);
    if (controller.setProperty(QStringLiteral("options/glsl-shaders"), shaders) < 0) return;

    QElapsedTimer clock;
    clock.start();
    const QDir cache(controller.getProperty(QStringLiteral("options/gpu-shader-cache-dir")).toString());
    const auto filesBefore = cache.entryList(QDir::Files).size();
    const auto render = [&](mpv_render_param *setup, mpv_render_param target, int flipY,
                            mpv_render_param *windowTarget = nullptr, mpv_render_param *nativeTarget = nullptr) {
        if (renderSample(controller.mpv(), task, setup, target, flipY, windowTarget, nativeTarget)) {
            qInfo() << "[MpvShaderWarmup] Startup frame rendered | backend:" << (surface ? "OpenGL" : "D3D11")
                    << "| shaders:" << files.size() << "| elapsed (ms):" << clock.elapsed()
                    << "| cache files before/after:" << filesBefore << QDir(cache.path()).entryList(QDir::Files).size();
        }
    };

    
    
    const QSize outputSize = surface ? QSize(448, 252) : QSize(640, 360);
    if (surface) {
        QOpenGLContext gl;
        gl.setScreen(surface->screen());
        gl.setFormat(surface->format());
        if (!gl.create() || !gl.makeCurrent(surface)) {
            qWarning() << "[MpvShaderWarmup] OpenGL context creation or activation failed";
            return;
        }
        const auto doneCurrent = qScopeGuard([&gl] { gl.doneCurrent(); });
        QOpenGLFramebufferObject fbo(outputSize, QOpenGLFramebufferObject::NoAttachment,
                                     GL_TEXTURE_2D, GL_RGBA8);
        if (!fbo.isValid()) {
            qWarning() << "[MpvShaderWarmup] OpenGL framebuffer creation failed";
            return;
        }
        mpv_opengl_init_params init{
            [](void *context, const char *name) -> void * {
                return reinterpret_cast<void *>(static_cast<QOpenGLContext *>(context)->getProcAddress(name));
            }, &gl
        };
        mpv_render_param setup[]{
            {MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_OPENGL)},
            {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &init},
            {MPV_RENDER_PARAM_INVALID, nullptr}
        };
        mpv_opengl_fbo target{int(fbo.handle()), fbo.width(), fbo.height(), 0};
        QOpenGLFramebufferObject window(QSize(224, 140), QOpenGLFramebufferObject::NoAttachment,
                                        GL_TEXTURE_2D, GL_RGBA8);
        mpv_opengl_fbo smaller{int(window.handle()), window.width(), window.height(), 0};
        mpv_render_param windowTarget{MPV_RENDER_PARAM_OPENGL_FBO, &smaller};
        if (!window.isValid()) qWarning() << "[MpvShaderWarmup] Downscale framebuffer unavailable";
        QOpenGLFramebufferObject nativeSize(QSize(320, 180), QOpenGLFramebufferObject::NoAttachment,
                                             GL_TEXTURE_2D, GL_RGBA8);
        mpv_opengl_fbo native{int(nativeSize.handle()), nativeSize.width(), nativeSize.height(), 0};
        mpv_render_param nativeTarget{MPV_RENDER_PARAM_OPENGL_FBO, &native};
        if (!nativeSize.isValid()) qWarning() << "[MpvShaderWarmup] Native-size framebuffer unavailable";
        render(setup, {MPV_RENDER_PARAM_OPENGL_FBO, &target}, 1,
               window.isValid() ? &windowTarget : nullptr, nativeSize.isValid() ? &nativeTarget : nullptr);
        return;
    }
#if defined(QEMBY_MPV_D3D11_RENDER)
    QRhiD3D11InitParams rhiParams;
    std::unique_ptr<QRhi> rhi(QRhi::create(QRhi::D3D11, &rhiParams));
    if (!rhi) {
        qWarning() << "[MpvShaderWarmup] D3D11 device creation failed";
        return;
    }
    std::unique_ptr<QRhiTexture> texture(rhi->newTexture(QRhiTexture::RGBA8, outputSize, 1,
                                                        QRhiTexture::RenderTarget));
    if (!texture->create()) {
        qWarning() << "[MpvShaderWarmup] Texture creation failed";
        return;
    }
    const auto *handles = static_cast<const QRhiD3D11NativeHandles *>(rhi->nativeHandles());
    mpv_d3d11_init_params init{handles->dev};
    mpv_render_param setup[]{
        {MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_D3D11)},
        {MPV_RENDER_PARAM_D3D11_INIT_PARAMS, &init},
        {MPV_RENDER_PARAM_INVALID, nullptr}
    };
    mpv_d3d11_fbo target{reinterpret_cast<void *>(texture->nativeTexture().object)};
    render(setup, {MPV_RENDER_PARAM_D3D11_FBO, &target}, 0);
#endif
}
#endif
