# Writes the git branch a development bundle is built from into its resources,
# where the editor reads it to write beside its status dot
# (Constants::DevelopmentBuildBranch). A detached HEAD writes its short commit
# instead; a checkout git cannot read writes nothing, and the editor shows none.
#
#   cmake -DCHECKOUT_DIR=<repository> -DOUTPUT_FILE=<Resources/build-branch.txt> -P write-build-branch.cmake

if(NOT DEFINED CHECKOUT_DIR OR NOT DEFINED OUTPUT_FILE)
    message(FATAL_ERROR "write-build-branch.cmake: CHECKOUT_DIR and OUTPUT_FILE are required")
endif()

file(REMOVE "${OUTPUT_FILE}")

find_program(GIT_PROGRAM git)
if(NOT GIT_PROGRAM)
    return()
endif()

execute_process(
    COMMAND "${GIT_PROGRAM}" -C "${CHECKOUT_DIR}" branch --show-current
    OUTPUT_VARIABLE BUILD_BRANCH
    RESULT_VARIABLE BRANCH_RESULT
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
)
if(NOT BRANCH_RESULT EQUAL 0)
    return()
endif()

if(BUILD_BRANCH STREQUAL "")
    execute_process(
        COMMAND "${GIT_PROGRAM}" -C "${CHECKOUT_DIR}" rev-parse --short HEAD
        OUTPUT_VARIABLE BUILD_BRANCH
        RESULT_VARIABLE COMMIT_RESULT
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
    )
    if(NOT COMMIT_RESULT EQUAL 0 OR BUILD_BRANCH STREQUAL "")
        return()
    endif()
    set(BUILD_BRANCH "detached at ${BUILD_BRANCH}")
endif()

file(WRITE "${OUTPUT_FILE}" "${BUILD_BRANCH}\n")
