# Checks that the executable is connected to the formatter, which the CLI tests
# can't show because they call run_cli directly.
function(run_blitz_md mode expected_result expected_output)
    execute_process(
        COMMAND "${executable}" "${mode}" note.md
        WORKING_DIRECTORY "${fixture_dir}"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE output
        ERROR_VARIABLE errors
    )
    if(NOT result STREQUAL expected_result OR NOT output STREQUAL expected_output
            OR NOT errors STREQUAL "")
        message(FATAL_ERROR "Unexpected result of ${mode}: exit status ${result}, "
            "expected ${expected_result}\nstdout:\n${output}\nstderr:\n${errors}")
    endif()
endfunction()

file(REMOVE_RECURSE "${fixture_dir}")
file(WRITE "${fixture_dir}/note.md" "Title\n===\n* _a_\n")

run_blitz_md(--check 2 "note.md\n")
run_blitz_md(--write 0 "note.md\n")
run_blitz_md(--check 0 "")

file(READ "${fixture_dir}/note.md" content)
if(NOT content STREQUAL "# Title\n\n- *a*\n")
    message(FATAL_ERROR "Unexpected formatted file:\n${content}")
endif()
