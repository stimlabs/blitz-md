function(run_step step)
    execute_process(
        COMMAND ${ARGN}
        RESULT_VARIABLE result
        OUTPUT_VARIABLE output
        ERROR_VARIABLE output
    )
    if(NOT result STREQUAL "0")
        message(FATAL_ERROR "${step} failed (${result})\n${output}")
    endif()
    set(step_output "${output}" PARENT_SCOPE)
endfunction()

set(fixture_source "${fixture_dir}/source")
set(fixture_build "${fixture_dir}/build")
file(REMOVE_RECURSE "${fixture_dir}")
file(COPY "${source_dir}/CMakeLists.txt" "${source_dir}/src"
    "${source_dir}/tests" "${source_dir}/assets" DESTINATION "${fixture_source}")

set(generator_args -G "${generator}")
if(platform)
    list(APPEND generator_args -A "${platform}")
endif()
if(toolset)
    list(APPEND generator_args -T "${toolset}")
endif()
set(build_args)
set(test_args)
if(config)
    list(APPEND build_args --config "${config}")
    list(APPEND test_args -C "${config}")
endif()

run_step("Configure discovery fixture"
    "${CMAKE_COMMAND}" -S "${fixture_source}" -B "${fixture_build}"
    ${generator_args} "-DCMAKE_CXX_COMPILER=${compiler}"
    "-DCMAKE_BUILD_TYPE=${config}" -DBUILD_TESTING=ON)
run_step("Build normal test target"
    "${CMAKE_COMMAND}" --build "${fixture_build}" --target blitz-md-tests ${build_args})

# Add the test after the initial build so the rebuild must discover it.
file(WRITE "${fixture_source}/tests/discovery_probe.cpp" [=[
#include "commonmark_corpus.hpp"
#include "test_runner.hpp"

#include <iostream>

BLITZ_MD_TEST(discovered_test) {
    std::cout << "blitz-md discovery probe executed\n";
    blitz_md::test::corpus.get_example(3);
}
]=])

run_step("Rebuild normal test target"
    "${CMAKE_COMMAND}" --build "${fixture_build}" --target blitz-md-tests ${build_args})
run_step("Run normal CTest entry"
    "${CMAKE_COMMAND}" -E chdir "${fixture_build}"
    "${ctest}" ${test_args} -V -R "^blitz-md-tests$")
if(NOT step_output MATCHES "blitz-md discovery probe executed")
    message(FATAL_ERROR "The newly added test did not run\n${step_output}")
endif()
