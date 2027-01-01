cmake_minimum_required(VERSION 3.20)

project(nox VERSION 0.1.0 DESCRIPTION "Native process execution and orchestration engine" LANGUAGES CXX)

include(CTest)

add_library(nox_core src/process.cpp)
target_include_directories(nox_core PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_compile_features(nox_core PUBLIC cxx_std_20)

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(nox_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(nox src/main.cpp)
target_link_libraries(nox PRIVATE nox_core)

if(BUILD_TESTING)
    add_executable(nox_process_tests tests/process_tests.cpp)
    target_link_libraries(nox_process_tests PRIVATE nox_core)
    add_test(NAME nox_process_tests COMMAND nox_process_tests)
endif()
