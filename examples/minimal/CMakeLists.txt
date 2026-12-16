cmake_minimum_required(VERSION 3.27)
project(OpenUIWXMinimalHost LANGUAGES CXX)

find_package(OpenUIWX 0.1 CONFIG REQUIRED)
find_package(Threads REQUIRED)
add_executable(openuiwx_minimal_host main.cpp)
target_link_libraries(openuiwx_minimal_host PRIVATE OpenUIWX::Renderer Threads::Threads)

include(CTest)
if(BUILD_TESTING)
    add_test(NAME installed_sdk.offline_stream COMMAND openuiwx_minimal_host --verify)
    set_tests_properties(installed_sdk.offline_stream PROPERTIES TIMEOUT 30 LABELS native)
endif()
