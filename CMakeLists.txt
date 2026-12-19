cmake_minimum_required(VERSION 3.27)
project(OpenUIWX VERSION 0.1.0 LANGUAGES CXX)

include(CTest)
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
option(OPENUIWX_BUILD_WORKBENCH "Build the native developer Workbench" ON)
option(OPENUIWX_BUILD_RENDERER "Build the native renderer and Rust runtime adapter" ON)
option(OPENUIWX_NATIVE_SMOKE "Build the wxWidgets display smoke test" ON)
option(OPENUIWX_PACKAGE_LINUX "Enable the Linux SDK and offline Workbench archive" OFF)
option(OPENUIWX_CARGO_OFFLINE "Build the locked Rust runtime without contacting the registry" OFF)

# Co-locate the in-tree Workbench and renderer DLL for Windows launches.
if(WIN32 AND NOT DEFINED CMAKE_RUNTIME_OUTPUT_DIRECTORY)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/bin")
endif()

add_library(openuiwx_core STATIC src/core/utf8_stream.cpp)
add_library(OpenUIWX::Core ALIAS openuiwx_core)
set_target_properties(openuiwx_core PROPERTIES EXPORT_NAME Core POSITION_INDEPENDENT_CODE ON)
target_compile_features(openuiwx_core PUBLIC cxx_std_20)
target_include_directories(openuiwx_core PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
install(TARGETS openuiwx_core EXPORT OpenUIWXTargets)
install(FILES include/openui/wx/utf8_stream.hpp DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/openui/wx")

if(OPENUIWX_BUILD_RENDERER)
    find_package(wxWidgets 3.2 REQUIRED COMPONENTS core base adv richtext)
elseif(BUILD_TESTING AND OPENUIWX_NATIVE_SMOKE)
    find_package(wxWidgets 3.2 REQUIRED COMPONENTS core base)
endif()

if(OPENUIWX_BUILD_RENDERER)
    include(GenerateExportHeader)
    find_package(Threads REQUIRED)
    find_program(OPENUIWX_CARGO cargo REQUIRED)
    file(GLOB runtime_vendor_sources CONFIGURE_DEPENDS src/runtime/vendor/openui-lang/src/*.rs)
    set(cargo_target "${CMAKE_CURRENT_BINARY_DIR}/cargo-target")
    set(runtime_archive "${cargo_target}/debug/${CMAKE_STATIC_LIBRARY_PREFIX}openuiwx_runtime${CMAKE_STATIC_LIBRARY_SUFFIX}")
    if(OPENUIWX_CARGO_OFFLINE)
        set(cargo_offline --offline)
    endif()
    add_custom_command(OUTPUT "${runtime_archive}"
        COMMAND "${OPENUIWX_CARGO}" build --locked ${cargo_offline}
                --manifest-path "${CMAKE_CURRENT_SOURCE_DIR}/src/runtime/Cargo.toml"
                --target-dir "${cargo_target}"
        DEPENDS src/runtime/Cargo.toml src/runtime/Cargo.lock src/runtime/src/lib.rs
                src/runtime/src/tools.rs src/runtime/src/catalog.rs src/runtime/src/native.rs src/runtime/vendor/openui-lang/Cargo.toml
                ${runtime_vendor_sources} schemas/standard.json
        COMMENT "Building the pinned OpenUI Lang runtime adapter"
        VERBATIM)
    add_custom_target(openuiwx_runtime_build DEPENDS "${runtime_archive}")

    add_library(openuiwx_renderer SHARED src/render/renderer_panel.cpp src/render/catalog_controls.cpp
        src/render/markdown.cpp src/render/markdown_control.cpp src/render/media_controls.cpp src/render/list_controls.cpp src/render/card_controls.cpp
        src/render/modal_control.cpp src/render/editable_table_control.cpp src/render/flex_layout.cpp)
    add_library(OpenUIWX::Renderer ALIAS openuiwx_renderer)
    add_dependencies(openuiwx_renderer openuiwx_runtime_build)
    set_target_properties(openuiwx_renderer PROPERTIES
        EXPORT_NAME Renderer CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON
        VERSION ${PROJECT_VERSION} SOVERSION ${PROJECT_VERSION_MAJOR})
    generate_export_header(openuiwx_renderer
        EXPORT_FILE_NAME "${CMAKE_CURRENT_BINARY_DIR}/include/openui/wx/renderer_export.hpp")
    target_compile_features(openuiwx_renderer PUBLIC cxx_std_20)
    target_include_directories(openuiwx_renderer PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>"
        "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
    target_link_libraries(openuiwx_renderer PUBLIC wxWidgets::wxWidgets
        PRIVATE OpenUIWX::Core "${runtime_archive}" Threads::Threads ${CMAKE_DL_LIBS})
    if(MSVC)
        # System imports reported by rustc --print=native-static-libs for the MSVC archive.
        target_link_libraries(openuiwx_renderer PRIVATE kernel32 ntdll userenv ws2_32 dbghelp)
    endif()
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_link_options(openuiwx_renderer PRIVATE "LINKER:--exclude-libs,ALL" "LINKER:--no-undefined")
    endif()
    install(TARGETS openuiwx_renderer EXPORT OpenUIWXTargets)
    install(FILES include/openui/wx/renderer_panel.hpp
        "${CMAKE_CURRENT_BINARY_DIR}/include/openui/wx/renderer_export.hpp"
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/openui/wx")
    install(FILES THIRD_PARTY_NOTICES.md schemas/LICENSE-openui src/runtime/LICENSE-openui-lang
        src/runtime/LICENSE-openui-port DESTINATION "${CMAKE_INSTALL_DATADIR}/OpenUIWX/licenses")
endif()

if(OPENUIWX_BUILD_RENDERER AND OPENUIWX_BUILD_WORKBENCH)
    add_subdirectory(apps/workbench)
endif()

set(package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/OpenUIWX")
configure_package_config_file(cmake/OpenUIWXConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/OpenUIWXConfig.cmake" INSTALL_DESTINATION "${package_dir}")
write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/OpenUIWXConfigVersion.cmake"
    VERSION ${PROJECT_VERSION} COMPATIBILITY SameMajorVersion)
install(EXPORT OpenUIWXTargets NAMESPACE OpenUIWX:: DESTINATION "${package_dir}")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/OpenUIWXConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/OpenUIWXConfigVersion.cmake" DESTINATION "${package_dir}")

if(BUILD_TESTING)
    add_executable(openuiwx_utf8_stream_test tests/core/utf8_stream_test.cpp)
    target_link_libraries(openuiwx_utf8_stream_test PRIVATE OpenUIWX::Core)
    add_test(NAME core.utf8_stream COMMAND openuiwx_utf8_stream_test)

    if(OPENUIWX_BUILD_RENDERER)
        add_executable(openuiwx_bar_layout_test tests/core/bar_layout_test.cpp)
        target_include_directories(openuiwx_bar_layout_test PRIVATE src/render)
        target_compile_features(openuiwx_bar_layout_test PRIVATE cxx_std_20)
        target_link_libraries(openuiwx_bar_layout_test PRIVATE wxWidgets::wxWidgets)
        add_test(NAME core.bar_layout COMMAND openuiwx_bar_layout_test)
        add_executable(openuiwx_polar_layout_test tests/core/polar_layout_test.cpp)
        target_include_directories(openuiwx_polar_layout_test PRIVATE src/render)
        target_compile_features(openuiwx_polar_layout_test PRIVATE cxx_std_20)
        target_link_libraries(openuiwx_polar_layout_test PRIVATE wxWidgets::wxWidgets)
        add_test(NAME core.polar_layout COMMAND openuiwx_polar_layout_test)
        add_executable(openuiwx_point_layout_test tests/core/point_layout_test.cpp)
        target_include_directories(openuiwx_point_layout_test PRIVATE src/render)
        target_compile_features(openuiwx_point_layout_test PRIVATE cxx_std_20)
        target_link_libraries(openuiwx_point_layout_test PRIVATE wxWidgets::wxWidgets)
        add_test(NAME core.point_layout COMMAND openuiwx_point_layout_test)
        add_executable(openuiwx_markdown_test tests/core/markdown_test.cpp src/render/markdown.cpp)
        target_include_directories(openuiwx_markdown_test PRIVATE src/render)
        target_compile_features(openuiwx_markdown_test PRIVATE cxx_std_20)
        add_test(NAME core.markdown COMMAND openuiwx_markdown_test)
        add_test(NAME runtime.adapter COMMAND "${OPENUIWX_CARGO}" test --locked ${cargo_offline}
            --manifest-path "${CMAKE_CURRENT_SOURCE_DIR}/src/runtime/Cargo.toml"
            --target-dir "${cargo_target}")
    endif()

    if(OPENUIWX_NATIVE_SMOKE)
        add_executable(openuiwx_native_smoke WIN32 MACOSX_BUNDLE tests/native/smoke.cpp)
        target_link_libraries(openuiwx_native_smoke PRIVATE wxWidgets::wxWidgets)
        target_compile_features(openuiwx_native_smoke PRIVATE cxx_std_20)
        add_test(NAME native.wxwidgets_smoke COMMAND openuiwx_native_smoke)
        set_tests_properties(native.wxwidgets_smoke PROPERTIES TIMEOUT 15 LABELS native)
    endif()
endif()

if(OPENUIWX_PACKAGE_LINUX)
    include(cmake/LinuxPackage.cmake)
endif()
