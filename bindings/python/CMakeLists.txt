cmake_minimum_required(VERSION 3.27)
project(OpenUIWXPython LANGUAGES CXX)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "The wxPython embedding proof currently targets Linux wxGTK.")
endif()

find_package(OpenUIWX 0.1 CONFIG REQUIRED)
find_package(Python3 3.12 REQUIRED COMPONENTS Interpreter Development.Module)
execute_process(
    COMMAND "${Python3_EXECUTABLE}" -c
        "import pathlib, wx; print(pathlib.Path(wx.__file__).parent / 'include')"
    RESULT_VARIABLE wxpython_result OUTPUT_VARIABLE wxpython_include OUTPUT_STRIP_TRAILING_WHITESPACE)
if(NOT wxpython_result STREQUAL "0" OR NOT EXISTS "${wxpython_include}/wxPython/wxpy_api.h")
    message(FATAL_ERROR "Install wxPython and its Phoenix extension headers for the selected Python interpreter.")
endif()

Python3_add_library(_openui_wx MODULE WITH_SOABI bridge.cpp)
target_include_directories(_openui_wx SYSTEM PRIVATE "${wxpython_include}")
target_link_libraries(_openui_wx PRIVATE OpenUIWX::Renderer ${CMAKE_DL_LIBS})
set_target_properties(_openui_wx PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
configure_file(openui_wx.py openui_wx.py COPYONLY)

if(SKBUILD)
    if(NOT OpenUIWX_VERSION VERSION_EQUAL SKBUILD_PROJECT_VERSION)
        message(FATAL_ERROR "The SDK and Python package must have the same release version.")
    endif()
    set(OPENUIWX_WHEEL_NOTICES "" CACHE PATH "Complete licenses directory from the packaged Linux SDK")
    if(NOT EXISTS "${OPENUIWX_WHEEL_NOTICES}/rust-dependencies.json" OR
       NOT EXISTS "${OPENUIWX_WHEEL_NOTICES}/rust/COPYRIGHT-library.html" OR
       NOT EXISTS "${OPENUIWX_WHEEL_NOTICES}/wxWidgets/copyright")
        message(FATAL_ERROR "Set OPENUIWX_WHEEL_NOTICES to the licenses directory from the packaged Linux SDK.")
    endif()

    set_target_properties(_openui_wx PROPERTIES INSTALL_RPATH "$ORIGIN/openui_wx.libs")
    install(TARGETS _openui_wx LIBRARY DESTINATION .)
    install(FILES openui_wx.py DESTINATION .)
    # Install the actual shared library under its SONAME, with no dependency on
    # symlinks or the original SDK prefix after wheel installation.
    install(FILES "$<TARGET_FILE:OpenUIWX::Renderer>" DESTINATION openui_wx.libs
        RENAME "$<TARGET_SONAME_FILE_NAME:OpenUIWX::Renderer>")
    install(DIRECTORY "${OPENUIWX_WHEEL_NOTICES}/" DESTINATION openui_wx.libs/licenses)

    set(examples "${CMAKE_CURRENT_SOURCE_DIR}/../../examples/wxpython")
    install(FILES
        "${examples}/__init__.py" "${examples}/report.py"
        "${examples}/stations.py" "${examples}/stations.csv" "${examples}/station-report.openui"
        "${examples}/notes.py" "${examples}/verify_queries.py" "${examples}/verify_mutations.py" "${examples}/verify_media.py"
        verify_abi.py "${examples}/../../apps/workbench/fixtures/quarterly-report.openui"
        DESTINATION openui_wx_examples)
endif()


include(CTest)
if(BUILD_TESTING)
    add_test(NAME installed_sdk.wxpython_embedding
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../../examples/wxpython/report.py"
            --verify --binding-dir "$<TARGET_FILE_DIR:_openui_wx>")
    set_tests_properties(installed_sdk.wxpython_embedding PROPERTIES TIMEOUT 25 LABELS native)
    add_test(NAME installed_sdk.wxpython_queries
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/../../examples/wxpython/verify_queries.py"
            "$<TARGET_FILE_DIR:_openui_wx>")
    add_test(NAME installed_sdk.wxpython_queries_destroy_event
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/../../examples/wxpython/verify_queries.py"
            "$<TARGET_FILE_DIR:_openui_wx>" --consume-destroy)
    set_tests_properties(installed_sdk.wxpython_queries installed_sdk.wxpython_queries_destroy_event
        PROPERTIES TIMEOUT 25 LABELS native)
    add_test(NAME installed_sdk.wxpython_mutations
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/../../examples/wxpython/verify_mutations.py"
            "$<TARGET_FILE_DIR:_openui_wx>")
    set_tests_properties(installed_sdk.wxpython_mutations PROPERTIES TIMEOUT 25 LABELS native)
    add_test(NAME installed_sdk.wxpython_media
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/../../examples/wxpython/verify_media.py"
            "$<TARGET_FILE_DIR:_openui_wx>")
    set_tests_properties(installed_sdk.wxpython_media PROPERTIES TIMEOUT 25 LABELS native)
    add_test(NAME installed_sdk.wxpython_abi_guard
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verify_abi.py"
            "$<TARGET_FILE_DIR:_openui_wx>")
    set_tests_properties(installed_sdk.wxpython_abi_guard PROPERTIES TIMEOUT 10)
endif()
