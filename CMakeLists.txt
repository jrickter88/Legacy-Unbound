cmake_minimum_required(VERSION 3.20)
project(gdl_port LANGUAGES C CXX)

# Layout and plan: docs/architecture.md.
#   gdl_platform  - SDL2 window, clock, audio device; GL 3.3 renderer
#   gdl_game      - the decomp's code, from the generated copy in build/gen
#                   (added once decomp/src has code)
#   gdl           - the executable

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# 32-bit first: the Xbox code and data assume 4-byte pointers. A 32-bit
# build needs an x86 host (Windows: -A Win32; Linux: -m32). macOS arm64
# has no 32-bit target, so the Mac build is 64-bit and goes through the
# layout tables from the start.
if(CMAKE_SIZEOF_VOID_P EQUAL 4)
  set(GDL_PTR32 ON)
else()
  set(GDL_PTR32 OFF)
endif()
message(STATUS "gdl: ${CMAKE_SIZEOF_VOID_P}-byte pointers (GDL_PTR32=${GDL_PTR32})")
# Nintendo Switch: devkitPro's Switch.cmake toolchain sets NINTENDO_SWITCH.
# 64-bit arm64 only, so no boot path and, later, the layout tables
# (docs/switch.md).
if(NINTENDO_SWITCH)
  message(STATUS "gdl: Nintendo Switch (devkitA64, libnx)")
endif()

# Android (docs/android.md): the NDK's toolchain file sets ANDROID. arm64
# only, the game build (GDL_GAME_C) over SDL2's Android backend and OpenGL
# ES 3.2, as libmain.so in an APK (android/, Gradle).
if(ANDROID)
  if(NOT CMAKE_ANDROID_ARCH_ABI STREQUAL "arm64-v8a" AND NOT ANDROID_ABI STREQUAL "arm64-v8a")
    message(FATAL_ERROR "gdl: Android builds are arm64-v8a only")
  endif()
  set(GDL_ANDROID ON)
  set(CMAKE_POSITION_INDEPENDENT_CODE ON)
  set(GDL_GAME_C ON CACHE BOOL "" FORCE)
  set(GDL_DATA_AT_RUNTIME ON CACHE BOOL "" FORCE)
  set(GDL_FETCH_SDL2 ON CACHE BOOL "" FORCE)
  # GLES instead of desktop GL (gdl_gl.h, d3d_shader.c, platform.c).
  add_compile_definitions(GDL_GLES=1)
  # 16 KB pages: Google Play's requirement for Android 15 devices; still
  # loads where pages are 4 KB.
  add_link_options("LINKER:-z,max-page-size=16384")
  message(STATUS "gdl: Android ${ANDROID_PLATFORM} arm64-v8a (docs/android.md)")
endif()

