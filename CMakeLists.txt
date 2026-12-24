cmake_minimum_required(VERSION 3.19)

project(qEmby VERSION 0.1.0 LANGUAGES C CXX)
set(QEMBY_VERSION_SUFFIX "")

if(APPLE AND NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET 13.0)
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(GNUInstallDirs)
include(QEmbyPlatformDeps)

set(QEMBY_RUNTIME_LIB_SUBDIR "qemby" CACHE STRING
    "Subdirectory under the install libdir for bundled private runtime libraries")

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")


set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Static dependencies such as QCoro are linked into the shared qEmbyCore.
# Set PIC before FetchContent creates those dependency targets.
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    add_compile_options(/MP)
endif()

# ==========================================
# 允许通过缓存变量或环境变量提供 Qt 安装路径
# Windows 未显式指定时仍会尝试兼容现有本地默认路径
# ==========================================
set(QEMBY_QT_ROOT "" CACHE PATH
    "Optional Qt installation root or CMake prefix path")
    
qemby_append_default_qt_prefixes()

# 寻找 Qt6 (不再允许降级)
find_package(Qt6 6.2 REQUIRED COMPONENTS Widgets Core Network Concurrent OpenGLWidgets LinguistTools WebSockets Svg)
if(UNIX AND NOT APPLE)
    find_package(Qt6 QUIET COMPONENTS DBus)
endif()

# ==========================================
# 为第三方子模块 (qwindowkit/qmsetup) 注入所需的 Qt 版本环境变量
# ==========================================
set(QT_VERSION_MAJOR ${Qt6_VERSION_MAJOR})
set(QT_VERSION_MINOR ${Qt6_VERSION_MINOR})
set(QT_VERSION ${Qt6_VERSION})

# ==========================================
# 引入 QCoro (C++20 Coroutines for Qt)
# ==========================================
include(FetchContent)

function(qemby_ensure_noop_install_script build_dir)
    if(NOT build_dir)
        return()
    endif()

    file(MAKE_DIRECTORY "${build_dir}")
    file(WRITE "${build_dir}/cmake_install.cmake"
        "# qEmby placeholder install script for third-party dependency\n")
endfunction()

set(_qemby_saved_skip_install_rules ${CMAKE_SKIP_INSTALL_RULES})
set(CMAKE_SKIP_INSTALL_RULES ON)
FetchContent_Declare(
    QCoro
    GIT_REPOSITORY https://github.com/danvratil/qcoro.git
    GIT_TAG v0.10.0
)

# 强制 QCoro 使用 Qt6 进行编译，并关闭不必要的测试与示例构建以加快编译速度
set(QCORO_QT_MAJOR_VERSION 6 CACHE STRING "Use Qt6 for QCoro" FORCE)
set(QCORO_BUILD_EXAMPLES OFF CACHE BOOL "Disable QCoro examples" FORCE)
set(QCORO_WITH_QML OFF CACHE BOOL "Disable QCoro QML module" FORCE)
set(QCORO_WITH_QTQUICK OFF CACHE BOOL "Disable QCoro QtQuick module" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "Disable QCoro tests" FORCE)

FetchContent_MakeAvailable(QCoro)
FetchContent_GetProperties(QCoro)
qemby_ensure_noop_install_script("${qcoro_BINARY_DIR}")

# ==========================================
# 引入 spdlog (高性能线程安全日志库, MIT License)
# ==========================================
FetchContent_Declare(
    spdlog
    GIT_REPOSITORY https://github.com/gabime/spdlog.git
    GIT_TAG v1.15.3
)
set(SPDLOG_BUILD_EXAMPLE OFF CACHE BOOL "Disable spdlog examples" FORCE)
set(SPDLOG_BUILD_TESTS OFF CACHE BOOL "Disable spdlog tests" FORCE)
set(SPDLOG_INSTALL OFF CACHE BOOL "Disable spdlog install rules" FORCE)
FetchContent_MakeAvailable(spdlog)
FetchContent_GetProperties(spdlog)
qemby_ensure_noop_install_script("${spdlog_BINARY_DIR}")
set(CMAKE_SKIP_INSTALL_RULES ${_qemby_saved_skip_install_rules})
unset(_qemby_saved_skip_install_rules)

