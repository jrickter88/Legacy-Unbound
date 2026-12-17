# The updater's shared core (docs/updater.md): the version, the release
# feed, SHA-256, SHA256SUMS and HTTP. The PC launcher and the game builds
# (gdl.exe from GDL_GAME_C, gdl.nro) link it.
add_library(gdl_update STATIC update_core.c update_http.c update_notes.c)
target_include_directories(gdl_update PUBLIC "${PROJECT_SOURCE_DIR}/include")
if(MSVC)
  target_compile_definitions(gdl_update PRIVATE _CRT_SECURE_NO_WARNINGS)
  target_compile_options(gdl_update PRIVATE /W3)
else()
  target_compile_options(gdl_update PRIVATE -Wall -Wextra)
endif()

# The version and the feed in their own object, so a new version rebuilds
# only it.
add_library(gdl_update_version OBJECT update_version.c)
target_include_directories(gdl_update_version PRIVATE "${PROJECT_SOURCE_DIR}/include")
target_compile_definitions(gdl_update_version PRIVATE
  "GDL_VERSION_STR=\"${GDL_VERSION_CLEAN}\"" "GDL_UPDATE_URL_STR=\"${GDL_UPDATE_FEED}\""
  "GDL_UPDATE_MODE_STR=\"${GDL_UPDATE_MODE}\"")
target_sources(gdl_update PRIVATE $<TARGET_OBJECTS:gdl_update_version>)

# Which HTTP the updater, reports and cross-save get (update_http.c);
# "none" builds and runs, but every online feature quietly fails.
set(GDL_HTTP_BACKEND none)
if(WIN32)
  target_link_libraries(gdl_update PUBLIC winhttp)
  set(GDL_HTTP_BACKEND winhttp)
elseif(NINTENDO_SWITCH)
  # devkitPro's switch-curl (dkp-pacman -S switch-curl), with libnx's TLS.
  # Without it gdl.nro builds and never offers an update.
  find_library(GDL_CURL_LIB NAMES curl)
  find_path(GDL_CURL_INCLUDE curl/curl.h)
  find_library(GDL_Z_LIB NAMES z)
  if(GDL_CURL_LIB AND GDL_CURL_INCLUDE AND GDL_Z_LIB)
    message(STATUS "gdl: updater over switch-curl (${GDL_CURL_LIB})")
    target_compile_definitions(gdl_update PRIVATE GDL_HAVE_CURL=1 CURL_STATICLIB)
    target_include_directories(gdl_update PRIVATE "${GDL_CURL_INCLUDE}")
    target_link_libraries(gdl_update PUBLIC "${GDL_CURL_LIB}" "${GDL_Z_LIB}")
    set(GDL_HTTP_BACKEND switch-curl)
  else()
    message(STATUS "gdl: no switch-curl; gdl.nro builds without updates")
  endif()
elseif(ANDROID)
  # Java's HttpURLConnection over JNI (NativeHttp.java), through SDL2's
  # JNI environment and activity.
  target_link_libraries(gdl_update PUBLIC SDL2::SDL2)
  set(GDL_HTTP_BACKEND android-java)
else()
  find_package(CURL QUIET)
  if(CURL_FOUND)
    target_compile_definitions(gdl_update PRIVATE GDL_HAVE_CURL=1)
    target_link_libraries(gdl_update PUBLIC CURL::libcurl)
    set(GDL_HTTP_BACKEND libcurl)
  elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # tools/scripts/linux_sysroot.py has libcurl's headers without sudo.
    message(STATUS "gdl: no libcurl headers; this Linux build never updates")
  endif()
endif()
# A build that ships has to have HTTP: CI configures its builds with
# GDL_REQUIRE_HTTP=ON (tools/ci.py, docs/report.md "Tests"), so a build
# that lost its HTTP (no switch-curl, no libcurl headers, a new platform)
# fails there instead of shipping with no reports, codes or updates.
option(GDL_REQUIRE_HTTP "Stop the configure when this build would have no HTTP" OFF)
message(STATUS "gdl: HTTP: ${GDL_HTTP_BACKEND}")
if(GDL_REQUIRE_HTTP AND GDL_HTTP_BACKEND STREQUAL "none")
  message(FATAL_ERROR "gdl: this build has no HTTP (GDL_REQUIRE_HTTP): reports, cross-save codes, sync and "
                      "updates would all fail. Install the platform's HTTP library (docs/report.md, \"Tests\").")
endif()
set(GDL_HTTP_BACKEND "${GDL_HTTP_BACKEND}" PARENT_SCOPE)

# The Linux folder build's tarball apply (update_linux.c, docs/updater.md).
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  target_sources(gdl_update PRIVATE update_linux.c)
endif()

# Versions, the JSON scan, SHA-256, SHA256SUMS, URLs and the file swap;
# no network.
if(NOT NINTENDO_SWITCH)
  add_executable(test_update tests/test_update.c)
  target_link_libraries(test_update PRIVATE gdl_update)
  if(MSVC)
    target_compile_definitions(test_update PRIVATE _CRT_SECURE_NO_WARNINGS)
  endif()
  file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/test_update_data")
  add_test(NAME update_core COMMAND test_update "${CMAKE_CURRENT_BINARY_DIR}/test_update_data")
  # tools/release.py's allow-list and version checks, on fake builds.
  add_test(NAME release_selftest COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tools/release.py" --self-test)
  set_tests_properties(release_selftest PROPERTIES PASS_REGULAR_EXPRESSION "self-test: PASS")
  # Crash reports against stored symbols (tools/symbolize.py), and the
  # hotfix routine on a throwaway repository (tools/hotfix.py).
  add_test(NAME symbolize_selftest COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tools/symbolize.py" --self-test)
  set_tests_properties(symbolize_selftest PROPERTIES PASS_REGULAR_EXPRESSION "self-test: PASS")
  add_test(NAME hotfix_selftest COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tools/hotfix.py" --self-test)
  set_tests_properties(hotfix_selftest PROPERTIES PASS_REGULAR_EXPRESSION "self-test: PASS")
  # The Linux folder build's update against the mock feed: a bad hash and a
  # lib/ link out refused, the release applied, the player's files untouched
  # (tools/scripts/update_e2e_linux.py).
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CURL_FOUND)
    add_test(NAME update_e2e_linux
      COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tools/scripts/update_e2e_linux.py"
              --test-update "$<TARGET_FILE:test_update>" --work "${CMAKE_CURRENT_BINARY_DIR}/update_e2e_linux")
    set_tests_properties(update_e2e_linux PROPERTIES PASS_REGULAR_EXPRESSION "update_e2e_linux: PASS"
      FAIL_REGULAR_EXPRESSION "update_e2e_linux: FAIL")
  endif()
endif()
