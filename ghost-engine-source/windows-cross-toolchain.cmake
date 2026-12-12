# Builds the engine's Windows half on a Mac (sands-engine.md E11a): the runtime
# DLL, its import library and GhostPlayer.exe that a Windows export ships,
# compiled by clang-cl and linked by lld-link against Microsoft's C runtime and
# Windows SDK as xwin lays them out. Nothing of Microsoft's is in this
# repository: the SDK is fetched once per machine by windows-sdk.sh, under its
# licence, into GHOST_WINDOWS_SDK_DIR.
#
#   cmake -S . -B <dir> -DCMAKE_TOOLCHAIN_FILE=ghost-engine-source/windows-cross-toolchain.cmake
#
# GHOST_LLVM_DIR and GHOST_LLD_DIR name where clang-cl, llvm-lib, llvm-rc and
# lld-link are (Homebrew's llvm and lld by default), and GHOST_WINDOWS_SDK_DIR
# the xwin splat (~/Library/Application Support/Ghost Engine/toolchains/
# windows-sdk by default), each from the cache or the environment.

set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_VERSION 10.0)
set(CMAKE_SYSTEM_PROCESSOR AMD64)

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
# try_compile configures projects of its own with this file, and they see
# none of the cache unless told to pass these on.
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES GHOST_LLVM_DIR GHOST_LLD_DIR GHOST_WINDOWS_SDK_DIR)

foreach(tool "${GHOST_LLVM_DIR}/clang-cl" "${GHOST_LLD_DIR}/lld-link" "${GHOST_WINDOWS_SDK_DIR}/crt/include")
    if(NOT EXISTS "${tool}")
        message(FATAL_ERROR "windows-cross-toolchain.cmake: ${tool} is not there. Install Homebrew's llvm and lld, "
                            "and run ghost-engine-source/windows-sdk.sh for the SDK.")
    endif()
endforeach()

set(CMAKE_C_COMPILER "${GHOST_LLVM_DIR}/clang-cl")
set(CMAKE_CXX_COMPILER "${GHOST_LLVM_DIR}/clang-cl")
set(CMAKE_C_COMPILER_TARGET x86_64-pc-windows-msvc)
set(CMAKE_CXX_COMPILER_TARGET x86_64-pc-windows-msvc)
set(CMAKE_LINKER "${GHOST_LLD_DIR}/lld-link")
set(CMAKE_AR "${GHOST_LLVM_DIR}/llvm-lib")
set(CMAKE_RC_COMPILER "${GHOST_LLVM_DIR}/llvm-rc")
set(CMAKE_MT "${GHOST_LLVM_DIR}/llvm-mt")

# The SDK's headers as system headers (/imsvc, so their warnings stay theirs)
# and its libraries, for x64. /X-free: clang-cl reads no INCLUDE here anyway.
set(GHOST_WINDOWS_INCLUDE_FLAGS "")
foreach(directory crt/include sdk/include/ucrt sdk/include/um sdk/include/shared sdk/include/winrt)
    string(APPEND GHOST_WINDOWS_INCLUDE_FLAGS " /imsvc \"${GHOST_WINDOWS_SDK_DIR}/${directory}\"")
endforeach()
set(GHOST_WINDOWS_LIBRARY_FLAGS "")
foreach(directory crt/lib/x86_64 sdk/lib/um/x86_64 sdk/lib/ucrt/x86_64)
    string(APPEND GHOST_WINDOWS_LIBRARY_FLAGS " /libpath:\"${GHOST_WINDOWS_SDK_DIR}/${directory}\"")
endforeach()
# The compiler says it is the MSVC whose STL it is handed, which that STL
# checks for.
set(CMAKE_C_FLAGS_INIT "-fms-compatibility-version=19.44 ${GHOST_WINDOWS_INCLUDE_FLAGS}")
set(CMAKE_CXX_FLAGS_INIT "-fms-compatibility-version=19.44 ${GHOST_WINDOWS_INCLUDE_FLAGS}")
set(CMAKE_RC_FLAGS_INIT "/I \"${GHOST_WINDOWS_SDK_DIR}/sdk/include/um\" /I \"${GHOST_WINDOWS_SDK_DIR}/sdk/include/shared\"")
foreach(kind EXE SHARED MODULE)
    set(CMAKE_${kind}_LINKER_FLAGS_INIT "${GHOST_WINDOWS_LIBRARY_FLAGS}")
endforeach()

# CMake's own test programs link the release C runtime: the debug one is not
# fetched (it is not Microsoft's to redistribute, and nothing ships it).
set(CMAKE_TRY_COMPILE_CONFIGURATION Release)

# Only the target's own files are looked for in the SDK, never the Mac's.
set(CMAKE_FIND_ROOT_PATH "${GHOST_WINDOWS_SDK_DIR}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
