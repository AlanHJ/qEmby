#include "mpvwidget.h"
#include "mpvplaysurfaces.h"
#include "nativedanmakuoverlay.h"
#include "../utils/layoututils.h"

#include <QDebug>
#include <algorithm>

#if defined(QEMBY_MPV_D3D11_RENDER)



#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <cstring>
#include <rhi/qrhi.h>
#include <mpv/render_d3d11.h>
#endif

namespace {

#if defined(QEMBY_MPV_D3D11_RENDER)
struct QuadParams {
    float opacity;
    float padding[3];
};
static_assert(sizeof(QuadParams) == 16);



const char kQuadVertexShaderHlsl[] = R"(
struct VSOut {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};
VSOut main(uint vid : SV_VertexID) {
    VSOut o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.pos = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    o.uv = uv;
    return o;
}
)";

const char kQuadPixelShaderHlsl[] = R"(
cbuffer QuadParams : register(b0) { float opacity; };
Texture2D quadTex : register(t0);
SamplerState quadSampler : register(s0);
struct VSOut {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};
float4 main(VSOut i) : SV_Target {
    // 预乘 alpha 纹理 × 标量 = 正确的全局透明度 (opacity=1.0 时输出=原样采样)。
    return quadTex.Sample(quadSampler, i.uv) * opacity;
}
)";



using D3DCompileFn = HRESULT(WINAPI *)(LPCVOID, SIZE_T, LPCSTR,
                                       const D3D10_SHADER_MACRO *, LPD3D10INCLUDE,
                                       LPCSTR, LPCSTR, UINT, UINT,
                                       ID3DBlob **, ID3DBlob **);

bool compileQuadShader(const char *source, const char *entry, const char *target,
                       ID3DBlob **blobOut) {
    static D3DCompileFn compile = nullptr;
    static bool resolved = false;
    if (!resolved) {
        resolved = true;
        for (const wchar_t *name : {L"d3dcompiler_47.dll", L"d3dcompiler_43.dll"}) {
            if (HMODULE module = LoadLibraryExW(name, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
                compile = reinterpret_cast<D3DCompileFn>(
                    GetProcAddress(module, "D3DCompile"));
                if (compile) {
                    break;
                }
                FreeLibrary(module);
            }
        }
        qInfo() << "[MpvWidget] D3DCompile resolved:" << (compile != nullptr);
    }
    if (!compile) {
        return false;
    }
    ID3DBlob *errors = nullptr;
    const HRESULT hr = compile(source, strlen(source), nullptr, nullptr, nullptr,
                               entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0,
                               blobOut, &errors);
    if (errors) {
        if (FAILED(hr)) {
            qWarning() << "[MpvWidget] HLSL compilation failed"
                       << "| entry:" << entry
                       << "| log:" << QString::fromUtf8(
                              static_cast<const char *>(errors->GetBufferPointer()),
                              static_cast<int>(errors->GetBufferSize()));
        }
        errors->Release();
    }
    return SUCCEEDED(hr);
}
#endif

} 

#if defined(QEMBY_MPV_D3D11_RENDER)
void MpvWidget::freeMpvRenderContext() {
    if (!m_mpv_gl) {
        return;
    }
    mpv_render_context_set_update_callback(m_mpv_gl, nullptr, nullptr);
    mpv_render_context_free(m_mpv_gl);
    m_mpv_gl = nullptr;
}












ID3D11Device *MpvWidget::d3dDevice() const {
    if (!m_d3dSurface->rhi()) {
        return nullptr;
    }
    auto *native = static_cast<const QRhiD3D11NativeHandles *>(m_d3dSurface->rhi()->nativeHandles());
    return native ? static_cast<ID3D11Device *>(native->dev) : nullptr;
}

ID3D11DeviceContext *MpvWidget::d3dContext() const {
    if (!m_d3dSurface->rhi()) {
        return nullptr;
    }
    auto *native = static_cast<const QRhiD3D11NativeHandles *>(m_d3dSurface->rhi()->nativeHandles());
    return native ? static_cast<ID3D11DeviceContext *>(native->context) : nullptr;
}

