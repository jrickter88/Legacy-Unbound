# gdl_game: the decomp's C, from the generated copy in build/gen.
# Built for the Switch, where every
# function the game reaches must exist as C, and with GDL_GAME_C for 64-bit
# Windows the same way (docs/pc64.md), to reproduce Switch runs on the PC.
# The Win32 PC build keeps the boot path, where the original bytes fill the
# gaps. MSVC stands in for GCC on Windows: the GNU linker flags below have
# MSVC equivalents (/WHOLEARCHIVE, /FORCE:MULTIPLE), dumpbin reads the
# archives for switch_stubs.py, and the forwarders are MASM.
#
# What it calls and nobody defines becomes a generated stub that logs its
# name the first time it runs and stops the game, so the link always
# closes. tools/switch_stubs.py writes the stubs and the worklist
# (switch_stubs.json and .md in the build folder).

# The units the decomp's build compiles (its splits.txt), under build/gen.
# decomp/src also holds drafts and whole-file versions of the same
# functions, which no build uses. The .cpp units are compiled as C++
# without exceptions or RTTI; their headers put the game's functions in
# extern "C" blocks, so they keep the C names symbols.txt gives them. Ones
# that don't build yet are in switch_skip.txt.
set(GDL_GAME_SPLITS "${GDL_DECOMP_DIR}/config/xbox/splits.txt")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${GDL_GAME_SPLITS}")
file(STRINGS "${GDL_GAME_SPLITS}" GDL_GAME_UNITS REGEX "^src/[^ :]+\\.(c|cpp):")
set(GDL_GAME_SRCS)
# The data units are there even when the decomp leaves them out:
# gen_game.py makes them from the player's files (docs/data-at-runtime.md).
foreach(unit IN LISTS GDL_GAME_UNITS)
  string(REGEX REPLACE ":.*$" "" rel "${unit}")
  if(EXISTS "${GDL_DECOMP_DIR}/${rel}" OR rel MATCHES "^src/r?data/.*\\.c$")
    list(APPEND GDL_GAME_SRCS "${GDL_GEN_DIR}/${rel}")
  endif()
endforeach()
list(REMOVE_DUPLICATES GDL_GAME_SRCS)
# Units that don't build for aarch64 yet (switch_skip.txt).
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/switch_skip.txt")
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/switch_skip.txt" GDL_GAME_SKIP REGEX "^src/")
foreach(line IN LISTS GDL_GAME_SKIP)
  string(REGEX REPLACE "[ \t]*#.*$" "" rel "${line}")
  list(REMOVE_ITEM GDL_GAME_SRCS "${GDL_GEN_DIR}/${rel}")
endforeach()
set_source_files_properties(${GDL_GAME_SRCS} PROPERTIES GENERATED TRUE)
# Units that #include another .c or .cpp (items.15b.c includes items.15.c,
# a dozen include audio_whole.c). MSBuild's include tracking leaves out a
# file that is itself a compiled source in the project, so on the pc64
# build the includer's .obj went stale when only the included file
# changed. Make's dependency scan does follow them. The Visual Studio
# generator ignores OBJECT_DEPENDS on compiled sources, so for MSVC the
# edges, followed through nested includes, go to a list that a step
# before gdl_game's compile reads (tools/scripts/touch_includers.cmake):
# an includer older than a file it includes is touched, and MSBuild then
# rebuilds it as a changed source. The scan reads GDL_DECOMP_DIR, where
# gen_game.py copies from; a new such #include is picked up at the next
# configure (a splits.txt change, or any cmake run).
set(GDL_GAME_INCLUDE_EDGES)
if(MSVC)
  foreach(src IN LISTS GDL_GAME_SRCS)
    file(RELATIVE_PATH rel "${GDL_GEN_DIR}" "${src}")
    set(todo "${rel}")
    set(seen)
    set(deps)
    while(todo)
      list(POP_FRONT todo cur)
      if(NOT EXISTS "${GDL_DECOMP_DIR}/${cur}")
        continue()
      endif()
      file(STRINGS "${GDL_DECOMP_DIR}/${cur}" incs
           REGEX "^[ \t]*#[ \t]*include[ \t]+\"[^\"]+\\.(c|cpp)\"")
      get_filename_component(dir "${cur}" DIRECTORY)
      foreach(inc IN LISTS incs)
        string(REGEX REPLACE "^[^\"]*\"([^\"]+)\".*$" "\\1" f "${inc}")
        get_filename_component(f "${GDL_DECOMP_DIR}/${dir}/${f}" ABSOLUTE)
        file(RELATIVE_PATH f "${GDL_DECOMP_DIR}" "${f}")
        if(NOT f IN_LIST seen)
          list(APPEND seen "${f}")
          list(APPEND todo "${f}")
          list(APPEND deps "${GDL_GEN_DIR}/${f}")
        endif()
      endforeach()
    endwhile()
    if(deps)
      list(JOIN deps "|" deps)
      string(APPEND GDL_GAME_INCLUDE_EDGES "${src}|${deps}\n")
    endif()
  endforeach()
endif()
set(GDL_GAME_CPP_SRCS ${GDL_GAME_SRCS})
list(FILTER GDL_GAME_CPP_SRCS INCLUDE REGEX "\\.cpp$")
if(MSVC)
  set(GDL_GAME_NOEXC "/EHs-c-;/GR-;/D_HAS_EXCEPTIONS=0")
