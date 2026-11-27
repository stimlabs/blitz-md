execute_process(
    COMMAND "${runner}"
    RESULT_VARIABLE result
    ERROR_VARIABLE output
)

if(NOT result MATCHES "^[1-9][0-9]*$")
    message(FATAL_ERROR "Expected a nonzero exit status, got ${result}\n${output}")
endif()

string(CONCAT expected
    "test with a dynamically generated name: intentional failure\n"
    "original mutable name: intentional failure after name mutation\n"
    "test after failure ran\n"
    "end-of-run hook ran\n"
)
if(NOT output STREQUAL expected)
    message(FATAL_ERROR "Expected runner output:\n${expected}Actual runner output:\n${output}")
endif()
