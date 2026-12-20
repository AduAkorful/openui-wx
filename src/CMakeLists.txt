# OpenUIWX::Core: the dependency-free UTF-8 stream boundary.
add_library(openuiwx_core STATIC core/utf8_stream.cpp)
add_library(OpenUIWX::Core ALIAS openuiwx_core)
set_target_properties(openuiwx_core PROPERTIES EXPORT_NAME Core POSITION_INDEPENDENT_CODE ON)
target_compile_features(openuiwx_core PUBLIC cxx_std_20)
openuiwx_enable_warnings(openuiwx_core)
target_include_directories(openuiwx_core PUBLIC
    "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
install(TARGETS openuiwx_core EXPORT OpenUIWXTargets)
install(FILES "${PROJECT_SOURCE_DIR}/include/openui/wx/utf8_stream.hpp"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/openui/wx")

if(NOT OPENUIWX_BUILD_RENDERER)
    return()
endif()

# OpenUIWX::Renderer: the shared wxWidgets renderer with the Rust runtime linked in privately.
include(GenerateExportHeader)
find_package(Threads REQUIRED)

add_library(openuiwx_renderer SHARED
    renderer/renderer_panel.cpp
    renderer/panel_session.cpp
    renderer/panel_widgets.cpp
    renderer/panel_update.cpp
    renderer/panel_refresh.cpp
    renderer/panel_events.cpp
    renderer/panel_accessibility.cpp
    renderer/charts/chart_canvas.cpp
    renderer/charts/chart_control.cpp
    renderer/charts/chart_tooltip.cpp
    renderer/controls/calm_controls.cpp
    renderer/controls/card_controls.cpp
    renderer/controls/choice_items.cpp
    renderer/controls/code_view.cpp
    renderer/controls/data_table.cpp
    renderer/controls/date_range_control.cpp
    renderer/controls/gallery_preview.cpp
    renderer/controls/table_grid.cpp
    renderer/controls/text_lines.cpp
    renderer/controls/surface.cpp
    renderer/controls/toggle_controls.cpp
    renderer/controls/editable_table_control.cpp
    renderer/controls/list_controls.cpp
    renderer/controls/markdown_control.cpp
    renderer/controls/media_controls.cpp
    renderer/controls/modal_control.cpp
    renderer/controls/month_calendar.cpp
    renderer/controls/range_slider.cpp
    renderer/layout/flex_layout.cpp
    renderer/theme/calm_theme.cpp
    renderer/theme/elevation.cpp
    renderer/theme/lucide.cpp
    renderer/theme/svg_path.cpp
    renderer/theme/typography.cpp
    renderer/theme/vector_icons.cpp
    renderer/markdown/highlight.cpp
    renderer/markdown/markdown_layout.cpp
    renderer/markdown/markdown.cpp)
add_library(OpenUIWX::Renderer ALIAS openuiwx_renderer)
add_dependencies(openuiwx_renderer openuiwx_runtime_build)
set_target_properties(openuiwx_renderer PROPERTIES
    EXPORT_NAME Renderer CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON
    VERSION ${PROJECT_VERSION} SOVERSION ${PROJECT_VERSION_MAJOR})
generate_export_header(openuiwx_renderer
    EXPORT_FILE_NAME "${PROJECT_BINARY_DIR}/include/openui/wx/renderer_export.hpp")
target_compile_features(openuiwx_renderer PUBLIC cxx_std_20)
openuiwx_enable_warnings(openuiwx_renderer)
target_include_directories(openuiwx_renderer
    PUBLIC
        "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>"
        "$<BUILD_INTERFACE:${PROJECT_BINARY_DIR}/include>"
        "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/renderer")
target_link_libraries(openuiwx_renderer
    PUBLIC wxWidgets::wxWidgets
    PRIVATE OpenUIWX::Core "${OPENUIWX_RUNTIME_ARCHIVE}" Threads::Threads ${CMAKE_DL_LIBS})
if(MSVC)
    # System imports reported by rustc --print=native-static-libs for the MSVC archive.
    target_link_libraries(openuiwx_renderer PRIVATE kernel32 ntdll userenv ws2_32 dbghelp)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(openuiwx_renderer PRIVATE "LINKER:--exclude-libs,ALL" "LINKER:--no-undefined")
endif()

install(TARGETS openuiwx_renderer EXPORT OpenUIWXTargets)
install(FILES "${PROJECT_SOURCE_DIR}/include/openui/wx/renderer_panel.hpp"
    "${PROJECT_BINARY_DIR}/include/openui/wx/renderer_export.hpp"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/openui/wx")
install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" "${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md" "${PROJECT_SOURCE_DIR}/schemas/LICENSE-openui"
    runtime/LICENSE-openui-lang runtime/LICENSE-openui-port renderer/theme/LICENSE-lucide
    DESTINATION "${CMAKE_INSTALL_DATADIR}/OpenUIWX/licenses")