else()
  set(GDL_GAME_NOEXC "-fno-exceptions;-fno-rtti")
endif()
set_source_files_properties(${GDL_GAME_CPP_SRCS} PROPERTIES COMPILE_OPTIONS "${GDL_GAME_NOEXC}")
if(NOT GDL_GAME_SRCS)
  message(STATUS "gdl: decomp/src has no C; gdl_game skipped")
  return()
endif()

add_library(gdl_game STATIC ${GDL_GAME_SRCS})
gdl_target_defaults(gdl_game)
target_include_directories(gdl_game PRIVATE "${GDL_GEN_DIR}/include")
# Game code as the decomp writes it: the original compiler took these.
# -fpermissive: GCC 14 makes implicit declarations and pointer type
# mismatches errors, which the original compiler only warned about.
# MSVC takes them as warnings anyway; /bigobj for the largest data units.
if(MSVC)
  target_compile_options(gdl_game PRIVATE /w /bigobj)
  target_compile_definitions(gdl_game PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
  target_compile_options(gdl_game PRIVATE -w -fpermissive)
  if(GDL_ANDROID)
    # bionic's <stdlib.h> includes <stdio.h>, whose printf declaration
    # breaks in a unit that #defines printf before including it
    # (world.1b.c): those units get <stdio.h> before anything, so the later
    # include is a no-op.
    foreach(src IN LISTS GDL_GAME_SRCS)
      file(RELATIVE_PATH rel "${GDL_GEN_DIR}" "${src}")
      if(EXISTS "${GDL_DECOMP_DIR}/${rel}")
        file(STRINGS "${GDL_DECOMP_DIR}/${rel}" def_printf REGEX "^#define printf[ (]")
        if(def_printf)
          set_property(SOURCE "${src}" APPEND PROPERTY COMPILE_OPTIONS -include stdio.h)
        endif()
      endif()
    endforeach()
  endif()
  if(GDL_MACOS OR GDL_ANDROID)
    # Apple clang (and the NDK's) has no -fpermissive: the same mismatches back to
    # warnings (which -w hides), one by one.
    target_compile_options(gdl_game PRIVATE -Wno-error=implicit-function-declaration
      -Wno-error=implicit-int -Wno-error=incompatible-function-pointer-types
      -Wno-error=int-conversion -Wno-error=incompatible-pointer-types)
  endif()
endif()
add_dependencies(gdl_game gdl_gen)
# One maths library for the game on every platform (include/gdl_gamemath.h,
# docs/determinism.md): the decomp's sin, cos, tan, atan, atan2, acos and
# log go to gamemath.c, so PCs, Switches, Linux and Macs in one LAN game
# compute the same camera and the same angles. The 32-bit MSVC reference
# build keeps the x87 C runtime, as the original had.
if(NOT (MSVC AND GDL_PTR32))
  target_sources(gdl_game PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/gamemath.c")
  set(GDL_GAMEMATH_H "${PROJECT_SOURCE_DIR}/include/gdl_gamemath.h")
  if(MSVC)
    target_compile_options(gdl_game PRIVATE "/FI${GDL_GAMEMATH_H}")
  else()
    # SHELL: keeps the pair together (CMake folds a repeated -include).
    target_compile_options(gdl_game PRIVATE "SHELL:-include ${GDL_GAMEMATH_H}")
  endif()
endif()
if(NOT NINTENDO_SWITCH)
  add_executable(test_gamemath tests/test_gamemath.c gamemath.c)
  gdl_target_defaults(test_gamemath)
  target_link_libraries(test_gamemath PRIVATE gdl_functional_x87math)
  if(NOT MSVC)
    target_link_libraries(test_gamemath PRIVATE m)
  endif()
  add_test(NAME gamemath COMMAND test_gamemath)
  # The game's own options saved as they change (prefs_save.c).
  add_executable(test_prefs_save tests/test_prefs_save.c prefs_save.c)
  gdl_target_defaults(test_prefs_save)
  target_include_directories(test_prefs_save PRIVATE "${PROJECT_SOURCE_DIR}/include")
  add_test(NAME prefs_save COMMAND test_prefs_save)
endif()
# Rollback's write tracking (netstate_track.c, docs/netstate.md): every
# store in the game's own code calls a hook that marks the page it writes,
# so dirty-page snapshots know exactly which pages changed. GCC and clang
# only; the instrumentation is the thread sanitizer's calls (every load and
# store, a plain global's too: the address sanitizer's leaves out stores it
# can prove in bounds) with hooks of our own and no runtime; loads do
# nothing.
option(GDL_WRITE_TRACK "Mark the pages the game's stores write (rollback)" OFF)
if(GDL_WRITE_TRACK AND NOT MSVC)
  set(GDL_WRITE_TRACK_FLAGS -fsanitize=thread --param=tsan-instrument-func-entry-exit=0)
  # Every game source but the draw's own files, the whole frame: the logic
  # calls into code/mb (nodes, blits, text, the camera), the sound update
  # into code/iop. The draw's files (GDL_WRITE_TRACK_DRAW) cost most when
  # instrumented (the walk itself, pb_tree and mb_objects, is cheap and is
  # instrumented); their own state is the render side's (SIDE in
  # gamedata_sections.py), what they write into the game's nodes a go-back
  # writes again (gdl_mb_rewalk), and the rest is holes or marked
  # (netstate.c, patches.txt). The write census (GDL_WT_CENSUS=3 on pc64,
  # netstate.c, which has the same list) is what checks it.
  set(GDL_WRITE_TRACK_DRAW "/pb_objregs" "/pb_objects[.]c" "/mb_blit_draw[.]cpp" "/pb_texture" "/pb_dma[.]c" "/pb_render[.]c" "/pb_geom[.]c" "/pb_blit[.]c" "/pb_text[.]c" "/pb_frame" "/pb_screen[.]c")
  foreach(src ${GDL_GAME_SRCS})
    set(draw OFF)
    foreach(d ${GDL_WRITE_TRACK_DRAW})
      if(src MATCHES "${d}")
        set(draw ON)
      endif()
    endforeach()
    if(NOT draw)
      set_property(SOURCE "${src}" APPEND PROPERTY COMPILE_OPTIONS ${GDL_WRITE_TRACK_FLAGS})
    endif()
  endforeach()
endif()
# The game's .data and .bss in sections of their own, so a whole-game
# snapshot (netstate.c, docs/netstate.md) copies the game's memory and
# nothing of the platform's: tools/scripts/gamedata_sections.py renames them
# in the built library (and the data stubs' library below).
option(GDL_NETSTATE_SECTIONS "Gather the game's data in its own sections (netstate.c)" ON)
function(gdl_gamedata_sections target)
  if(NOT GDL_NETSTATE_SECTIONS)
    return()
  endif()
  if(MSVC)
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${GDL_PY} "${PROJECT_SOURCE_DIR}/tools/scripts/gamedata_sections.py" coff "$<TARGET_FILE:${target}>"
      VERBATIM)
  elseif(GDL_MACOS)
    # Mach-O: the section headers renamed in place (no objcopy on a Mac).
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${GDL_PY} "${PROJECT_SOURCE_DIR}/tools/scripts/gamedata_sections.py" macho "$<TARGET_FILE:${target}>"
      VERBATIM)
  elseif(CMAKE_OBJCOPY)
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${GDL_PY} "${PROJECT_SOURCE_DIR}/tools/scripts/gamedata_sections.py" elf
              --objcopy "${CMAKE_OBJCOPY}" "$<TARGET_FILE:${target}>"
      VERBATIM)
  endif()
