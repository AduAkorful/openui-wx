if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR CMAKE_CROSSCOMPILING OR
   NOT OPENUIWX_BUILD_RENDERER OR NOT OPENUIWX_BUILD_WORKBENCH OR
   (OPENUIWX_WORKBENCH_OPENAI AND NOT OPENUIWX_WORKBENCH_OPENAI STREQUAL "AUTO"))
    message(FATAL_ERROR "The Linux archive requires a native Linux SDK and an offline Workbench.")
endif()

foreach(directory IN ITEMS BINDIR DATADIR INCLUDEDIR LIBDIR)
    if(IS_ABSOLUTE "${CMAKE_INSTALL_${directory}}")
        message(FATAL_ERROR "CMAKE_INSTALL_${directory} must be relative for a relocatable archive.")
    endif()
endforeach()

find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_program(OPENUIWX_RUSTC rustc REQUIRED)
find_file(OPENUIWX_WX_COPYRIGHT copyright
    PATHS /usr/share/doc/libwxgtk3.2-1t64 /usr/share/doc/libwxgtk3.2-1
    NO_DEFAULT_PATH REQUIRED)
find_file(OPENUIWX_WX_LGPL LGPL-2 PATHS /usr/share/common-licenses NO_DEFAULT_PATH REQUIRED)

set(notices_dir "${CMAKE_INSTALL_DATADIR}/OpenUIWX/licenses")
install(FILES "${OPENUIWX_WX_COPYRIGHT}"
    DESTINATION "${notices_dir}/wxWidgets" RENAME copyright)
install(FILES "${OPENUIWX_WX_LGPL}" DESTINATION "${notices_dir}/wxWidgets" RENAME LGPL-2)
configure_file("${CMAKE_CURRENT_LIST_DIR}/InstallPackageNotices.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/InstallPackageNotices.cmake" @ONLY)
install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/InstallPackageNotices.cmake")

install(FILES docs/packaging/linux-sdk.md DESTINATION . RENAME README.md)
install(FILES LICENSE DESTINATION .)
install(DIRECTORY examples/minimal examples/data-inspector
    DESTINATION "${CMAKE_INSTALL_DATADIR}/OpenUIWX/examples"
    FILES_MATCHING PATTERN "*.cpp" PATTERN "CMakeLists.txt")
install(FILES apps/workbench/fixtures/quarterly-report.openui apps/workbench/fixtures/source-v1.ouwxtrace
    DESTINATION "${CMAKE_INSTALL_DATADIR}/OpenUIWX/examples/workbench")

set(CPACK_GENERATOR TGZ)
set(CPACK_PACKAGE_NAME OpenUIWX)
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_FILE_NAME "OpenUIWX-${PROJECT_VERSION}-linux-${CMAKE_SYSTEM_PROCESSOR}")
set(CPACK_PACKAGE_CHECKSUM SHA256)
include(CPack)
