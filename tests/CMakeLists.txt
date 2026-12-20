# Unit and smoke tests for the in-tree build. Tests that consume the installed SDK
# live in tests/installed_sdk and are configured as a separate project.

function(openuiwx_unit_test name source)
    add_executable(openuiwx_${name}_test ${source} ${ARGN})
    target_compile_features(openuiwx_${name}_test PRIVATE cxx_std_20)
    openuiwx_enable_warnings(openuiwx_${name}_test)
    target_include_directories(openuiwx_${name}_test PRIVATE "${PROJECT_SOURCE_DIR}/src/renderer")
    add_test(NAME core.${name} COMMAND openuiwx_${name}_test)
endfunction()

add_executable(openuiwx_utf8_stream_test unit/utf8_stream_test.cpp)
target_link_libraries(openuiwx_utf8_stream_test PRIVATE OpenUIWX::Core)
openuiwx_enable_warnings(openuiwx_utf8_stream_test)
add_test(NAME core.utf8_stream COMMAND openuiwx_utf8_stream_test)

if(OPENUIWX_BUILD_RENDERER)
    foreach(layout IN ITEMS bar polar point)
        openuiwx_unit_test(${layout}_layout unit/${layout}_layout_test.cpp)
        target_link_libraries(openuiwx_${layout}_layout_test PRIVATE wxWidgets::wxWidgets)
    endforeach()
    foreach(chart IN ITEMS axis_scale chart_hover)
        openuiwx_unit_test(${chart} unit/${chart}_test.cpp)
        target_link_libraries(openuiwx_${chart}_test PRIVATE wxWidgets::wxWidgets)
    endforeach()
    openuiwx_unit_test(slider_marks unit/slider_marks_test.cpp)
    openuiwx_unit_test(easing unit/easing_test.cpp)
    openuiwx_unit_test(lucide unit/lucide_test.cpp "${PROJECT_SOURCE_DIR}/src/renderer/theme/lucide.cpp"
                       "${PROJECT_SOURCE_DIR}/src/renderer/theme/svg_path.cpp")
    openuiwx_unit_test(markdown unit/markdown_test.cpp "${PROJECT_SOURCE_DIR}/src/renderer/markdown/markdown.cpp")
    openuiwx_unit_test(highlight unit/highlight_test.cpp "${PROJECT_SOURCE_DIR}/src/renderer/markdown/highlight.cpp")
    openuiwx_unit_test(markdown_layout unit/markdown_layout_test.cpp "${PROJECT_SOURCE_DIR}/src/renderer/markdown/markdown.cpp"
                       "${PROJECT_SOURCE_DIR}/src/renderer/markdown/markdown_layout.cpp")
    add_test(NAME runtime.adapter COMMAND "${OPENUIWX_CARGO}" test ${OPENUIWX_CARGO_ARGS})
endif()

if(OPENUIWX_NATIVE_SMOKE)
    add_executable(openuiwx_native_smoke WIN32 MACOSX_BUNDLE smoke/smoke.cpp)
    target_link_libraries(openuiwx_native_smoke PRIVATE wxWidgets::wxWidgets)
    target_compile_features(openuiwx_native_smoke PRIVATE cxx_std_20)
    openuiwx_enable_warnings(openuiwx_native_smoke)
    add_test(NAME native.wxwidgets_smoke COMMAND openuiwx_native_smoke)
    set_tests_properties(native.wxwidgets_smoke PROPERTIES TIMEOUT 15 LABELS native)
endif()