endfunction()
gdl_gamedata_sections(gdl_game)
if(GDL_MACOS)
  # Apple's linker has no --allow-multiple-definition: a name the decomp
  # defines in several units keeps its first definition strong and the
  # rest weak, so the first wins as on the other builds (docs/macos.md).
  add_custom_command(TARGET gdl_game POST_BUILD
    COMMAND ${GDL_PY} "${PROJECT_SOURCE_DIR}/tools/scripts/macho_first_wins.py" "$<TARGET_FILE:gdl_game>"
    VERBATIM)
endif()
if(GDL_GAME_INCLUDE_EDGES)
  set(GDL_GAME_EDGES_FILE "${CMAKE_CURRENT_BINARY_DIR}/gdl_game_include_edges.txt")
  file(WRITE "${GDL_GAME_EDGES_FILE}" "${GDL_GAME_INCLUDE_EDGES}")
  add_custom_target(gdl_game_includers
    COMMAND "${CMAKE_COMMAND}" -DEDGES=${GDL_GAME_EDGES_FILE}
            -P "${PROJECT_SOURCE_DIR}/tools/scripts/touch_includers.cmake"
    COMMENT "gdl_game: units whose included .c changed")
  add_dependencies(gdl_game_includers gdl_gen)
  add_dependencies(gdl_game gdl_game_includers)
endif()

