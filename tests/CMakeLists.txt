# Debian and Ubuntu ship GoogleTest as sources too. Cross builds need them, as the libraries are for the host.
set(ELFDECODER_GTEST_SOURCE "" CACHE PATH "Build GoogleTest from this directory instead of using the installed one")
if(ELFDECODER_GTEST_SOURCE)
    set(INSTALL_GTEST OFF)
    set(BUILD_GMOCK OFF)
    add_subdirectory(${ELFDECODER_GTEST_SOURCE} googletest EXCLUDE_FROM_ALL SYSTEM)
else()
    find_package(GTest REQUIRED)
endif()
include(GoogleTest)

add_executable(elfdecoder_tests
    app_test.cpp
    archive_test.cpp
    attributes_test.cpp
    check_test.cpp
    content_test.cpp
    core_test.cpp
    debug_tables_test.cpp
    debug_test.cpp
    files_test.cpp
    header_test.cpp
    names_test.cpp
    tables_test.cpp
    text_test.cpp
    unpack_test.cpp)
target_include_directories(elfdecoder_tests PRIVATE ${PROJECT_SOURCE_DIR}/lib/src)
target_compile_definitions(elfdecoder_tests PRIVATE
    ELFDECODER_SAMPLES="${PROJECT_SOURCE_DIR}/samples"
    ELFDECODER_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data"
    $<$<BOOL:${ELFDECODER_SANITIZE}>:ELFDECODER_SANITIZE>)
target_link_libraries(elfdecoder_tests PRIVATE elfdecoder_app elfdecoder_options GTest::gtest_main)
gtest_discover_tests(elfdecoder_tests DISCOVERY_TIMEOUT 60)

add_test(NAME program_runs COMMAND ${PROJECT_NAME} ${PROJECT_SOURCE_DIR}/samples/simple.bin)
set_tests_properties(program_runs PROPERTIES PASS_REGULAR_EXPRESSION "Machine: +AMD x86-64")

# readelf must find the same in the files. Other versions of it show some things in another way.
find_program(READELF readelf)
find_package(Python3 COMPONENTS Interpreter)
if(READELF AND Python3_FOUND AND NOT CMAKE_CROSSCOMPILING)
    execute_process(COMMAND ${READELF} --version OUTPUT_VARIABLE readelf_version ERROR_QUIET)
    if(readelf_version MATCHES "GNU readelf .* 2\\.42")
        add_test(NAME same_as_readelf
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/compare_with_readelf.py
                    $<TARGET_FILE:${PROJECT_NAME}> ${READELF} --at-least 11
                    ${CMAKE_CURRENT_SOURCE_DIR}/data ${PROJECT_SOURCE_DIR}/samples)
    endif()
endif()
