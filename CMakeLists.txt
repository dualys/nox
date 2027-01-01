cmake_minimum_required(VERSION 3.20)

project(nox VERSION 0.1.0 DESCRIPTION "Native process execution and orchestration engine" LANGUAGES CXX)

include(CTest)

add_library(nox_core src/process.cpp)
target_include_directories(nox_core PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_compile_features(nox_core PUBLIC cxx_std_20)

function(nox_enable_warnings target)
    if (CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif ()
endfunction()

nox_enable_warnings(nox_core)

add_executable(nox src/main.cpp)
target_link_libraries(nox PRIVATE nox_core)
nox_enable_warnings(nox)

if (BUILD_TESTING)
    add_executable(nox_process_helper tests/process_helper.cpp)
    target_compile_features(nox_process_helper PRIVATE cxx_std_20)
    nox_enable_warnings(nox_process_helper)

    add_library(nox_core_test STATIC src/process.cpp)
    target_include_directories(nox_core_test PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
    target_compile_features(nox_core_test PUBLIC cxx_std_20)
    target_compile_definitions(nox_core_test PRIVATE NOX_ENABLE_PROCESS_TEST_HOOKS)
    nox_enable_warnings(nox_core_test)

    add_executable(nox_process_tests tests/process_tests.cpp)
    target_link_libraries(nox_process_tests PRIVATE nox_core_test)
    if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 9)
        target_link_libraries(nox_process_tests PRIVATE stdc++fs)
    endif ()
    target_compile_definitions(nox_process_tests PRIVATE
            NOX_ENABLE_PROCESS_TEST_HOOKS
            NOX_TEST_HELPER_PATH=\"$<TARGET_FILE:nox_process_helper>\")
    add_dependencies(nox_process_tests nox_process_helper)
    nox_enable_warnings(nox_process_tests)
    add_test(NAME nox_process_tests COMMAND nox_process_tests)
    set_tests_properties(nox_process_tests PROPERTIES TIMEOUT 60)
endif ()

install(TARGETS nox DESTINATION bin)
