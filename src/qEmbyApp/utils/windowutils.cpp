#include "windowutils.h"
#include "playerpreferenceutils.h"

#include <QDebug>
#include <QWidget>
#include <QOpenGLWidget>
#if defined(QEMBY_MPV_D3D11_RENDER)
#include <QRhiWidget>
#endif

#ifdef Q_OS_WIN
#include <QLibrary>
#include <QOperatingSystemVersion>
#include <qt_windows.h>
#endif

namespace WindowUtils {

bool useNativeEmbeddedPlayer()
{
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    
    
    
    static const bool useNative = [] {
        const auto os = QOperatingSystemVersion::current();
        return os >= QOperatingSystemVersion::Windows10 && os < QOperatingSystemVersion::Windows11
            && !GetSystemMetrics(SM_REMOTESESSION)
            && !PlayerPreferenceUtils::usesD3D11Renderer()
            && !qEnvironmentVariableIsSet("QT_WIDGETS_NO_CHILD_RHI");
    }();
    return useNative;
#else
    return false;
#endif
}

void preparePlayerComposition(QWidget *window)
{
#if (defined(Q_OS_WIN) || defined(Q_OS_LINUX)) && \
    (QT_VERSION >= QT_VERSION_CHECK(6, 4, 0))
    if (!window || !window->isWindow())
        return;
    const auto anchorName = QStringLiteral("playerCompositionAnchor");
    if (window->findChild<QWidget *>(anchorName, Qt::FindDirectChildrenOnly))
        return;
    if (window->testAttribute(Qt::WA_WState_Created)) {
        qWarning() << "[WindowUtils] Player composition preparation was too late"
                   << "| windowClass:" << window->metaObject()->className();
        return;
    }

    
    
    
    QWidget *anchor = nullptr;
    const bool useD3D11 = PlayerPreferenceUtils::usesD3D11Renderer();
#if defined(QEMBY_MPV_D3D11_RENDER)
    if (useD3D11) {
        auto *rhiAnchor = new QRhiWidget(window);
        rhiAnchor->setApi(QRhiWidget::Api::Direct3D11);
        anchor = rhiAnchor;
    }
#endif
    if (!anchor) anchor = new QOpenGLWidget(window);
    anchor->setObjectName(anchorName);
    anchor->setFixedSize(1, 1);
    anchor->setFocusPolicy(Qt::NoFocus);
    anchor->setAttribute(Qt::WA_TransparentForMouseEvents);
    anchor->hide();
    qInfo() << "[WindowUtils] Player composition prepared before native window creation"
            << "| backend:" << (useD3D11 ? "D3D11" : "OpenGL")
            << "| windowClass:" << window->metaObject()->className()
            << "| nativeWindowCreated:" << window->testAttribute(Qt::WA_WState_Created);
#else
    Q_UNUSED(window);
#endif
}

void suppressNativeFrameBorder(QWidget *window)
{
#ifdef Q_OS_WIN
    if (!window || !window->isWindow() || !window->internalWinId())
        return;

    using DwmSetWindowAttributePtr = HRESULT(WINAPI *)(HWND, DWORD, LPCVOID, DWORD);
    static QLibrary dwmapi(QStringLiteral("dwmapi"));
    static const auto setAttribute = reinterpret_cast<DwmSetWindowAttributePtr>(
        dwmapi.resolve("DwmSetWindowAttribute"));
    if (!setAttribute) {
        qWarning() << "[WindowUtils] DWM border control unavailable";
        return;
    }

    
    
    
    
    constexpr DWORD borderColorAttribute = 34; 
    constexpr COLORREF noBorderColor = 0xFFFFFFFE; 
    const auto handle = reinterpret_cast<HWND>(window->internalWinId());
    const HRESULT result = setAttribute(handle, borderColorAttribute,
                                        &noBorderColor, sizeof(noBorderColor));
    
    
    qInfo() << "[WindowUtils] DWM outline suppression | applied:" << SUCCEEDED(result)
            << "| result:" << QString::number(static_cast<quint32>(result), 16)
            << "| state:" << window->windowState();
#else
    Q_UNUSED(window);
#endif
}

void syncNativeMaximizeCapability(QWidget *window, bool enabled)
{
#ifdef Q_OS_WIN
    
    
    
    if (!window || !window->isWindow() || window->isFullScreen() || !window->internalWinId())
        return;

    const auto handle = reinterpret_cast<HWND>(window->internalWinId());
    const LONG_PTR oldStyle = GetWindowLongPtrW(handle, GWL_STYLE);
    const bool allowMaximize = enabled &&
        window->windowFlags().testFlag(Qt::WindowMaximizeButtonHint) &&
        !window->windowFlags().testFlag(Qt::MSWindowsFixedSizeDialogHint) &&
        window->minimumWidth() < window->maximumWidth() &&
        window->minimumHeight() < window->maximumHeight();
    const LONG_PTR newStyle = allowMaximize
        ? oldStyle | WS_MAXIMIZEBOX : oldStyle & ~LONG_PTR(WS_MAXIMIZEBOX);
    if (oldStyle == newStyle)
        return;

    
    
    
    SetLastError(ERROR_SUCCESS);
    if (!SetWindowLongPtrW(handle, GWL_STYLE, newStyle) && GetLastError() != ERROR_SUCCESS) {
        qWarning() << "[WindowUtils] Failed to update maximize style | error:" << GetLastError();
        return;
    }
    if (!SetWindowPos(handle, nullptr, 0, 0, 0, 0,
                      SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER |
                      SWP_NOACTIVATE | SWP_FRAMECHANGED)) {
        qWarning() << "[WindowUtils] Failed to refresh window frame | error:" << GetLastError();
    }
    qInfo() << "[WindowUtils] Native maximize capability | requested:" << enabled
            << "| before:" << bool(oldStyle & WS_MAXIMIZEBOX)
            << "| after:" << bool(GetWindowLongPtrW(handle, GWL_STYLE) & WS_MAXIMIZEBOX)
            << "| minimum:" << window->minimumSize()
            << "| maximum:" << window->maximumSize();
#else
    Q_UNUSED(window);
    Q_UNUSED(enabled);
#endif
}

} 