include(QEmbyPlugins)

option(QEMBY_BUILD_ANIME4K "Build the optional qEmbyAnime4K plugin" ON)
if(QEMBY_BUILD_ANIME4K)
    qemby_add_plugin(qEmbyAnime4K
        src/anime4kplugin/anime4kplugin.cpp
        src/anime4kplugin/anime4ksession.cpp
        src/anime4kplugin/anime4ksession.h
        src/anime4kplugin/anime4ksettings.cpp
        src/anime4kplugin/anime4ksettings.h
        src/anime4kplugin/anime4kshadermanager.cpp
        src/qEmbyApp/components/discreteslider.cpp
        src/qEmbyApp/components/discreteslider.h
        src/qEmbyApp/components/shaderlistwidget.cpp
        src/qEmbyApp/components/shaderlistwidget.h)
    target_link_libraries(qEmbyAnime4K PRIVATE Qt6::Widgets Qt6::Concurrent)
    qt_add_resources(qEmbyAnime4K anime4k_shaders PREFIX "/plugins/anime4k/v4.0.1"
        BASE "${CMAKE_CURRENT_SOURCE_DIR}/src/anime4kplugin/shaders"
        FILES
            src/anime4kplugin/shaders/Anime4K_AutoDownscalePre_x2.glsl
            src/anime4kplugin/shaders/Anime4K_AutoDownscalePre_x4.glsl
            src/anime4kplugin/shaders/Anime4K_Clamp_Highlights.glsl
            src/anime4kplugin/shaders/Anime4K_Darken_Fast.glsl
            src/anime4kplugin/shaders/Anime4K_Darken_HQ.glsl
            src/anime4kplugin/shaders/Anime4K_Darken_VeryFast.glsl
            src/anime4kplugin/shaders/Anime4K_Deblur_DoG.glsl
            src/anime4kplugin/shaders/Anime4K_Deblur_Original.glsl
            src/anime4kplugin/shaders/Anime4K_Denoise_Bilateral_Mean.glsl
            src/anime4kplugin/shaders/Anime4K_Denoise_Bilateral_Median.glsl
            src/anime4kplugin/shaders/Anime4K_Denoise_Bilateral_Mode.glsl
            src/anime4kplugin/shaders/Anime4K_Restore_CNN_L.glsl
            src/anime4kplugin/shaders/Anime4K_Restore_CNN_M.glsl
            src/anime4kplugin/shaders/Anime4K_Restore_CNN_S.glsl
            src/anime4kplugin/shaders/Anime4K_Restore_CNN_Soft_L.glsl
            src/anime4kplugin/shaders/Anime4K_Restore_CNN_Soft_M.glsl
            src/anime4kplugin/shaders/Anime4K_Restore_CNN_Soft_S.glsl
            src/anime4kplugin/shaders/Anime4K_Restore_CNN_Soft_UL.glsl
            src/anime4kplugin/shaders/Anime4K_Restore_CNN_Soft_VL.glsl
            src/anime4kplugin/shaders/Anime4K_Restore_CNN_UL.glsl
            src/anime4kplugin/shaders/Anime4K_Restore_CNN_VL.glsl
            src/anime4kplugin/shaders/Anime4K_Thin_Fast.glsl
            src/anime4kplugin/shaders/Anime4K_Thin_HQ.glsl
            src/anime4kplugin/shaders/Anime4K_Thin_VeryFast.glsl
            src/anime4kplugin/shaders/Anime4K_Upscale_CNN_x2_L.glsl
            src/anime4kplugin/shaders/Anime4K_Upscale_CNN_x2_M.glsl
            src/anime4kplugin/shaders/Anime4K_Upscale_CNN_x2_S.glsl
            src/anime4kplugin/shaders/Anime4K_Upscale_CNN_x2_UL.glsl
            src/anime4kplugin/shaders/Anime4K_Upscale_CNN_x2_VL.glsl
            src/anime4kplugin/shaders/Anime4K_Upscale_DTD_x2.glsl
            src/anime4kplugin/shaders/Anime4K_Upscale_Deblur_DoG_x2.glsl
            src/anime4kplugin/shaders/Anime4K_Upscale_Deblur_Original_x2.glsl
            src/anime4kplugin/shaders/Anime4K_Upscale_Denoise_CNN_x2_L.glsl
            src/anime4kplugin/shaders/Anime4K_Upscale_Denoise_CNN_x2_M.glsl
            src/anime4kplugin/shaders/Anime4K_Upscale_Denoise_CNN_x2_S.glsl
            src/anime4kplugin/shaders/Anime4K_Upscale_Denoise_CNN_x2_UL.glsl
            src/anime4kplugin/shaders/Anime4K_Upscale_Denoise_CNN_x2_VL.glsl
            src/anime4kplugin/shaders/Anime4K_Upscale_DoG_x2.glsl
            src/anime4kplugin/shaders/Anime4K_Upscale_Original_x2.glsl
            src/anime4kplugin/shaders/LICENSE
            src/anime4kplugin/shaders/README.md)
