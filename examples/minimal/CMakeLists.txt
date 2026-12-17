cmake_minimum_required(VERSION 3.27)
project(OpenUIWXMinimalHost LANGUAGES CXX)

find_package(OpenUIWX 0.1 CONFIG REQUIRED)
find_package(Threads REQUIRED)
if(MSVC)
    add_compile_options(/utf-8)
endif()

add_executable(openuiwx_minimal_host WIN32 MACOSX_BUNDLE main.cpp)
target_link_libraries(openuiwx_minimal_host PRIVATE OpenUIWX::Renderer Threads::Threads)

include(CTest)
if(BUILD_TESTING)
    add_test(NAME installed_sdk.offline_stream COMMAND openuiwx_minimal_host --verify)
    set_tests_properties(installed_sdk.offline_stream PROPERTIES TIMEOUT 30 LABELS native)
endif()

if(BUILD_TESTING)
    add_executable(openuiwx_catalog_test WIN32 MACOSX_BUNDLE catalog_test.cpp)
    target_link_libraries(openuiwx_catalog_test PRIVATE OpenUIWX::Renderer)
    add_test(NAME installed_sdk.native_catalog COMMAND openuiwx_catalog_test)
    set_tests_properties(installed_sdk.native_catalog PROPERTIES TIMEOUT 30 LABELS native)
endif()
