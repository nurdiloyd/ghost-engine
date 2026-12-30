# 3.17: `cmake -E rm` in the POST_BUILD steps, CMAKE_MSVC_RUNTIME_LIBRARY and
# CONFIGURE_DEPENDS globs all need it (windows-port.md D3). 3.20: what Jolt
# Physics' own CMake asks for (jolt-physics.md).
cmake_minimum_required(VERSION 3.20)

# The one version number: a whole number on the first line of ghost-engine-source/version.txt, stepped
# forward by ghost-engine-source/next-version.py before a build that is to carry a new one (a build never
# steps it), the branch it was taken on below it. Read here so CMake tooling sees a version too; the bundles
# are stamped and named by the post-build step (bump-version.sh, bump-version.cmake on Windows).
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/ghost-engine-source/version.txt" GHOST_ENGINE_VERSION LIMIT_COUNT 1)
string(STRIP "${GHOST_ENGINE_VERSION}" GHOST_ENGINE_VERSION)

# Every Mac build runs on macOS 26 and later, and on nothing earlier
# (photoreal.md D9): the editor, the runtime, the player and, through
# DeveloperTools::DeploymentTarget, every module the editor builds, so an API
# of macOS 26 needs no @available guard. Set before project(), which reads it,
# and filled in a cache an older configure left empty; export.sh passes its
# own. Nothing else reads it.
if(NOT CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "26.0" CACHE STRING "The oldest macOS this build runs on" FORCE)
endif()

project(GhostEngine VERSION ${GHOST_ENGINE_VERSION})

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# MSVC (windows-port.md D1 and D10). One C runtime for every image, and the
# dynamic one: std::string, std::unique_ptr<IGame> and vtables cross between the
# editor, the runtime DLL and every game module, so they must share one heap.
# Set before any target, the fetched ones included, so all of them take it.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
# UTF-8 source and execution character sets, standard conformance, C++
# exceptions, and a __cplusplus that tells the truth: for cl.exe, and for the
# clang-cl a Mac builds the Windows half with (windows-cross-toolchain.cmake),
# which MSVC is set for too. Quoted: unquoted, CMake splits the list at its
# semicolons before it evaluates the expression.
if(MSVC)
    add_compile_options(
        "$<$<COMPILE_LANGUAGE:CXX>:/utf-8;/permissive-;/EHsc;/Zc:__cplusplus>"
        "$<$<COMPILE_LANGUAGE:C>:/utf-8>"
    )
endif()

# A game project adds this directory to build the engine it runs on. It wants the
# runtime and its dependencies; the editor is an application, and building one
# from inside a game's build tree would write bundles nobody asked for.
option(GHOST_ENGINE_BUILD_EDITOR "Build the Ghost Engine editor application" ON)

include(FetchContent)