bool MpvWidget::initMpvRenderContext() {
    freeMpvRenderContext();

    ID3D11Device *device = d3dDevice();
    if (!device) {
        qCritical() << "[MpvWidget] Qt RHI Direct3D 11 device unavailable";
        emit errorOccurred(tr("Direct3D 11 rendering initialization failed."));
        return false;
    }

    mpv_d3d11_init_params d3d11_init{device};
    mpv_render_param params[]{
        {MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_D3D11)},
        {MPV_RENDER_PARAM_D3D11_INIT_PARAMS, &d3d11_init},
        {MPV_RENDER_PARAM_INVALID, nullptr}
    };

    const int createError = mpv_render_context_create(&m_mpv_gl, m_controller->mpv(), params);
    if (createError < 0) {
        qCritical() << "[MpvWidget] MPV D3D11 render context creation failed"
                    << "| error:" << mpv_error_string(createError);
        emit errorOccurred(tr("Direct3D 11 rendering initialization failed."));
        return false;
    }

    mpv_render_context_set_update_callback(m_mpv_gl, onMpvRenderUpdate, this);
    m_mpvDevice = device;

    qInfo() << "[MpvWidget] MPV render context initialized"
            << "| backend:D3D11 | sharedD3D11Device:" << true
            << "| device:" << device
            << "| resumePending:" << m_resumeWhenRenderReady;

    onRenderContextReady();
    return true;
}

void MpvWidget::initialize(QRhiCommandBuffer *cb) {
    Q_UNUSED(cb);
    ID3D11Device *device = d3dDevice();
    if (m_mpv_gl && device && device == m_mpvDevice) {
        
        
        
        qInfo() << "[MpvWidget] Qt RHI texture re-initialized | device unchanged"
                << "| keeping MPV D3D11 render context";
        if (m_d3dColorRtv) {
            m_d3dColorRtv->Release();
            m_d3dColorRtv = nullptr;
        }
        if (m_d3dColorTex) {
            m_d3dColorTex->Release();
            m_d3dColorTex = nullptr;
        }
        return;
    }

    resetVideoPresentation(false);
    releaseD3D11Resources();
    m_nativeCompositeFailed = false;
    if (m_nativeDanmakuOverlay) {
        m_nativeDanmakuOverlay->invalidateGraphicsCache();
    }

    qInfo() << "[MpvWidget] Qt RHI initialized"
            << "| api:" << (m_d3dSurface->api() == QRhiWidget::Api::Direct3D11 ? "d3d11" : "other")
            << "| device:" << device;
    initMpvRenderContext();
}

