# Regenerates this folder from an AFDKO git clone: copies the files listed in
# manifest.txt at the pinned revision, then applies "patches/*.patch" in name
# order. Usage:
#
#     cmake -DAFDKO_DIR=<afdko clone> -P update.cmake
#
# Files are read from git objects, so the clone just needs to contain the
# pinned revision: its checked out branch and work tree don't matter.
# To add a patch, edit the regenerated files, then run from this folder:
#
#     git diff --relative > patches/NNNN-description.patch

cmake_minimum_required(VERSION 3.23)

if("${AFDKO_DIR}" STREQUAL "")
    message(FATAL_ERROR "Usage: cmake -DAFDKO_DIR=<afdko clone> -P update.cmake")
endif()

find_program(GIT_EXECUTABLE git REQUIRED)

set(DST_DIR "${CMAKE_CURRENT_LIST_DIR}")
set(CONTROL_FILES manifest.txt update.cmake patches)

set(REVISION "")
set(SRC_PATHS "")
file(STRINGS "${DST_DIR}/manifest.txt" LINES)
foreach(LINE IN LISTS LINES)
    string(REGEX REPLACE "#.*" "" LINE "${LINE}")
    string(STRIP "${LINE}" LINE)
    if(LINE MATCHES "^revision[ \t]+([0-9a-f]+)$")
        set(REVISION "${CMAKE_MATCH_1}")
    elseif(NOT LINE STREQUAL "")
        list(APPEND SRC_PATHS "${LINE}")
    endif()
endforeach()

if(REVISION STREQUAL "")
    message(FATAL_ERROR "manifest.txt has no revision line")
endif()

execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${AFDKO_DIR}" cat-file -e "${REVISION}^{commit}"
    RESULT_VARIABLE RESULT ERROR_QUIET)
if(NOT RESULT EQUAL 0)
    message(FATAL_ERROR "Revision ${REVISION} not found in \"${AFDKO_DIR}\": fetch it first")
endif()

# Remove the previous copy, so files dropped from the manifest don't linger
file(GLOB ENTRIES LIST_DIRECTORIES true RELATIVE "${DST_DIR}" "${DST_DIR}/*")
foreach(ENTRY IN LISTS ENTRIES)
    if(NOT ENTRY IN_LIST CONTROL_FILES)
        file(REMOVE_RECURSE "${DST_DIR}/${ENTRY}")
    endif()
endforeach()

# NOTE: "cat-file blob" writes the stored bytes, without any line ending conversion
foreach(SRC_PATH IN LISTS SRC_PATHS)
    get_filename_component(DST_PARENT "${DST_DIR}/${SRC_PATH}" DIRECTORY)
    file(MAKE_DIRECTORY "${DST_PARENT}")
    execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${AFDKO_DIR}" cat-file blob "${REVISION}:${SRC_PATH}"
        OUTPUT_FILE "${DST_DIR}/${SRC_PATH}"
        RESULT_VARIABLE RESULT ERROR_VARIABLE ERROR)
    if(NOT RESULT EQUAL 0)
        message(FATAL_ERROR "Can't read ${SRC_PATH} at ${REVISION}: ${ERROR}")
    endif()
endforeach()

# NOTE: Inside a work tree "git apply" resolves paths from its top level and
# silently skips the ones outside the current folder, so prefix the folder
execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse --show-prefix
    WORKING_DIRECTORY "${DST_DIR}" RESULT_VARIABLE RESULT
    OUTPUT_VARIABLE PREFIX OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
set(APPLY_ARGS "")
if(RESULT EQUAL 0 AND NOT PREFIX STREQUAL "")
    set(APPLY_ARGS "--directory=${PREFIX}")
endif()

file(GLOB PATCHES "${DST_DIR}/patches/*.patch")
list(SORT PATCHES)
foreach(PATCH IN LISTS PATCHES)
    execute_process(COMMAND "${GIT_EXECUTABLE}" apply --verbose ${APPLY_ARGS} "${PATCH}"
        WORKING_DIRECTORY "${DST_DIR}" RESULT_VARIABLE RESULT ERROR_VARIABLE OUTPUT)
    if(NOT RESULT EQUAL 0 OR OUTPUT MATCHES "Skipped patch")
        message(FATAL_ERROR "Can't apply ${PATCH}:\n${OUTPUT}")
    endif()
endforeach()

list(LENGTH SRC_PATHS FILE_COUNT)
list(LENGTH PATCHES PATCH_COUNT)
message(STATUS "Copied ${FILE_COUNT} files at revision ${REVISION}, applied ${PATCH_COUNT} patches")
