# Ghost Engine, in two halves.
#
# `ghost-engine-runtime` is the engine: the window, the clock, the platform
# shell, the log, audio, input, GL, the game host and the world a project's game
# can be (SceneGame, with its SceneService and SceneRenderer). It is a SHARED
# library on purpose. The editor, every game module loaded at runtime and every
# player built from a game project must share ONE copy of its static state — the
# service locators, Input's latched keys, the play flag, GLFW's — and a static
# library linked into each of them would give each its own.
#
# `${PROJECT_NAME}` is the editor application, and the only target here that
# produces a bundle. It links the runtime and adds what only an editor has: the
# AI service, the project store and the UI, drawn with BendGUI, which only the
# editor links (game-ui.md D1, D8). A game project configures this directory
# with GHOST_ENGINE_BUILD_EDITOR off and gets the runtime alone.

# The optimised development editor (editor-performance.md M1, M4): a Release
# tree built as a development editor is, and on Windows the daily one, since
# the Debug build costs 2 to 27 times its work a frame (M3). `dev.py build`
# configures it, in a build tree of its own, as "GE <n> - Dev": the " - Dev"
# marker gives it the checkout's workspace. It carries the agent server and
# the Debug build's test hooks, so every command and test that drives a
# development editor drives it, and it builds a project's module against its
# own C runtime, /MD at iterator-debug level 0 (ProjectBuilder). Its exports
# ship the carried Windows player, as a Debug editor's do, never the editor's
# own runtime with its unauthenticated server. The Debug tree stays for the
# debugger (`dev.py build --debug`), as "GE <n> - Dev Debug" on Windows; on
# a Mac, Debug is still the development build. Windows only, for now.
option(GHOST_OPTIMIZED_EDITOR "Build the editor optimised (Release) with the agent server: editor-performance.md M1" OFF)
if(GHOST_OPTIMIZED_EDITOR AND NOT WIN32)
    message(FATAL_ERROR "GHOST_OPTIMIZED_EDITOR is built on Windows only (editor-performance.md M1).")
endif()
if(GHOST_OPTIMIZED_EDITOR AND NOT CMAKE_BUILD_TYPE STREQUAL "Release")
    message(FATAL_ERROR "GHOST_OPTIMIZED_EDITOR is a Release tree: configure it with -DCMAKE_BUILD_TYPE=Release.")
endif()
# Whether this tree's editor is a development one: Debug, or the optimised one.
if(CMAKE_BUILD_TYPE STREQUAL "Debug" OR GHOST_OPTIMIZED_EDITOR)
    set(GHOST_DEVELOPMENT_EDITOR TRUE)
else()
    set(GHOST_DEVELOPMENT_EDITOR FALSE)
endif()
set(GHOST_DEVELOPMENT_CONFIG "$<OR:$<CONFIG:Debug>,$<BOOL:${GHOST_OPTIMIZED_EDITOR}>>")
# The shipping Windows editor answers agents as the development one does, its
# agent server and its test hooks compiled into its runtime (drive-exports.md
# D5, the user's word of 2026-12-13): so it carries the Windows player its
# exports ship, built apart without a server (ghost-windows-player below), as
# the optimised development editor does. That sub-build is itself a shipping
# tree, and is configured with this OFF. Windows only, for now.
option(GHOST_SHIPPING_AGENT_SERVER "Give the shipping Windows editor the agent server: drive-exports.md D5" ON)
if(WIN32 AND NOT CMAKE_CROSSCOMPILING AND NOT GHOST_DEVELOPMENT_EDITOR AND GHOST_SHIPPING_AGENT_SERVER)
    set(GHOST_SHIPPING_EDITOR_SERVER TRUE)
else()
    set(GHOST_SHIPPING_EDITOR_SERVER FALSE)
endif()
# Whether this tree's editor has the agent server: every development editor,
# and the shipping Windows one above.
if(GHOST_DEVELOPMENT_EDITOR OR GHOST_SHIPPING_EDITOR_SERVER)
    set(GHOST_EDITOR_AGENT_SERVER TRUE)
else()
    set(GHOST_EDITOR_AGENT_SERVER FALSE)
endif()
set(GHOST_AGENT_SERVER_CONFIG "$<OR:${GHOST_DEVELOPMENT_CONFIG},$<BOOL:${GHOST_SHIPPING_EDITOR_SERVER}>>")

# CONFIGURE_DEPENDS: a new source file is picked up by the next build, without
# a reconfigure.
file(GLOB_RECURSE ENGINE_RUNTIME_SOURCES CONFIGURE_DEPENDS "src/Runtime/*.cpp")
file(GLOB_RECURSE ENGINE_EDITOR_SOURCES CONFIGURE_DEPENDS "src/Editor/*.cpp")