bool MpvWidget::ensureD3D11Resources(const QSize &targetSize) {
    ID3D11Device *device = d3dDevice();
    if (!device || !d3dContext()) {
        return false;
    }

    if (!m_quadVs || !m_quadPs) {
        ID3DBlob *vsBlob = nullptr;
        ID3DBlob *psBlob = nullptr;
        if (!compileQuadShader(kQuadVertexShaderHlsl, "main", "vs_4_0", &vsBlob) ||
            !compileQuadShader(kQuadPixelShaderHlsl, "main", "ps_4_0", &psBlob)) {
            if (vsBlob) vsBlob->Release();
            if (psBlob) psBlob->Release();
            return false;
        }
        HRESULT hr = device->CreateVertexShader(vsBlob->GetBufferPointer(),
                                                vsBlob->GetBufferSize(), nullptr, &m_quadVs);
        if (SUCCEEDED(hr)) {
            hr = device->CreatePixelShader(psBlob->GetBufferPointer(),
                                           psBlob->GetBufferSize(), nullptr, &m_quadPs);
        }
        vsBlob->Release();
        psBlob->Release();
        if (FAILED(hr)) {
            qWarning() << "[MpvWidget] Danmaku quad shader creation failed | hr:" << Qt::hex << hr;
            return false;
        }

        D3D11_BLEND_DESC blend{};
        blend.RenderTarget[0].BlendEnable = TRUE;
        blend.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
        blend.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        blend.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        blend.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        blend.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        blend.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        blend.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        device->CreateBlendState(&blend, &m_blendState);

        D3D11_SAMPLER_DESC sampler{};
        sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler.MaxLOD = D3D11_FLOAT32_MAX;
        device->CreateSamplerState(&sampler, &m_sampler);

        D3D11_RASTERIZER_DESC rasterizer{};
        rasterizer.FillMode = D3D11_FILL_SOLID;
        rasterizer.CullMode = D3D11_CULL_NONE;
        rasterizer.DepthClipEnable = TRUE;
        
        rasterizer.ScissorEnable = TRUE;
        device->CreateRasterizerState(&rasterizer, &m_rasterState);

        D3D11_DEPTH_STENCIL_DESC depth{};
        depth.DepthEnable = FALSE;
        depth.StencilEnable = FALSE;
        device->CreateDepthStencilState(&depth, &m_depthState);

        if (!m_blendState || !m_sampler || !m_rasterState || !m_depthState) {
            qWarning() << "[MpvWidget] Danmaku pipeline state creation failed";
            return false;
        }
        prepareD3DEffectShader(device);
    }

    if (!m_videoQuadParams || !m_danmakuQuadParams) {
        D3D11_BUFFER_DESC cbd{};
        cbd.ByteWidth = sizeof(QuadParams);
        cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        if (!m_videoQuadParams) {
            const QuadParams opaque{1.0f, {}};
            D3D11_SUBRESOURCE_DATA initial{};
            initial.pSysMem = &opaque;
            cbd.Usage = D3D11_USAGE_IMMUTABLE;
            if (FAILED(device->CreateBuffer(&cbd, &initial, &m_videoQuadParams))) {
                qWarning() << "[MpvWidget] Video quad constant buffer creation failed";
                return false;
            }
        }
        cbd.Usage = D3D11_USAGE_DEFAULT;
        if (!m_danmakuQuadParams && FAILED(device->CreateBuffer(&cbd, nullptr, &m_danmakuQuadParams))) {
            qWarning() << "[MpvWidget] Danmaku quad constant buffer creation failed";
            return false;
        }
    }

    
    auto *colorTex = reinterpret_cast<ID3D11Texture2D *>(
        m_d3dSurface->colorTexture() ? m_d3dSurface->colorTexture()->nativeTexture().object : 0);
    if (colorTex != m_d3dColorTex) {
        if (m_d3dColorRtv) {
            m_d3dColorRtv->Release();
            m_d3dColorRtv = nullptr;
        }
        if (m_d3dColorTex) {
            m_d3dColorTex->Release();
            m_d3dColorTex = nullptr;
        }
        if (colorTex &&
            SUCCEEDED(device->CreateRenderTargetView(colorTex, nullptr, &m_d3dColorRtv))) {
            m_d3dColorTex = colorTex;
            m_d3dColorTex->AddRef();
        } else {
            qWarning() << "[MpvWidget] Danmaku overlay RTV creation failed";
            return false;
        }
    }

    
    if (m_videoTex && m_videoTexSize != targetSize) {
        m_videoSrv->Release();
        m_videoSrv = nullptr;
        m_videoTex->Release();
        m_videoTex = nullptr;
        m_videoTexSize = QSize();
    }
    if (!m_videoTex) {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = static_cast<UINT>(targetSize.width());
        desc.Height = static_cast<UINT>(targetSize.height());
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device->CreateTexture2D(&desc, nullptr, &m_videoTex)) ||
            FAILED(device->CreateShaderResourceView(m_videoTex, nullptr, &m_videoSrv))) {
            if (m_videoTex) { m_videoTex->Release(); m_videoTex = nullptr; }
            qWarning() << "[MpvWidget] Video cache texture creation failed | size:" << targetSize;
            return false;
        }
        m_videoTexSize = targetSize;
        m_videoTextureDirty = true;
        m_videoTextureValid = false;
    }
    return true;
}

void MpvWidget::prepareD3DEffectShader(ID3D11Device *device) {
    const auto source = PlayerEffectShader::pixelD3D();
    ID3DBlob *blob = nullptr;
    if (!compileQuadShader(source.constData(), "main", "ps_4_0", &blob)) return;
    HRESULT hr = device->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &m_effectPs);
    blob->Release();
    if (SUCCEEDED(hr)) {
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth = sizeof(PlayerEffectShader::Parameters);
        desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        desc.Usage = D3D11_USAGE_DEFAULT;
        hr = device->CreateBuffer(&desc, nullptr, &m_effectParams);
    }
    if (FAILED(hr)) {
        if (m_effectPs) { m_effectPs->Release(); m_effectPs = nullptr; }
        qWarning() << "[PlayerEffectTransition] D3D11 effect shader unavailable, using painter" << Qt::hex << hr;
        return;
    }
    qDebug() << "[PlayerEffectTransition] D3D11 effect shader ready";
}

void MpvWidget::QuadTexture::release() {
    if (srv) srv->Release();
    if (tex) tex->Release();
    *this = {};
}

