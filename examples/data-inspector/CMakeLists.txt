cmake_minimum_required(VERSION 3.27)
project(OpenUIWXDataInspector LANGUAGES CXX)

find_package(OpenUIWX 0.1 CONFIG REQUIRED)
include(CTest)
add_executable(openuiwx_data_inspector WIN32 MACOSX_BUNDLE main.cpp)
target_link_libraries(openuiwx_data_inspector PRIVATE OpenUIWX::Renderer)

if(BUILD_TESTING)
    add_test(NAME installed_sdk.data_inspector COMMAND openuiwx_data_inspector --verify)
    set_tests_properties(installed_sdk.data_inspector PROPERTIES TIMEOUT 20 LABELS native)
endif()
