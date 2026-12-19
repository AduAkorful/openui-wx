cmake_minimum_required(VERSION 3.27)

get_filename_component(project_source "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
if(NOT DEFINED OPENUIWX_VERIFY_OUTPUT)
    set(OPENUIWX_VERIFY_OUTPUT "${project_source}/build/desktop-verification")
endif()
get_filename_component(output "${OPENUIWX_VERIFY_OUTPUT}" ABSOLUTE)
string(TIMESTAMP timestamp "%Y%m%d-%H%M%S" UTC)
string(RANDOM LENGTH 8 suffix)
set(run_dir "${output}/${timestamp}-${suffix}")
set(sdk_build "${run_dir}/sdk-build")
set(sdk_prefix "${run_dir}/sdk")
set(installed_package "-DOpenUIWX_DIR=${sdk_prefix}/lib/cmake/OpenUIWX")

cmake_host_system_information(RESULT host_arch QUERY OS_PLATFORM)
message(STATUS "Desktop verification on ${CMAKE_HOST_SYSTEM_NAME} ${host_arch}")
message(STATUS "Build directories and test logs will be under ${run_dir}")

unset(ENV{OPENAI_API_KEY})
unset(ENV{OPENROUTER_API_KEY})
option(OPENUIWX_VERIFY_CARGO_OFFLINE "Use an existing Cargo dependency cache" OFF)
set(configure_args ${OPENUIWX_VERIFY_CONFIGURE_ARGS} -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release)

function(run)
    execute_process(COMMAND ${ARGV} COMMAND_ERROR_IS_FATAL ANY)
endfunction()

function(build_and_test name source)
    set(binary "${run_dir}/${name}")
    run("${CMAKE_COMMAND}" -S "${source}" -B "${binary}" ${configure_args} ${ARGN})
    run("${CMAKE_COMMAND}" --build "${binary}" --config Release)
    run("${CMAKE_CTEST_COMMAND}" --test-dir "${binary}" -C Release --output-on-failure --no-tests=error)
endfunction()

run("${CMAKE_COMMAND}" -S "${project_source}" -B "${sdk_build}" ${configure_args}
    "-DCMAKE_INSTALL_PREFIX=${sdk_prefix}" -DCMAKE_INSTALL_LIBDIR=lib
    -DOPENUIWX_BUILD_WORKBENCH=ON -DOPENUIWX_BUILD_RENDERER=ON
    -DOPENUIWX_NATIVE_SMOKE=ON -DOPENUIWX_WORKBENCH_OPENAI=OFF
    "-DOPENUIWX_CARGO_OFFLINE=${OPENUIWX_VERIFY_CARGO_OFFLINE}")
run("${CMAKE_COMMAND}" --build "${sdk_build}" --config Release)
run("${CMAKE_CTEST_COMMAND}" --test-dir "${sdk_build}" -C Release --output-on-failure --no-tests=error)
run("${CMAKE_COMMAND}" --install "${sdk_build}" --config Release)

if(CMAKE_HOST_WIN32)
    set(ENV{PATH} "${sdk_prefix}/bin;$ENV{PATH}")
endif()
build_and_test(host "${project_source}/examples/minimal" "${installed_package}")
build_and_test(catalog "${project_source}/tests/installed_sdk" "${installed_package}")
build_and_test(workbench "${project_source}/apps/workbench" "${installed_package}"
    -DOPENUIWX_WORKBENCH_OPENAI=OFF)

message(STATUS "Desktop verification passed. SDK and test logs are under ${run_dir}")