bool MpvWidget::drawEffectLayers(ID3D11DeviceContext *context, const QRect &target) {
    auto *device = d3dDevice();
    if (!device) return false;
    const auto &layers = m_effectTransition->renderLayers(devicePixelRatioF(), m_effectPs && m_effectParams);
    for (std::size_t i = 0; i < layers.size(); ++i) {
        const auto &layer = layers[i];
        const QImage &image = layer.pixels;
        if (image.isNull()) continue;
        const QRect clip = layer.usesShader() ? target : QRect(layer.origin, image.size()).intersected(target);
        if (clip.isEmpty()) continue;
        auto &gpu = m_effectTextures[i];
        const QSize capacity = layer.textureSize(gpu.size);
        if (capacity != gpu.size || gpu.shaderTexture != layer.usesShader()) {
            gpu.release();
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = static_cast<UINT>(capacity.width());
            desc.Height = static_cast<UINT>(capacity.height());
            desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
            desc.Format = layer.usesShader() ? DXGI_FORMAT_R8G8B8A8_UNORM : DXGI_FORMAT_B8G8R8A8_UNORM;
            desc.Usage = D3D11_USAGE_DEFAULT;
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            if (FAILED(device->CreateTexture2D(&desc, nullptr, &gpu.tex)) ||
                FAILED(device->CreateShaderResourceView(gpu.tex, nullptr, &gpu.srv))) {
                gpu.release();
                return false;
            }
            gpu.size = capacity;
            gpu.imageKey = 0;
            gpu.shaderTexture = layer.usesShader();
        }
        if (gpu.imageKey != image.cacheKey()) {
            const D3D11_BOX box{0, 0, 0, static_cast<UINT>(image.width()), static_cast<UINT>(image.height()), 1};
            context->UpdateSubresource(gpu.tex, 0, &box, image.constBits(), static_cast<UINT>(image.bytesPerLine()), 0);
            gpu.imageKey = image.cacheKey();
        }
        if (layer.usesShader()) {
            for (const auto &draw : layer.draws) {
                const QRect region = draw.clip.intersected(target);
                if (region.isEmpty()) continue;
                bindQuadLayer(context, region, true, 1.0f);
                context->PSSetShader(m_effectPs, nullptr, 0);
                context->UpdateSubresource(m_effectParams, 0, nullptr, draw.values.data(), 0, 0);
                context->PSSetConstantBuffers(0, 1, &m_effectParams);
                drawQuad(context, gpu.srv, target);
            }
            continue;
        }
        bindQuadLayer(context, clip, true, 1.0f);
        drawQuad(context, gpu.srv, QRect(layer.origin, capacity));
    }
    return true;
}

void MpvWidget::releaseD3D11Resources() {
    if (m_effectPs) { m_effectPs->Release(); m_effectPs = nullptr; }
    if (m_effectParams) { m_effectParams->Release(); m_effectParams = nullptr; }
    for (auto &layer : m_effectTextures) layer.release();
    freeMpvRenderContext();
    m_mpvDevice = nullptr;
    m_uiRefreshTimer.stop();
    if (m_videoSrv) { m_videoSrv->Release(); m_videoSrv = nullptr; }
    if (m_videoTex) { m_videoTex->Release(); m_videoTex = nullptr; }
    m_videoTexSize = QSize();
    m_videoTextureDirty = true;
    m_videoTextureValid = false;
    m_d3dResizePreviewForSubmit = false;
    m_d3dResizeClock.invalidate();
    m_slowVideoRenderObserved = false;
    releaseDanmakuSpriteTexes();
    m_danmakuSpriteEpoch = ~quint64(0);
    m_spriteUseTick = 0;
    if (m_d3dColorRtv) { m_d3dColorRtv->Release(); m_d3dColorRtv = nullptr; }
    if (m_d3dColorTex) { m_d3dColorTex->Release(); m_d3dColorTex = nullptr; }
    if (m_quadVs) { m_quadVs->Release(); m_quadVs = nullptr; }
    if (m_quadPs) { m_quadPs->Release(); m_quadPs = nullptr; }
    if (m_blendState) { m_blendState->Release(); m_blendState = nullptr; }
    if (m_sampler) { m_sampler->Release(); m_sampler = nullptr; }
    if (m_rasterState) { m_rasterState->Release(); m_rasterState = nullptr; }
    if (m_depthState) { m_depthState->Release(); m_depthState = nullptr; }
    if (m_videoQuadParams) { m_videoQuadParams->Release(); m_videoQuadParams = nullptr; }
    if (m_danmakuQuadParams) { m_danmakuQuadParams->Release(); m_danmakuQuadParams = nullptr; }
    m_quadParamOpacity = -1.0f;
}

void MpvWidget::releaseResources() {
    
    
    
    qInfo() << "[MpvWidget] Qt RHI released | keeping MPV render context"
            << "| hasContext:" << (m_mpv_gl != nullptr);
    if (m_d3dColorRtv) {
        m_d3dColorRtv->Release();
        m_d3dColorRtv = nullptr;
    }
    if (m_d3dColorTex) {
        m_d3dColorTex->Release();
        m_d3dColorTex = nullptr;
    }
}