option(GDL_FETCH_SDL2 "Always build SDL2 from source instead of using an installed one" OFF)
# Functional C (docs/functional-c-experiment.md): OFF keeps the original
# x86 for every function the decomp hasn't matched; ON makes the boot path
# use src/functional's C for the functions it lists instead.
option(GDL_FUNCTIONAL_C "Boot path: replace the original asm of src/functional's functions with their C" OFF)
# The Switch's game build on 64-bit Windows (docs/pc64.md): gdl.exe links the
# decomp's C, the generated stubs and src/game exactly as gdl.nro does, over
# the PC platform layer, so a gdl.nro crash can be reproduced headless on the
# PC. Its own build folder; it doesn't replace the Win32 boot path.
option(GDL_GAME_C "64-bit Windows: build gdl.exe from the decomp's C, as the Switch's gdl.nro" OFF)
if(GDL_GAME_C AND NOT NINTENDO_SWITCH AND NOT GDL_ANDROID)
  if(MSVC AND CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(GDL_LINUX OFF)
  elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SIZEOF_VOID_P EQUAL 8
         AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
    # 64-bit Linux (docs/linux.md): the same game build with GCC or clang,
    # for the Steam Deck and other Linux PCs.
    set(GDL_LINUX ON)
  elseif(APPLE AND CMAKE_SIZEOF_VOID_P EQUAL 8 AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm64|aarch64)$")
    # macOS on Apple Silicon (docs/macos.md): the same game build with
    # Apple clang, OpenGL 4.1, Mach-O and Apple's linker.
    set(GDL_MACOS ON)
  else()
    message(FATAL_ERROR "GDL_GAME_C needs 64-bit MSVC (-A x64), x86-64 Linux or arm64 macOS; the Switch builds it on its own")
  endif()
endif()
if(GDL_GAME_C AND MSVC)
  # The forwarders to the platform's gdl_ functions are MASM (switch_stubs.py).
  enable_language(ASM_MASM)
  # A release install is this build's gdl.exe and gdl-launcher.exe: the C
  # runtime linked in (/MT), so they start on a PC without the Visual C++
  # redistributable (VCRUNTIME140.dll). Every target here, SDL2 built from
  # source included, takes the same runtime. FFmpeg's DLLs import none.
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  set(CMAKE_POLICY_DEFAULT_CMP0091 NEW)
  set(SDL_FORCE_STATIC_VCRT ON CACHE BOOL "" FORCE)
endif()
if(GDL_GAME_C AND NOT NINTENDO_SWITCH)
  message(STATUS "gdl: GDL_GAME_C, the decomp's C as on the Switch (docs/pc64.md, docs/linux.md, docs/macos.md)")
endif()
if(GDL_LINUX)
  # The folder build is handed around (package_linux.py): no builder's home
  # path in its __FILE__ strings (SDL's asserts) or debug paths. Before
  # SDL2, so its sources take it too.
  add_compile_options("-ffile-prefix-map=${CMAKE_BINARY_DIR}=build"
                      "-ffile-prefix-map=${PROJECT_SOURCE_DIR}=.")
endif()
if(GDL_MACOS OR GDL_ANDROID)
  # The app is handed around too (package_macos.py, the APK): the same mapping.
  add_compile_options("-ffile-prefix-map=${CMAKE_BINARY_DIR}=build"
                      "-ffile-prefix-map=${PROJECT_SOURCE_DIR}=.")
endif()
find_package(Python3 3.9 REQUIRED COMPONENTS Interpreter)

# The version baked into gdl-launcher.exe, gdl.exe and gdl.nro (and its
# NACP), and where updates come from (docs/updater.md). A release build sets
# GDL_VERSION to dotted integers (a leading v is dropped); "dev" builds never
# offer an update. GDL_UPDATE_URL, when set, replaces GDL_UPDATE_REPO's
# releases/latest; GDL_UPDATE_URL in the environment or [update] url in
# gdl.ini replace both at run time.
set(GDL_VERSION "dev" CACHE STRING "Release version (dotted integers, e.g. 1.2.0), or dev")
set(GDL_UPDATE_REPO "trailerparktycoon/Legacy-Unbound" CACHE STRING "GitHub owner/repo the releases come from")
set(GDL_UPDATE_URL "" CACHE STRING "Release feed URL; empty: GDL_UPDATE_REPO's releases/latest")
# What an update does: apply (download, check, swap in) or notify (say so
# and point at the release page, for releases without prebuilt binaries).
set(GDL_UPDATE_MODE "apply" CACHE STRING "Updates: apply or notify")
set_property(CACHE GDL_UPDATE_MODE PROPERTY STRINGS apply notify)
if(NOT GDL_UPDATE_MODE MATCHES "^(apply|notify)$")
  message(FATAL_ERROR "GDL_UPDATE_MODE must be apply or notify, not ${GDL_UPDATE_MODE}")
endif()
string(REGEX REPLACE "^[vV]" "" GDL_VERSION_CLEAN "${GDL_VERSION}")
if(NOT GDL_VERSION_CLEAN STREQUAL "dev" AND NOT GDL_VERSION_CLEAN MATCHES "^[0-9]+(\\.[0-9]+)?(\\.[0-9]+)?(\\.[0-9]+)?$")
  message(FATAL_ERROR "GDL_VERSION must be dev or dotted integers (1.2.0), not ${GDL_VERSION}")
endif()
if(GDL_UPDATE_URL)
  set(GDL_UPDATE_FEED "${GDL_UPDATE_URL}")
else()
  set(GDL_UPDATE_FEED "https://api.github.com/repos/${GDL_UPDATE_REPO}/releases/latest")
endif()
message(STATUS "gdl: version ${GDL_VERSION_CLEAN}, updates (${GDL_UPDATE_MODE}) from ${GDL_UPDATE_FEED}")

# The decomp the build reads: -DGDL_DECOMP_DIR=<path>, else the
# GDL_DECOMP_DIR environment variable at the first configure, else the
# decomp/ submodule. A lane can build a port worktree against its own
# gdl-decomp worktree this way, without a junction in place of decomp/.
# Every generator gets the same path: GDL_PY runs Python with
# GDL_DECOMP_DIR set (tools/scripts/decomp_dir.py reads it). With the
# default the commands are exactly as before.
set(GDL_DECOMP_DEFAULT "${PROJECT_SOURCE_DIR}/decomp")
if(NOT "$ENV{GDL_DECOMP_DIR}" STREQUAL "")
  set(GDL_DECOMP_DEFAULT "$ENV{GDL_DECOMP_DIR}")
endif()
set(GDL_DECOMP_DIR "${GDL_DECOMP_DEFAULT}" CACHE PATH "The gdl-decomp checkout to build from")
get_filename_component(GDL_DECOMP_DIR "${GDL_DECOMP_DIR}" ABSOLUTE)
if(GDL_DECOMP_DIR STREQUAL "${PROJECT_SOURCE_DIR}/decomp")
  set(GDL_PY Python3::Interpreter)
else()
  if(NOT EXISTS "${GDL_DECOMP_DIR}/config/xbox/splits.txt")
    message(FATAL_ERROR "gdl: GDL_DECOMP_DIR ${GDL_DECOMP_DIR} is not a gdl-decomp checkout")
  endif()
  message(STATUS "gdl: decomp from ${GDL_DECOMP_DIR}")
  set(GDL_PY "${CMAKE_COMMAND}" -E env "GDL_DECOMP_DIR=${GDL_DECOMP_DIR}"
      "$<TARGET_FILE:Python3::Interpreter>")
endif()

# SDL2 first, so it builds with its own flags rather than the port's.
include(cmake/sdl2.cmake)
# Android: SDL2 loads GLES and EGL itself; the renderer reaches GL only
# through SDL_GL_GetProcAddress (gdl_gl.h).
if(NOT GDL_ANDROID)
  find_package(OpenGL REQUIRED)
endif()

# Flags for port and game code only.
set(GDL_COMPAT "${CMAKE_CURRENT_SOURCE_DIR}/include/port_compat.h")
function(gdl_target_defaults target)
  target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
  if(MSVC)
    target_compile_options(${target} PRIVATE "/FI${GDL_COMPAT}" /W3)
    if(GDL_PTR32 AND CMAKE_C_COMPILER_ID STREQUAL "MSVC")
      # The reference build: x87 code like the original's MSVC 7.0, with
      # every float result rounded to its declared type (/fp:strict), since
      # MSVC x86 otherwise keeps excess precision on the x87 stack
      # (docs/lessons, "Float determinism"). The x87 control word
      # itself is set at run time (src/platform/sdl/fpu.c).
      target_compile_options(${target} PRIVATE /fp:strict /arch:IA32)
    endif()
  else()
    target_compile_options(${target} PRIVATE -include "${GDL_COMPAT}" -Wall -Wextra
                           -fno-strict-aliasing)
    if(NINTENDO_SWITCH OR GDL_LINUX OR GDL_MACOS OR GDL_ANDROID)
      # The same flags on 64-bit Linux and macOS, whose game must step exactly as
      # the Switch's and the PC's (rollback crossplay, docs/linux.md).
      # GCC contracts a * b + c into an FMA on arm64 by default, and the
      # original wrapped signed overflow (docs/lessons, "Float determinism").
      # Plain char is unsigned on arm64 but signed on the Xbox and the PC:
      # the game keeps -1 in char fields (struct item's opener), which the
      # Switch read as 255, splitting a LAN game from the PC
      # (docs/netplay.md). Frame records everywhere, for the crash report's
      # backtrace.
      target_compile_options(${target} PRIVATE -ffp-contract=off -fwrapv -fsigned-char
                             -fno-omit-frame-pointer)
    else()
      # The same on Linux and the Mac, which play LAN games with PCs and
      # Switches: Apple's clang contracts into FMAs on arm64 by default.
      target_compile_options(${target} PRIVATE -ffp-contract=off -fwrapv -fsigned-char)
    endif()
    if(GDL_MACOS)
      # The SDK's headers turn sprintf, strncpy and the rest into
      # __builtin___*_chk macros, which break the game's own prototypes
      # for them.
      target_compile_definitions(${target} PRIVATE _FORTIFY_SOURCE=0)
    endif()
    if(GDL_ANDROID)
      # The same in bionic's headers; the NDK's flags turn it on.
      target_compile_options(${target} PRIVATE -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0)
    endif()
  endif()
endfunction()

# The generated copy of the decomp. The generator only writes files whose
# content changed, so running it every build is cheap.
# The data units (src/data, src/rdata) come with it, made from the player's
# files when the decomp leaves them out; with GDL_DATA_AT_RUNTIME they hold
# no game values and the game fills them from default.xbe at start-up
# (docs/data-at-runtime.md). datarun_table.c lists their fill functions.
# A tree whose decomp has no src/rdata but datarun/ (the public one) can
# only build this way, so there it is the default.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/datarun/src/rdata" AND NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/decomp/src/rdata")
  set(GDL_DATA_AT_RUNTIME_DEFAULT ON)
else()
  set(GDL_DATA_AT_RUNTIME_DEFAULT OFF)
endif()
option(GDL_DATA_AT_RUNTIME "Game builds: data tables without the game's values, filled from default.xbe at start-up" ${GDL_DATA_AT_RUNTIME_DEFAULT})
set(GDL_GEN_DIR "${CMAKE_BINARY_DIR}/gen")
set(GDL_DATARUN_TABLE "${CMAKE_BINARY_DIR}/switch-stubs/datarun_table.c")
set(GDL_GEN_ARGS --datarun-table "${GDL_DATARUN_TABLE}" --rdata-cache "${CMAKE_BINARY_DIR}/gen-rdata")
if(GDL_DATA_AT_RUNTIME)
  list(APPEND GDL_GEN_ARGS --data-at-runtime)
  message(STATUS "gdl: GDL_DATA_AT_RUNTIME, data tables filled from default.xbe at start-up")
endif()
add_custom_target(gdl_gen ALL
  COMMAND ${GDL_PY} "${CMAKE_CURRENT_SOURCE_DIR}/tools/scripts/gen_game.py"
          --out "${GDL_GEN_DIR}" ${GDL_GEN_ARGS}
  BYPRODUCTS "${GDL_DATARUN_TABLE}"
  WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
  COMMENT "Generating build/gen from the decomp"
  VERBATIM)

add_library(gdl_platform STATIC
  src/platform/sdl/capture.c
  src/platform/sdl/clock.c
  src/platform/sdl/config.c
  src/platform/sdl/fpu.c
  src/platform/sdl/gamescope.c
  src/platform/sdl/loadstats.c
  src/platform/sdl/platform.c
  src/platform/sdl/sleep.c
  src/platform/sdl/video_options.c
  src/platform/sdl/vpad.c
  src/platform/gl/gl.c
  src/platform/gl/rt.c
  src/platform/xdk/xdk_mem.c
  src/platform/xbe.c
  src/platform/button_words.c
  src/platform/pad_layout.c
  src/platform/portable.c)
gdl_target_defaults(gdl_platform)
target_compile_definitions(gdl_platform PRIVATE _CRT_SECURE_NO_WARNINGS)
target_include_directories(gdl_platform PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
if(GDL_ANDROID)
  target_link_libraries(gdl_platform PUBLIC SDL2::SDL2 log)
else()
  target_link_libraries(gdl_platform PUBLIC SDL2::SDL2 OpenGL::GL)
endif()
if(NINTENDO_SWITCH)
  # libnx calls userAppInit/userAppExit around main (logs, sdmc paths,
  # settings) and __libnx_exception_handler on a fault (the crash report).
  # Its references are weak, which never pull a member out of a static
  # library, so every executable asks for them by name. __libnx_initheap
  # (nx_heap.c) replaces libnx's weak one: a second NRO in the same
  # Homebrew Menu session skips heap pages the first one left locked.
  target_sources(gdl_platform PRIVATE src/platform/switch/nx_init.c src/platform/switch/nx_pad.c
                 src/platform/switch/nx_applet.c src/platform/switch/nx_crash.c
                 src/platform/switch/nx_rumble.c src/platform/switch/nx_cpu.c
                 src/platform/switch/nx_heap.c src/platform/switch/nx_vsync.c)
  target_link_options(gdl_platform INTERFACE "LINKER:-u,userAppInit" "LINKER:-u,userAppExit"
                      "LINKER:-u,__libnx_exception_handler" "LINKER:-u,__libnx_initheap")
endif()

if(APPLE)
  # The display's vblanks for the frame clock (a CVDisplayLink).
  target_sources(gdl_platform PRIVATE src/platform/sdl/mac_vsync.c)
  target_link_libraries(gdl_platform PUBLIC "-framework CoreVideo" "-framework ApplicationServices")
endif()

# Before the modules, so their tests register.
enable_testing()

# The XDK replacement modules (src/platform/xdk/README.md). Each folder owns
# its own CMakeLists.txt. gdl_platform calls their hooks and they use its
# config and clock, so the static libraries depend on each other.
set(GDL_XDK_MODULES gfx audio xapi)
foreach(mod IN LISTS GDL_XDK_MODULES)
  add_subdirectory(src/platform/xdk/${mod})
  target_link_libraries(gdl_platform PUBLIC gdl_xdk_${mod})
endforeach()

# Functional C for functions the decomp hasn't matched (GDL_FUNCTIONAL_C).
add_subdirectory(src/functional)

# gdlboot.exe over gdlhost.dll: the game's own x86 code (32-bit Windows only).
set(GDL_BOOT_XDK_LIBS)
foreach(mod IN LISTS GDL_XDK_MODULES)
  list(APPEND GDL_BOOT_XDK_LIBS gdl_xdk_${mod})
endforeach()
add_subdirectory(src/platform/boot)

if(GDL_ANDROID)
  # SDLActivity loads libmain.so and calls its SDL_main (SDL_main.h
  # renames main).
  add_library(gdl SHARED src/platform/sdl/main.c src/platform/sdl/disc_find.c)
  set_target_properties(gdl PROPERTIES OUTPUT_NAME main)
  gdl_target_defaults(gdl)
  target_link_libraries(gdl PRIVATE gdl_platform)
  # Every exit in libmain.so runs only its own exit handlers, then ends the
  # process (main.c's __wrap_exit).
  target_link_options(gdl PRIVATE -Wl,--wrap=exit)
else()
add_executable(gdl src/platform/sdl/main.c src/platform/sdl/disc_find.c)
gdl_target_defaults(gdl)
target_link_libraries(gdl PRIVATE gdl_platform)
# The port owns main(); no SDL2main.
target_compile_definitions(gdl PRIVATE SDL_MAIN_HANDLED)
endif()
if(GDL_GAME_C AND WIN32)
  # No console window behind the game when a player starts gdl.exe; its
  # output still goes to whatever handles it was given (the launcher's
  # last-run.log, ci.py's pipe, GDL_LOG), and a command prompt's console
  # when started from one (src/platform/sdl/main.c).
  set_target_properties(gdl PROPERTIES WIN32_EXECUTABLE ON)
  target_link_options(gdl PRIVATE /ENTRY:mainCRTStartup)
endif()
add_dependencies(gdl gdl_gen)

# The updater's core: version, release feed, SHA-256, HTTP (src/update).
add_subdirectory(src/update)
# Problem reports: collect, redact, pack and send (src/report, docs/report.md).
add_subdirectory(src/report)

# The decomp's C as a library, its stubs and a link check (the Switch, and
# 64-bit Windows with GDL_GAME_C; src/game/CMakeLists.txt).
if(NINTENDO_SWITCH OR GDL_GAME_C)
  # The movie player those builds use in place of the Xbox's
  # (src/platform/movie, docs/movies.md).
  add_subdirectory(src/platform/movie)
  add_subdirectory(src/game)
  # FFmpeg's DLLs next to gdl.exe (pc64).
  gdl_movie_copy_dlls(gdl)
endif()

# The PC launcher: settings, game files and Play (launcher/, docs/launcher.md).
if(NOT NINTENDO_SWITCH AND NOT GDL_ANDROID)
  add_subdirectory(launcher)
endif()

# The Linux folder build (docs/linux.md, tools/scripts/package_linux.py):
# gdl and gdl-launcher side by side with the shared libraries in lib/, found
# through RPATH $ORIGIN/lib wherever the folder is unpacked. `cmake --install`
# writes that folder (the FFmpeg libraries come from src/platform/movie).
if(GDL_LINUX)
  set_target_properties(gdl gdl_launcher PROPERTIES
    BUILD_RPATH "$ORIGIN/lib"
    INSTALL_RPATH "$ORIGIN/lib")
  install(TARGETS gdl gdl_launcher RUNTIME DESTINATION .)
  # The package's allow-list refuses game files and strays (no build needed).
  add_test(NAME package_linux_selftest
    COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tools/scripts/package_linux.py" --self-test)
  set_tests_properties(package_linux_selftest PROPERTIES PASS_REGULAR_EXPRESSION "self-test PASS")
endif()

# The Mac's folder build (docs/macos.md): FFmpeg's dylibs in lib/ next to
# gdl, found through @executable_path/lib; the build tree also finds them
# where build_ffmpeg.py put them (CMake adds that folder itself).
if(GDL_MACOS)
  set_target_properties(gdl gdl_launcher PROPERTIES
    BUILD_RPATH "@executable_path/lib"
    INSTALL_RPATH "@executable_path/lib")
  install(TARGETS gdl gdl_launcher RUNTIME DESTINATION .)
  # The app's allow-list refuses game files and strays (no build needed).
  add_test(NAME package_macos_selftest
    COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tools/scripts/package_macos.py" --self-test)
  set_tests_properties(package_macos_selftest PROPERTIES PASS_REGULAR_EXPRESSION "self-test PASS")
endif()

# The platform smoke test (headless ctest here, gdl_smoke.nro on the Switch).
add_subdirectory(src/platform/smoke)
if(NINTENDO_SWITCH)
  add_subdirectory(src/platform/switch)
endif()

# Three fixed-clock frames are exactly 50000 us, and the line names the
# pointer size the build was configured for. The no-display runs take the
# paths a headless host without a display takes: SDL's dummy video driver
# (no GL context), and a video driver that doesn't exist (SDL_Init fails).
math(EXPR GDL_PTR_BITS "${CMAKE_SIZEOF_VOID_P} * 8")
set(GDL_SMOKE_OUT "gdl: 3 frames, clock 50000 us \\(fixed\\), ${GDL_PTR_BITS}-bit")
set(GDL_SMOKE_ENV "GDL_HEADLESS=1;GDL_FRAMES=3;SDL_AUDIODRIVER=dummy")
# With GDL_GAME_C gdl.exe runs the game, not empty frames (ci.py's pc64 step
# runs it instead).
if(NOT GDL_GAME_C)
add_test(NAME headless_smoke COMMAND gdl)
set_tests_properties(headless_smoke PROPERTIES
  ENVIRONMENT "${GDL_SMOKE_ENV}"
  PASS_REGULAR_EXPRESSION "${GDL_SMOKE_OUT}")
add_test(NAME headless_no_gl COMMAND gdl)
set_tests_properties(headless_no_gl PROPERTIES
  ENVIRONMENT "${GDL_SMOKE_ENV};SDL_VIDEODRIVER=dummy"
  PASS_REGULAR_EXPRESSION "${GDL_SMOKE_OUT}")
add_test(NAME headless_no_video COMMAND gdl)
set_tests_properties(headless_no_video PROPERTIES
  ENVIRONMENT "${GDL_SMOKE_ENV};SDL_VIDEODRIVER=gdl-none"
  PASS_REGULAR_EXPRESSION "${GDL_SMOKE_OUT}")
endif()

# The x87 control word: the Xbox's by default, GDL_X87_CW to override, and
# put back after something changes it (src/platform/sdl/fpu.c).
add_executable(platform_fpu src/platform/sdl/tests/test_fpu.c)
gdl_target_defaults(platform_fpu)
target_link_libraries(platform_fpu PRIVATE gdl_platform)
target_compile_definitions(platform_fpu PRIVATE SDL_MAIN_HANDLED)
add_test(NAME platform_fpu COMMAND platform_fpu)
add_test(NAME platform_fpu_env COMMAND platform_fpu 037F)
set_tests_properties(platform_fpu_env PROPERTIES ENVIRONMENT "GDL_X87_CW=037F")

# The game files next to the game and the launcher: disc/Default.xbe found
# as disc/default.xbe off Windows, where names keep their case
# (src/platform/sdl/disc_find.c). The folder holds an empty file, no game file.
set(GDL_DISC_FIND_DIR "${PROJECT_BINARY_DIR}/test_disc_find")
file(MAKE_DIRECTORY "${GDL_DISC_FIND_DIR}/disc")
file(WRITE "${GDL_DISC_FIND_DIR}/disc/Default.xbe" "")
# A disc folder holding only the disc's video part, as a PC's DVD drive
# shows an Xbox disc (gdl_disc_video_only).
file(MAKE_DIRECTORY "${GDL_DISC_FIND_DIR}/video/disc/VIDEO_TS")
add_executable(platform_disc_find src/platform/sdl/tests/test_disc_find.c src/platform/sdl/disc_find.c)
gdl_target_defaults(platform_disc_find)
target_compile_definitions(platform_disc_find PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME platform_disc_find COMMAND platform_disc_find "${GDL_DISC_FIND_DIR}/")

# Invite links: only a link of exactly the right shape gives a room code
# (include/gdl_invite.h).
add_executable(platform_invite src/platform/sdl/tests/test_invite.c)
gdl_target_defaults(platform_invite)
target_include_directories(platform_invite PRIVATE "${PROJECT_SOURCE_DIR}/include")
add_test(NAME platform_invite COMMAND platform_invite)

# gamescope and the Steam Deck from the session's variables, for starting in
# fullscreen there (src/platform/sdl/gamescope.c).
add_executable(platform_gamescope src/platform/sdl/tests/test_gamescope.c src/platform/sdl/gamescope.c)
gdl_target_defaults(platform_gamescope)
add_test(NAME platform_gamescope COMMAND platform_gamescope)

# Controllers' face-button layouts: the table, the A/B swap of SDL's
# mapping, and auto glyphs, on a virtual pad (src/platform/pad_layout.c).
add_executable(platform_pad_layout src/platform/sdl/tests/test_pad_layout.c)
gdl_target_defaults(platform_pad_layout)
target_link_libraries(platform_pad_layout PRIVATE gdl_platform)
target_compile_definitions(platform_pad_layout PRIVATE SDL_MAIN_HANDLED _CRT_SECURE_NO_WARNINGS)
add_test(NAME platform_pad_layout COMMAND platform_pad_layout)
set_tests_properties(platform_pad_layout PROPERTIES ENVIRONMENT "GDL_HEADLESS=1;SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy")

# The settings file: written with defaults, read back, overridden by the
# environment, and ignored by headless runs (src/platform/sdl/config.c).
add_executable(platform_config src/platform/sdl/tests/test_config.c)
gdl_target_defaults(platform_config)
target_link_libraries(platform_config PRIVATE gdl_platform)
target_compile_definitions(platform_config PRIVATE SDL_MAIN_HANDLED _CRT_SECURE_NO_WARNINGS)
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/test_config")
add_test(NAME platform_config COMMAND platform_config "${CMAKE_CURRENT_BINARY_DIR}/test_config")
