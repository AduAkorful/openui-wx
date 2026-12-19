cmake_minimum_required(VERSION 3.27)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(OpenUIWXWorkbench LANGUAGES CXX)
    find_package(OpenUIWX 0.1 CONFIG REQUIRED)
    include(CTest)
endif()

set(quarterly_report "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/quarterly-report.openui")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${quarterly_report}")
file(READ "${quarterly_report}" QUARTERLY_REPORT)
configure_file(src/report_fixture.hpp.in report_fixture.hpp @ONLY)

add_executable(openuiwx_workbench WIN32 MACOSX_BUNDLE
    src/app.cpp
    src/inspectors.cpp
    src/replay.cpp
    src/source_trace.cpp
    src/trace_files.cpp
    src/trace_page.cpp
    src/trace_report.cpp
    src/trace_verification.cpp
    src/ui_text.cpp
    src/workbench_frame.cpp)
if(MSVC)
    target_compile_options(openuiwx_workbench PRIVATE /utf-8)
endif()
target_include_directories(openuiwx_workbench PRIVATE src "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(openuiwx_workbench PRIVATE OpenUIWX::Renderer OpenUIWX::Core)
if(COMMAND openuiwx_enable_warnings)
    openuiwx_enable_warnings(openuiwx_workbench)
endif()

if(OPENUIWX_PACKAGE_LINUX)
    file(RELATIVE_PATH workbench_libdir "${CMAKE_INSTALL_FULL_BINDIR}" "${CMAKE_INSTALL_FULL_LIBDIR}")
    set_target_properties(openuiwx_workbench PROPERTIES INSTALL_RPATH "$ORIGIN/${workbench_libdir}")
    install(TARGETS openuiwx_workbench RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
endif()

set(OPENUIWX_WORKBENCH_OPENAI AUTO CACHE STRING
    "Build the Workbench live client for OpenAI, OpenRouter and local OpenAI-compatible servers (AUTO, ON or OFF)")
set_property(CACHE OPENUIWX_WORKBENCH_OPENAI PROPERTY STRINGS AUTO ON OFF)
set(workbench_live OFF)
if(OPENUIWX_WORKBENCH_OPENAI STREQUAL "AUTO")
    # The relocatable Linux archive stays offline; other builds get live generation when its
    # libraries are present, and it is enabled at run time only when a provider is configured.
    if(NOT OPENUIWX_PACKAGE_LINUX)
        find_package(CURL 7.85 QUIET)
        find_package(json-c CONFIG QUIET)
        if(CURL_FOUND AND json-c_FOUND)
            set(workbench_live ON)
        else()
            message(STATUS "Workbench live generation disabled: install libcurl 7.85+ and json-c development files to enable it")
        endif()
    endif()
elseif(OPENUIWX_WORKBENCH_OPENAI)
    find_package(CURL 7.85 REQUIRED)
    find_package(json-c CONFIG REQUIRED)
    set(workbench_live ON)
endif()
if(workbench_live)
    message(STATUS "Workbench live generation enabled")
    find_package(Threads REQUIRED)
    set(system_prompt "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/upstream-system-prompt.txt")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${system_prompt}")
    file(READ "${system_prompt}" system_prompt_hex HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "'\\\\x\\1'," SYSTEM_PROMPT_BYTES "${system_prompt_hex}")
    configure_file(src/system_prompt.hpp.in system_prompt.hpp @ONLY)
    target_sources(openuiwx_workbench PRIVATE src/live_generation.cpp src/providers.cpp src/responses_provider.cpp)
    target_compile_definitions(openuiwx_workbench PRIVATE OPENUIWX_WORKBENCH_RESPONSES)
    target_link_libraries(openuiwx_workbench PRIVATE CURL::libcurl json-c::json-c Threads::Threads)
endif()

if(BUILD_TESTING)
    target_sources(openuiwx_workbench PRIVATE tests/verify.cpp)
    target_compile_definitions(openuiwx_workbench PRIVATE OPENUIWX_WORKBENCH_VERIFY)
    add_test(NAME native.workbench COMMAND openuiwx_workbench --verify)
    add_test(NAME native.workbench_local COMMAND openuiwx_workbench --verify-local)
    add_test(NAME native.workbench_trace COMMAND openuiwx_workbench --verify-trace)
    set_tests_properties(native.workbench native.workbench_local native.workbench_trace PROPERTIES TIMEOUT 25 LABELS native)
    add_test(NAME native.workbench_trace_file
        COMMAND "${CMAKE_COMMAND}" "-DWORKBENCH=$<TARGET_FILE:openuiwx_workbench>"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/verify_trace_file.cmake")
    set_tests_properties(native.workbench_trace_file PROPERTIES TIMEOUT 50 LABELS native)
    if(workbench_live)
        set_tests_properties(native.workbench native.workbench_local native.workbench_trace native.workbench_trace_file
            PROPERTIES ENVIRONMENT "OPENAI_API_KEY=;OPENROUTER_API_KEY=;OPENUIWX_LOCAL_MODEL=")
        find_package(Python3 REQUIRED COMPONENTS Interpreter)
        add_test(NAME native.workbench_live_transport
            COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_openai.py" $<TARGET_FILE:openuiwx_workbench>)
        set_tests_properties(native.workbench_live_transport PROPERTIES TIMEOUT 30 LABELS native)
    endif()
endif()