ID3D11ShaderResourceView *MpvWidget::ensureSpriteTexture(int spriteId) {
    auto it = m_danmakuSpriteTexes.find(spriteId);
    if (it != m_danmakuSpriteTexes.end()) {
        it->lastUsedTick = m_spriteUseTick;
        return it->srv;
    }
    ID3D11Device *device = d3dDevice();
    if (!device || !m_nativeDanmakuOverlay) return nullptr;
    QImage image = m_nativeDanmakuOverlay->spriteImage(spriteId);
    if (image.isNull()) {
        return nullptr;
    }
    
    DXGI_FORMAT format = DXGI_FORMAT_B8G8R8A8_UNORM;
    if (image.format() != QImage::Format_ARGB32_Premultiplied &&
        image.format() != QImage::Format_RGB32) {
        image = image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
        format = DXGI_FORMAT_R8G8B8A8_UNORM;
    }
    if (image.isNull()) {
        return nullptr;
    }
    DanmakuSpriteTex entry;
    entry.size = image.size();
    entry.lastUsedTick = m_spriteUseTick;
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = static_cast<UINT>(image.width());
    desc.Height = static_cast<UINT>(image.height());
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = format;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA pixels{};
    pixels.pSysMem = image.constBits();
    pixels.SysMemPitch = static_cast<UINT>(image.bytesPerLine());
    HRESULT hr = device->CreateTexture2D(&desc, &pixels, &entry.tex);
    if (SUCCEEDED(hr)) {
        hr = device->CreateShaderResourceView(entry.tex, nullptr, &entry.srv);
    }
    if (FAILED(hr)) {
        entry.release();
        
        static int spriteUploadWarnings = 0;
        if (spriteUploadWarnings < 16) {
            ++spriteUploadWarnings;
            qWarning() << "[MpvWidget] Danmaku sprite texture upload failed"
                       << "| id:" << spriteId << "| hr:" << Qt::hex << hr;
        }
        return nullptr;
    }
    m_danmakuSpriteTexes.insert(spriteId, entry);
    return entry.srv;
}

void MpvWidget::releaseDanmakuSpriteTexes() {
    for (auto it = m_danmakuSpriteTexes.begin(); it != m_danmakuSpriteTexes.end(); ++it) {
        it->release();
    }
    m_danmakuSpriteTexes.clear();
}

void MpvWidget::evictIdleSpriteTextures() {
    
    constexpr qint64 kIdleEvictTicks = 300;
    for (auto it = m_danmakuSpriteTexes.begin(); it != m_danmakuSpriteTexes.end();) {
        if (m_spriteUseTick - it->lastUsedTick > kIdleEvictTicks) {
            it->release();
            it = m_danmakuSpriteTexes.erase(it);
        } else {
            ++it;
        }
    }
}

void MpvWidget::bindQuadLayer(ID3D11DeviceContext *context, const QRect &clip,
                              bool alphaBlend, float opacity) {
    ID3D11Buffer *params = alphaBlend ? m_danmakuQuadParams : m_videoQuadParams;
    const D3D11_RECT scissorRect{clip.x(), clip.y(), clip.x() + clip.width(), clip.y() + clip.height()};
    context->RSSetScissorRects(1, &scissorRect);
    context->RSSetState(m_rasterState);
    context->IASetInputLayout(nullptr);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(m_quadVs, nullptr, 0);
    context->PSSetShader(m_quadPs, nullptr, 0);
    context->PSSetSamplers(0, 1, &m_sampler);
    if (alphaBlend && m_quadParamOpacity != opacity) {
        m_quadParamOpacity = opacity;
        const QuadParams data{opacity, {}};
        context->UpdateSubresource(params, 0, nullptr, &data, 0, 0);
    }
    context->PSSetConstantBuffers(0, 1, &params);
    context->OMSetBlendState(alphaBlend ? m_blendState : nullptr, nullptr, 0xffffffffu);
    context->OMSetDepthStencilState(m_depthState, 0);
    context->OMSetRenderTargets(1, &m_d3dColorRtv, nullptr);
}

void MpvWidget::drawQuad(ID3D11DeviceContext *context, ID3D11ShaderResourceView *srv, const QRectF &dst) {
    
    D3D11_VIEWPORT vp{};
    vp.TopLeftX = static_cast<FLOAT>(dst.x());
    vp.TopLeftY = static_cast<FLOAT>(dst.y());
    vp.Width = static_cast<FLOAT>(dst.width());
    vp.Height = static_cast<FLOAT>(dst.height());
    vp.MaxDepth = 1.0f;
    context->RSSetViewports(1, &vp);
    context->PSSetShaderResources(0, 1, &srv);
    context->Draw(3, 0);
}

