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
    add_test(NAME installed_sdk.wxpython_abi_guard
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verify_abi.py"
            "$<TARGET_FILE_DIR:_openui_wx>")
    set_tests_properties(installed_sdk.wxpython_abi_guard PROPERTIES TIMEOUT 10)
endif()