endif()

# The optional AI subtitles plugin owns the Whisper runtime.
option(QEMBY_BUILD_WHISPER "Build the optional qEmbyAiSubtitles plugin" ON)
function(qemby_add_ai_subtitles)
    set(CMAKE_AUTOMOC OFF)
    set(CMAKE_AUTOUIC OFF)
    set(CMAKE_AUTORCC OFF)
    set(_ai_subtitle_sources
        aiproviderdialog.cpp
        aiproviderutils.cpp
        aisubtitleconfig.cpp
        aisubtitlesettings.cpp
        aisubtitletranslator.cpp
        localtranslationsettings.cpp
        localtranslationservice.cpp
        onlinespeechclient.cpp
        playeraisubtitlecontroller.cpp
        speechproviderdialog.cpp
        speechproviderutils.cpp
        speechrecognitionutils.cpp
        subtitleappearance.cpp
        subtitlecolorpicker.cpp
        subtitlefloatingwindow.cpp
        subtitlehistory.cpp
        subtitlehistorylibrary.cpp
        subtitleplaybacksettings.cpp
        whispermodeldownload.cpp
        whispermodelsettings.cpp
        whispermodelutils.cpp
        whisperplugin.cpp
    )
    list(TRANSFORM _ai_subtitle_sources PREPEND "src/whisperplugin/")
    if(WIN32 AND (
        CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64|X86_64)$" OR
        CMAKE_GENERATOR_PLATFORM STREQUAL "x64" OR
        CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "x64") AND CMAKE_SIZEOF_VOID_P EQUAL 8 AND
        NOT CMAKE_GENERATOR_PLATFORM MATCHES "^[Aa][Rr][Mm]" AND
        NOT CMAKE_CXX_COMPILER_ARCHITECTURE_ID MATCHES "^[Aa][Rr][Mm]")
        # Compile the adapter against the headers of the exact downloaded release.
        FetchContent_Declare(whisper_official_headers
            URL https://codeload.github.com/ggml-org/whisper.cpp/tar.gz/refs/tags/b5907
            URL_HASH SHA256=6896da37782405144d9c26160d51bac9eca265dfe6b15c744b25342aa46fd56b
            SOURCE_SUBDIR qemby-headers-only
        )
        FetchContent_MakeAvailable(whisper_official_headers)
        qemby_add_plugin(qEmbyAiSubtitles
            ${_ai_subtitle_sources}
            src/whisperplugin/officialruntime.cpp
            src/whisperplugin/whisperruntimesettings.h
            src/whisperplugin/whisperruntimesettings.cpp
        )
        target_compile_definitions(qEmbyAiSubtitles PRIVATE QEMBY_OFFICIAL_WHISPER)
        target_include_directories(qEmbyAiSubtitles PRIVATE
            "${whisper_official_headers_SOURCE_DIR}/include"
            "${whisper_official_headers_SOURCE_DIR}/ggml/include")
        return()
    endif()
    set(CMAKE_C_VISIBILITY_PRESET hidden)
    set(CMAKE_CXX_VISIBILITY_PRESET hidden)
    set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
    set(CMAKE_POLICY_DEFAULT_CMP0063 NEW)
    set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
    set(BUILD_SHARED_LIBS OFF)
    foreach(opt WHISPER_BUILD_TESTS WHISPER_BUILD_EXAMPLES WHISPER_BUILD_SERVER
                WHISPER_USE_SYSTEM_GGML WHISPER_USE_SYSTEM_LLAMA
                GGML_NATIVE GGML_SSE42 GGML_AVX GGML_AVX2 GGML_BMI2 GGML_FMA GGML_F16C
                GGML_OPENMP GGML_METAL GGML_BLAS GGML_BACKEND_DL)
        set(${opt} OFF)
    endforeach()
    FetchContent_Declare(whisper_cpp
        URL https://codeload.github.com/ggml-org/whisper.cpp/tar.gz/refs/tags/v1.9.6
        URL_HASH SHA256=7ab15dc88022d2425ad94dcffd8abbf1b6d7018089b4e48d6b40780738e0b445
    )
    FetchContent_MakeAvailable(whisper_cpp)
    set_property(DIRECTORY "${whisper_cpp_SOURCE_DIR}" PROPERTY EXCLUDE_FROM_ALL TRUE)

    qemby_add_plugin(qEmbyAiSubtitles ${_ai_subtitle_sources})
    target_link_libraries(qEmbyAiSubtitles PRIVATE whisper)