# EnTT - Entity Component System (Industry standard, incredibly fast ECS)
FetchContent_Declare(
    entt
    GIT_REPOSITORY https://github.com/skypjack/entt.git
    GIT_TAG        v3.13.0
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(entt)

# nlohmann_json - Standard C++ JSON library 
FetchContent_Declare(
    json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG        v3.11.3
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(json)

# GLM - Mathematics Library
FetchContent_Declare(
    glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG        0.9.9.8
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(glm)

# GLFW - Native Windowing & Input (Replaces Raylib)
FetchContent_Declare(
    glfw
    GIT_REPOSITORY https://github.com/glfw/glfw.git
    GIT_TAG        3.3.8
    GIT_SHALLOW    TRUE
)
set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(glfw)
# GLFW is linked into the engine's runtime and nowhere else, so the window and
# GLFW's state are in one image; the editor's GUI calls that copy (the engine's
# game-ui.md D8). A Windows DLL exports only what it is told to, so GLFW is
# built as GLFW's own switch says for a DLL of it, and its functions are the
# runtime DLL's exports. Elsewhere the runtime exports them as it is.
if(WIN32)
    target_compile_definitions(glfw PRIVATE _GLFW_BUILD_DLL)
endif()

# miniaudio - playback device and audio decoders. Fetched as the single header
# it is, rather than as its repository: the project ships a CMakeLists that
# would build its tests and examples, and none of that belongs in this build.
FetchContent_Declare(
    miniaudio
    URL "https://raw.githubusercontent.com/mackron/miniaudio/0.11.21/miniaudio.h"
    DOWNLOAD_NO_EXTRACT TRUE
)
FetchContent_MakeAvailable(miniaudio)

# stb_dxt - block compression of a project's textures on the decoding workers
# (sands-engine.md E65): BC1 and BC3, BC5 for normal maps. One header, fetched
# as it is at a pinned commit of stb, by its hash.
FetchContent_Declare(
    stbdxt
    URL "https://raw.githubusercontent.com/nothings/stb/48fb1c9709f973041a7e6992d720ac625266cdd3/stb_dxt.h"
    URL_HASH SHA256=8f1a6cc3af7057679a36d32915aff15894521170bcdf95f47c101fdbb1f90500
    DOWNLOAD_NO_EXTRACT TRUE
)
FetchContent_MakeAvailable(stbdxt)

# Jolt Physics - the rigid bodies (jolt-physics.md). Its own CMake, in its
# Build folder, as a static library the runtime links and nothing else names
# (jolt-physics.md D4). Fetched as `jolt`, not by its repository's name: the
# name is in every object's path, and MSVC stops at 260 characters.
#
# Its options, before it is added, because it applies them as it is read and
# its compile definitions are PUBLIC: what includes its headers must be built
# with the same ones (D3). The C runtime every image here shares, not its
# static one. Single precision, and no promise of the same floats on another
# platform. Exceptions and RTTI as the engine has them, since the engine's
# classes derive from Jolt's. Neither link-time optimisation nor warnings as
# errors: nothing else here is built so, and a newer compiler must not stop
# the build on a warning in code this repository cannot edit. No trap on a
# floating-point exception in a process a game's own arithmetic shares. Its
# asserts in a Debug tree and in no other. Its debug renderer in every tree
# that builds an editor (GHOST_JOLT_DEBUG_RENDERER, on by default): the
# editor's Physics button draws what Jolt sees (jolt-physics.md D3, as the
# user widened it on 2026-12-13), and it costs nothing while nothing is drawn;
# the Windows player a development editor carries is built without it
# (ghost-engine-source/CMakeLists, ghost-windows-player). None of its GPU compute, profiler, object
# streams or install rules. Its instruction set is its own default, AVX2 and
# FMA (D3).
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
set(DOUBLE_PRECISION OFF CACHE BOOL "" FORCE)
set(CROSS_PLATFORM_DETERMINISTIC OFF CACHE BOOL "" FORCE)
set(CPP_EXCEPTIONS_ENABLED ON CACHE BOOL "" FORCE)
set(CPP_RTTI_ENABLED ON CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)
set(ENABLE_ALL_WARNINGS OFF CACHE BOOL "" FORCE)
set(FLOATING_POINT_EXCEPTIONS_ENABLED OFF CACHE BOOL "" FORCE)
set(OVERRIDE_CXX_FLAGS OFF CACHE BOOL "" FORCE)
set(GENERATE_DEBUG_SYMBOLS OFF CACHE BOOL "" FORCE)
set(PROFILER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
set(PROFILER_IN_DISTRIBUTION OFF CACHE BOOL "" FORCE)
set(DEBUG_RENDERER_IN_DISTRIBUTION OFF CACHE BOOL "" FORCE)
set(ENABLE_OBJECT_STREAM OFF CACHE BOOL "" FORCE)
set(ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(JPH_USE_DX12 OFF CACHE BOOL "" FORCE)
set(JPH_USE_VK OFF CACHE BOOL "" FORCE)
set(JPH_USE_MTL OFF CACHE BOOL "" FORCE)
set(JPH_USE_CPU_COMPUTE OFF CACHE BOOL "" FORCE)
option(GHOST_JOLT_DEBUG_RENDERER "Build Jolt's debug renderer, which the editor's Physics button draws" ON)
if(GHOST_JOLT_DEBUG_RENDERER)
    set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE ON CACHE BOOL "" FORCE)
else()
    set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
endif()
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(USE_ASSERTS ON CACHE BOOL "" FORCE)
else()
    set(USE_ASSERTS OFF CACHE BOOL "" FORCE)
endif()
FetchContent_Declare(
    jolt
    GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
    GIT_TAG        v5.7.0
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  Build
)
# Optimised in a Debug tree too: the editor a developer runs is a Debug build,
# and a solver at -O0 is several times slower than itself. A directory takes
# the flags as they stand when it is added, so they are changed for the time
# Jolt's is and put back: under cl.exe /RTC1 goes, which forbids /O2, and the
# Debug C runtime stays.
set(GHOST_CXX_FLAGS_DEBUG_BEFORE_JOLT "${CMAKE_CXX_FLAGS_DEBUG}")
if(MSVC)
    string(REPLACE "/RTC1" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
    string(REPLACE "/Od" "/O2" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
    string(REPLACE "/Ob0" "/Ob2" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
else()
    set(CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG} -O2")
endif()
# Jolt picks its instruction set under cl.exe only where a Visual Studio
# generator has named the platform; under Ninja nothing does, and it would be
# built for SSE2 with none of its JPH_USE_* definitions. Named for the time it
# is read, when the target is 64-bit x86.
if(MSVC AND CMAKE_SIZEOF_VOID_P EQUAL 8 AND NOT CMAKE_VS_PLATFORM_NAME
   AND NOT CMAKE_SYSTEM_PROCESSOR MATCHES "ARM64|aarch64")
    set(CMAKE_VS_PLATFORM_NAME "x64")
    set(GHOST_NAMED_PLATFORM_FOR_JOLT TRUE)
endif()
FetchContent_MakeAvailable(jolt)
if(GHOST_NAMED_PLATFORM_FOR_JOLT)
    unset(CMAKE_VS_PLATFORM_NAME)
endif()
set(CMAKE_CXX_FLAGS_DEBUG "${GHOST_CXX_FLAGS_DEBUG_BEFORE_JOLT}")
if(WIN32)
    # A Release build keeps its debug information in its objects, as the
    # engine's own do (sands-engine.md E11), so a crash names Jolt's functions.
    target_compile_options(Jolt PRIVATE $<$<CONFIG:Release>:/Z7>)
endif()

# Opus - the codec a voice goes over a room's line in (VoiceService), by its
# own CMake as a static library the runtime links and nothing else names. The
# release's archive, by the hash its authors publish. Its neural parts (DRED,
# OSCE) stay off, as they are by default. Fetched before RNNoise, which has
# files of the same names and none of the same functions.
set(OPUS_INSTALL_PKG_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
set(OPUS_INSTALL_CMAKE_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    opus
    URL      "https://github.com/xiph/opus/releases/download/v1.5.2/opus-1.5.2.tar.gz"
    URL_HASH SHA256=65c1d2f78b9f2fb20082c38cbe47c951ad5839345876e46941612ee87f9a7ce1
)
FetchContent_MakeAvailable(opus)

# RNNoise - takes what is not a voice out of a microphone's sound, and says
# how surely there is one in it (VoiceCleaner). Its release has no CMake: the
# library's own sources are listed here, for the AVX2 every processor that
# runs Jolt's build has, so its choosing between instruction sets as it runs
# is left out.
FetchContent_Declare(
    rnnoise
    URL      "https://github.com/xiph/rnnoise/releases/download/v0.2/rnnoise-0.2.tar.gz"
    URL_HASH SHA256=90fce4b00b9ff24c08dbfe31b82ffd43bae383d85c5535676d28b0a2b11c0d37
)
FetchContent_MakeAvailable(rnnoise)
add_library(rnnoise STATIC
    "${rnnoise_SOURCE_DIR}/src/denoise.c"
    "${rnnoise_SOURCE_DIR}/src/rnn.c"
    "${rnnoise_SOURCE_DIR}/src/pitch.c"
    "${rnnoise_SOURCE_DIR}/src/kiss_fft.c"
    "${rnnoise_SOURCE_DIR}/src/celt_lpc.c"
    "${rnnoise_SOURCE_DIR}/src/nnet.c"
    "${rnnoise_SOURCE_DIR}/src/nnet_default.c"
    "${rnnoise_SOURCE_DIR}/src/parse_lpcnet_weights.c"
    "${rnnoise_SOURCE_DIR}/src/rnnoise_data.c"
    "${rnnoise_SOURCE_DIR}/src/rnnoise_tables.c"
)
target_include_directories(rnnoise PUBLIC "${rnnoise_SOURCE_DIR}/include" PRIVATE "${rnnoise_SOURCE_DIR}/src")
target_compile_definitions(rnnoise PRIVATE _USE_MATH_DEFINES)
if(MSVC AND NOT CMAKE_SYSTEM_PROCESSOR MATCHES "ARM64|aarch64")
    target_compile_options(rnnoise PRIVATE /arch:AVX2)
endif()
# Optimised in a Debug tree too, as Jolt is: a voice is worked on a hundred
# times a second.
foreach(voice_library opus rnnoise)
    if(MSVC)
        target_compile_options(${voice_library} PRIVATE $<$<CONFIG:Release>:/Z7>)
    else()
        target_compile_options(${voice_library} PRIVATE $<$<CONFIG:Debug>:-O2>)
    endif()
endforeach()

# Sparkle - the editor's updater on macOS (auto-update.md). The release's
# archive as it is, pinned by its hash: the framework the editor links and
# carries, and the tools that sign an update (bin/sign_update) and make the
# key (bin/generate_keys). The editor only; a game and its player never link it.
if(APPLE AND GHOST_ENGINE_BUILD_EDITOR)
    FetchContent_Declare(
        sparkle
        URL      "https://github.com/sparkle-project/Sparkle/releases/download/2.10.0/Sparkle-2.10.0.tar.xz"
        URL_HASH SHA256=c2bf58aa8387266ac179357b1415d6f2635f044da8be41042af32425dae6da0c
    )
    FetchContent_MakeAvailable(sparkle)
endif()

# Modules. Each one owns its sources, include directories and assets; this file
# only fetches the shared dependencies and stitches the modules together.

# Vendored GL loader, generated by glad. Both modules below include it, so it is
# declared here rather than inside either of them. Nothing links the target:
# glad.c is compiled into the runtime, the one image that owns the GL function
# table, and the target is kept for its include directory (windows-port.md D2).
add_subdirectory(ghost-engine-source/src/Plugins/glad EXCLUDE_FROM_ALL)

# BendGUI knows nothing about the engine; the editor links it. It is
# bend-gui/bend-gui-source/, the bend-gui repository being a git
# submodule (github.com/nurdiloyd/bend-gui), shared with Ghost Todo, built here
# HOSTED: an OBJECT library compiled into the editor against the runtime's GLFW
# and glad table, which it imports (its CMakeLists says what that needs).
set(BEND_GUI_HOSTED ON CACHE BOOL "BendGUI is compiled into the editor against the runtime's GLFW and glad" FORCE)
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/bend-gui/bend-gui-source/CMakeLists.txt")
    message(FATAL_ERROR "bend-gui is empty: it is a git submodule. Run "
                        "`git submodule update --init` (export-debug.sh and dev.py build do it themselves).")
endif()
add_subdirectory(bend-gui/bend-gui-source)

add_subdirectory(ghost-engine-source)
