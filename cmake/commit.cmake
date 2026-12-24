# Sets ELFDECODER_COMMIT to the commit of the sources, or to nothing if they are not from git.
set(ELFDECODER_COMMIT "")
find_package(Git QUIET)
if(GIT_FOUND AND EXISTS "${PROJECT_SOURCE_DIR}/.git")
    execute_process(
        COMMAND ${GIT_EXECUTABLE} describe --always --dirty --abbrev=7 --exclude=*
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
        OUTPUT_VARIABLE ELFDECODER_COMMIT
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET)
    # Every commit adds a line to this file, so the version is made again after it.
    set(git_log "${PROJECT_SOURCE_DIR}/.git/logs/HEAD")
    if(EXISTS "${git_log}")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${git_log}")
    endif()
endif()
