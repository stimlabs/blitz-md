file(MAKE_DIRECTORY "${fixture_dir}")
set(fixture_corpus "${fixture_dir}/spec-0-31-2.json")
configure_file("${corpus_path}" "${fixture_corpus}" COPYONLY)

# Section names and inclusive example ranges from CommonMark 0.31.2.
set(sections
    "Tabs|1|11"
    "Backslash escapes|12|24"
    "Entity and numeric character references|25|41"
    "Precedence|42|42"
    "Thematic breaks|43|61"
    "ATX headings|62|79"
    "Setext headings|80|106"
    "Indented code blocks|107|118"
    "Fenced code blocks|119|147"
    "HTML blocks|148|191"
    "Link reference definitions|192|218"
    "Paragraphs|219|226"
    "Blank lines|227|227"
    "Block quotes|228|252"
    "List items|253|300"
    "Lists|301|326"
    "Inlines|327|327"
    "Code spans|328|349"
    "Emphasis and strong emphasis|350|481"
    "Links|482|571"
    "Images|572|593"
    "Autolinks|594|612"
    "Raw HTML|613|632"
    "Hard line breaks|633|647"
    "Soft line breaks|648|649"
    "Textual content|650|652"
)

function(check_coverage actual covered repeated)
    set(expected "CommonMark 0.31.2 example coverage\n")
    foreach(section IN LISTS sections)
        string(REPLACE "|" ";" fields "${section}")
        list(GET fields 0 name)
        list(GET fields 1 first)
        list(GET fields 2 last)
        math(EXPR total "${last} - ${first} + 1")
        set(covered_count 0)
        set(uncovered "")
        foreach(number RANGE "${first}" "${last}")
            list(FIND covered "${number}" position)
            if(position LESS 0)
                string(APPEND uncovered " ${number}")
            else()
                math(EXPR covered_count "${covered_count} + 1")
            endif()
        endforeach()
        string(APPEND expected
            "${name}: ${covered_count}/${total} covered\n  Uncovered:${uncovered}\n")
    endforeach()
    string(APPEND expected "Repeated requests:\n${repeated}")
    if(NOT actual STREQUAL expected)
        message(FATAL_ERROR "Unexpected coverage report\nExpected:\n${expected}Actual:\n${actual}")
    endif()
endfunction()

execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env --unset=BLITZ_MD_TEST_CORPUS_FAILURE "${runner}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE step_output
    ERROR_VARIABLE step_output
)
if(NOT result STREQUAL "0")
    message(FATAL_ERROR "Expected the corpus fixture to pass (${result})\n${step_output}")
endif()

check_coverage("${step_output}" "1;652" "  Example 1: 2\n")

execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env BLITZ_MD_TEST_CORPUS_FAILURE=1
        "${runner}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE diagnostic
)
set(expected_diagnostic
    "corpus_failure_fixture: intentional corpus assertion failure\n  CommonMark example 2 (Tabs)\n")
if(NOT result MATCHES "^[1-9][0-9]*$" OR NOT diagnostic STREQUAL expected_diagnostic)
    message(FATAL_ERROR "Unexpected failure diagnostic (exit ${result})\nExpected:\n${expected_diagnostic}Actual:\n${diagnostic}")
endif()
check_coverage("${output}" "1;2;652" "  Example 1: 2\n  Example 2: 2\n")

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