# The files that are one platform's half of something (windows-port.md D11):
# taken out of the globs and put back for the platform they are for. The .mm
# files are Objective-C++ and exist on macOS alone.
set(ENGINE_POSIX_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/Runtime/Infrastructure/ProcessPosix.cpp")
set(ENGINE_WINDOWS_RUNTIME_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/Runtime/Infrastructure/ProcessWin32.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Runtime/Infrastructure/VideoEncoderWin32.cpp")
# The video encoder where there is neither Media Foundation nor AVFoundation
# (screen-recording.md D3): VideoEncoderWin32.cpp is Windows' half, and
# VideoEncoderMacOS.mm, which the .mm glob takes in, the Mac's.
set(ENGINE_NO_VIDEO_ENCODER_RUNTIME_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Runtime/Infrastructure/VideoEncoderNone.cpp")
set(ENGINE_WINDOWS_EDITOR_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Editor/Contexts/Editor/Services/LocalDataServiceWindows.cpp")
# The updater where Sparkle is not: UpdateServiceMacOS.mm is its macOS half.
set(ENGINE_NO_SPARKLE_EDITOR_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Editor/Contexts/Editor/Services/UpdateServiceNone.cpp")
# The window's system half where there is no Cocoa: NativeWindowMacOS.mm is
# its macOS half (sands-engine.md E10).
set(ENGINE_NO_COCOA_RUNTIME_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Runtime/Infrastructure/Bridges/NativeWindowNone.cpp")
list(REMOVE_ITEM ENGINE_RUNTIME_SOURCES ${ENGINE_POSIX_SOURCES} ${ENGINE_WINDOWS_RUNTIME_SOURCES}
     ${ENGINE_NO_COCOA_RUNTIME_SOURCES} ${ENGINE_NO_VIDEO_ENCODER_RUNTIME_SOURCES})
list(REMOVE_ITEM ENGINE_EDITOR_SOURCES ${ENGINE_WINDOWS_EDITOR_SOURCES} ${ENGINE_NO_SPARKLE_EDITOR_SOURCES})
if(WIN32)
    list(APPEND ENGINE_RUNTIME_SOURCES ${ENGINE_WINDOWS_RUNTIME_SOURCES})
    list(APPEND ENGINE_EDITOR_SOURCES ${ENGINE_WINDOWS_EDITOR_SOURCES})
else()
    list(APPEND ENGINE_RUNTIME_SOURCES ${ENGINE_POSIX_SOURCES})
endif()
if(NOT WIN32 AND NOT APPLE)
    list(APPEND ENGINE_RUNTIME_SOURCES ${ENGINE_NO_VIDEO_ENCODER_RUNTIME_SOURCES})
endif()
if(NOT APPLE)
    list(APPEND ENGINE_EDITOR_SOURCES ${ENGINE_NO_SPARKLE_EDITOR_SOURCES})
    list(APPEND ENGINE_RUNTIME_SOURCES ${ENGINE_NO_COCOA_RUNTIME_SOURCES})
endif()
if(APPLE)
    file(GLOB_RECURSE ENGINE_RUNTIME_OBJCXX_SOURCES CONFIGURE_DEPENDS "src/Runtime/*.mm")
    file(GLOB_RECURSE ENGINE_EDITOR_OBJCXX_SOURCES CONFIGURE_DEPENDS "src/Editor/*.mm")
    list(APPEND ENGINE_RUNTIME_SOURCES ${ENGINE_RUNTIME_OBJCXX_SOURCES})
    list(APPEND ENGINE_EDITOR_SOURCES ${ENGINE_EDITOR_OBJCXX_SOURCES})
    # The video encoder's writer, input and adaptor are held under ARC, as
    # the path tracer's objects are.
    set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/src/Runtime/Infrastructure/VideoEncoderMacOS.mm"
        PROPERTIES COMPILE_OPTIONS "-fobjc-arc;-Werror=unguarded-availability-new")
endif()

# The path tracer's two halves (path-tracing.md D2): Metal on macOS, and none —
# a path-traced scene drawn raster — everywhere else. `none` on macOS builds the
# half Windows builds, which is how a Mac checks that it still compiles.
if(APPLE)
    set(GHOST_RAY_TRACING_BACKEND "metal" CACHE STRING "The path tracer's half: metal or none")
else()
    set(GHOST_RAY_TRACING_BACKEND "none" CACHE STRING "The path tracer's half: none")
endif()
# A Windows Release build keeps its debug information (sands-engine.md E11):
# a crash's minidump (CrashReports) names a module and an address, and only
# the build's .pdb turns those into a function and a line. /Z7 keeps it in the
# objects, so no mspdbsrv is shared between the compiler's jobs; the linker
# writes the .pdb beside each image and, with /OPT:REF and /OPT:ICF asked for
# again (/DEBUG turns them off), the image itself is what it was. The .pdb is
# the developer's and never goes into an export: an export lays the ones of
# what it ships in a folder beside it.
if(WIN32)
    add_compile_options($<$<CONFIG:Release>:/Z7>)
    add_link_options($<$<CONFIG:Release>:/DEBUG> $<$<CONFIG:Release>:/OPT:REF> $<$<CONFIG:Release>:/OPT:ICF>)
endif()
set(ENGINE_RAY_TRACING_METAL_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Runtime/Contexts/Services/RayTracingServiceMacOS.mm"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Runtime/Contexts/Game/PathTracerMetal.mm"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Runtime/Contexts/Game/FrameInterpolationMetal.mm")
set(ENGINE_RAY_TRACING_NONE_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Runtime/Contexts/Services/RayTracingServiceNone.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Runtime/Contexts/Game/PathTracerNone.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Runtime/Contexts/Game/FrameInterpolationNone.cpp")
list(REMOVE_ITEM ENGINE_RUNTIME_SOURCES ${ENGINE_RAY_TRACING_METAL_SOURCES} ${ENGINE_RAY_TRACING_NONE_SOURCES})
if(GHOST_RAY_TRACING_BACKEND STREQUAL "metal")
    list(APPEND ENGINE_RUNTIME_SOURCES ${ENGINE_RAY_TRACING_METAL_SOURCES})
    # Its objects are held under ARC, which nothing else in the build uses.
    # Every build runs on macOS 26 and later (photoreal.md D9), so an API newer
    # than that, unguarded by @available, is an error here rather than a crash
    # there.
    set_source_files_properties(${ENGINE_RAY_TRACING_METAL_SOURCES}
        PROPERTIES COMPILE_OPTIONS "-fobjc-arc;-Werror=unguarded-availability-new")
else()
    list(APPEND ENGINE_RUNTIME_SOURCES ${ENGINE_RAY_TRACING_NONE_SOURCES})
endif()

# The physical sky's tables are computed on the CPU whenever a scene's sky or
# sun changes (Atmosphere.cpp, photoreal.md M2a): optimised in every build,
# or a Debug editor's frame stalls for a second each time instead of 80 ms.
# Likewise the specular albedo table the tracer's kernels are compiled with
# (SpecularAlbedo.cpp, M3a): 167 ms at -O0. And a ground layer's marks paired
# with how deep each is pressed for the GPU (GroundLayerMarkPairs.cpp,
# sands-engine.md E19e): a chunk coming near was 13 ms of a frame at -O0.
# And a ground layer's texels straightened for its round edge
# (GroundLayerStraight.cpp, E57), a chunk of them at a time too. And a
# heightfield's fine window baked for the GPU (HeightfieldFine.cpp, E58), a
# few thousand texels a frame while a game blends a change in. And a
# project's textures block compressed as they load (TextureCompression.cpp,
# E65). And a heightfield's detail baked into its texels and bounded
# (HeightfieldDetailTexels.cpp, E82), a hundred thousand samples a frame
# while a game's ground changes every tick near the camera. Under cl.exe
# those four files optimise themselves, by pragmas round their functions,
# since a Debug tree's /RTC1 forbids /O2 (E58); the others are left as the
# tree compiles them there.
if(NOT MSVC)
    set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/src/Runtime/Contexts/Game/Atmosphere.cpp"
                                "${CMAKE_CURRENT_SOURCE_DIR}/src/Runtime/Contexts/Game/SpecularAlbedo.cpp"
                                "${CMAKE_CURRENT_SOURCE_DIR}/src/Runtime/Contexts/Game/GroundLayerMarkPairs.cpp"
                                "${CMAKE_CURRENT_SOURCE_DIR}/src/Runtime/Contexts/Game/GroundLayerStraight.cpp"
                                "${CMAKE_CURRENT_SOURCE_DIR}/src/Runtime/Contexts/Game/HeightfieldFine.cpp"
                                "${CMAKE_CURRENT_SOURCE_DIR}/src/Runtime/Contexts/Game/HeightfieldDetailTexels.cpp"
                                "${CMAKE_CURRENT_SOURCE_DIR}/src/Runtime/Infrastructure/TextureCompression.cpp"
        PROPERTIES COMPILE_OPTIONS "-O2")
endif()

# glad.c is compiled here and nowhere else: the runtime is the one image that
# owns the GL function table, as it owns GLFW and the window (windows-port.md D2).
# What every runtime this build makes is, whatever it is optimised for.
function(ghost_configure_runtime target)
    # PUBLIC where a game module or the editor compiles against it: those headers
    # reach them through the runtime rather than repeating the list. GLFW is
    # linked into the runtime and nowhere else, so it is PRIVATE, and its
    # include directory is passed on by hand; the editor's GUI calls the
    # runtime's copy (the top level's CMakeLists). BendGUI is not the runtime's
    # (game-ui.md D8): only stb's headers are taken from beside it, for the
    # runtime's own static stb_truetype and stb_image (Font.cpp,
    # TextureLoader.cpp).
    target_include_directories(${target} PUBLIC
        src/Runtime
        "${miniaudio_SOURCE_DIR}"
        $<TARGET_PROPERTY:glad,INTERFACE_INCLUDE_DIRECTORIES>
        $<TARGET_PROPERTY:glfw,INTERFACE_INCLUDE_DIRECTORIES>
    )
    target_include_directories(${target} PRIVATE "${BEND_GUI_STB_DIR}" "${stbdxt_SOURCE_DIR}")
    target_link_libraries(${target} PUBLIC EnTT::EnTT nlohmann_json::nlohmann_json glm)
    target_link_libraries(${target} PRIVATE glfw)
    # Jolt Physics, in the runtime and named nowhere else: PRIVATE, so its
    # headers and its definitions reach the runtime's own sources and no game
    # module's (jolt-physics.md D4).
    target_link_libraries(${target} PRIVATE Jolt)
    # The voice's codec and its cleaning (VoiceService), as private.
    target_link_libraries(${target} PRIVATE opus rnnoise)

    # The agent protocol: a loopback server with no authentication at all, so it is
    # in editors and the dev exports that ask for it and in no game that ships (drive-exports.md
    # D1, D5): the editor's Debug runtime, the optimised development editor's and
    # the shipping Windows editor's (above), and the development runtime below. A
    # shipped game's runtime, the carried Windows player's, has none of its code.
    # The test hooks (X-Ghost-As-User, set_window_visible, physics_selftest,
    # set_path_tracing_debug, GHOST_KEPT_MODULES) go with the editor's server, the
    # shipping editor's too (D5, widened 2026-12-13), never with an export's.
    target_compile_definitions(${target} PUBLIC $<${GHOST_AGENT_SERVER_CONFIG}:GHOST_AGENT_SERVER>
                                                $<${GHOST_AGENT_SERVER_CONFIG}:GHOST_DEBUG_HOOKS>)

    if(APPLE)
        # CoreAudio, AudioToolbox and CoreFoundation are miniaudio's CoreAudio backend.
        target_link_libraries(${target} PUBLIC "-framework OpenGL" "-framework Cocoa" "-framework IOKit" "-framework CoreVideo" "-framework Metal" "-framework MetalKit" "-framework QuartzCore" "-framework CoreAudio" "-framework AudioToolbox" "-framework CoreFoundation")
        # AVFoundation and CoreMedia write a recording's video (screen-recording.md
        # D2, VideoEncoderMacOS.mm); nothing outside the runtime names them.
        target_link_libraries(${target} PRIVATE "-framework AVFoundation" "-framework CoreMedia")
        if(GHOST_RAY_TRACING_BACKEND STREQUAL "metal")
            # The path tracer's denoiser, upscalers and the surfaces it shares with
            # GL, which nothing outside the runtime names.
            target_link_libraries(${target} PRIVATE "-framework MetalPerformanceShaders" "-framework MetalFX"
                                                    "-framework IOSurface")
        endif()
    elseif(WIN32)
        # A Windows DLL exports nothing unless told (windows-port.md D2). Every
        # function is exported; the classes a module derives from, and data, carry
        # GHOST_API as well. glad's table is exported by glad's own switch, so the
        # vendored header is never edited: _BUILD here, the import side everywhere
        # that compiles against the runtime. GLFW's functions are exported by
        # GLFW's own switch, set on its target (the top level's CMakeLists).
        set_target_properties(${target} PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
        target_compile_definitions(${target}
            PRIVATE GHOST_RUNTIME_EXPORTS GLAD_GLAPI_EXPORT_BUILD
            PUBLIC GLAD_GLAPI_EXPORT WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS _WIN32_WINNT=0x0A00
        )
        # ws2_32 is the agent server's (cpp-httplib), dwmapi the dark caption's.
        # opengl32 is never linked: GLFW loads it, and glad takes every entry point
        # from glfwGetProcAddress. miniaudio loads its own backends.
        target_link_libraries(${target} PUBLIC ws2_32 user32 gdi32 shell32 ole32 dwmapi)
        # dbghelp writes a crash's minidump (CrashReports, sands-engine.md E11).
        target_link_libraries(${target} PRIVATE dbghelp)
        # setupapi lists the graphics cards and their drivers (GraphicsCards).
        target_link_libraries(${target} PRIVATE setupapi)
        # winhttp sends a game's crash reports to its makers (ReportSender).
        target_link_libraries(${target} PRIVATE winhttp)
        # Media Foundation, Windows' own, which writes a recording's video
        # (screen-recording.md D2); nothing outside the runtime names it.
        target_link_libraries(${target} PRIVATE mfplat mfreadwrite mfuuid)
    endif()
endfunction()

add_library(ghost-engine-runtime SHARED ${ENGINE_RUNTIME_SOURCES} src/Plugins/glad/src/glad.c)
ghost_configure_runtime(ghost-engine-runtime)

# The registry and the physics world are reconciled for every body every
# substep (SceneBodies, jolt-physics.md D7), through entt's and glm's small
# functions: left out of line, as a Debug tree leaves everything, that walk
# costs more than the step it serves (3 microseconds a body where the solver
# takes one). So this one source is inlined and optimised in a Debug tree too,
# as Jolt itself is; the file turns its own runtime checks off, which MSVC
# will not have beside optimisation.
if(MSVC)
    set_source_files_properties(src/Runtime/Contexts/Game/SceneBodies.cpp PROPERTIES
        COMPILE_OPTIONS "$<$<CONFIG:Debug>:/Ob2>")
endif()

# The runtime a dev export that asks for the agent server carries (ExportSettings,
# drive-exports.md M3, D1 b): the
# same sources with the agent server compiled in and a token on it, under the
# same name, so the player and a game module bind to it as to the other and an
# export swaps one file for the other. Built on a Mac, for the Mac, and in
# every Windows Release tree: the Mac's cross-build and the Windows editor's
# export kit (both below), each making both DLLs, so they carry one toolchain
# stamp. A Windows Debug tree has none: its runtime is a Debug one, which
# exports never carry.
#
# In a Debug build it is also the runtime the editor's player carries, so every
# Debug export is a dev one: the Debug runtime runs at -O0, and a game
# exported with it spent two thirds of its frame outside the GPU (photoreal.md
# M1), so this one is -O2. It keeps the asserts, and with them every struct's
# layout. In a Release build it is a second compile, carried beside the
# shipping runtime, which is the player's own. A Windows editor with the
# agent server has none: its exports take the carried player's (below).
if(APPLE OR (WIN32 AND NOT CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT GHOST_EDITOR_AGENT_SERVER))
    add_library(ghost-engine-runtime-development SHARED ${ENGINE_RUNTIME_SOURCES} src/Plugins/glad/src/glad.c)
    ghost_configure_runtime(ghost-engine-runtime-development)
    target_compile_definitions(ghost-engine-runtime-development PUBLIC GHOST_AGENT_SERVER GHOST_AGENT_TOKEN)
    if(NOT WIN32)
        target_compile_options(ghost-engine-runtime-development PRIVATE $<$<CONFIG:Debug>:-O2>)
    endif()
    set_target_properties(ghost-engine-runtime-development PROPERTIES
        OUTPUT_NAME ghost-engine-runtime
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/development-runtime"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/development-runtime"
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/development-runtime"
    )
endif()
if(APPLE AND CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(GHOST_PLAYER_RUNTIME ghost-engine-runtime-development)
else()
    set(GHOST_PLAYER_RUNTIME ghost-engine-runtime)
endif()

# What a game compiles against, and nothing it links.
#
# A game module is opened by a host that already has the runtime loaded, so the
# module must not carry a runtime of its own: linking one would put a second copy
# of every static in the process — the service locators, Input's latched keys,
# BendGUI's frame state — and the symptoms of that are unreadable. The module
# takes headers from here and leaves its engine symbols undefined, and dyld binds
# them to the host's runtime when it is loaded.
#
# A player links `ghost-engine-runtime` directly instead: there is no host, so
# there is nothing to share with.
#
# BendGUI is not among them: it is the editor's GUI, and a game draws its
# screens as objects (game-ui.md D1, D8).
add_library(ghost-engine-api INTERFACE)
target_include_directories(ghost-engine-api INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Runtime"
    "${miniaudio_SOURCE_DIR}"
    $<TARGET_PROPERTY:glad,INTERFACE_INCLUDE_DIRECTORIES>
)
# Header-only every one of them, so this adds includes and no objects.
target_link_libraries(ghost-engine-api INTERFACE EnTT::EnTT nlohmann_json::nlohmann_json glm)

if(WIN32)
    # A DLL cannot leave its engine symbols for the loader to find: on Windows
    # a module links the runtime's import library, and the GL table is imported
    # from it (windows-port.md D2).
    target_link_libraries(ghost-engine-api INTERFACE ghost-engine-runtime)
    target_compile_definitions(ghost-engine-api INTERFACE GLAD_GLAPI_EXPORT)
endif()

# The entry point of a shipped game: the runtime, one game and a loop. A game
# project links this beside its own sources and gets an application; the
# GhostCreateGame the module macro defined is resolved at link time here, because
# a player has exactly one game and knows which.
add_library(ghost-player-main STATIC src/Player/PlayerMain.cpp src/Player/PlayerSplash.cpp src/Player/PlayerSystem.cpp
            src/Player/SteamPlatform.cpp src/Player/SteamRooms.cpp src/Player/AccountSaves.cpp
            src/Player/LoadingDots.cpp)
target_link_libraries(ghost-player-main PUBLIC ghost-engine-runtime)
if(WIN32)
    # The splash's loading dots, turned by Windows' own compositor (LoadingDots).
    target_link_libraries(ghost-player-main PUBLIC d3d11 dcomp)
endif()

if(NOT GHOST_ENGINE_BUILD_EDITOR)
    return()
endif()

# The two layouts (windows-port.md D3). On macOS an application is a bundle and
# its executable sits in Contents/MacOS, so the runtime and the resources are a
# level up from it. On Windows it is a folder named like the bundle, holding
# the executable with the runtime DLL beside it and Resources/ inside. Every
# path below is formed from these, relative to the executable's directory, and
# on macOS each one expands to the path this file always used.
if(APPLE)
    set(GHOST_RUNTIME_SUBDIR "../Frameworks")
    set(GHOST_RESOURCES_SUBDIR "../Resources")
    set(GHOST_PLAYER_DIR_NAME "GhostPlayer.app")
    set(GHOST_PLAYER_APP_DIR "$<TARGET_BUNDLE_DIR:GhostPlayer>")
else()
    set(GHOST_RUNTIME_SUBDIR ".")
    set(GHOST_RESOURCES_SUBDIR "Resources")
    set(GHOST_PLAYER_DIR_NAME "GhostPlayer")
    set(GHOST_PLAYER_APP_DIR "$<TARGET_FILE_DIR:GhostPlayer>")
endif()

if(WIN32)
    # What a Windows executable carries besides its code: an icon and a version
    # block (GhostEngine.rc.in), the manifest that makes it UTF-8 and long-path
    # aware (GhostEngine.manifest, merged by the linker with its own), and the
    # GUI subsystem — a console window would take the focus from the window the
    # agent's screenshots read — entered through the ordinary main().
    function(ghost_windows_executable target description)
        set(GHOST_RC_ICON "${CMAKE_CURRENT_SOURCE_DIR}/assets/GhostEngine.ico")
        set(GHOST_RC_DESCRIPTION "${description}")
        set(GHOST_RC_NAME "${description}")
        configure_file("${CMAKE_CURRENT_SOURCE_DIR}/GhostEngine.rc.in" "${CMAKE_CURRENT_BINARY_DIR}/${target}.rc" @ONLY)
        # The resource compiler does not tell Ninja what a .rc reads: without
        # this a new icon stays out of every tree already built.
        set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/${target}.rc" PROPERTIES OBJECT_DEPENDS "${GHOST_RC_ICON}")
        target_sources(${target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/${target}.rc"
                                         "${CMAKE_CURRENT_SOURCE_DIR}/GhostEngine.manifest")
        set_target_properties(${target} PROPERTIES WIN32_EXECUTABLE TRUE)
        if(MSVC)
            target_link_options(${target} PRIVATE /ENTRY:mainCRTStartup)
        endif()
    endfunction()
endif()

# The player a project the editor builds exports as (every-project-native.md
# D9): no game linked in, the project's module opened from its own PlugIns.
# Built here and copied into the editor's bundle below, so exporting is a copy
# of this, the project's data and its module, and a signature.
add_executable(GhostPlayer MACOSX_BUNDLE src/Player/ModulePlayerGame.cpp)
target_link_libraries(GhostPlayer PRIVATE ghost-player-main)
set_target_properties(GhostPlayer PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/player"
    MACOSX_BUNDLE_BUNDLE_NAME "Ghost Player"
    BUILD_WITH_INSTALL_RPATH TRUE
    INSTALL_RPATH "@executable_path/../Frameworks"
)
if(WIN32)
    # A folder of its own, the Windows counterpart of GhostPlayer.app, which the
    # editor's build copies whole.
    set(GHOST_PLAYER_FOLDER "${CMAKE_CURRENT_BINARY_DIR}/player/GhostPlayer")
    set_target_properties(GhostPlayer PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${GHOST_PLAYER_FOLDER}")
    ghost_windows_executable(GhostPlayer "Ghost Player")

    # The runtime beside it, copied whenever the runtime itself is linked. The
    # player's own post-build copy below runs only when GhostPlayer.exe is
    # linked, and on Windows that is not every time the runtime changes: the
    # player links the import library, which a change that leaves the exports
    # as they were does not rewrite. The folder then kept the runtime of an
    # earlier build, and an export copied it beside a module built for the
    # newer one: where the two differed in GHOST_MODULE_ABI_VERSION the game
    # never left its splash. The folder is named outright, since
    # $<TARGET_FILE_DIR:GhostPlayer> here would make the runtime depend on the
    # player that depends on it.
    add_custom_command(TARGET ${GHOST_PLAYER_RUNTIME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${GHOST_PLAYER_FOLDER}"
        COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:${GHOST_PLAYER_RUNTIME}> "${GHOST_PLAYER_FOLDER}/"
        VERBATIM
    )
endif()

# A development export's own MCP server (project-skills.md M3, D3): a console
# program, ghost-agent.exe, that an agent's client runs from the export's
# .mcp.json to start, drive and read the export's player and its skills. It
# links no runtime, only cpp-httplib and nlohmann_json, and the C++ runtime
# statically, since it sits in the export's .claude/ apart from the DLLs
# beside the player. Built with the player, so the Windows kit, which asks for
# the player alone, makes it too; carried in windows-x64/development-tools/.
if(WIN32)
    add_executable(ghost-agent src/AgentBridge/AgentBridgeMain.cpp)
    target_include_directories(ghost-agent PRIVATE src/Runtime/Plugins)
    target_link_libraries(ghost-agent PRIVATE nlohmann_json::nlohmann_json ws2_32)
    target_compile_definitions(ghost-agent PRIVATE _CRT_SECURE_NO_WARNINGS _WIN32_WINNT=0x0A00)
    set_target_properties(ghost-agent PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/development-tools"
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    )
    add_dependencies(GhostPlayer ghost-agent)
endif()

add_dependencies(GhostPlayer ${GHOST_PLAYER_RUNTIME})
if(TARGET ghost-engine-runtime-development)
    # Built with the player, so the Windows cross-build, which asks for the
    # player alone, makes it too.
    add_dependencies(GhostPlayer ghost-engine-runtime-development)
endif()

# What it needs to run standing on its own: the runtime beside it, and the
# runtime's own font that a TextRenderer is drawn in (Constants::WorldFont,
# ui-objects.md D8). No GUI's: a player links none (game-ui.md D8). The notices
# go with it too: an exported game is a copy of this player, carrying the same
# libraries and fonts.
add_custom_command(TARGET GhostPlayer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:GhostPlayer>/${GHOST_RESOURCES_SUBDIR}
    # A tree built before game-ui.md M5 left BendGUI's assets here, which an
    # export would carry.
    COMMAND ${CMAKE_COMMAND} -E rm -rf $<TARGET_FILE_DIR:GhostPlayer>/${GHOST_RESOURCES_SUBDIR}/bend-gui-source
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/THIRD_PARTY_NOTICES.txt $<TARGET_FILE_DIR:GhostPlayer>/${GHOST_RESOURCES_SUBDIR}/
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:GhostPlayer>/${GHOST_RUNTIME_SUBDIR}
    COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:${GHOST_PLAYER_RUNTIME}> $<TARGET_FILE_DIR:GhostPlayer>/${GHOST_RUNTIME_SUBDIR}/
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:GhostPlayer>/${GHOST_RESOURCES_SUBDIR}/ghost-engine-source/assets
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts $<TARGET_FILE_DIR:GhostPlayer>/${GHOST_RESOURCES_SUBDIR}/ghost-engine-source/assets/fonts
    # The agent's pointer, drawn over a game an agent drives (AgentOverlay,
    # drive-exports.md M4).
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:GhostPlayer>/${GHOST_RESOURCES_SUBDIR}/ghost-engine-source/assets/icons
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/icon-cursor-2.png
            ${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/icon-cursor-2-shadow.png
            $<TARGET_FILE_DIR:GhostPlayer>/${GHOST_RESOURCES_SUBDIR}/ghost-engine-source/assets/icons/
    # "Made with Ghost Engine", the opening every exported game shows
    # (PlayerSplash), and the face of what it says under a long load: the
    # editor's Gabarito Bold, one file of the editor's fonts beside the splash's
    # pictures. Emptied first, since an export would carry a picture the splash
    # no longer has.
    COMMAND ${CMAKE_COMMAND} -E rm -rf $<TARGET_FILE_DIR:GhostPlayer>/${GHOST_RESOURCES_SUBDIR}/ghost-engine-source/assets/splash
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/assets/splash
            $<TARGET_FILE_DIR:GhostPlayer>/${GHOST_RESOURCES_SUBDIR}/ghost-engine-source/assets/splash
    COMMAND ${CMAKE_COMMAND} -E copy ${BEND_GUI_ASSETS_DIR}/fonts/Gabarito-Bold.ttf
            $<TARGET_FILE_DIR:GhostPlayer>/${GHOST_RESOURCES_SUBDIR}/ghost-engine-source/assets/splash/
    VERBATIM
)
if(WIN32)
    # The editor's icons, and the PlugIns folder an export puts the module in
    # (windows-port.md D8).
    add_custom_command(TARGET GhostPlayer POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:GhostPlayer>/Resources/ghost-engine-source/assets
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/assets/icons $<TARGET_FILE_DIR:GhostPlayer>/Resources/ghost-engine-source/assets/icons
        COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:GhostPlayer>/PlugIns
        VERBATIM
    )

    # Steam's library beside the player (sands-engine.md E12), which the
    # player opens for a game whose manifest names a Steam app
    # (SteamPlatform) and an export keeps only for such a game. It is the
    # Steamworks SDK's, which is not in the repository (Valve's agreement):
    # GHOST_STEAMWORKS_SDK names the SDK's sdk/ folder, else the environment's
    # STEAMWORKS_SDK, else the newest C:/tools/steamworks_sdk_*/sdk. Named and
    # empty, none is looked for: the shipping editor, handed to anyone, goes
    # without it (dev.py release). Without one, the player has no Steam and
    # says so in its log.
    if(NOT DEFINED GHOST_STEAMWORKS_SDK)
        if(DEFINED ENV{STEAMWORKS_SDK})
            file(TO_CMAKE_PATH "$ENV{STEAMWORKS_SDK}" GHOST_STEAMWORKS_SDK)
        else()
            file(GLOB GHOST_STEAMWORKS_SDKS LIST_DIRECTORIES true "C:/tools/steamworks_sdk_*/sdk")
            list(SORT GHOST_STEAMWORKS_SDKS COMPARE NATURAL ORDER DESCENDING)
            list(LENGTH GHOST_STEAMWORKS_SDKS GHOST_STEAMWORKS_SDK_COUNT)
            if(GHOST_STEAMWORKS_SDK_COUNT GREATER 0)
                list(GET GHOST_STEAMWORKS_SDKS 0 GHOST_STEAMWORKS_SDK)
            endif()
        endif()
    endif()
    set(GHOST_STEAM_LIBRARY "${GHOST_STEAMWORKS_SDK}/redistributable_bin/win64/steam_api64.dll")
    if(NOT GHOST_STEAMWORKS_SDK STREQUAL "" AND EXISTS "${GHOST_STEAM_LIBRARY}")
        message(STATUS "Carrying Steam's library beside the player, from ${GHOST_STEAMWORKS_SDK}")
        add_custom_command(TARGET GhostPlayer POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy "${GHOST_STEAM_LIBRARY}" $<TARGET_FILE_DIR:GhostPlayer>/
            VERBATIM
        )
    else()
        message(STATUS "No Steamworks SDK (GHOST_STEAMWORKS_SDK, STEAMWORKS_SDK or C:/tools/steamworks_sdk_*): "
                       "the player goes without Steam's library")
        add_custom_command(TARGET GhostPlayer POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E rm -f $<TARGET_FILE_DIR:GhostPlayer>/steam_api64.dll
            VERBATIM
        )
    endif()
endif()

set(APP_ICON "assets/GhostEngine.icns")
set_source_files_properties(${APP_ICON} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")

add_executable(${PROJECT_NAME} MACOSX_BUNDLE ${ENGINE_EDITOR_SOURCES} ${APP_ICON})
# Which editor this is, for what differs between a development editor and the
# shipping one once both have the server and the hooks: the export's default.
target_compile_definitions(${PROJECT_NAME} PRIVATE $<${GHOST_DEVELOPMENT_CONFIG}:GHOST_DEVELOPMENT_EDITOR>)

# The linker writes the bundle inside the build tree, and bump-version moves the
# numbered development bundle into the checkout's own
# ghost-engine-workspace/export (GHOST_ENGINE_BUNDLE_DESTINATION).
# A Release bundle stays where it was linked: export.sh points this at a staging
# folder and packages it into archive/releases. The Debug bundle carries its
# configuration in its name, which is also how the app tells the two apart at
# runtime (see Constants::UserDataDir). Deliberately not a cache entry: a cached
# value survives a reconfigure and would keep writing the bundle wherever an
# older configure put it.
if(NOT DEFINED GHOST_ENGINE_OUTPUT_DIR)
    set(GHOST_ENGINE_OUTPUT_DIR "${CMAKE_BINARY_DIR}/bundles")
endif()

# Every checkout's development bundle lands in the same folder, so a worktree's
# carries the worktree's folder name after the marker: ".claude/worktrees/sands"
# builds "GE 12 - Dev (sands).app", and a sibling from before,
# "../project-engine-sands", the same, less the main checkout's name and a dash
# before it. The main checkout's carries none. The same rule is dev.py's and run-debug.sh's CHECKOUT_TAG. It is
# "GE", not "Ghost Engine", so Explorer shows the number whole under its icon.
set(GHOST_CHECKOUT_TAG "")
if(NOT IS_DIRECTORY "${CMAKE_SOURCE_DIR}/.git")
    get_filename_component(GHOST_CHECKOUT_NAME "${CMAKE_SOURCE_DIR}" NAME)
    # A worktree's .git is a file: "gitdir: <main checkout>/.git/worktrees/<name>".
    file(STRINGS "${CMAKE_SOURCE_DIR}/.git" GHOST_GITDIR_LINE LIMIT_COUNT 1 REGEX "^gitdir: ")
    string(REGEX MATCH "([^/\\\\]+)[/\\\\]\\.git[/\\\\]worktrees[/\\\\]" GHOST_GITDIR_MATCH "${GHOST_GITDIR_LINE}")
    if(GHOST_GITDIR_MATCH)
        set(GHOST_MAIN_CHECKOUT_PREFIX "${CMAKE_MATCH_1}-")
        string(LENGTH "${GHOST_MAIN_CHECKOUT_PREFIX}" GHOST_PREFIX_LENGTH)
        string(LENGTH "${GHOST_CHECKOUT_NAME}" GHOST_NAME_LENGTH)
        string(FIND "${GHOST_CHECKOUT_NAME}" "${GHOST_MAIN_CHECKOUT_PREFIX}" GHOST_PREFIX_AT)
        if(GHOST_PREFIX_AT EQUAL 0 AND GHOST_NAME_LENGTH GREATER GHOST_PREFIX_LENGTH)
            string(SUBSTRING "${GHOST_CHECKOUT_NAME}" ${GHOST_PREFIX_LENGTH} -1 GHOST_CHECKOUT_NAME)
        endif()
    endif()
    set(GHOST_CHECKOUT_TAG " (${GHOST_CHECKOUT_NAME})")
endif()
# Each checkout's own folder (the user's word, 2026-12-06: a worktree's editor
# is its own, beside its sources, and nothing shared on the Desktop). On Windows
# that is the checkout's archive/releases, where the shipping editor goes too
# (the user's word, 2026-12-13), and dev.py build zips it there and sets its
# .pdb beside it; ghost-engine-workspace/export was the place before, and
# bump-version sweeps this checkout's numbered bundles from it
# (GHOST_ENGINE_FORMER_BUNDLE_DESTINATION), so the first build after the move
# takes the old one away. On a Mac it is ghost-engine-workspace/export, and
# Desktop/project-engine/exports the former place (2026-12-05).
if(WIN32)
    set(GHOST_DESKTOP_DIRECTORY "$ENV{USERPROFILE}/Desktop")
else()
    set(GHOST_DESKTOP_DIRECTORY "$ENV{HOME}/Desktop")
endif()
file(TO_CMAKE_PATH "${GHOST_DESKTOP_DIRECTORY}" GHOST_DESKTOP_DIRECTORY)
if(WIN32)
    set(GHOST_ENGINE_BUNDLE_DESTINATION "${CMAKE_SOURCE_DIR}/archive/releases")
    set(GHOST_ENGINE_FORMER_BUNDLE_DESTINATION "${CMAKE_SOURCE_DIR}/ghost-engine-workspace/export")
else()
    set(GHOST_ENGINE_BUNDLE_DESTINATION "${CMAKE_SOURCE_DIR}/ghost-engine-workspace/export")
    set(GHOST_ENGINE_FORMER_BUNDLE_DESTINATION "${GHOST_DESKTOP_DIRECTORY}/project-engine/exports")
endif()

# A development bundle away from the checkout finds its workspace by this file in
# its resources (Constants::DevelopmentWorkspaceFile).
set(GHOST_DEVELOPMENT_WORKSPACE_FILE "${CMAKE_BINARY_DIR}/development-workspace.txt")
file(WRITE "${GHOST_DEVELOPMENT_WORKSPACE_FILE}" "${CMAKE_SOURCE_DIR}/ghost-engine-workspace")
# Where a Windows development editor keeps its data, its projects, log,
# settings and port: %LOCALAPPDATA%\Ghost Engine Dev, and a worktree's in
# "Ghost Engine Dev (<name>)" (the user's word, 2026-12-13), out of the
# checkout. The bundles stay in the workspace's export/ (above). A Mac's
# development editor keeps its data in the workspace, with no such file
# (Constants::DevelopmentDataFile).
set(GHOST_DEVELOPMENT_DATA_FILE "${CMAKE_BINARY_DIR}/development-data.txt")
if(WIN32 AND NOT CMAKE_CROSSCOMPILING)
    file(TO_CMAKE_PATH "$ENV{LOCALAPPDATA}" GHOST_LOCAL_APP_DATA)
    file(WRITE "${GHOST_DEVELOPMENT_DATA_FILE}" "${GHOST_LOCAL_APP_DATA}/Ghost Engine Dev${GHOST_CHECKOUT_TAG}")
else()
    file(REMOVE "${GHOST_DEVELOPMENT_DATA_FILE}")
endif()

set_target_properties(${PROJECT_NAME} PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${GHOST_ENGINE_OUTPUT_DIR}"
    OUTPUT_NAME "Ghost Engine"
    OUTPUT_NAME_DEBUG "GE - Dev${GHOST_CHECKOUT_TAG}"
    MACOSX_BUNDLE_BUNDLE_NAME "Ghost Engine"
    # An identifier of its own for the development build (export.sh writes the
    # release's over it): AppKit's open panel, Home's Open Project, is never
    # made for an app that has none ([NSOpenPanel openPanel] answers nil).
    MACOSX_BUNDLE_GUI_IDENTIFIER "com.nurdigames.ghostengine.dev"
    MACOSX_BUNDLE_ICON_FILE "GhostEngine.icns"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    MACOSX_BUNDLE_LONG_VERSION_STRING "${PROJECT_VERSION}"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    # The runtime dylib is copied into Contents/Frameworks below, and this is how
    # the executable finds it there.
    BUILD_WITH_INSTALL_RPATH TRUE
    INSTALL_RPATH "@executable_path/../Frameworks"
)
if(WIN32)
    # The folder is the bundle: "GE - Dev/GE - Dev.exe",
    # numbered by bump-version.cmake as the .app is by bump-version.sh. The
    # marker in the folder's name is what Constants::UserDataDir reads. The
    # daily development editor is the optimised one, "GE <n> - Dev (<name>)";
    # the Debug tree's is "GE <n> - Dev Debug (<name>)" beside it.
    set_target_properties(${PROJECT_NAME} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${GHOST_ENGINE_OUTPUT_DIR}/Ghost Engine"
        OUTPUT_NAME_DEBUG "GE - Dev Debug${GHOST_CHECKOUT_TAG}"
        RUNTIME_OUTPUT_DIRECTORY_DEBUG "${GHOST_ENGINE_OUTPUT_DIR}/GE - Dev Debug${GHOST_CHECKOUT_TAG}"
    )
    if(GHOST_OPTIMIZED_EDITOR)
        set_target_properties(${PROJECT_NAME} PROPERTIES
            OUTPUT_NAME "GE - Dev${GHOST_CHECKOUT_TAG}"
            RUNTIME_OUTPUT_DIRECTORY "${GHOST_ENGINE_OUTPUT_DIR}/GE - Dev${GHOST_CHECKOUT_TAG}"
        )
    endif()
    ghost_windows_executable(${PROJECT_NAME} "Ghost Engine")
endif()

target_include_directories(${PROJECT_NAME} PRIVATE src/Editor)
# BendGUI's objects are compiled into the editor and nowhere else: the editor's
# GUI, never the runtime's or a game's (game-ui.md D1, D8).
target_link_libraries(${PROJECT_NAME} PRIVATE ghost-engine-runtime bend-gui)
if(APPLE)
    # Sparkle, the updater (auto-update.md): found as a framework in the
    # fetched release, and loaded from Contents/Frameworks, where the post-build
    # below puts it, through the rpath the runtime is found by.
    target_compile_options(${PROJECT_NAME} PRIVATE "-F${sparkle_SOURCE_DIR}")
    target_link_libraries(${PROJECT_NAME} PRIVATE "-F${sparkle_SOURCE_DIR}" "-framework Sparkle")
endif()

# The header a behaviour includes, and all of the engine it sees, compiled here
# on its own, with no include directory but its own. An engine include creeping
# into it breaks this target, and with it the editor's build, before it can
# break anybody's behaviour.
add_library(ghost-behaviour-sdk-check OBJECT src/BehaviourSdkCheck/GhostBehaviourStandsAlone.cpp)
target_include_directories(ghost-behaviour-sdk-check PRIVATE src/Runtime/Behaviour)
add_dependencies(${PROJECT_NAME} ghost-behaviour-sdk-check)

# On Windows a module links the runtime's import library, so the SDK carries it
# beside the headers (windows-port.md D2). Nothing to add on macOS, where a module
# leaves its engine symbols for dyld.
set(GHOST_SDK_PLATFORM_ARGS "")
if(WIN32)
    set(GHOST_SDK_PLATFORM_ARGS
        -DSDK_LIB_DIR=$<TARGET_FILE_DIR:${PROJECT_NAME}>/${GHOST_RESOURCES_SUBDIR}/sdk/lib
        -DRUNTIME_IMPORT_LIB=$<TARGET_LINKER_FILE:ghost-engine-runtime>
    )
endif()

# Post-build copy of the files the app opens at runtime. PlatformService chdirs
# into Contents/Resources (Resources/ on Windows), so these paths are what the
# code sees as relative paths. Of the engine's own assets the icons and the
# world's font are read; the iconset beside them is the source of the
# application's icon.
#
# ORDER MATTERS ACROSS THESE BLOCKS. POST_BUILD commands run in the order they
# are added, and the last of them renames the bundle after its build number —
# which takes the path $<TARGET_FILE_DIR> names out from under anything that
# follows. Every copy therefore happens before the version step, and the version
# step is on its own at the end.
add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:${PROJECT_NAME}>/${GHOST_RESOURCES_SUBDIR}
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/THIRD_PARTY_NOTICES.txt $<TARGET_FILE_DIR:${PROJECT_NAME}>/${GHOST_RESOURCES_SUBDIR}/
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:${PROJECT_NAME}>/${GHOST_RUNTIME_SUBDIR}
    COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:ghost-engine-runtime> $<TARGET_FILE_DIR:${PROJECT_NAME}>/${GHOST_RUNTIME_SUBDIR}/
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:${PROJECT_NAME}>/${GHOST_RESOURCES_SUBDIR}/bend-gui-source
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${BEND_GUI_ASSETS_DIR} $<TARGET_FILE_DIR:${PROJECT_NAME}>/${GHOST_RESOURCES_SUBDIR}/bend-gui-source/assets
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:${PROJECT_NAME}>/${GHOST_RESOURCES_SUBDIR}/ghost-engine-source/assets
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/assets/icons $<TARGET_FILE_DIR:${PROJECT_NAME}>/${GHOST_RESOURCES_SUBDIR}/ghost-engine-source/assets/icons
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts $<TARGET_FILE_DIR:${PROJECT_NAME}>/${GHOST_RESOURCES_SUBDIR}/ghost-engine-source/assets/fonts
    # What a dev export's icon is marked with (DevRibbon).
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:${PROJECT_NAME}>/${GHOST_RESOURCES_SUBDIR}/ghost-engine-source/assets/export
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/assets/export/dev-ribbon.png
            ${CMAKE_CURRENT_SOURCE_DIR}/assets/GhostEngine.ico
            $<TARGET_FILE_DIR:${PROJECT_NAME}>/${GHOST_RESOURCES_SUBDIR}/ghost-engine-source/assets/export/
    COMMAND ${CMAKE_COMMAND} -E rm -rf $<TARGET_FILE_DIR:${PROJECT_NAME}>/${GHOST_RESOURCES_SUBDIR}/${GHOST_PLAYER_DIR_NAME}
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${GHOST_PLAYER_APP_DIR} $<TARGET_FILE_DIR:${PROJECT_NAME}>/${GHOST_RESOURCES_SUBDIR}/${GHOST_PLAYER_DIR_NAME}
    # What New Project writes into a project (Constants::ProjectTemplateDir).
    COMMAND ${CMAKE_COMMAND} -E rm -rf $<TARGET_FILE_DIR:${PROJECT_NAME}>/${GHOST_RESOURCES_SUBDIR}/templates
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/templates $<TARGET_FILE_DIR:${PROJECT_NAME}>/${GHOST_RESOURCES_SUBDIR}/templates
    # The modelling pipeline the editor's model commands run (modelling-pipeline.md M2).
    COMMAND ${CMAKE_COMMAND} -E rm -rf $<TARGET_FILE_DIR:${PROJECT_NAME}>/${GHOST_RESOURCES_SUBDIR}/tools/modelling
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/tools/modelling $<TARGET_FILE_DIR:${PROJECT_NAME}>/${GHOST_RESOURCES_SUBDIR}/tools/modelling
    # What ProjectBuilder compiles a project's module against: the headers
    # `ghost-engine-api` names above, and nothing it links (Constants::ProjectSdkDir).
    COMMAND ${CMAKE_COMMAND}
        -DSDK_INCLUDE_DIR=$<TARGET_FILE_DIR:${PROJECT_NAME}>/${GHOST_RESOURCES_SUBDIR}/sdk/include
        -DRUNTIME_DIR=${CMAKE_CURRENT_SOURCE_DIR}/src/Runtime
        -DGLAD_INCLUDE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/src/Plugins/glad/include
        -DENTT_INCLUDE_DIR=${entt_SOURCE_DIR}/src
        -DJSON_INCLUDE_DIR=${json_SOURCE_DIR}/include
        -DGLM_DIR=${glm_SOURCE_DIR}/glm
        -DMINIAUDIO_HEADER=${miniaudio_SOURCE_DIR}/miniaudio.h
        ${GHOST_SDK_PLATFORM_ARGS}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/copy-project-sdk.cmake
    # Every argument quoted for the shell as it is: a worktree's bundle,
    # "GE - Dev (<name>).app", has brackets in its path.
    VERBATIM
)

if(WIN32)
    # The runtime's debug symbols beside it, and the PlugIns folder that sits
    # beside Resources as Contents/PlugIns does (Constants::BundleModulesDir).
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_PDB_FILE:ghost-engine-runtime> $<TARGET_FILE_DIR:${PROJECT_NAME}>/
        COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:${PROJECT_NAME}>/PlugIns
        VERBATIM
    )
endif()

# A Windows player to export with (sands-engine.md E11a), carried in the
# editor's Resources (Constants::WindowsPlayerDir): the engine's Windows half
# built beside the editor — this source tree again, Release, the runtime DLLs
# and GhostPlayer.exe only — with the C++ runtime's DLLs Microsoft lets a
# program ship beside it, and the runtime's import library a module for it
# links. A Windows export carries this, never the editor's own player.
#
# On a Mac it is cross-built, where this Mac has clang-cl, lld-link and
# Microsoft's C runtime and Windows SDK as windows-sdk.sh lays them out, with
# windows-cross-toolchain.cmake; the paths are the toolchain file's, from the
# cache or the environment. In a Windows Debug tree it is built with the same
# cl.exe, because the Debug player imports the Debug C runtime
# (VCRUNTIME140D.dll, ucrtbased.dll and the rest), which only the Build Tools
# install and which no one may redistribute; its redistributable DLLs are the
# toolset's own (VsDevCmd's VCToolsRedistDir, else the newest beside cl.exe),
# or GHOST_WINDOWS_REDIST_DIR's. GHOST_WINDOWS_PLAYER AUTO builds it when the
# tools are there, ON insists, OFF never.
#
# What a module built with /MD can import of the C++ runtime: the runtime
# itself, its second exception table, and the library with its two later
# additions.
set(GHOST_WINDOWS_REDIST_FILES vcruntime140.dll vcruntime140_1.dll msvcp140.dll msvcp140_1.dll msvcp140_2.dll)
# Built on Windows, the toolset's own redistributable C++ runtime: VsDevCmd's
# VCToolsRedistDir, else the newest beside cl.exe, or GHOST_WINDOWS_REDIST_DIR's.
# The Windows player carries it (below), and so does every editor that is not
# Debug (the C++ runtime beside the editor, below).
if(WIN32 AND NOT CMAKE_CROSSCOMPILING)
    if(NOT DEFINED GHOST_WINDOWS_REDIST_DIR)
        # VsDevCmd's spelling, backslashes and a trailing one, in CMake's.
        file(TO_CMAKE_PATH "$ENV{VCToolsRedistDir}" GHOST_REDIST_ROOT)
        string(REGEX REPLACE "/+$" "" GHOST_REDIST_ROOT "${GHOST_REDIST_ROOT}")
        if(GHOST_REDIST_ROOT STREQUAL "")
            # cl.exe is VC/Tools/MSVC/<version>/bin/Hostx64/x64/cl.exe, and
            # the runtime it ships VC/Redist/MSVC/<version>/.
            get_filename_component(GHOST_VC_DIR "${CMAKE_CXX_COMPILER}/../../../../../.." ABSOLUTE)
            file(GLOB GHOST_REDIST_ROOTS LIST_DIRECTORIES true "${GHOST_VC_DIR}/Redist/MSVC/14.*")
            list(SORT GHOST_REDIST_ROOTS COMPARE NATURAL ORDER DESCENDING)
            list(LENGTH GHOST_REDIST_ROOTS GHOST_REDIST_ROOT_COUNT)
            if(GHOST_REDIST_ROOT_COUNT GREATER 0)
                list(GET GHOST_REDIST_ROOTS 0 GHOST_REDIST_ROOT)
            endif()
        endif()
        file(GLOB GHOST_REDIST_CRT_DIRS LIST_DIRECTORIES true "${GHOST_REDIST_ROOT}/x64/Microsoft.VC*.CRT")
        list(SORT GHOST_REDIST_CRT_DIRS COMPARE NATURAL ORDER DESCENDING)
        list(LENGTH GHOST_REDIST_CRT_DIRS GHOST_REDIST_CRT_COUNT)
        set(GHOST_WINDOWS_REDIST_DIR "")
        if(GHOST_REDIST_CRT_COUNT GREATER 0)
            list(GET GHOST_REDIST_CRT_DIRS 0 GHOST_WINDOWS_REDIST_DIR)
        endif()
    endif()
endif()
set(GHOST_WINDOWS_KIT_WANTED FALSE)
if(APPLE)
    set(GHOST_WINDOWS_KIT_WANTED TRUE)
    foreach(setting GHOST_LLVM_DIR GHOST_LLD_DIR GHOST_WINDOWS_SDK_DIR)
        if(NOT DEFINED ${setting} AND DEFINED ENV{${setting}})
            set(${setting} "$ENV{${setting}}")
        endif()
    endforeach()
    if(NOT DEFINED GHOST_LLVM_DIR)
        set(GHOST_LLVM_DIR "/opt/homebrew/opt/llvm/bin")
    endif()
    if(NOT DEFINED GHOST_LLD_DIR)
        set(GHOST_LLD_DIR "/opt/homebrew/opt/lld/bin")
    endif()
    if(NOT DEFINED GHOST_WINDOWS_SDK_DIR)
        set(GHOST_WINDOWS_SDK_DIR "$ENV{HOME}/Library/Application Support/Ghost Engine/toolchains/windows-sdk")
    endif()
    set(GHOST_WINDOWS_REDIST_DIR "${GHOST_WINDOWS_SDK_DIR}/crt/redist/x64")
    set(GHOST_WINDOWS_TOOLS_FOUND TRUE)
    foreach(required "${GHOST_LLVM_DIR}/clang-cl" "${GHOST_LLD_DIR}/lld-link" "${GHOST_WINDOWS_SDK_DIR}/crt/include")
        if(NOT EXISTS "${required}")
            set(GHOST_WINDOWS_TOOLS_FOUND FALSE)
        endif()
    endforeach()
    set(GHOST_WINDOWS_TOOLS_MISSING
        "clang-cl, lld-link or the Windows SDK is missing (BUILD.md, \"Windows exports from a Mac\")")
    set(GHOST_WINDOWS_KIT_HOW "cross-built with ${GHOST_LLVM_DIR}/clang-cl")
    set(GHOST_WINDOWS_KIT_ARGS
        "-DCMAKE_TOOLCHAIN_FILE=${CMAKE_CURRENT_SOURCE_DIR}/windows-cross-toolchain.cmake"
        "-DGHOST_LLVM_DIR=${GHOST_LLVM_DIR}"
        "-DGHOST_LLD_DIR=${GHOST_LLD_DIR}"
        "-DGHOST_WINDOWS_SDK_DIR=${GHOST_WINDOWS_SDK_DIR}"
    )
elseif(WIN32 AND NOT CMAKE_CROSSCOMPILING AND GHOST_EDITOR_AGENT_SERVER)
    set(GHOST_WINDOWS_KIT_WANTED TRUE)
    set(GHOST_WINDOWS_TOOLS_FOUND TRUE)
    set(GHOST_WINDOWS_TOOLS_MISSING
        "the Build Tools' redistributable C++ runtime (VC/Redist/MSVC/<version>/x64/Microsoft.VC143.CRT) is missing")
    set(GHOST_WINDOWS_KIT_HOW "built Release with ${CMAKE_CXX_COMPILER}, its C++ runtime from ${GHOST_WINDOWS_REDIST_DIR}")
    set(GHOST_WINDOWS_KIT_ARGS
        "-DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}"
        "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
        "-DCMAKE_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
    )
endif()
if(GHOST_WINDOWS_KIT_WANTED)
    set(GHOST_WINDOWS_PLAYER "AUTO" CACHE STRING "Carry a Windows player to export with: AUTO, ON or OFF")
    foreach(library ${GHOST_WINDOWS_REDIST_FILES})
        if(NOT EXISTS "${GHOST_WINDOWS_REDIST_DIR}/${library}")
            set(GHOST_WINDOWS_TOOLS_FOUND FALSE)
        endif()
    endforeach()
    if(GHOST_WINDOWS_PLAYER STREQUAL "ON" AND NOT GHOST_WINDOWS_TOOLS_FOUND)
        message(FATAL_ERROR "GHOST_WINDOWS_PLAYER is ON, but ${GHOST_WINDOWS_TOOLS_MISSING}.")
    endif()
endif()
# The optimised development editor's own runtime answers anyone on loopback,
# and so does the shipping Windows editor's, so a Windows export from either
# must ship the carried player, never its own.
if((GHOST_OPTIMIZED_EDITOR OR GHOST_SHIPPING_EDITOR_SERVER) AND
   (NOT GHOST_WINDOWS_TOOLS_FOUND OR GHOST_WINDOWS_PLAYER STREQUAL "OFF"))
    message(FATAL_ERROR "A Release editor with the agent server carries the Windows player its exports ship, and "
                        "${GHOST_WINDOWS_TOOLS_MISSING} (or GHOST_WINDOWS_PLAYER is OFF).")
endif()
if(GHOST_WINDOWS_KIT_WANTED AND GHOST_WINDOWS_TOOLS_FOUND AND NOT GHOST_WINDOWS_PLAYER STREQUAL "OFF")
    message(STATUS "Carrying a Windows player, ${GHOST_WINDOWS_KIT_HOW}")
    include(ExternalProject)
    cmake_host_system_information(RESULT GHOST_HOST_CORES QUERY NUMBER_OF_LOGICAL_CORES)
    set(GHOST_WINDOWS_BUILD_DIR "${CMAKE_BINARY_DIR}/windows-x64")
    # The carried player has Steam's library from the SDK this build has, or
    # none when this one was told to have none: not told, it looks for an SDK
    # itself, and the player every export ships would carry it all the same.
    set(GHOST_WINDOWS_KIT_STEAM_ARGS "")
    if(DEFINED GHOST_STEAMWORKS_SDK)
        set(GHOST_WINDOWS_KIT_STEAM_ARGS "-DGHOST_STEAMWORKS_SDK=${GHOST_STEAMWORKS_SDK}")
    endif()
    # Every build asks it to build, so a changed runtime source is
    # compiled for Windows too; with nothing changed that is a second or
    # two. The fetched libraries are this build's own copies. Its editor
    # target is never built, but its output folder is made all the same,
    # so it is pointed into the sub-build rather than at the exports.
    ExternalProject_Add(ghost-windows-player
        SOURCE_DIR "${CMAKE_SOURCE_DIR}"
        BINARY_DIR "${GHOST_WINDOWS_BUILD_DIR}"
        CMAKE_ARGS
            ${GHOST_WINDOWS_KIT_ARGS}
            ${GHOST_WINDOWS_KIT_STEAM_ARGS}
            -DCMAKE_BUILD_TYPE=Release
            -DCMAKE_POLICY_VERSION_MINIMUM=3.5
            # A shipped game draws no physics lines and has no agent server:
            # only an editor does (drive-exports.md D5).
            -DGHOST_JOLT_DEBUG_RENDERER=OFF
            -DGHOST_SHIPPING_AGENT_SERVER=OFF
            "-DGHOST_ENGINE_OUTPUT_DIR=${GHOST_WINDOWS_BUILD_DIR}/editor"
            "-DFETCHCONTENT_SOURCE_DIR_ENTT=${entt_SOURCE_DIR}"
            "-DFETCHCONTENT_SOURCE_DIR_JSON=${json_SOURCE_DIR}"
            "-DFETCHCONTENT_SOURCE_DIR_GLM=${glm_SOURCE_DIR}"
            "-DFETCHCONTENT_SOURCE_DIR_GLFW=${glfw_SOURCE_DIR}"
            "-DFETCHCONTENT_SOURCE_DIR_MINIAUDIO=${miniaudio_SOURCE_DIR}"
            "-DFETCHCONTENT_SOURCE_DIR_STBDXT=${stbdxt_SOURCE_DIR}"
            "-DFETCHCONTENT_SOURCE_DIR_JOLT=${jolt_SOURCE_DIR}"
            "-DFETCHCONTENT_SOURCE_DIR_OPUS=${opus_SOURCE_DIR}"
            "-DFETCHCONTENT_SOURCE_DIR_RNNOISE=${rnnoise_SOURCE_DIR}"
        BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --target GhostPlayer --parallel ${GHOST_HOST_CORES}
        BUILD_ALWAYS TRUE
        INSTALL_COMMAND ""
    )
    add_dependencies(${PROJECT_NAME} ghost-windows-player)
    set(GHOST_WINDOWS_KIT_IN_BUNDLE "$<TARGET_FILE_DIR:${PROJECT_NAME}>/${GHOST_RESOURCES_SUBDIR}/windows-x64")
    set(GHOST_WINDOWS_REDIST_PATHS "")
    foreach(library ${GHOST_WINDOWS_REDIST_FILES})
        list(APPEND GHOST_WINDOWS_REDIST_PATHS "${GHOST_WINDOWS_REDIST_DIR}/${library}")
    endforeach()
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E rm -rf "${GHOST_WINDOWS_KIT_IN_BUNDLE}"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${GHOST_WINDOWS_BUILD_DIR}/ghost-engine-source/player/GhostPlayer"
                "${GHOST_WINDOWS_KIT_IN_BUNDLE}/GhostPlayer"
        COMMAND ${CMAKE_COMMAND} -E copy ${GHOST_WINDOWS_REDIST_PATHS} "${GHOST_WINDOWS_KIT_IN_BUNDLE}/GhostPlayer/"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${GHOST_WINDOWS_KIT_IN_BUNDLE}/sdk/lib"
        COMMAND ${CMAKE_COMMAND} -E copy "${GHOST_WINDOWS_BUILD_DIR}/ghost-engine-source/ghost-engine-runtime.lib"
                "${GHOST_WINDOWS_KIT_IN_BUNDLE}/sdk/lib/"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${GHOST_WINDOWS_KIT_IN_BUNDLE}/development-tools"
        COMMAND ${CMAKE_COMMAND} -E copy
                "${GHOST_WINDOWS_BUILD_DIR}/ghost-engine-source/development-tools/ghost-agent.exe"
                "${GHOST_WINDOWS_KIT_IN_BUNDLE}/development-tools/"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${GHOST_WINDOWS_KIT_IN_BUNDLE}/development-runtime"
        COMMAND ${CMAKE_COMMAND} -E copy
                "${GHOST_WINDOWS_BUILD_DIR}/ghost-engine-source/development-runtime/ghost-engine-runtime.dll"
                "${GHOST_WINDOWS_KIT_IN_BUNDLE}/development-runtime/"
        # The two runtimes' debug information, each beside what an export
        # takes it with (the player's own is in its folder already): the
        # shipping one's in symbols/, the development one's by its DLL.
        COMMAND ${CMAKE_COMMAND} -E make_directory "${GHOST_WINDOWS_KIT_IN_BUNDLE}/symbols"
        COMMAND ${CMAKE_COMMAND} -E copy
                "${GHOST_WINDOWS_BUILD_DIR}/ghost-engine-source/ghost-engine-runtime.pdb"
                "${GHOST_WINDOWS_KIT_IN_BUNDLE}/symbols/"
        COMMAND ${CMAKE_COMMAND} -E copy
                "${GHOST_WINDOWS_BUILD_DIR}/ghost-engine-source/development-runtime/ghost-engine-runtime.pdb"
                "${GHOST_WINDOWS_KIT_IN_BUNDLE}/development-runtime/"
        VERBATIM
    )
endif()

# The C++ runtime beside every Windows editor that is not Debug, and beside its
# own player: the optimised development one and the shipping one load the
# DLLs they were linked against, not whatever System32 holds, so what is
# tried in the one is what the other runs (auto-update.md D9), and a game the
# shipping editor exports copies its player's folder and runs where the
# Build Tools are not. A Debug editor imports the Debug runtime, which may
# not be handed out and comes only with the Build Tools. Before the version
# step, which renames the folder.
if(WIN32 AND NOT CMAKE_CROSSCOMPILING AND NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(GHOST_EDITOR_REDIST_PATHS "")
    foreach(library ${GHOST_WINDOWS_REDIST_FILES})
        if(EXISTS "${GHOST_WINDOWS_REDIST_DIR}/${library}")
            list(APPEND GHOST_EDITOR_REDIST_PATHS "${GHOST_WINDOWS_REDIST_DIR}/${library}")
        endif()
    endforeach()
    list(LENGTH GHOST_WINDOWS_REDIST_FILES GHOST_REDIST_WANTED_COUNT)
    list(LENGTH GHOST_EDITOR_REDIST_PATHS GHOST_REDIST_FOUND_COUNT)
    if(GHOST_REDIST_FOUND_COUNT EQUAL GHOST_REDIST_WANTED_COUNT)
        message(STATUS "Carrying the C++ runtime beside the editor, from ${GHOST_WINDOWS_REDIST_DIR}")
        add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy ${GHOST_EDITOR_REDIST_PATHS} "$<TARGET_FILE_DIR:${PROJECT_NAME}>/"
            COMMAND ${CMAKE_COMMAND} -E copy ${GHOST_EDITOR_REDIST_PATHS}
                    "$<TARGET_FILE_DIR:${PROJECT_NAME}>/${GHOST_RESOURCES_SUBDIR}/${GHOST_PLAYER_DIR_NAME}/"
            VERBATIM
        )
    else()
        message(WARNING "The editor goes without the C++ runtime beside it: the redistributable DLLs "
                        "(${GHOST_WINDOWS_REDIST_FILES}) are not all in \"${GHOST_WINDOWS_REDIST_DIR}\".")
    endif()
endif()

# The player has to exist before the copy above runs.
add_dependencies(${PROJECT_NAME} GhostPlayer)

if(APPLE AND NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
    # A Release editor's player carries the shipping runtime; a development
    # export swaps this one in (Constants::DevelopmentRuntimeFile). A Debug
    # editor's player carries it already.
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:${PROJECT_NAME}>/${GHOST_RESOURCES_SUBDIR}/development-runtime"
        COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:ghost-engine-runtime-development>
                "$<TARGET_FILE_DIR:${PROJECT_NAME}>/${GHOST_RESOURCES_SUBDIR}/development-runtime/"
        VERBATIM
    )
endif()

if(APPLE)
    # Sparkle into Contents/Frameworks, copied by ditto because a framework is
    # made of symbolic links that a plain copy would turn into files. Its XPC
    # services are left out: the editor is not sandboxed (auto-update.md D3).
    # Taking them out breaks the framework's seal, so it is sealed again ad hoc
    # here; export.sh signs it with the Developer ID.
    set(GHOST_SPARKLE_IN_BUNDLE "$<TARGET_FILE_DIR:${PROJECT_NAME}>/../Frameworks/Sparkle.framework")
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND rm -rf "${GHOST_SPARKLE_IN_BUNDLE}"
        COMMAND ditto "${sparkle_SOURCE_DIR}/Sparkle.framework" "${GHOST_SPARKLE_IN_BUNDLE}"
        COMMAND rm -rf "${GHOST_SPARKLE_IN_BUNDLE}/Versions/B/XPCServices" "${GHOST_SPARKLE_IN_BUNDLE}/XPCServices"
        COMMAND codesign --force --sign - "${GHOST_SPARKLE_IN_BUNDLE}"
        VERBATIM
    )
endif()

if(GHOST_DEVELOPMENT_EDITOR)
    # Where a development editor's workspace and data are.
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy "${GHOST_DEVELOPMENT_WORKSPACE_FILE}"
                "$<TARGET_FILE_DIR:${PROJECT_NAME}>/${GHOST_RESOURCES_SUBDIR}/"
        COMMAND ${CMAKE_COMMAND} -E rm -f "$<TARGET_FILE_DIR:${PROJECT_NAME}>/${GHOST_RESOURCES_SUBDIR}/development-data.txt"
        COMMAND ${CMAKE_COMMAND} "-DSOURCE_FILE=${GHOST_DEVELOPMENT_DATA_FILE}"
                "-DDESTINATION_DIR=$<TARGET_FILE_DIR:${PROJECT_NAME}>/${GHOST_RESOURCES_SUBDIR}"
                -P ${CMAKE_CURRENT_SOURCE_DIR}/copy-if-present.cmake
        VERBATIM
    )
endif()
# The branch the checkout was on when this bundle was made, which the editor
# writes beside its status dot (Constants::BuildBranch), in every editor, the
# shipping one too (the user's word, 2026-12-13): asked of git at every build,
# not at configure, so a switch is seen.
add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} "-DCHECKOUT_DIR=${CMAKE_SOURCE_DIR}"
            "-DOUTPUT_FILE=$<TARGET_FILE_DIR:${PROJECT_NAME}>/${GHOST_RESOURCES_SUBDIR}/build-branch.txt"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/write-build-branch.cmake
    VERBATIM
)

# Every produced bundle gets the next build number, Debug and Release alike, and
# the development one is moved to the checkout's archive/releases (Windows) or
# ghost-engine-workspace/export (macOS). Last, because it renames the
# bundle out from under the paths above. A Ninja POST_BUILD command on Windows is
# started without a shell that could run a .sh, so there the same step is a
# CMake script.
if(GHOST_DEVELOPMENT_EDITOR)
    set(GHOST_BUMP_DESTINATION "${GHOST_ENGINE_BUNDLE_DESTINATION}")
    set(GHOST_BUMP_FORMER_DESTINATION "${GHOST_ENGINE_FORMER_BUNDLE_DESTINATION}")
else()
    set(GHOST_BUMP_DESTINATION "")
    set(GHOST_BUMP_FORMER_DESTINATION "")
endif()
if(APPLE)
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/bump-version.sh" "$<TARGET_BUNDLE_DIR:${PROJECT_NAME}>" "${GHOST_BUMP_DESTINATION}" "${GHOST_BUMP_FORMER_DESTINATION}"
        VERBATIM
    )
elseif(WIN32)
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -DAPP_DIR=$<TARGET_FILE_DIR:${PROJECT_NAME}> "-DDESTINATION_DIR=${GHOST_BUMP_DESTINATION}"
                "-DFORMER_DESTINATION_DIR=${GHOST_BUMP_FORMER_DESTINATION}"
                -P ${CMAKE_CURRENT_SOURCE_DIR}/bump-version.cmake
        VERBATIM
    )
endif()
