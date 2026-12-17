# xapi: pads, files, saves, timers and the rest of XAPI (docs/xapi.md).
add_library(gdl_xdk_xapi STATIC
  file.c
  hostfs.c
  net.c
  net_chat.c
  net_log.c
  net_sim.c
  net_wire.c
  os.c
  pad.c
  bindings.c
  charrec.c
  save.c
  savebundle.c
  savestore.c
  timer.c
  xiso.c)
gdl_target_defaults(gdl_xdk_xapi)
# Plain C library calls; MSVC's _s variants aren't portable.
target_compile_definitions(gdl_xdk_xapi PRIVATE _CRT_SECURE_NO_WARNINGS)
target_link_libraries(gdl_xdk_xapi PUBLIC gdl_platform)
if(GDL_ANDROID)
  # bionic's funopen for a picked disc image's descriptor (xiso.c), before
  # any header (port_compat.h is included first).
  set_source_files_properties(xiso.c PROPERTIES COMPILE_DEFINITIONS _BSD_SOURCE)
endif()
# LAN play (net.c): the build both ends must share, from the port's and the
# decomp's commits when this was configured.
find_package(Git QUIET)
# -DGDL_NET_BUILD=<port>/<decomp> when this git can't read the checkout:
# WSL's git on a Windows worktree, whose .git names a Windows path
# (tools/scripts/linux_sysroot.py passes it). A build that says "unknown"
# can't join or host a session with any other build.
set(GDL_NET_BUILD "" CACHE STRING "LAN build id <port rev>/<decomp rev>; empty: from git")
if(GDL_NET_BUILD)
  set(GDL_NET_BUILD_ID "${GDL_NET_BUILD}")
else()
  set(GDL_NET_BUILD_ID "unknown")
endif()
if(GIT_FOUND AND NOT GDL_NET_BUILD)
  execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse --short=10 HEAD
                  WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" OUTPUT_VARIABLE gdl_port_rev
                  OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse --short=10 HEAD
                  WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}/decomp" OUTPUT_VARIABLE gdl_decomp_rev
                  OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  if(gdl_port_rev AND gdl_decomp_rev)
    set(GDL_NET_BUILD_ID "${gdl_port_rev}/${gdl_decomp_rev}")
  endif()
  # Configure again when either checkout moves to another commit, or a
  # build folder that is reused keeps the id of its first configure: Gradle
  # reruns CMake only when its arguments change, and a desktop folder only
  # on a CMakeLists change. logs/HEAD grows at every commit, checkout and
  # reset; HEAD and the branch's loose ref are there for a checkout
  # without reflogs.
  foreach(gdl_dir "${PROJECT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/decomp")
    execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse --symbolic-full-name HEAD
                    WORKING_DIRECTORY "${gdl_dir}" OUTPUT_VARIABLE gdl_ref
                    OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    set(gdl_git_files HEAD logs/HEAD)
    if(gdl_ref MATCHES "^refs/")
      list(APPEND gdl_git_files "${gdl_ref}")
    endif()
    foreach(gdl_f IN LISTS gdl_git_files)
      execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse --git-path "${gdl_f}"
                      WORKING_DIRECTORY "${gdl_dir}" OUTPUT_VARIABLE gdl_path
                      OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
      if(gdl_path)
        get_filename_component(gdl_path "${gdl_path}" ABSOLUTE BASE_DIR "${gdl_dir}")
        if(EXISTS "${gdl_path}")
          set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${gdl_path}")
        endif()
      endif()
    endforeach()
  endforeach()
endif()
if(GDL_NET_BUILD_ID STREQUAL "unknown")
  message(WARNING "gdl: no build id (git couldn't read this checkout): netplay only with other "
                  "\"unknown\" builds; pass -DGDL_NET_BUILD=<port rev>/<decomp rev>")
endif()
set_source_files_properties(net.c PROPERTIES COMPILE_DEFINITIONS "GDL_NET_BUILD=\"${GDL_NET_BUILD_ID}\"")
if(WIN32)
  target_link_libraries(gdl_xdk_xapi PUBLIC ws2_32)
endif()

# Headless unit tests, one executable each, run by ctest (and so ci.py).
function(gdl_xapi_test name)
  add_executable(xapi_${name} tests/test_${name}.c)
  gdl_target_defaults(xapi_${name})
  target_compile_definitions(xapi_${name} PRIVATE SDL_MAIN_HANDLED _CRT_SECURE_NO_WARNINGS)
  target_link_libraries(xapi_${name} PRIVATE gdl_xdk_xapi)
  add_test(NAME xapi_${name} COMMAND xapi_${name})
  set_tests_properties(xapi_${name} PROPERTIES
    ENVIRONMENT "GDL_HEADLESS=1;SDL_AUDIODRIVER=dummy;SDL_VIDEODRIVER=dummy")
endfunction()

gdl_xapi_test(os)
gdl_xapi_test(pad)
add_test(NAME xapi_pad_env COMMAND xapi_pad env)
set_tests_properties(xapi_pad_env PROPERTIES ENVIRONMENT
  "GDL_HEADLESS=1;SDL_AUDIODRIVER=dummy;GDL_PAD_SCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/tests/pad_script.txt")
# Button remapping: script lines as pad buttons, player 2's own buttons, a
# scratch gdl.ini to save to (bindings.c).
add_test(NAME xapi_pad_remap COMMAND xapi_pad remap)
set_tests_properties(xapi_pad_remap PROPERTIES ENVIRONMENT
  "GDL_HEADLESS=1;SDL_AUDIODRIVER=dummy;GDL_PAD_SCRIPT_RAW=1;GDL_PAD2_BUTTONS=a=y;GDL_CONFIG=${CMAKE_CURRENT_BINARY_DIR}/test_remap.ini")
add_executable(xapi_file tests/test_file.c)
gdl_target_defaults(xapi_file)
target_compile_definitions(xapi_file PRIVATE SDL_MAIN_HANDLED _CRT_SECURE_NO_WARNINGS)
target_link_libraries(xapi_file PRIVATE gdl_xdk_xapi)
foreach(mode dir image)
  add_test(NAME xapi_file_${mode} COMMAND xapi_file ${mode})
  set_tests_properties(xapi_file_${mode} PROPERTIES ENVIRONMENT "GDL_HEADLESS=1;SDL_AUDIODRIVER=dummy")
endforeach()
gdl_xapi_test(save)
# A character from another console: its checks (charrec.c).
gdl_xapi_test(charrec)
# A session's saves in memory, each player's own, saved only by its console (savestore.c).
gdl_xapi_test(store)
# Saves bundles: export, import with a backup first, the backups kept (savebundle.c).
gdl_xapi_test(savebundle)
# LAN play's packets: protocol 2's header and the 1,200-byte cap (net_wire.c).
gdl_xapi_test(net)
gdl_xapi_test(resume)
# A session's log of final frames, for catching a console up (net_log.c).
gdl_xapi_test(net_log)
gdl_xapi_test(timer)
add_test(NAME xapi_timer_live COMMAND xapi_timer live)
set_tests_properties(xapi_timer_live PROPERTIES ENVIRONMENT "GDL_HEADLESS=1;GDL_FIXED_CLOCK=0;SDL_AUDIODRIVER=dummy")
