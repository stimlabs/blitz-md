file(MAKE_DIRECTORY "${fixture_dir}")
set(fixture_corpus "${fixture_dir}/spec-0-31-2.json")
configure_file("${corpus_path}" "${fixture_corpus}" COPYONLY)

execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env --unset=BLITZ_MD_TEST_CORPUS_FAILURE "${runner}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE step_output
    ERROR_VARIABLE step_output
)
if(NOT result STREQUAL "0")
    message(FATAL_ERROR "Expected the corpus fixture to pass (${result})\n${step_output}")
endif()

foreach(expected IN ITEMS
    "Tabs: 1/11 covered\n  Uncovered: 2 3 4 5 6 7 8 9 10 11\n"
    "Textual content: 1/3 covered\n  Uncovered: 650 651\n"
    "Example 1: 2\n")
    string(FIND "${step_output}" "${expected}" position)
    if(position LESS 0)
        message(FATAL_ERROR "Missing coverage output: ${expected}\n${step_output}")
    endif()
endforeach()

execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env BLITZ_MD_TEST_CORPUS_FAILURE=1
        "${runner}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE output
)
if(NOT result MATCHES "^[1-9][0-9]*$"
   OR NOT output MATCHES "corpus_coverage_fixture: intentional corpus assertion failure"
   OR NOT output MATCHES "\n  CommonMark example 2 \\(Tabs\\)\n")
    message(FATAL_ERROR "Expected a failed assertion with example context\n${output}")
endif()
if(NOT output MATCHES "Tabs: 2/11 covered" OR NOT output MATCHES "Example 2: 2\n")
    message(FATAL_ERROR "Expected coverage to include the failing test's request\n${output}")
endif()

file(WRITE "${fixture_corpus}"
    [=[ [{"markdown":"\r","section":"Tabs","example":1}] ]=])
execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env --unset=BLITZ_MD_TEST_CORPUS_FAILURE "${runner}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE output
)
if(NOT result MATCHES "^[1-9][0-9]*$" OR NOT output MATCHES "unsupported escape")
    message(FATAL_ERROR "Expected the corpus reader to reject the escape\n${output}")
endif()
