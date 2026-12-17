cmake_minimum_required(VERSION 3.27)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(OpenUIWXWorkbench LANGUAGES CXX)
    find_package(OpenUIWX 0.1 CONFIG REQUIRED)
    include(CTest)
endif()

add_executable(openuiwx_workbench WIN32 MACOSX_BUNDLE main.cpp)
target_link_libraries(openuiwx_workbench PRIVATE OpenUIWX::Renderer)

if(BUILD_TESTING)
    target_sources(openuiwx_workbench PRIVATE verify.cpp)
    target_compile_definitions(openuiwx_workbench PRIVATE OPENUIWX_WORKBENCH_VERIFY)
    add_test(NAME native.workbench COMMAND openuiwx_workbench --verify)
    set_tests_properties(native.workbench PROPERTIES TIMEOUT 25 LABELS native)
endif()