int MpvWidget::uiRefreshIntervalMs() const {
    return std::max(4, qRound(displayPeriodMs()));
}

bool MpvWidget::uiPacingNeeded() const {
    return m_mediaLoaded && !m_playbackPaused && !m_playbackBuffering;
}

void MpvWidget::updateUiRefreshTimer() {
    const bool needed = uiPacingNeeded();
    if (needed == m_uiRefreshTimer.isActive()) return;
    qInfo() << "[MpvWidget] UI refresh timer | active:" << needed
            << "| mediaLoaded:" << m_mediaLoaded << "| paused:" << m_playbackPaused
            << "| danmaku:" << (m_nativeDanmakuOverlay && m_nativeDanmakuOverlay->isActive());
    if (needed) {
        m_paceVsyncClock.invalidate();
        m_uiRefreshTimer.start(uiRefreshIntervalMs());
    } else {
        m_uiRefreshTimer.stop();
    }
}

void MpvWidget::render(QRhiCommandBuffer *cb) {
    if (!m_mpv_gl) {
        return;
    }
    const QSize targetSize = m_d3dSurface->colorTexture() ? m_d3dSurface->colorTexture()->pixelSize() : QSize();
    if (targetSize.isEmpty()) {
        return;
    }
    updateUiRefreshTimer();

    auto *colorTex = reinterpret_cast<ID3D11Texture2D *>(
        m_d3dSurface->colorTexture()->nativeTexture().object);
    
    
    const bool fullscreen = window()->isFullScreen();
    const bool targetSizeChanged = targetSize != m_videoTexSize;
    const bool fullscreenResize = targetSizeChanged && fullscreen != m_d3dTargetFullscreen && m_videoTextureValid;
    if (fullscreenResize) m_d3dResizeClock.start();
    
    
    
    const bool awaitingPreview = m_d3dResizePreviewForSubmit && m_d3dResizeClock.isValid() &&
                                 m_d3dResizeClock.elapsed() < 100;
    const bool preview = (fullscreenResize || awaitingPreview) && targetSizeChanged &&
                         m_videoTextureValid && !m_videoTextureDirty && preferCachedResizeFrame();
    const bool measureTarget = targetSizeChanged && !preview && m_d3dResizeClock.isValid();
    const qint64 setupStart = measureTarget ? m_d3dResizeClock.nsecsElapsed() : 0;
    const bool pipelineReady = colorTex && ensureD3D11Resources(preview ? m_videoTexSize : targetSize);
    if (measureTarget) {
        qDebug() << "[MpvWidget][D3D11] Resize video target | pixels:" << targetSize
                 << "| ready:" << pipelineReady
                 << "| setupMs:" << (m_d3dResizeClock.nsecsElapsed() - setupStart) / 1e6;
    }
    if (m_nativeDanmakuOverlay) m_nativeDanmakuOverlay->setGraphicsAvailable(pipelineReady);
    if (!colorTex) {
        return;
    }
    m_d3dTargetFullscreen = fullscreen;
    m_d3dResizePreviewForSubmit = preview && pipelineReady;
    if (fullscreenResize && m_d3dResizePreviewForSubmit)
        qDebug() << "[MpvWidget][D3D11] Resize preview | cached:" << m_videoTexSize << "| pixels:" << targetSize;

    
    
    
    const bool newVideoFrame =
        (mpv_render_context_update(m_mpv_gl) & MPV_RENDER_UPDATE_FRAME) != 0;
    if (newVideoFrame) {
        m_videoRenderPending = true;   
    }
    bool renderVideo = !pipelineReady || m_videoTextureDirty;
    if (!renderVideo && m_videoRenderPending && !m_d3dResizePreviewForSubmit) {
        
        
        const bool affordable = m_consecutiveSlowVideoRenders < 2;
        const bool starved = m_videoRenderDeferTicks >= 2;
        if (affordable || starved || !uiPacingNeeded() || !m_videoPresented ||
            m_redrawState == RedrawState::Requested) {
            renderVideo = true;
            m_videoRenderDeferTicks = 0;
        } else {
            ++m_videoRenderDeferTicks;
            ++m_perfDeferTicks;
        }
    }

    
    mpv_render_frame_info info{};
    if (renderVideo && !m_videoPresented) {
        mpv_render_context_get_info(m_mpv_gl, {MPV_RENDER_PARAM_NEXT_FRAME_INFO, &info});
    }

    QElapsedTimer perfFrame;
    perfFrame.start();

    bool danmakuActive = pipelineReady && m_nativeDanmakuOverlay &&
                         m_nativeDanmakuOverlay->isActive() && !m_nativeCompositeFailed;
    
    
    QVector<NativeDanmakuOverlay::SpritePlacement> danmakuPlacements;
    qreal danmakuOpacity = 1.0;
    QRect danmakuClipDevicePx;
    if (danmakuActive) {
        QElapsedTimer perfRaster;
        perfRaster.start();
        const qreal danmakuPosition = m_nativeDanmakuOverlay->beginFrame();
        const bool collected =
            m_nativeDanmakuOverlay->collectActiveSprites(danmakuPosition, &danmakuPlacements);
        if (collected) {
            danmakuOpacity = m_nativeDanmakuOverlay->contentOpacity();
            
            const qreal dpr = devicePixelRatioF();
            const QRectF clip = m_nativeDanmakuOverlay->clipSurface();
            danmakuClipDevicePx = QRect(qRound(clip.x() * dpr), qRound(clip.y() * dpr),
                                        qRound(clip.width() * dpr), qRound(clip.height() * dpr));
            
            const quint64 spriteEpoch = m_nativeDanmakuOverlay->spriteCacheEpoch();
            if (spriteEpoch != m_danmakuSpriteEpoch) {
                m_danmakuSpriteEpoch = spriteEpoch;
                releaseDanmakuSpriteTexes();
            }
            ++m_spriteUseTick;
            for (const NativeDanmakuOverlay::SpritePlacement &placement :
                 std::as_const(danmakuPlacements)) {
                ensureSpriteTexture(placement.spriteId);   
            }
        }
        
        const qint64 rasterNs = perfRaster.nsecsElapsed();
        m_perfRasterNs += rasterNs;
        m_perfRasterMaxNs = std::max(m_perfRasterMaxNs, rasterNs);
        if (collected && m_spriteUseTick % 120 == 0) {
            evictIdleSpriteTextures();                     
        }
    }

    cb->beginPass(m_d3dSurface->renderTarget(), Qt::black, {1.0f, 0}, nullptr,
                  QRhiCommandBuffer::ExternalContent);
    cb->beginExternal();

    if (renderVideo) {
        m_videoTextureDirty = false;
        
        
        mpv_d3d11_fbo fbo{pipelineReady ? m_videoTex : colorTex};
        
        
        
        int blockForTarget = 0;
        mpv_render_param params[] = {
            {MPV_RENDER_PARAM_D3D11_FBO, &fbo},
            {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &blockForTarget},
            {MPV_RENDER_PARAM_INVALID, nullptr}
        };
        QElapsedTimer perfMpv;
        perfMpv.start();
        const int result = mpv_render_context_render(m_mpv_gl, params);
        const qint64 mpvNs = perfMpv.nsecsElapsed();
        m_perfMpvNs += mpvNs;
        m_perfMpvMaxNs = std::max(m_perfMpvMaxNs, mpvNs);
        const qreal costMs = mpvNs / 1e6;
        if (result >= 0) observeVideoRenderCost(costMs);
        if (m_redrawState == RedrawState::Requested) {
            qDebug() << "[PlayerEffectTransition] D3D11 redraw | mpv render (ms):" << costMs
                     << "| result:" << result;
        }
        const qreal budgetMs = displayPeriodMs();
        m_consecutiveSlowVideoRenders = costMs > budgetMs
            ? std::min(m_consecutiveSlowVideoRenders + 1, 2) : 0;
        if (costMs > 2 * budgetMs) {
            ++m_slowRenderCount;
            if (m_slowRenderCount == 1) {
                qInfo() << "[MpvWidget][D3D11] Slow video render | ms:" << costMs
                        << "| budgetMs:" << budgetMs << "| positionSec:" << m_lastVideoPositionSec
                        << "| hwdec:" << (m_activeHwdec.isEmpty() ? QStringLiteral("unknown") : m_activeHwdec)
                        << "| pixels:" << targetSize;
            }
        }
        m_videoRenderPending = false;      
        m_videoRenderDeferTicks = 0;
        ++m_perfVideoRenders;
        
        static int diagnosticFrames = 0;
        static int diagnosticFailures = 0;
        if (diagnosticFrames < 5) {
            ++diagnosticFrames;
            qInfo() << "[MpvWidget][D3D11][Diag] frame:" << diagnosticFrames
                    << "| renderResult:" << result
                    << "| infoFlags:" << info.flags
                    << "| videoTex:" << (pipelineReady ? m_videoTex : colorTex)
                    << "| targetSize:" << targetSize;
        }
        if (result >= 0) {
            m_videoTextureValid = pipelineReady;
            const bool framePresent = (info.flags & MPV_RENDER_FRAME_INFO_PRESENT) &&
                (!(info.flags & MPV_RENDER_FRAME_INFO_REDRAW) ||
                 (m_mediaLoaded && m_videoOutputAvailable));
            recordVideoFrameRendered(framePresent);
        } else if (diagnosticFailures < 16) {
            ++diagnosticFailures;
            qWarning() << "[MpvWidget] D3D11 video render failed | error:" << result;
        }
    } else if (m_videoTextureValid) {
        
        updateVideoPresentationForSwap();
    }

    auto *context = d3dContext();
    const bool effect = m_effectTransition && m_effectTransition->usesVideoSurface();
    if (!effect || !pipelineReady || !context) {
        if (effect) m_effectTransition->useWidgetFallback();
        for (auto &layer : m_effectTextures) {
            if (layer.tex) layer.release();
        }
    }
    if (pipelineReady && context) {
        const QRect targetRect(QPoint(0, 0), targetSize);
        
        if (m_videoTextureValid) {
            bindQuadLayer(context, targetRect, false, 1.0f);
            const QRectF dst = m_d3dResizePreviewForSubmit
                ? LayoutUtils::fitCentered(m_videoTexSize, targetRect) : QRectF(targetRect);
            drawQuad(context, m_videoSrv, dst);
        }
        const QRect clip = danmakuClipDevicePx.intersected(targetRect);
        if (danmakuActive && !danmakuPlacements.isEmpty() && !clip.isEmpty()) {
            bindQuadLayer(context, clip, true, static_cast<float>(danmakuOpacity));
            
            
            const qreal dpr = devicePixelRatioF();
            for (const NativeDanmakuOverlay::SpritePlacement &placement :
                 std::as_const(danmakuPlacements)) {
                const auto it = m_danmakuSpriteTexes.constFind(placement.spriteId);
                if (it == m_danmakuSpriteTexes.constEnd() || !it->srv) {
                    m_nativeDanmakuOverlay->recordSpriteDraw(placement.source, false);
                    continue;
                }
                const QRectF dst(placement.x * dpr, placement.y * dpr,
                                 it->size.width(), it->size.height());
                if (dst.intersects(clip)) {
                    drawQuad(context, it->srv, dst);
                    m_nativeDanmakuOverlay->recordSpriteDraw(placement.source, true, placement.x);
                }
            }
        }
        if (effect && !drawEffectLayers(context, targetRect)) m_effectTransition->useWidgetFallback();
        ID3D11ShaderResourceView *nullSrv = nullptr;
        context->PSSetShaderResources(0, 1, &nullSrv);
    }

    cb->endExternal();
    cb->endPass();

    
    ++m_perfPaints;
    m_perfFrameMaxNs = std::max(m_perfFrameMaxNs, perfFrame.nsecsElapsed());
    if (!m_perfClock.isValid()) {
        m_perfClock.start();
    } else if (m_perfClock.elapsed() >= 2000) {
        const qreal sec = m_perfClock.elapsed() / 1000.0;
        const qreal paints = static_cast<qreal>(std::max<qint64>(1, m_perfPaints));
        qInfo() << "[MpvWidget][Perf] paintsPerSec:" << m_perfPaints / sec
                << "| ticksPerSec:" << m_perfTicks / sec
                << "| rasterAvgMs:" << m_perfRasterNs / 1e6 / paints
                << "| rasterMaxMs:" << m_perfRasterMaxNs / 1e6
                << "| mpvAvgMs:" << m_perfMpvNs / 1e6 / paints
                << "| mpvMaxMs:" << m_perfMpvMaxNs / 1e6
                << "| frameMaxMs:" << m_perfFrameMaxNs / 1e6
                << "| uiTimerActive:" << m_uiRefreshTimer.isActive()
                << "| paceVsync:" << m_perfPaceVsync
                << "| paceFallback:" << m_perfPaceFallback
                << "| watchdogChecks:" << m_perfWatchdogChecks
                << "| videoRenders:" << m_perfVideoRenders
                << "| deferTicks:" << m_perfDeferTicks << "| slowVideoRenders:" << m_slowRenderCount;
        m_slowRenderCount = 0;
        m_perfClock.restart();
        m_perfPaints = 0;
        m_perfTicks = 0;
        m_perfPaceVsync = m_perfPaceFallback = 0;
        m_perfWatchdogChecks = 0;
        m_perfRasterNs = m_perfRasterMaxNs = 0;
        m_perfMpvNs = m_perfMpvMaxNs = 0;
        m_perfFrameMaxNs = 0;
        m_perfVideoRenders = m_perfDeferTicks = 0;
    }
}

#endif
