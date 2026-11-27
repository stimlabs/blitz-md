cmake_minimum_required(VERSION 3.16)
project(blitz-md LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(blitz-md-files STATIC src/files.cpp)
target_include_directories(blitz-md-files PUBLIC src)

add_executable(blitz-md src/main.cpp)
target_link_libraries(blitz-md PRIVATE blitz-md-files)

include(CTest)
if(BUILD_TESTING)
    set(runner_fixture "${CMAKE_CURRENT_SOURCE_DIR}/tests/runner_fixture.cpp")
    file(GLOB_RECURSE test_sources CONFIGURE_DEPENDS "tests/*.cpp")
    list(REMOVE_ITEM test_sources "${runner_fixture}")
    add_executable(blitz-md-tests ${test_sources})
    target_link_libraries(blitz-md-tests PRIVATE blitz-md-files)
    target_include_directories(blitz-md-tests PRIVATE tests)
    target_compile_definitions(blitz-md-tests PRIVATE
        BLITZ_MD_CORPUS_PATH="${CMAKE_CURRENT_SOURCE_DIR}/assets/spec-0-31-2.json")
    add_test(NAME blitz-md-tests COMMAND blitz-md-tests)

    add_executable(blitz-md-runner-fixture tests/test_runner.cpp "${runner_fixture}")
    add_test(NAME blitz-md-runner-integration
        COMMAND "${CMAKE_COMMAND}"
            "-Drunner=$<TARGET_FILE:blitz-md-runner-fixture>"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_runner.cmake")

    add_test(NAME blitz-md-test-discovery
        COMMAND "${CMAKE_COMMAND}"
            "-Dsource_dir=${CMAKE_CURRENT_SOURCE_DIR}"
            "-Dfixture_dir=${CMAKE_CURRENT_BINARY_DIR}/test-discovery"
            "-Dgenerator=${CMAKE_GENERATOR}"
            "-Dplatform=${CMAKE_GENERATOR_PLATFORM}"
            "-Dtoolset=${CMAKE_GENERATOR_TOOLSET}"
            "-Dcompiler=${CMAKE_CXX_COMPILER}"
            "-Dconfig=$<CONFIG>"
            "-Dctest=${CMAKE_CTEST_COMMAND}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_discovery.cmake")
endif()
