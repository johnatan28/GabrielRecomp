cmake_minimum_required(VERSION 3.20)

# ============================================================================
# GabrielRecomp - Van Helsing (original Xbox) - Static Recompilation
#
# Copy this template to your game project root and customize:
#   1. Change the project name below
#   2. Set XBOXRECOMP_DIR to where you cloned xboxrecomp
#   3. Adjust source file lists as you add game-specific code
#   4. Add any game-specific compile definitions or link libraries
# ============================================================================

project(GabrielRecomp C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# Common definitions
add_compile_definitions(
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

# ── xboxrecomp toolkit ──────────────────────────────────────────
#
# Option A: xboxrecomp as a subdirectory (simplest)
#   Place xboxrecomp/ next to your game project and use a relative path.
#
# Option B: find_package (if you install xboxrecomp system-wide)
#   find_package(xboxrecomp REQUIRED)
#
# Adjust this path to point to your xboxrecomp clone:
set(XBOXRECOMP_DIR "${CMAKE_CURRENT_SOURCE_DIR}/tools/xboxrecomp" CACHE PATH
    "Path to the xboxrecomp toolkit root directory")

# Clang targeting MinGW: the build the RecompLauncher prepare step runs on the
# player's PC (generated code cannot be shipped, so it is compiled there).
#   -fms-extensions   __declspec(thread) is ignored without it, and the toolkit
#                     keys some thread-locals on _WIN32 (nv2a_pb_exec.c NV_TLS):
#                     they would silently become process-wide variables. It also
#                     makes recomp_manual.c's `extern __declspec(thread) g_esp`
#                     and main.c's #pragma const_seg TLS callback work.
#   -fwrapv / -fno-strict-aliasing   the generated code models x86 registers and
#                     guest memory with plain integer arithmetic and pointer
#                     casts; MSVC never exploits either kind of UB, so neither
#                     may this build.
if(MINGW AND CMAKE_C_COMPILER_ID MATCHES "Clang")
    add_compile_options(-fms-extensions -fwrapv -fno-strict-aliasing
                        -Werror=implicit-function-declaration)
    # -fms-extensions also honours #pragma comment(lib, ...). The toolkit asks
    # for "xaudio2.lib", which MinGW ships only as libxaudio2_8.a (the DLL the
    # toolkit links explicitly anyway); give the linker that name for it.
    find_library(VH_MINGW_XAUDIO2_8 xaudio2_8 REQUIRED)
    set(VH_MINGW_LIBALIAS "${CMAKE_BINARY_DIR}/mingw-libalias")
    file(MAKE_DIRECTORY "${VH_MINGW_LIBALIAS}")
    file(COPY_FILE "${VH_MINGW_XAUDIO2_8}" "${VH_MINGW_LIBALIAS}/libxaudio2.a" ONLY_IF_DIFFERENT)
    link_directories("${VH_MINGW_LIBALIAS}")
endif()

# Add xboxrecomp as a subdirectory -- this builds all 6 runtime libraries
# and provides the 'xboxrecomp' umbrella target to link against.
add_subdirectory(${XBOXRECOMP_DIR} ${CMAKE_BINARY_DIR}/xboxrecomp)

# ── Recompiled game executable ──────────────────────────────────

# Collect generated recompiled code.
# The recomp pipeline outputs files into src/recomp/gen/.
# With --split 1000, you get gen_0000.c, gen_0001.c, etc.
# CONFIGURE_DEPENDS so re-running the recompiler picks up added/removed files
# without a manual re-configure. A plain GLOB is evaluated once at configure
# time, so a newly generated file (an extra chunk, recomp_stubs_unresolved.c)
# is silently left out of the build and shows up as unresolved externals.
set(VH_GEN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src/recomp/gen" CACHE PATH "Reference generated sources")
file(GLOB RECOMP_GEN_SOURCES CONFIGURE_DEPENDS "${VH_GEN_DIR}/*.c")

# Core game sources
set(GAME_SOURCES
    src/main.c
    src/vh_launch.c
    src/recomp_manual.c
    src/gpu/d3d11_backend.c
    # Add game-specific sources here, e.g.:
    # src/asset_loader.c
    # src/custom_renderer.c
)

# The recomp pipeline also generates a dispatch header and function declarations.
# These are included by the generated .c files:
#   src/recomp/gen/recomp_funcs.h    - extern declarations for all recompiled functions
#   src/recomp/recomp_dispatch.h     - binary search dispatch table
#   src/recomp/recomp_types.h        - register model, ICALL macros, MEM helpers

add_executable(${PROJECT_NAME} WIN32
    ${GAME_SOURCES}
    ${RECOMP_GEN_SOURCES}
)

# Link against the xboxrecomp umbrella target (all 6 runtime libraries)
target_link_libraries(${PROJECT_NAME} PRIVATE xboxrecomp)

# Include paths for generated recomp headers
target_include_directories(${PROJECT_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/recomp
    ${VH_GEN_DIR}
    ${XBOXRECOMP_DIR}/include
    ${XBOXRECOMP_DIR}/src/kernel
)

# Only the game-independent host main changes for this profile. European guest
# sources are compiled on the player's PC and never included in the SDK.
add_library(GabrielRecompEuHost OBJECT src/main.c)
target_compile_definitions(GabrielRecompEuHost PRIVATE VH_PROFILE_EU_AU=1)
target_include_directories(GabrielRecompEuHost PRIVATE $<TARGET_PROPERTY:${PROJECT_NAME},INCLUDE_DIRECTORIES>)
target_link_libraries(GabrielRecompEuHost PRIVATE xboxrecomp)

# Windows SDK libraries needed at link time
target_link_libraries(${PROJECT_NAME} PRIVATE
    d3d11
    d3dcompiler
    dxgi
    dxguid
    $<IF:$<BOOL:${MINGW}>,xinput1_4,xinput>   # see src/input/CMakeLists.txt
    winmm
    # Lets the fault handler resolve the host RIP back to the generated
    # function's symbol, i.e. to the guest function that faulted.
    dbghelp
)

# MSVC-specific: large address aware, increase section limit for big generated files
if(MSVC)
    target_link_options(${PROJECT_NAME} PRIVATE
        /LARGEADDRESSAWARE
    )
    # The generated code files can be very large. Increase object file section limit.
    target_compile_options(${PROJECT_NAME} PRIVATE /bigobj)
endif()

# ── Release stub (GabrielRecomp.exe in a RecompLauncher release) ─
#
# Holds no game code: it runs the setup step (runtime\prepare\prepare.py) and
# then the game the step built on the player's PC. See src/stub/vh_stub.c.
# Started on its own it shows the options window (src/stub/vh_options_window.c)
# and keeps them in <data>\settings.ini (src/stub/vh_settings.c); when the game
# is not built yet the same window asks for the disc and runs the setup step.
add_executable(GabrielRecompStub WIN32 src/stub/vh_stub.c src/stub/vh_settings.c
               src/stub/vh_options_window.c src/stub/vh_menu_audio.c src/stub/vh_proc.c src/vh_launch.c src/stub/vh_stub.rc)
target_include_directories(GabrielRecompStub PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_property(SOURCE src/stub/vh_stub.rc APPEND PROPERTY OBJECT_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/stub/assets/gabriel.ico;${CMAKE_CURRENT_SOURCE_DIR}/src/stub/assets/fireplace.pcm;${CMAKE_CURRENT_SOURCE_DIR}/src/stub/assets/lodge.bmp")
target_link_libraries(GabrielRecompStub PRIVATE shell32 user32 gdi32 comctl32 comdlg32 ole32 winmm uxtheme)
if(MINGW)
    target_link_options(GabrielRecompStub PRIVATE -municode)
elseif(MSVC)
    # vh_stub.rc carries the manifest; the linker's own would be a duplicate.
    target_link_options(GabrielRecompStub PRIVATE /MANIFEST:NO)
endif()

# ── Profiling symbols (optional) ────────────────────────────────
#
# -DVH_PROFILE_SYMBOLS=ON writes a PDB next to the exe so scripts/prof.py can
# name hot functions: full debug info for the toolkit and src/*.c, public
# symbols only (link /DEBUG) for the 1.3M generated lines, which keeps the
# build time close to a plain Release. Optimisation flags are unchanged.
option(VH_PROFILE_SYMBOLS "Emit a PDB for sampling profiles" OFF)
if(MSVC AND VH_PROFILE_SYMBOLS)
    foreach(t xbox_kernel xbox_nv2a xbox_d3d8 xbox_apu xbox_dsound xbox_input)
        if(TARGET ${t})
            target_compile_options(${t} PRIVATE /Zi /FS)
        endif()
    endforeach()
    set_source_files_properties(${GAME_SOURCES} PROPERTIES COMPILE_OPTIONS "/Zi;/FS")
    target_link_options(${PROJECT_NAME} PRIVATE /DEBUG /OPT:REF /OPT:ICF)
endif()

# ── Game-specific additions ─────────────────────────────────────
#
# Add any game-specific libraries, loaders, or custom renderers below.
# Examples:
#
# # Custom texture loader for your game's format
# target_sources(${PROJECT_NAME} PRIVATE src/texture_loader.c)
#
# # If your game uses RenderWare, you may need a RW bridge layer
# target_sources(${PROJECT_NAME} PRIVATE src/rw_bridge.c)
#
# # Additional compile definitions for debugging
# target_compile_definitions(${PROJECT_NAME} PRIVATE
#     ENABLE_ICALL_TRACE=1
#     VERBOSE_KERNEL_LOG=1
# )
