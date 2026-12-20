cmake_minimum_required(VERSION 3.27)
project(OpenUIWXScreenshots LANGUAGES CXX)

find_package(OpenUIWX 0.1 CONFIG REQUIRED)

add_executable(openuiwx_capture capture.cpp)
target_compile_features(openuiwx_capture PRIVATE cxx_std_20)
target_link_libraries(openuiwx_capture PRIVATE OpenUIWX::Renderer)
