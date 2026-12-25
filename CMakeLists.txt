cmake_minimum_required(VERSION 3.22)

project(ELFDecoder VERSION 1.0.0 DESCRIPTION "Executable and Linkable Format decoder" LANGUAGES CXX)

if(PROJECT_IS_TOP_LEVEL AND NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(ELFDECODER_BUILD_TESTS "Build the tests (needs GoogleTest)" ${PROJECT_IS_TOP_LEVEL})
option(ELFDECODER_BUILD_FUZZERS "Build the libFuzzer targets (needs clang)" OFF)
option(ELFDECODER_WERROR "Treat compiler warnings as errors" OFF)
option(ELFDECODER_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(ELFDECODER_COVERAGE "Build for coverage measurement" OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
include(GNUInstallDirs)
include(cmake/commit.cmake)

add_library(elfdecoder_options INTERFACE)
# Members with default values may be left out of an initializer.
target_compile_options(elfdecoder_options INTERFACE
    -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion -Wold-style-cast
    -Wnon-virtual-dtor -Woverloaded-virtual -Wcast-align -Wno-missing-field-initializers
    $<$<BOOL:${ELFDECODER_WERROR}>:-Werror>)
if(ELFDECODER_SANITIZE)
    set(sanitizers -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
    target_compile_options(elfdecoder_options INTERFACE ${sanitizers})
    target_link_options(elfdecoder_options INTERFACE ${sanitizers})
endif()
if(ELFDECODER_COVERAGE)
    target_compile_options(elfdecoder_options INTERFACE --coverage -O0)
    target_link_options(elfdecoder_options INTERFACE --coverage)
endif()
if(ELFDECODER_BUILD_FUZZERS)
    target_compile_options(elfdecoder_options INTERFACE -fsanitize=fuzzer-no-link)
    target_link_options(elfdecoder_options INTERFACE -fsanitize=fuzzer-no-link)
endif()

add_subdirectory(lib)

configure_file(app/build_version.h.in generated/build_version.h @ONLY)
add_library(elfdecoder_app STATIC
    app/app.cpp
    app/options.cpp
    app/debug_printer.cpp app/printer.cpp
    app/text.cpp)
target_include_directories(elfdecoder_app PUBLIC app PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_link_libraries(elfdecoder_app PUBLIC elfdecoder PRIVATE elfdecoder_options)

add_executable(${PROJECT_NAME} main.cpp)
target_link_libraries(${PROJECT_NAME} PRIVATE elfdecoder_app elfdecoder_options)
install(TARGETS ${PROJECT_NAME})

if(ELFDECODER_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(ELFDECODER_BUILD_FUZZERS)
    add_subdirectory(fuzz)
endif()
