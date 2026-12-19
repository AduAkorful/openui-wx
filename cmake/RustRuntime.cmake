# Builds the Rust OpenUI Lang runtime adapter (src/runtime) as a static archive with Cargo.
# Defines:
#   openuiwx_runtime_build        custom target producing the archive
#   OPENUIWX_RUNTIME_ARCHIVE      path to the static archive
#   OPENUIWX_CARGO_TARGET_DIR     Cargo target directory, shared with the adapter tests
#   OPENUIWX_CARGO_ARGS           arguments common to every Cargo invocation

find_program(OPENUIWX_CARGO cargo REQUIRED)

set(runtime_dir "${PROJECT_SOURCE_DIR}/src/runtime")
set(OPENUIWX_CARGO_TARGET_DIR "${PROJECT_BINARY_DIR}/cargo-target")
set(OPENUIWX_RUNTIME_ARCHIVE
    "${OPENUIWX_CARGO_TARGET_DIR}/debug/${CMAKE_STATIC_LIBRARY_PREFIX}openuiwx_runtime${CMAKE_STATIC_LIBRARY_SUFFIX}")
set(OPENUIWX_CARGO_ARGS --locked --manifest-path "${runtime_dir}/Cargo.toml" --target-dir "${OPENUIWX_CARGO_TARGET_DIR}")
if(OPENUIWX_CARGO_OFFLINE)
    list(APPEND OPENUIWX_CARGO_ARGS --offline)
endif()

file(GLOB runtime_sources CONFIGURE_DEPENDS
    "${runtime_dir}/src/*.rs" "${runtime_dir}/vendor/openui-lang/src/*.rs")
add_custom_command(OUTPUT "${OPENUIWX_RUNTIME_ARCHIVE}"
    COMMAND "${OPENUIWX_CARGO}" build ${OPENUIWX_CARGO_ARGS}
    DEPENDS "${runtime_dir}/Cargo.toml" "${runtime_dir}/Cargo.lock"
            "${runtime_dir}/vendor/openui-lang/Cargo.toml" ${runtime_sources}
            "${PROJECT_SOURCE_DIR}/schemas/standard.json"
    COMMENT "Building the pinned OpenUI Lang runtime adapter"
    VERBATIM)
add_custom_target(openuiwx_runtime_build DEPENDS "${OPENUIWX_RUNTIME_ARCHIVE}")