endfunction()
if(QEMBY_BUILD_WHISPER)
    qemby_add_ai_subtitles()
    set_target_properties(qEmbyAiSubtitles PROPERTIES AUTOMOC ON)
    target_link_libraries(qEmbyAiSubtitles PRIVATE Qt6::Widgets Qt6::Network Qt6::Concurrent)
    qemby_add_plugin_translations(qEmbyAiSubtitles
        AiProvider AiProviderDialog AiSubtitleSettings AiSubtitleTranslator
        LocalTranslationService LocalTranslationSettings OnlineSpeechClient PlayerAiSubtitleController
        SpeechProvider SpeechProviderDialog SpeechRecognition SubtitleColorPicker SubtitleFloatingWindow
        SubtitleHistoryLibrary SubtitlePlaybackSettings WhisperModelDownload WhisperModelSettings WhisperRuntimeSettings)
endif()
# ==========================================

set(QWINDOWKIT_INSTALL OFF CACHE BOOL
    "Disable QWindowKit development install rules inside qEmby" FORCE)

if(WIN32)
    # Let Qt paint the entire client area, including the resize edges. Keeping
    # native side/bottom borders can expose a light frame during login expansion
    # even when the application uses the dark theme. QWindowKit retains DWM
    # shadows and handles resizing inside the client edges in this mode.
    set(QWINDOWKIT_ENABLE_WINDOWS_SYSTEM_BORDERS OFF CACHE BOOL
        "Use application-painted window edges on Windows" FORCE)
endif()

add_subdirectory(libs/qwindowkit)
add_subdirectory(libs/qwindowkit/examples/shared)
add_subdirectory(src/qEmbyCore)
add_subdirectory(src/qEmbyApp)

include(QEmbyPackaging)
