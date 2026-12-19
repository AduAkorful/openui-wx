# Compiler warnings for OpenUI WX's own targets. Third-party and generated code is not affected.
option(OPENUIWX_WARNINGS_AS_ERRORS "Treat compiler warnings in OpenUI WX targets as errors" OFF)

function(openuiwx_enable_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 $<$<BOOL:${OPENUIWX_WARNINGS_AS_ERRORS}>:/WX>)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic
            $<$<BOOL:${OPENUIWX_WARNINGS_AS_ERRORS}>:-Werror>)
    endif()
endfunction()
