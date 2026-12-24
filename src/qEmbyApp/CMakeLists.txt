# src/qEmbyApp/CMakeLists.txt

set(TS_FILES
    resources/i18n/qEmby_zh_CN.ts
    resources/i18n/qEmby_fr_FR.ts
)
# set(QSS_QWK_FILES ../../libs/qwindowkit/examples/mainwindow/mainwindow.qrc)
# set(QRC_QWK_FILES ../../libs/qwindowkit/examples/shared/resources/shared.qrc)
set(APP_QRC_FILES resources/resources.qrc)

file(GLOB_RECURSE APP_HEADERS CONFIGURE_DEPENDS "*.h")
file(GLOB_RECURSE APP_SOURCES CONFIGURE_DEPENDS "*.cpp")
# These components are built into the Anime4K plugin.
list(REMOVE_ITEM APP_HEADERS
    "${CMAKE_CURRENT_SOURCE_DIR}/components/discreteslider.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/components/shaderlistwidget.h")
list(REMOVE_ITEM APP_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/components/discreteslider.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/components/shaderlistwidget.cpp")
 
# ==========================================
# 平台原生资源配置 (如 Windows .exe 图标)
# ==========================================
if(WIN32)
    set(APP_NATIVE_RESOURCES qEmbyApp.rc)
endif()

qt_add_executable(qEmbyApp
    MANUAL_FINALIZATION
    ${APP_HEADERS} 
    ${APP_SOURCES}
    ${TS_FILES}
    ${APP_QRC_FILES}
    ${APP_NATIVE_RESOURCES} # <-- 将 .rc 资源文件加入编译列表
)

# ==========================================
# 集成 libmpv 播放器核心
# Windows 使用仓库内置 libmpv
# Linux / macOS 优先使用系统安装的 libmpv
# ==========================================
qemby_link_libmpv(qEmbyApp)

if(WIN32)
    target_link_libraries(qEmbyApp PRIVATE advapi32)
    if(Qt6_VERSION VERSION_LESS 6.7)
        set(_qemby_d3d11_default OFF)
    else()
        set(_qemby_d3d11_default ON)
    endif()
    option(QEMBY_ENABLE_D3D11_RENDERER "Build the selectable Windows Direct3D 11 renderer" ${_qemby_d3d11_default})
    if(QEMBY_ENABLE_D3D11_RENDERER)
        if(Qt6_VERSION VERSION_LESS 6.7)
            message(FATAL_ERROR "QEMBY_ENABLE_D3D11_RENDERER requires Qt 6.7 or later")
        endif()
        if(NOT TARGET Qt6::GuiPrivate)
            find_package(Qt6 REQUIRED COMPONENTS GuiPrivate)
        endif()
        target_link_libraries(qEmbyApp PRIVATE Qt6::GuiPrivate)
        target_compile_definitions(qEmbyApp PRIVATE QEMBY_MPV_D3D11_RENDER=1)
    endif()
endif()

# ==========================================
# 集成 MDK 播放器核心
# ==========================================

# 1. 动态定位根目录下的 libs/mdk-sdk 文件夹
# 如果 CMAKE_SOURCE_DIR 指向了 src/qEmbyApp，这里的路径可能会错，
# 但既然你之前 libmpv 能用，说明 CMAKE_SOURCE_DIR 是 qEmby 根目录。
# set(MDK_DIR "${CMAKE_SOURCE_DIR}/libs/mdk-sdk")
# set(MDK_DLL_FILE "${MDK_DIR}/bin/x64/mdk.dll")

# 2. 引入头文件目录
# target_include_directories(qEmbyApp PRIVATE "${MDK_DIR}/include")

# 3. 终极解法：直接指定 mdk.lib 的绝对物理路径
# set(MDK_LIB_FILE "${MDK_DIR}/lib/x64/mdk.lib")

# 如果你想加个保险，可以取消下面三行的注释来让 CMake 在生成期帮你检查路径是否正确
# if(NOT EXISTS "${MDK_LIB_FILE}")
#     message(FATAL_ERROR "绝对路径错误！找不到文件: ${MDK_LIB_FILE}")
# endif()

# add_custom_command(TARGET qEmbyApp POST_BUILD
#     COMMAND ${CMAKE_COMMAND} -E copy_if_different
#     "${MDK_DLL_FILE}"
#     $<TARGET_FILE_DIR:qEmbyApp>
#     COMMENT "正在自动拷贝 mdk.dll 到输出目录..."
# )

target_compile_definitions(qEmbyApp PRIVATE
    APP_NAME="${PROJECT_NAME}"
    APP_VERSION="${PROJECT_VERSION}${QEMBY_VERSION_SUFFIX}"
)

target_link_libraries(qEmbyApp PRIVATE
    Qt${QT_VERSION_MAJOR}::Gui
    Qt${QT_VERSION_MAJOR}::Svg
    Qt${QT_VERSION_MAJOR}::Widgets
    Qt${QT_VERSION_MAJOR}::Network
    Qt${QT_VERSION_MAJOR}::OpenGLWidgets
    Qt${QT_VERSION_MAJOR}::Concurrent
    qEmbyCore
    QWKWidgets
    WidgetFrame
    QCoro6::Core
    QCoro6::Network
    spdlog::spdlog
)
target_link_libraries(qEmbyApp PRIVATE Qt${QT_VERSION_MAJOR}::Core)

if(APPLE)
    target_sources(qEmbyApp PRIVATE utils/videoresize_mac.mm)
    target_link_libraries(qEmbyApp PRIVATE
        "-framework AppKit"
        "-framework CoreFoundation"
        "-framework IOKit"
    )
endif()

if(TARGET Qt${QT_VERSION_MAJOR}::DBus)
    target_link_libraries(qEmbyApp PRIVATE Qt${QT_VERSION_MAJOR}::DBus)
    target_compile_definitions(qEmbyApp PRIVATE QEMBY_HAS_QT_DBUS=1)
endif()

# # 3. 处理翻译
# if(${QT_VERSION_MAJOR} GREATER_EQUAL 6)
#     # 注意路径从 ${CMAKE_SOURCE_DIR} 改为 ${CMAKE_CURRENT_SOURCE_DIR}
#     qt_create_translation(QM_FILES ${CMAKE_CURRENT_SOURCE_DIR} ${TS_FILES})
# else()
#     qt5_create_translation(QM_FILES ${CMAKE_CURRENT_SOURCE_DIR} ${TS_FILES})
# endif()


if(QT_VERSION_MAJOR EQUAL 6)
    # 自动编译 TS 为 QM，并将生成的 QM 虚拟嵌入到 :/i18n/ 资源路径下
    file(GLOB _qemby_translation_sources CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/../whisperplugin/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../whisperplugin/*.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/../anime4kplugin/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../anime4kplugin/*.h")
    if(Qt6_VERSION VERSION_LESS 6.7)
        list(APPEND _qemby_translation_sources ${APP_HEADERS} ${APP_SOURCES} ${APP_QRC_FILES})
    endif()
    qt_add_translations(qEmbyApp
        TS_FILES ${TS_FILES}
        SOURCES ${_qemby_translation_sources}
        RESOURCE_PREFIX "/i18n"
        LUPDATE_OPTIONS -no-obsolete
    )
else()
    # 兼容 Qt 5.x 保留的后备方案
    qt5_create_translation(QM_FILES ${CMAKE_CURRENT_SOURCE_DIR} ${TS_FILES})
    target_sources(qEmbyApp PRIVATE ${QM_FILES})
endif()

# 4. 设置平台属性 (Windows 和 macOS)
if(${QT_VERSION} VERSION_LESS 6.1.0)
    set(BUNDLE_ID_OPTION MACOSX_BUNDLE_GUI_IDENTIFIER com.hl.qEmby)
endif()

# 注意：目标从 qEmby 改为 qEmbyApp
set_target_properties(qEmbyApp PROPERTIES
    ${BUNDLE_ID_OPTION}
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
    MACOSX_BUNDLE TRUE
    WIN32_EXECUTABLE TRUE
    # MACOSX_BUNDLE_ICON_FILE app.icns # 如果未来需要适配 macOS 图标，取消此注释
)

# 5. 设置安装规则
include(GNUInstallDirs)

set(_qemby_app_runtime_install_dir "${CMAKE_INSTALL_BINDIR}")
if(UNIX AND NOT APPLE AND QEMBY_RUNTIME_LIB_SUBDIR)
    set(_qemby_app_runtime_install_dir
        "${CMAKE_INSTALL_LIBDIR}/${QEMBY_RUNTIME_LIB_SUBDIR}")
endif()

# 注意：目标从 qEmby 改为 qEmbyApp
install(TARGETS qEmbyApp
    BUNDLE DESTINATION .
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${_qemby_app_runtime_install_dir}
)

get_property(_qemby_plugin_targets GLOBAL PROPERTY QEMBY_PLUGIN_TARGETS)
if(_qemby_plugin_targets)
    add_dependencies(qEmbyApp ${_qemby_plugin_targets})
    if(NOT APPLE)
        install(TARGETS ${_qemby_plugin_targets}
            RUNTIME DESTINATION "${_qemby_app_runtime_install_dir}/plugins/qemby"
            LIBRARY DESTINATION "${_qemby_app_runtime_install_dir}/plugins/qemby"
        )
    endif()
endif()

# 6. 最终确定 (必须在 install() 之后)
if(QT_VERSION_MAJOR EQUAL 6)
    # 注意：目标从 qEmby 改为 qEmbyApp
    qt_finalize_executable(qEmbyApp)
endif()

# CI-only executable, never installed or included in release packages.
option(QEMBY_BUILD_PLAYBACK_PROBE "Build the offline playback regression driver" OFF)
if(QEMBY_BUILD_PLAYBACK_PROBE AND UNIX AND NOT APPLE)
    set(_probe_sources ${APP_SOURCES})
    list(FILTER _probe_sources EXCLUDE REGEX "/main\\.cpp$")
    qt_add_executable(qEmbyPlaybackProbe EXCLUDE_FROM_ALL
        ${APP_HEADERS} ${_probe_sources} ${APP_QRC_FILES}
        "${CMAKE_SOURCE_DIR}/scripts/release/playback-probe.cpp")
    get_target_property(_probe_links qEmbyApp LINK_LIBRARIES)
    get_target_property(_probe_defines qEmbyApp COMPILE_DEFINITIONS)
    target_link_libraries(qEmbyPlaybackProbe PRIVATE ${_probe_links})
    target_compile_definitions(qEmbyPlaybackProbe PRIVATE ${_probe_defines})
    target_include_directories(qEmbyPlaybackProbe PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_options(qEmbyPlaybackProbe PRIVATE -g1)
endif()

# ==========================================
# 终极防弹方案：调用 windeployqt 自动补全所有 Qt 依赖
# ==========================================
if(WIN32)
    # 找到 Qt 官方的部署工具
    set(_windeployqt_hints)
    if(QEMBY_QT_ROOT)
        list(APPEND _windeployqt_hints "${QEMBY_QT_ROOT}/bin")
    endif()
    if(DEFINED ENV{QTDIR} AND NOT "$ENV{QTDIR}" STREQUAL "")
        list(APPEND _windeployqt_hints "$ENV{QTDIR}/bin")
    endif()
    list(APPEND _windeployqt_hints "E:/Qt/6.9.3/msvc2022_64/bin")
    list(REMOVE_DUPLICATES _windeployqt_hints)

    find_program(WINDEPLOYQT_EXECUTABLE windeployqt PATHS ${_windeployqt_hints})
    
    if(WINDEPLOYQT_EXECUTABLE)
        # 在 qEmbyApp 编译完成后的那一刻，自动执行该工具
        add_custom_command(TARGET qEmbyApp POST_BUILD
            COMMAND ${WINDEPLOYQT_EXECUTABLE} $<TARGET_FILE:qEmbyApp>
            COMMENT "正在召唤 windeployqt 自动补全所有的 Qt DLL 和底层插件..."
        )
    else()
        message(WARNING "未找到 windeployqt，自动部署失败！")
    endif()
endif()