# The functions fakelib.h folds the PS2 SDK calls onto, with the bodies it
# documents (fakelib_folded.c). The port defines them, so they get no stub.
# fatal_log.c is the fatal-error screen (bulletproof_printf) as a log line;
# fatal_version.c holds the version it writes, an object of its own so
# entry.c setting it doesn't pull fatal_log.o into gdl (on macOS that
# clashed with gdl_game's bulletproof_printf and EmergencyMessageBox).
add_library(gdl_game_fakelib STATIC fakelib_folded.c fakelib_files.c fatal_log.c fatal_version.c)
gdl_target_defaults(gdl_game_fakelib)
# fatal_log.c's fatal.txt goes with the run files (gdl_run.h).
set_source_files_properties(fatal_log.c PROPERTIES INCLUDE_DIRECTORIES "${PROJECT_SOURCE_DIR}/include")
if(MSVC)
  target_compile_definitions(gdl_game_fakelib PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
# Where the run files go (run_dir.c, include/gdl_run.h): fatal_log.c,
# stub_log.c, the watchdog and the crash reports write there. Last in each
# link, after every library that names it.
add_library(gdl_game_rundir STATIC run_dir.c)
gdl_target_defaults(gdl_game_rundir)
target_include_directories(gdl_game_rundir PRIVATE "${PROJECT_SOURCE_DIR}/include")
if(MSVC)
  target_compile_definitions(gdl_game_rundir PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
# Port definitions over the platform's pads (g3d_pads.c), for the NRO only:
# gdl_game_link keeps every section, where pad.c would drag SDL and Mesa's
# unused objects in, so it links the generated stub for the same name. In
# the NRO this library comes before the stubs and wins.
add_library(gdl_game_pads STATIC g3d_pads.c)
gdl_target_defaults(gdl_game_pads)
target_include_directories(gdl_game_pads PRIVATE "${PROJECT_SOURCE_DIR}/include")

# The model files in the host layout (model_expand.c defines SetupModel,
# which has no C in the decomp yet), from field tables generated out of the
# decomp's headers (tools/scripts/gen_layouts.py). NRO only, before the
# stubs, like gdl_game_pads.
set(GDL_LAYOUTS_C "${CMAKE_CURRENT_BINARY_DIR}/layouts.c")
set(GDL_LAYOUTS_TOOL "${PROJECT_SOURCE_DIR}/tools/scripts/gen_layouts.py")
add_custom_command(
  OUTPUT "${GDL_LAYOUTS_C}"
  COMMAND ${GDL_PY} "${GDL_LAYOUTS_TOOL}" --include "${GDL_GEN_DIR}/include"
          --out "${GDL_LAYOUTS_C}"
          shared/mb_model.h:MODELHEADER shared/mb_model.h:ROMTEX mb/mb_objects.h:ROMOBJECT
  DEPENDS gdl_gen "${GDL_LAYOUTS_TOOL}"
  COMMENT "gen_layouts: model struct layouts"
  VERBATIM)
# The node-tree trace wraps two game functions with GNU ld's --wrap, which
# the MSVC linker has no form of, so it is GCC only.
if(MSVC)
  add_library(gdl_game_models STATIC model_expand.c netstate_mark.c player_watch.c gfx_menu.c buttons_menu.c prefs_save.c menu_fit.c quick_chat.c game_wide.c wide_hold.c "${GDL_LAYOUTS_C}")
else()
  add_library(gdl_game_models STATIC model_expand.c netstate_mark.c mbtree_trace.c player_watch.c gfx_menu.c buttons_menu.c prefs_save.c menu_fit.c quick_chat.c game_wide.c wide_hold.c
    "${GDL_LAYOUTS_C}")
endif()
gdl_target_defaults(gdl_game_models)
target_include_directories(gdl_game_models PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}"
  "${GDL_GEN_DIR}/include" "${PROJECT_SOURCE_DIR}/include")
if(NOT MSVC)
  target_compile_options(gdl_game_models PRIVATE -fpermissive)
endif()
add_dependencies(gdl_game_models gdl_gen)

# The state hash for cross-build determinism checks (statehash.c,
# GDL_STATEHASH, docs/statehash.md): reads the players, enemies and items
# through the decomp's headers, so it needs the generated include tree. The
# bot (trailer_bot.c, GDL_BOT) and CI's game rules report (gamecheck.c,
# GDL_GAMECHECK) read the same state.
add_library(gdl_game_statehash STATIC statehash.c gamecheck.c trailer_bot.c netstate.c netstate_track.c netstate_wp.c rollback.c rollback_smooth.c)
# The tracker also needs the port's code that writes the game's memory for
# it: the pads and files it fills in (fakelib, g3d_pads, xapi), the model
# setup.
if(GDL_WRITE_TRACK AND NOT MSVC)
  foreach(t gdl_game_fakelib gdl_game_pads gdl_game_models gdl_xdk_xapi)
    if(TARGET ${t})
      target_compile_options(${t} PRIVATE ${GDL_WRITE_TRACK_FLAGS})
    endif()
  endforeach()
  # The thread sanitizer instruments every load as well, and the tracker
  # needs only the stores: each read hook's call becomes a no-op in the
  # built libraries (tools/scripts/tsan_strip_reads.py). GDL_WRITE_TRACK_READS
  # keeps them (for measuring).
  option(GDL_WRITE_TRACK_READS "Keep the thread sanitizer's read hook calls" OFF)
  if(NOT GDL_WRITE_TRACK_READS)
    foreach(t gdl_game gdl_game_fakelib gdl_game_pads gdl_game_models)
      add_custom_command(TARGET ${t} POST_BUILD
        COMMAND ${GDL_PY} "${PROJECT_SOURCE_DIR}/tools/scripts/tsan_strip_reads.py" "$<TARGET_FILE:${t}>"
        VERBATIM)
    endforeach()
  endif()
endif()
gdl_target_defaults(gdl_game_statehash)
target_include_directories(gdl_game_statehash PRIVATE "${GDL_GEN_DIR}/include" "${PROJECT_SOURCE_DIR}/include")
if(MSVC)
  target_compile_definitions(gdl_game_statehash PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
  target_compile_options(gdl_game_statehash PRIVATE -fpermissive)
endif()
add_dependencies(gdl_game_statehash gdl_gen)

# The start screen and LAN lobby (net_screen.c, docs/netplay.md), drawn
# with the launcher's 2D code and fonts (launcher/ui_*.c), which are built
# into the game.
set(GDL_UI_FONTS_C "${CMAKE_CURRENT_BINARY_DIR}/game_fonts.c")
add_custom_command(OUTPUT "${GDL_UI_FONTS_C}"
  COMMAND ${GDL_PY} "${PROJECT_SOURCE_DIR}/tools/scripts/embed_files.py" "${GDL_UI_FONTS_C}"
          "font_regular=${PROJECT_SOURCE_DIR}/launcher/fonts/Lato-Regular.ttf"
          "font_bold=${PROJECT_SOURCE_DIR}/launcher/fonts/Lato-Bold.ttf"
          "font_display=${PROJECT_SOURCE_DIR}/launcher/fonts/NewRocker-Regular.ttf"
  DEPENDS "${PROJECT_SOURCE_DIR}/tools/scripts/embed_files.py"
  COMMENT "Embedding the start screen's fonts"
  VERBATIM)
add_library(gdl_game_netscreen STATIC net_screen.c net_title.c netcheck.c
  "${PROJECT_SOURCE_DIR}/launcher/ui_draw.c" "${PROJECT_SOURCE_DIR}/launcher/ui_font.c"
  "${PROJECT_SOURCE_DIR}/launcher/ui_scene.c" "${PROJECT_SOURCE_DIR}/launcher/ui_net.c"
  "${PROJECT_SOURCE_DIR}/launcher/ui_notes.c" "${PROJECT_SOURCE_DIR}/launcher/ui_report.c"
  "${PROJECT_SOURCE_DIR}/launcher/ui_saves.c" "${PROJECT_SOURCE_DIR}/launcher/saves_sync.c" "${GDL_UI_FONTS_C}")
target_include_directories(gdl_game_netscreen PRIVATE "${PROJECT_SOURCE_DIR}/launcher"
  "${PROJECT_SOURCE_DIR}/src/platform/gl" "${PROJECT_SOURCE_DIR}/include")
# The Switch's update offer (docs/updater.md) uses the updater's core.
# The report screens (docs/report.md) use src/report.
target_link_libraries(gdl_game_netscreen PRIVATE SDL2::SDL2 gdl_update gdl_report)
if(MSVC)
  target_compile_definitions(gdl_game_netscreen PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
  target_link_libraries(gdl_game_netscreen PRIVATE m)
endif()
# The start screen's netplay pages drawn to PPM files at the PC's and the
# Switch's sizes, without a window (ui_shots.c). Not on the Switch.
if(NOT NINTENDO_SWITCH)
  add_executable(gdl_ui_shots ui_shots.c "${PROJECT_SOURCE_DIR}/launcher/ui_draw.c"
    "${PROJECT_SOURCE_DIR}/launcher/ui_font.c" "${PROJECT_SOURCE_DIR}/launcher/ui_scene.c"
    "${PROJECT_SOURCE_DIR}/launcher/ui_net.c" "${PROJECT_SOURCE_DIR}/launcher/ui_notes.c"
    "${PROJECT_SOURCE_DIR}/src/platform/xdk/xapi/net_wire.c" "${PROJECT_SOURCE_DIR}/src/update/update_notes.c"
    "${GDL_UI_FONTS_C}")
  target_include_directories(gdl_ui_shots PRIVATE "${PROJECT_SOURCE_DIR}/launcher"
    "${PROJECT_SOURCE_DIR}/src/platform/xdk/xapi" "${PROJECT_SOURCE_DIR}/include")
  if(MSVC)
    target_compile_definitions(gdl_ui_shots PRIVATE _CRT_SECURE_NO_WARNINGS)
  else()
    target_link_libraries(gdl_ui_shots PRIVATE m)
  endif()
endif()

# The worklist and the stubs, from the archives' symbols. Every library
# that defines game-called names belongs here, or its names get stubs that
# win the link: texfmt's XGSwizzleRect was stubbed on hardware run 17.
set(GDL_STUBS_DIR "${CMAKE_BINARY_DIR}/switch-stubs")
set(GDL_STUBS_LIBS gdl_platform gdl_xdk_gfx gdl_xdk_texfmt gdl_xdk_audio gdl_xdk_xapi
    gdl_functional_crtstr gdl_functional_x87math gdl_game_fakelib gdl_game_models)
set(GDL_STUBS_LIB_FILES "$<TARGET_FILE:gdl_game>")
set(GDL_STUBS_PLATFORM_FILES)
foreach(lib IN LISTS GDL_STUBS_LIBS)
  if(TARGET ${lib})
    list(APPEND GDL_STUBS_LIB_FILES "$<TARGET_FILE:${lib}>")
    if(lib MATCHES "^gdl_(platform|xdk_)")
      list(APPEND GDL_STUBS_PLATFORM_FILES "$<TARGET_FILE:${lib}>")
    endif()
  endif()
endforeach()
set(GDL_STUBS_TOOL "${PROJECT_SOURCE_DIR}/tools/scripts/switch_stubs.py")
if(MSVC)
  # dumpbin sits next to cl; switch_stubs.py finds the C runtime's
  # libraries from there and the Windows SDK.
  get_filename_component(GDL_CL_DIR "${CMAKE_C_COMPILER}" DIRECTORY)
  set(GDL_STUBS_NM "${GDL_CL_DIR}/dumpbin.exe")
  set(GDL_STUBS_TOOLCHAIN msvc)
  set(GDL_FORWARD_SRC "${GDL_STUBS_DIR}/forward.asm")
  # An AddressSanitizer build (/fsanitize=address in the C or C++ flags):
  # switch_stubs.py then reads the ASan runtime's libraries too, so the
  # __asan_* names aren't stubbed. Other builds pass nothing new.
  set(GDL_STUBS_ASAN)
  string(TOUPPER "${CMAKE_BUILD_TYPE}" GDL_BT)
  foreach(v CMAKE_C_FLAGS CMAKE_CXX_FLAGS CMAKE_C_FLAGS_${GDL_BT} CMAKE_CXX_FLAGS_${GDL_BT}
            CMAKE_C_FLAGS_RELWITHDEBINFO CMAKE_CXX_FLAGS_RELWITHDEBINFO
            CMAKE_C_FLAGS_DEBUG CMAKE_CXX_FLAGS_DEBUG)
    if("${${v}}" MATCHES "[-/]fsanitize=address")
      set(GDL_STUBS_ASAN --asan)
    endif()
  endforeach()
else()
  set(GDL_STUBS_NM "${CMAKE_NM}")
  if(GDL_LINUX)
    # x86-64 Linux: glibc's names aren't stubbed, the forwarders jump
    # (docs/linux.md).
    set(GDL_STUBS_TOOLCHAIN linux --cc "${CMAKE_C_COMPILER}")
  elseif(GDL_MACOS)
    # arm64 macOS: libSystem's names aren't stubbed, the forwarders are
    # Mach-O branches, the stubs weak (docs/macos.md).
    set(GDL_STUBS_TOOLCHAIN darwin --cc "${CMAKE_C_COMPILER}")
    # The libraries gdl links ahead of the stubs, whose definitions must
    # win (switch_stubs.py --override).
    set(GDL_STUBS_OVERRIDE gdl_game_netscreen gdl_update gdl_game_statehash gdl_game_pads
        gdl_movie_play)
    set(GDL_STUBS_OVERRIDE_ARGS --override)
    foreach(lib IN LISTS GDL_STUBS_OVERRIDE)
      list(APPEND GDL_STUBS_OVERRIDE_ARGS "$<TARGET_FILE:${lib}>")
    endforeach()
  elseif(GDL_ANDROID)
    # arm64 Android: bionic's, libc++'s and the builtins' names aren't
    # stubbed; the forwarders are arm64 branches (docs/android.md).
    set(GDL_STUBS_TOOLCHAIN android --cc "${CMAKE_C_COMPILER}" --cc-target "${CMAKE_C_COMPILER_TARGET}"
        --sysroot "${CMAKE_SYSROOT}")
  else()
    set(GDL_STUBS_TOOLCHAIN gnu)
  endif()
  set(GDL_FORWARD_SRC "${GDL_STUBS_DIR}/forward.c")
endif()
add_custom_command(
  OUTPUT "${GDL_STUBS_DIR}/stubs.c" "${GDL_FORWARD_SRC}" "${GDL_STUBS_DIR}/forward_check.c"
         "${GDL_STUBS_DIR}/datafill_table.c" "${GDL_STUBS_DIR}/datafill_layouts.c"
         "${GDL_STUBS_DIR}/datafill_checks.cpp"
         "${GDL_STUBS_DIR}/link.json" "${GDL_STUBS_DIR}/switch_stubs.json"
         "${GDL_STUBS_DIR}/switch_stubs.md"
  COMMAND ${GDL_PY} "${GDL_STUBS_TOOL}" link
          --out "${GDL_STUBS_DIR}" --nm "${GDL_STUBS_NM}" --toolchain ${GDL_STUBS_TOOLCHAIN}
          ${GDL_STUBS_ASAN}
          ${GDL_STUBS_OVERRIDE_ARGS}
          --game "$<TARGET_FILE:gdl_game>"
          --libs ${GDL_STUBS_LIB_FILES} --platform ${GDL_STUBS_PLATFORM_FILES}
          --gen "${GDL_GEN_DIR}"
  COMMAND ${GDL_PY} "${GDL_STUBS_TOOL}" report
          --out "${GDL_STUBS_DIR}" --link "${GDL_STUBS_DIR}/link.json"
  DEPENDS gdl_game ${GDL_STUBS_LIBS} ${GDL_STUBS_OVERRIDE} "${GDL_STUBS_TOOL}" "${GDL_LAYOUTS_TOOL}"
          "${CMAKE_CURRENT_SOURCE_DIR}/data_overrides.txt"
  WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
  COMMENT "switch_stubs: what gdl_game calls and nobody defines"
  VERBATIM)
# One target runs it; the libraries below and gdl depend on it, so a
# parallel build (Visual Studio's in particular) doesn't run it once per
# library at the same time.
add_custom_target(gdl_game_stubs_gen DEPENDS "${GDL_STUBS_DIR}/stubs.c" "${GDL_FORWARD_SRC}"
  "${GDL_STUBS_DIR}/forward_check.c" "${GDL_STUBS_DIR}/datafill_table.c"
  "${GDL_STUBS_DIR}/datafill_layouts.c" "${GDL_STUBS_DIR}/datafill_checks.cpp")
add_library(gdl_game_stubs STATIC "${GDL_STUBS_DIR}/stubs.c" stub_log.c)
gdl_target_defaults(gdl_game_stubs)
# stub_log.c's missing.txt goes with the run files (gdl_run.h).
set_source_files_properties(stub_log.c PROPERTIES INCLUDE_DIRECTORIES "${PROJECT_SOURCE_DIR}/include")
gdl_gamedata_sections(gdl_game_stubs)
# The struct data stubs' layouts (datafill.c), offsetof over the decomp's
# headers, so it needs the generated include tree, and the C++ checks of
# data_overrides.txt's field lists against the decomp's types. NRO only.
add_library(gdl_game_dlayouts STATIC "${GDL_STUBS_DIR}/datafill_layouts.c"
  "${GDL_STUBS_DIR}/datafill_checks.cpp")
set_source_files_properties("${GDL_STUBS_DIR}/datafill_checks.cpp" PROPERTIES
  COMPILE_OPTIONS "${GDL_GAME_NOEXC}")
gdl_target_defaults(gdl_game_dlayouts)
target_include_directories(gdl_game_dlayouts PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}"
  "${GDL_GEN_DIR}/include")
if(MSVC)
  target_compile_options(gdl_game_dlayouts PRIVATE /w)
else()
  target_compile_options(gdl_game_dlayouts PRIVATE -w)
endif()
# The game's plain names for the platform's gdl_ functions: trampolines in
# the NRO, stubs in the link check (switch_stubs.py says why).
add_library(gdl_game_forward STATIC "${GDL_FORWARD_SRC}")
gdl_target_defaults(gdl_game_forward)
add_library(gdl_game_forward_check STATIC "${GDL_STUBS_DIR}/forward_check.c")
gdl_target_defaults(gdl_game_forward_check)

foreach(t gdl_game_stubs gdl_game_dlayouts gdl_game_forward gdl_game_forward_check)
  add_dependencies(${t} gdl_game_stubs_gen)
endforeach()

# Proof that the game links: every gdl_game object, the port's game-side
# libraries and the stubs, with nothing left undefined. Not an NRO; it
# isn't run. The platform layer stands in as placeholders (below).
add_executable(gdl_game_link link_check.c)
gdl_target_defaults(gdl_game_link)
# No platform layer here: forward_check.c has a placeholder for each
# platform name the game side uses (switch_stubs.py says why).
# The game has C runtime functions of its own (mb/vsprintf.c's sprintf),
# which newlib (or the MSVC runtime) also defines. The game's come first and
# win, as on the Xbox.
if(MSVC)
  target_link_libraries(gdl_game_link PRIVATE gdl_game gdl_game_fakelib gdl_game_models
    gdl_game_stubs
    gdl_game_forward_check gdl_functional_crtstr gdl_functional_x87math legacy_stdio_definitions gdl_game_rundir)
  # /OPT:NOREF keeps every game section, as --no-gc-sections does.
  target_link_options(gdl_game_link PRIVATE "/WHOLEARCHIVE:$<TARGET_FILE:gdl_game>"
    /FORCE:MULTIPLE /OPT:NOREF /IGNORE:4006,4088)
elseif(GDL_MACOS)
  # Apple's linker: -force_load for the whole archive; no
  # --allow-multiple-definition, so the stubs are weak (switch_stubs.py)
  # and a real definition wins. It keeps every section without
  # -dead_strip.
  target_link_libraries(gdl_game_link PRIVATE gdl_game gdl_game_fakelib gdl_game_models
    gdl_game_stubs gdl_game_forward_check gdl_functional_crtstr gdl_functional_x87math)
  target_link_options(gdl_game_link PRIVATE "LINKER:-force_load,$<TARGET_FILE:gdl_game>")
else()
  # The toolchain has no WHOLE_ARCHIVE feature, so the GNU linker's flags.
  target_link_libraries(gdl_game_link PRIVATE
    -Wl,--whole-archive gdl_game -Wl,--no-whole-archive gdl_game_fakelib gdl_game_models
    gdl_game_stubs gdl_game_forward_check gdl_functional_crtstr gdl_functional_x87math gdl_game_rundir)
  target_link_options(gdl_game_link PRIVATE "LINKER:--allow-multiple-definition"
    # Its main calls nothing, so without this the linker would drop every
    # game section, and the undefined names in them, before checking.
    "LINKER:--no-gc-sections")
endif()

# The Switch gdl NRO runs the game: main.c
# calls gdl_game_main (entry.c) once the platform layer is up. Every
# gdl_game object goes in, so the stubs fire for whatever has no C.
if(TARGET gdl)
  # The data stubs' bytes from the player's XBE at start-up (datafill.c).
  # The table declares every game symbol as char[], which GCC warns about
  # for the C runtime's names: it only takes their addresses.
  # The data units' values from the XBE with GDL_DATA_AT_RUNTIME, or their
  # check with GDL_DATA_VERIFY (datarun.c; datarun_table.c from gen_game.py).
  target_sources(gdl PRIVATE entry.c datafill.c datarun.c watchdog.c "${GDL_STUBS_DIR}/datafill_table.c"
    "${GDL_DATARUN_TABLE}")
  set_source_files_properties("${GDL_DATARUN_TABLE}" PROPERTIES GENERATED TRUE)
  target_include_directories(gdl PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_definitions(gdl PRIVATE GDL_GAME=1)
  add_dependencies(gdl gdl_game_stubs_gen)
  # gdl_movie_play is PlayVQMovie (src/platform/movie), ahead of the stubs
  # like gdl_game_pads, so it wins over the stub of the same name.
  set(GDL_GAME_LIBS gdl_game_netscreen gdl_report gdl_update gdl_game_statehash gdl_game_fakelib gdl_game_pads
      gdl_movie_play gdl_game_models gdl_game_dlayouts
      gdl_game_stubs gdl_game_forward gdl_functional_crtstr gdl_functional_x87math gdl_game_rundir)
  if(MSVC)
    # The Switch's crash report as a Windows exception filter, and the low
    # 4 GB reserved (win_crash.c).
    target_sources(gdl PRIVATE win_crash.c win_profile.c)
    set_source_files_properties("${GDL_STUBS_DIR}/datafill_table.c" PROPERTIES
      GENERATED TRUE COMPILE_OPTIONS "/w;/Oi-")
    target_compile_definitions(gdl PRIVATE _CRT_SECURE_NO_WARNINGS)
    # legacy_stdio_definitions: the UCRT keeps vsprintf and the rest inline in
    # its headers; the game calls them as functions.
    target_link_libraries(gdl PRIVATE gdl_game ${GDL_GAME_LIBS} dbghelp winmm legacy_stdio_definitions)
    # The libraries come in that order, so gdl_game_pads wins over the stub
    # for the same name, as on the Switch.
    target_link_options(gdl PRIVATE "/WHOLEARCHIVE:$<TARGET_FILE:gdl_game>" /FORCE:MULTIPLE
      /IGNORE:4006,4088 /HIGHENTROPYVA /DYNAMICBASE)
  elseif(GDL_MACOS)
    # arm64 macOS (docs/macos.md): the crash report and run files
    # (mac_crash.c), every gdl_game object with -force_load, and the weak
    # stubs losing to any real definition (no --allow-multiple-definition
    # in Apple's linker). The --wrap features (the node-tree trace, the
    # watchdog's MBEndFrame breadcrumb, GDL_WRITE_TRACK) are off here:
    # Apple's linker has no --wrap.
    target_sources(gdl PRIVATE mac_crash.c)
    set_source_files_properties("${GDL_STUBS_DIR}/datafill_table.c" PROPERTIES
      GENERATED TRUE COMPILE_OPTIONS "-w;-fno-builtin")
    target_link_libraries(gdl PRIVATE gdl_game ${GDL_GAME_LIBS} pthread)
    target_link_options(gdl PRIVATE "LINKER:-force_load,$<TARGET_FILE:gdl_game>")
    if(GDL_WRITE_TRACK)
      message(FATAL_ERROR "GDL_WRITE_TRACK needs the GNU linker's --wrap; not on macOS")
    endif()
  else()
    if(GDL_ANDROID)
      # The crash report and run files (docs/android.md).
      target_sources(gdl PRIVATE android_crash.c)
    endif()
    if(GDL_LINUX)
      # The crash report, run files and the low 4 GB reserved, as
      # win_crash.c does on Windows (docs/linux.md).
      target_sources(gdl PRIVATE linux_crash.c)
      # dladdr, REG_ERR and the rest: port_compat.h comes in before the
      # file's own first line, so the feature macro goes on the command line.
      set_source_files_properties(linux_crash.c DIRECTORY "${PROJECT_SOURCE_DIR}"
        PROPERTIES COMPILE_DEFINITIONS _GNU_SOURCE)
      set_source_files_properties(netstate_wp.c PROPERTIES COMPILE_DEFINITIONS _GNU_SOURCE)
      target_link_libraries(gdl PRIVATE ${CMAKE_DL_LIBS} pthread)
    endif()
    set_source_files_properties("${GDL_STUBS_DIR}/datafill_table.c" PROPERTIES
      GENERATED TRUE COMPILE_OPTIONS "-w;-fno-builtin")
    target_link_libraries(gdl PRIVATE
      -Wl,--whole-archive gdl_game -Wl,--no-whole-archive ${GDL_GAME_LIBS})
    target_link_options(gdl PRIVATE "LINKER:--allow-multiple-definition"
      # The node-tree trace (mbtree_trace.c, GDL_TRACE_MBTREE=1).
      "LINKER:--wrap=MBNodeOrder" "LINKER:--wrap=MBNewNode"
      # The watchdog's MBEndFrame breadcrumb (watchdog.c).
      "LINKER:--wrap=MBEndFrame")
    if(GDL_WRITE_TRACK)
      # Block copies and fills the compiler leaves as calls (netstate_track.c).
      target_link_options(gdl PRIVATE "LINKER:--wrap=memcpy" "LINKER:--wrap=memset" "LINKER:--wrap=memmove"
        # The C library's other writes into the game's memory.
        "LINKER:--wrap=sprintf" "LINKER:--wrap=vsprintf" "LINKER:--wrap=snprintf" "LINKER:--wrap=vsnprintf"
        "LINKER:--wrap=strcpy" "LINKER:--wrap=strncpy" "LINKER:--wrap=strcat" "LINKER:--wrap=strncat"
        "LINKER:--wrap=stpcpy" "LINKER:--wrap=qsort" "LINKER:--wrap=modf")
      target_compile_definitions(gdl_game_statehash PRIVATE GDL_WRITE_TRACK=1)
    endif()
  endif()
endif()
