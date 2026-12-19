# Exercises every catalog component through the installed SDK, as an external host would.
cmake_minimum_required(VERSION 3.27)
project(OpenUIWXInstalledSdkTests LANGUAGES CXX)

find_package(OpenUIWX 0.1 CONFIG REQUIRED)

include(CTest)
add_executable(openuiwx_catalog_test WIN32 MACOSX_BUNDLE catalog_test.cpp)
target_link_libraries(openuiwx_catalog_test PRIVATE OpenUIWX::Renderer)
add_test(NAME installed_sdk.native_catalog COMMAND openuiwx_catalog_test)
set_tests_properties(installed_sdk.native_catalog PROPERTIES TIMEOUT 30 LABELS native)
