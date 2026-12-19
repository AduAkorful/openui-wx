cmake_minimum_required(VERSION 3.27)
project(OpenUIWX VERSION 0.1.0 DESCRIPTION "Native wxWidgets renderer for streamed OpenUI Lang" LANGUAGES CXX)

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")
include(CTest)
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(CompilerWarnings)

option(OPENUIWX_BUILD_RENDERER "Build the native renderer and Rust runtime adapter" ON)
option(OPENUIWX_BUILD_WORKBENCH "Build the native developer Workbench" ON)
option(OPENUIWX_NATIVE_SMOKE "Build the wxWidgets display smoke test" ON)
option(OPENUIWX_PACKAGE_LINUX "Enable the Linux SDK and offline Workbench archive" OFF)
option(OPENUIWX_CARGO_OFFLINE "Build the locked Rust runtime without contacting the registry" OFF)

# Co-locate the in-tree Workbench and renderer DLL for Windows launches.
if(WIN32 AND NOT DEFINED CMAKE_RUNTIME_OUTPUT_DIRECTORY)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin")
endif()

if(OPENUIWX_BUILD_RENDERER)
    find_package(wxWidgets 3.2 REQUIRED COMPONENTS core base adv richtext)
    include(RustRuntime)
elseif(BUILD_TESTING AND OPENUIWX_NATIVE_SMOKE)
    find_package(wxWidgets 3.2 REQUIRED COMPONENTS core base)
endif()

add_subdirectory(src)

if(OPENUIWX_BUILD_RENDERER AND OPENUIWX_BUILD_WORKBENCH)
    add_subdirectory(apps/workbench)
endif()

set(package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/OpenUIWX")
configure_package_config_file(cmake/OpenUIWXConfig.cmake.in
    "${PROJECT_BINARY_DIR}/OpenUIWXConfig.cmake" INSTALL_DESTINATION "${package_dir}")
write_basic_package_version_file("${PROJECT_BINARY_DIR}/OpenUIWXConfigVersion.cmake"
    VERSION ${PROJECT_VERSION} COMPATIBILITY SameMajorVersion)
install(EXPORT OpenUIWXTargets NAMESPACE OpenUIWX:: DESTINATION "${package_dir}")
install(FILES "${PROJECT_BINARY_DIR}/OpenUIWXConfig.cmake"
    "${PROJECT_BINARY_DIR}/OpenUIWXConfigVersion.cmake" DESTINATION "${package_dir}")

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()

if(OPENUIWX_PACKAGE_LINUX)
    include(LinuxPackage)
endif()
