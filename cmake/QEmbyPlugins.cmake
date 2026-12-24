include_guard(GLOBAL)

function(qemby_add_plugin target)
    add_library(${target} SHARED ${ARGN})

    set(_plugin_dir "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
    get_property(_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
    if(_multi_config)
        string(APPEND _plugin_dir "/$<CONFIG>")
    endif()
    if(APPLE)
        # Each plugin is loaded directly from the app bundle's PlugIns directory.
        set_target_properties(${target} PROPERTIES
            BUILD_WITH_INSTALL_NAME_DIR ON
            INSTALL_NAME_DIR "@loader_path")
        string(APPEND _plugin_dir "/qEmbyApp.app/Contents/PlugIns/qemby")
    else()
        string(APPEND _plugin_dir "/plugins/qemby")
    endif()

    set_target_properties(${target} PROPERTIES
        PREFIX ""
        C_VISIBILITY_PRESET hidden
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN YES
        RUNTIME_OUTPUT_DIRECTORY "${_plugin_dir}"
        LIBRARY_OUTPUT_DIRECTORY "${_plugin_dir}"
    )
    set_property(GLOBAL APPEND PROPERTY QEMBY_PLUGIN_TARGETS "${target}")
endfunction()

# Keep a single editable translation catalog. Embed just the plugin's contexts
# so a newer plugin can supply strings that an older host does not yet know.
function(qemby_add_plugin_translations target)
    set(contexts ${ARGN})
    set(directory "${CMAKE_CURRENT_BINARY_DIR}/translations/${target}")
    file(MAKE_DIRECTORY "${directory}")
    set(qm_files)
    foreach(locale IN ITEMS zh_CN fr_FR)
        set(catalog "${PROJECT_SOURCE_DIR}/src/qEmbyApp/resources/i18n/qEmby_${locale}.ts")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${catalog}")
        file(READ "${catalog}" xml)
        set(content "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<TS version=\"2.1\" language=\"${locale}\">\n")
        foreach(context IN LISTS contexts)
            string(FIND "${xml}" "<name>${context}</name>" position)
            if(position LESS 0)
                continue()
            endif()
            string(SUBSTRING "${xml}" 0 ${position} prefix)
            string(FIND "${prefix}" "<context>" start REVERSE)
            string(SUBSTRING "${xml}" ${start} -1 tail)
            string(FIND "${tail}" "</context>" end)
            math(EXPR length "${end} + 10")
            string(SUBSTRING "${tail}" 0 ${length} block)
            string(APPEND content "${block}\n")
        endforeach()
        set(ts "${directory}/${locale}.ts")
        set(qm "${directory}/${locale}.qm")
        file(GENERATE OUTPUT "${ts}" CONTENT "${content}</TS>\n")
        add_custom_command(OUTPUT "${qm}" COMMAND Qt6::lrelease "${ts}" -qm "${qm}" DEPENDS "${ts}" VERBATIM)
        list(APPEND qm_files "${qm}")
    endforeach()
    qt_add_resources(${target} ai_subtitle_translations PREFIX "/plugins/ai-subtitles/i18n"
        BASE "${directory}" FILES ${qm_files})
endfunction()
