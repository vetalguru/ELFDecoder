add_library(elfdecoder
    src/attribute_names.cpp
    src/archive.cpp
    src/attributes.cpp
    src/check.cpp
    src/check_dynamic.cpp
    src/check_header.cpp
    src/check_sections.cpp
    src/check_symbols.cpp
    src/content.cpp
    src/core_notes.cpp
    src/debug_frames.cpp
    src/debug_info.cpp
    src/debug_lines.cpp
    src/debug_lists.cpp
    src/debug_names.cpp
    src/debug_sections.cpp
    src/debug_tables.cpp
    src/debug_text.cpp
    src/dynamic.cpp
    src/elfdecoder.cpp
    src/function_arrays.cpp
    src/groups.cpp
    src/hash.cpp
    src/image.cpp
    src/machine_names.cpp
    src/names.cpp
    src/note_names.cpp
    src/notes.cpp
    src/relocation_names.cpp
    src/processor_flags.cpp
    src/read_file.cpp
    src/relocate.cpp
    src/relocations.cpp
    src/symbols.cpp
    src/versions.cpp
    src/xxhash.cpp
    src/zlib.cpp
    src/zstd.cpp)
add_library(elfdecoder::elfdecoder ALIAS elfdecoder)
target_compile_features(elfdecoder PUBLIC cxx_std_20)
target_include_directories(elfdecoder PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/inc>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/elfdecoder>)
# The warnings are for this project only, not for the ones that use the library.
target_link_libraries(elfdecoder PRIVATE $<BUILD_INTERFACE:elfdecoder_options>)
set_target_properties(elfdecoder PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    VERSION ${PROJECT_VERSION}
    SOVERSION ${PROJECT_VERSION_MAJOR})

include(CMakePackageConfigHelpers)
set(package_dir ${CMAKE_INSTALL_LIBDIR}/cmake/elfdecoder)
configure_package_config_file(${PROJECT_SOURCE_DIR}/cmake/elfdecoder-config.cmake.in
    elfdecoder-config.cmake INSTALL_DESTINATION ${package_dir})
write_basic_package_version_file(elfdecoder-config-version.cmake COMPATIBILITY SameMajorVersion)
install(TARGETS elfdecoder EXPORT elfdecoder-targets)
install(EXPORT elfdecoder-targets NAMESPACE elfdecoder:: DESTINATION ${package_dir})
install(FILES inc/elfarchive.h inc/elfcheck.h inc/elfconstants.h inc/elfdebug.h inc/elfdecoder.h inc/elfnames.h
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/elfdecoder)
install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/elfdecoder-config.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/elfdecoder-config-version.cmake
    DESTINATION ${package_dir})
