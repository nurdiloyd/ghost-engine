# Copies the headers a project's module is compiled against into the editor's
# bundle (Constants::ProjectSdkDir, every-project-native.md D3).
#
# They are what `ghost-engine-api` names in the engine's CMakeLists, and nothing
# else: the editor compiles a project against this copy in its own bundle, never
# against a source tree, so a development build builds projects the way a
# release does and a release needs no checkout of the engine.
#
# Run as a POST_BUILD step with -P, every directory passed in:
#   SDK_INCLUDE_DIR   where the headers go (emptied first)
#   RUNTIME_DIR       src/Runtime
#   GLAD_INCLUDE_DIR  glad's include/
#   ENTT_INCLUDE_DIR  EnTT's src/ (holding entt/)
#   JSON_INCLUDE_DIR  nlohmann_json's include/ (holding nlohmann/)
#   GLM_DIR           glm's glm/
#   MINIAUDIO_HEADER  miniaudio.h
#
# And on Windows only, where a module links the runtime's import library rather
# than leaving its engine symbols for the loader (windows-port.md D2):
#   SDK_LIB_DIR         where the library goes (emptied first)
#   RUNTIME_IMPORT_LIB  ghost-engine-runtime.lib

foreach(required SDK_INCLUDE_DIR RUNTIME_DIR GLAD_INCLUDE_DIR ENTT_INCLUDE_DIR JSON_INCLUDE_DIR GLM_DIR
        MINIAUDIO_HEADER)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "copy-project-sdk.cmake needs -D${required}=")
    endif()
endforeach()

# Emptied first, so a header the engine no longer has is not still offered.
file(REMOVE_RECURSE "${SDK_INCLUDE_DIR}")
file(MAKE_DIRECTORY "${SDK_INCLUDE_DIR}")

set(HEADER_PATTERNS PATTERN "*.h" PATTERN "*.hpp" PATTERN "*.inl")

# BendGUI.h is not among them: BendGUI is the editor's GUI, never a game's
# (game-ui.md D1), so a module that names it does not compile. Nor is the
# application's chrome, the runtime's painter and the agent's overlay it draws
# (game-ui.md D8): a game draws its screens as objects.
file(COPY "${RUNTIME_DIR}/" DESTINATION "${SDK_INCLUDE_DIR}" FILES_MATCHING ${HEADER_PATTERNS}
     PATTERN "WindowPainter.h" EXCLUDE PATTERN "AgentOverlay.h" EXCLUDE)
file(COPY "${GLAD_INCLUDE_DIR}/" DESTINATION "${SDK_INCLUDE_DIR}" FILES_MATCHING ${HEADER_PATTERNS})
file(COPY "${ENTT_INCLUDE_DIR}/entt" DESTINATION "${SDK_INCLUDE_DIR}" FILES_MATCHING ${HEADER_PATTERNS})
file(COPY "${JSON_INCLUDE_DIR}/nlohmann" DESTINATION "${SDK_INCLUDE_DIR}" FILES_MATCHING ${HEADER_PATTERNS})
file(COPY "${GLM_DIR}" DESTINATION "${SDK_INCLUDE_DIR}" FILES_MATCHING ${HEADER_PATTERNS})
file(COPY "${MINIAUDIO_HEADER}" DESTINATION "${SDK_INCLUDE_DIR}")

if(DEFINED RUNTIME_IMPORT_LIB AND NOT "${RUNTIME_IMPORT_LIB}" STREQUAL "")
    if(NOT DEFINED SDK_LIB_DIR OR "${SDK_LIB_DIR}" STREQUAL "")
        message(FATAL_ERROR "copy-project-sdk.cmake needs -DSDK_LIB_DIR= with -DRUNTIME_IMPORT_LIB=")
    endif()
    file(REMOVE_RECURSE "${SDK_LIB_DIR}")
    file(MAKE_DIRECTORY "${SDK_LIB_DIR}")
    file(COPY "${RUNTIME_IMPORT_LIB}" DESTINATION "${SDK_LIB_DIR}")
endif()
