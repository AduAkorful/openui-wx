string(RANDOM LENGTH 12 suffix)
set(scratch "${CMAKE_CURRENT_BINARY_DIR}/trace-file-${suffix}")
file(MAKE_DIRECTORY "${scratch}")
set(trace "${scratch}/test.ouwxtrace")

function(run_workbench expected_code command)
    execute_process(COMMAND "${WORKBENCH}" "${command}" ${ARGN}
        RESULT_VARIABLE code OUTPUT_VARIABLE output ERROR_VARIABLE errors TIMEOUT 15)
    if(NOT "${code}" STREQUAL "${expected_code}")
        message(FATAL_ERROR "${command} ${ARGN} returned ${code}, expected ${expected_code}\n${output}${errors}")
    endif()
endfunction()

# Produce the files in one native process, then read them in fresh processes.
run_workbench(0 --verify-trace "${trace}")
run_workbench(0 --check-trace "${trace}")
run_workbench(0 --check-trace "${trace}.cancel")
run_workbench(0 --check-trace "${trace}.malformed")
run_workbench(1 --check-trace "${trace}.diff")
run_workbench(2 --check-trace)
run_workbench(2 --check-trace "${trace}" extra)

file(COPY_FILE "${trace}" "${trace}.trailing")
file(APPEND "${trace}.trailing" "trailing data")
run_workbench(2 --check-trace "${trace}.trailing")
file(WRITE "${trace}.summary" [=[{"version":1,"replayable":false}]=])
run_workbench(2 --check-trace "${trace}.summary")
file(WRITE "${trace}.truncated" "OUWXTR1\n")
run_workbench(2 --check-trace "${trace}.truncated")
string(REPEAT "x" 1400000 oversized)
file(WRITE "${trace}.oversized" "${oversized}")
run_workbench(2 --check-trace "${trace}.oversized")

set(form "${scratch}/form.ouwxtrace")
run_workbench(0 --verify-form-capture "${form}")
run_workbench(0 --check-trace "${form}")
run_workbench(0 --verify-form-trace "${form}")

file(REMOVE_RECURSE "${scratch}")
