# Windows twin of bump-version.sh (windows-port.md D3): renames the folder the
# build just produced after the number version.txt holds, replacing the
# previously numbered one. It never steps the number: next-version.py does,
# before the build that is to carry it. A Ninja POST_BUILD command is started
# without a shell that could run a .sh, so on Windows this runs as the build's
# last step through `cmake -P`; on macOS bump-version.sh still does.
#
#   cmake -DAPP_DIR=<folder just built> [-DVERSION_FILE=<version.txt>] [-DDESTINATION_DIR=<folder>]
#         [-DFORMER_DESTINATION_DIR=<folder>] -P bump-version.cmake
#
# Given a destination (the checkout's ghost-engine-workspace/export, for the
# development folder), the numbered folder is moved there and the previous one
# is replaced there. Given a former destination (Desktop/project-engine/exports,
# where development folders went before), the numbered folders of the same name
# are swept from it too.
#
# "GE - Dev" becomes "GE 259 - Dev", "Ghost Engine"
# becomes "Ghost Engine 259". The number goes in front of the " - Dev" marker,
# which is what tells the running editor it is the development build. The
# previous numbered folder goes: it is output, not history.
#
# A folder that cannot be moved (a running editor, an Explorer window inside
# it) fails the build naming it. A build at the same number again replaces the
# folder that number already named.

cmake_minimum_required(VERSION 3.18)

if(NOT DEFINED APP_DIR OR "${APP_DIR}" STREQUAL "")
    message(FATAL_ERROR "bump-version.cmake: no folder given (-DAPP_DIR=)")
endif()
if(NOT DEFINED VERSION_FILE OR "${VERSION_FILE}" STREQUAL "")
    set(VERSION_FILE "${CMAKE_CURRENT_LIST_DIR}/version.txt")
endif()
if(NOT IS_DIRECTORY "${APP_DIR}")
    message(FATAL_ERROR "bump-version.cmake: ${APP_DIR} is not a folder")
endif()

# The number is the first line (the branch line below it is next-version.py's).
file(STRINGS "${VERSION_FILE}" BUILD_VERSION LIMIT_COUNT 1)
string(STRIP "${BUILD_VERSION}" BUILD_VERSION)
if(NOT BUILD_VERSION MATCHES "^[0-9]+$")
    message(FATAL_ERROR "bump-version.cmake: version.txt does not hold a whole number ('${BUILD_VERSION}')")
endif()

set(DEBUG_MARKER " - Dev")
get_filename_component(APP_PARENT "${APP_DIR}" DIRECTORY)
get_filename_component(APP_NAME "${APP_DIR}" NAME)
if(DEFINED DESTINATION_DIR AND NOT "${DESTINATION_DIR}" STREQUAL "")
    file(MAKE_DIRECTORY "${DESTINATION_DIR}")
    set(APP_PARENT "${DESTINATION_DIR}")
endif()

# The number goes in front of the marker, and a worktree's name after it stays
# where it is: "GE - Dev (sands)" becomes
# "GE 12 - Dev (sands)".
set(NAME_SUFFIX "")
set(NAME_PREFIX "${APP_NAME} ")
string(FIND "${APP_NAME}" "${DEBUG_MARKER}" MARKER_START)
if(MARKER_START GREATER 0)
    string(SUBSTRING "${APP_NAME}" 0 ${MARKER_START} APP_NAME_HEAD)
    string(SUBSTRING "${APP_NAME}" ${MARKER_START} -1 APP_NAME_TAIL)
    set(NAME_PREFIX "${APP_NAME_HEAD} ")
    set(NAME_SUFFIX "${APP_NAME_TAIL}")
endif()

set(VERSIONED_DIR "${APP_PARENT}/${NAME_PREFIX}${BUILD_VERSION}${NAME_SUFFIX}")

# The number inside the folder too, for the editor to show in its settings
# (Constants::BuildVersion), since a folder can be renamed by hand.
if(IS_DIRECTORY "${APP_DIR}/Resources")
    file(WRITE "${APP_DIR}/Resources/build-version.txt" "${BUILD_VERSION}\n")
endif()

# Only "<prefix><number><suffix>": the release sweep must not reach
# "GE 4 - Dev" and the other way round.
file(GLOB CANDIDATES LIST_DIRECTORIES true "${APP_PARENT}/*")
if(DEFINED FORMER_DESTINATION_DIR AND NOT "${FORMER_DESTINATION_DIR}" STREQUAL ""
   AND IS_DIRECTORY "${FORMER_DESTINATION_DIR}")
    file(GLOB FORMER_CANDIDATES LIST_DIRECTORIES true "${FORMER_DESTINATION_DIR}/*")
    list(APPEND CANDIDATES ${FORMER_CANDIDATES})
endif()
string(LENGTH "${NAME_PREFIX}" PREFIX_LENGTH)
string(LENGTH "${NAME_SUFFIX}" SUFFIX_LENGTH)
foreach(candidate IN LISTS CANDIDATES)
    if(NOT IS_DIRECTORY "${candidate}")
        continue()
    endif()
    get_filename_component(candidateName "${candidate}" NAME)
    string(LENGTH "${candidateName}" candidateLength)
    math(EXPR numberLength "${candidateLength} - ${PREFIX_LENGTH} - ${SUFFIX_LENGTH}")
    if(numberLength LESS 1)
        continue()
    endif()
    string(SUBSTRING "${candidateName}" 0 ${PREFIX_LENGTH} candidateHead)
    string(SUBSTRING "${candidateName}" ${PREFIX_LENGTH} ${numberLength} candidateNumber)
    math(EXPR suffixStart "${PREFIX_LENGTH} + ${numberLength}")
    string(SUBSTRING "${candidateName}" ${suffixStart} -1 candidateTail)
    if(NOT candidateHead STREQUAL NAME_PREFIX OR NOT candidateTail STREQUAL NAME_SUFFIX
       OR NOT candidateNumber MATCHES "^[0-9]+$")
        continue()
    endif()
    file(REMOVE_RECURSE "${candidate}")
    if(EXISTS "${candidate}")
        message(FATAL_ERROR "bump-version.cmake: could not remove ${candidate}; "
                            "close the editor or Explorer window using it and build again")
    endif()
endforeach()

file(RENAME "${APP_DIR}" "${VERSIONED_DIR}" RESULT RENAME_RESULT)
if(NOT RENAME_RESULT STREQUAL "0")
    message(FATAL_ERROR "bump-version.cmake: could not rename ${APP_DIR} to ${VERSIONED_DIR} "
                        "(${RENAME_RESULT}); close whatever holds a file inside it and build again")
endif()

message(STATUS "Build version ${BUILD_VERSION}")
