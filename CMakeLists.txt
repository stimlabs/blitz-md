cmake_minimum_required(VERSION 3.16)
project(blitz-md LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(blitz-md src/main.cpp)

include(CTest)
if(BUILD_TESTING)
    file(GLOB_RECURSE test_sources CONFIGURE_DEPENDS "tests/*.cpp")
    add_executable(blitz-md-tests ${test_sources})
    target_include_directories(blitz-md-tests PRIVATE tests)
    add_test(NAME blitz-md-tests COMMAND blitz-md-tests)
endif()
