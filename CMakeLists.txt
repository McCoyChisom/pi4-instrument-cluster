cmake_minimum_required(VERSION 3.16)
project(pi4_instrument_cluster VERSION 0.2.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(CLUSTER_BUILD_TESTS "Build unit and integration tests" ON)
option(CLUSTER_WERROR "Treat warnings as errors" ON)
option(CLUSTER_SANITIZE "Build with AddressSanitizer and UBSan" OFF)
set(CLUSTER_BUILD_DISPLAY AUTO CACHE STRING "Build the Qt/QML display (ON, OFF, AUTO = if Qt 6 is found)")
set(CLUSTER_BUILD_SOMEIP AUTO CACHE STRING "Build the vsomeip service (ON, OFF, AUTO = if vsomeip3 is found)")

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "" FORCE)
endif()

set(CLUSTER_WARNINGS -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion
    -Wstrict-prototypes -Wmissing-prototypes -Wformat=2 -Wundef -Wcast-align)
if(CLUSTER_WERROR)
  list(APPEND CLUSTER_WARNINGS -Werror)
endif()

if(CLUSTER_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
  add_link_options(-fsanitize=address,undefined)
endif()

include(GNUInstallDirs)

# --- QNX Neutrino 8.0 (cross-compiled with cmake/qnx-aarch64le.cmake) -----------
# The core, tools and lite display build for QNX; the Qt display and SOME/IP
# service do not.
if(CMAKE_SYSTEM_NAME STREQUAL "QNX")
  set(CLUSTER_QNX ON)
  # QNX hides POSIX and BSD extensions under -std=c11/c++20 unless asked.
  add_compile_definitions(_QNX_SOURCE)
  set(CLUSTER_QNX_SOCKETCAN_DIR "" CACHE PATH
      "Checkout of github.com/qnx/socketcan, for <hw/socketcan.h> (lib/can/public)")
  find_path(CLUSTER_QNX_SOCKETCAN_INCLUDE hw/socketcan.h
            PATHS "${CLUSTER_QNX_SOCKETCAN_DIR}/lib/can/public" NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
  if(NOT CLUSTER_QNX_SOCKETCAN_INCLUDE)
    find_path(CLUSTER_QNX_SOCKETCAN_INCLUDE hw/socketcan.h) # installed into the SDP's usr/include
  endif()
  if(NOT CLUSTER_QNX_SOCKETCAN_INCLUDE)
    message(FATAL_ERROR "hw/socketcan.h not found: set CLUSTER_QNX_SOCKETCAN_DIR to a checkout of "
                        "https://github.com/qnx/socketcan (see docs/qnx.md)")
  endif()
else()
  set(CLUSTER_QNX OFF)
endif()

# --- Protocol library: pure C, no OS dependencies. Shared with the display. --
add_library(cluster_proto STATIC core/src/can_codec.c)
target_include_directories(cluster_proto PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/core/include>
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_compile_options(cluster_proto PRIVATE ${CLUSTER_WARNINGS})
set_target_properties(cluster_proto PROPERTIES POSITION_INDEPENDENT_CODE ON)

# --- Core logic: HAL, debounce, state machine, RX/TX supervision. ---------------
add_library(cluster_core_lib STATIC
  core/src/debounce.c
  core/src/input_mock.c
  core/src/cluster_state.c
  core/src/rx_monitor.c
  core/src/cluster_core.c
  core/src/can_link.c)
target_link_libraries(cluster_core_lib PUBLIC cluster_proto)
target_compile_options(cluster_core_lib PRIVATE ${CLUSTER_WARNINGS})

# --- CAN transports: SocketCAN and the simulated bus over loopback UDP ----------
# (also used by the display).
add_library(cluster_canio STATIC core/src/can_socketcan.c core/src/can_udp.c core/src/can_open.c)
target_link_libraries(cluster_canio PUBLIC cluster_proto)
target_compile_options(cluster_canio PRIVATE ${CLUSTER_WARNINGS})
set_target_properties(cluster_canio PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(CLUSTER_QNX)
  target_include_directories(cluster_canio SYSTEM PRIVATE ${CLUSTER_QNX_SOCKETCAN_INCLUDE})
  target_link_libraries(cluster_canio PUBLIC socket) # QNX keeps the socket calls in libsocket
endif()

# --- Platform layer (Linux, QNX): timing, logging, sd_notify, diagnostics socket. --
add_library(cluster_platform STATIC core/src/platform.c core/src/diag.c core/src/diag_server.c)
target_link_libraries(cluster_platform PUBLIC cluster_core_lib cluster_canio)
target_compile_options(cluster_platform PRIVATE ${CLUSTER_WARNINGS})

# --- Executables ---------------------------------------------------------------
add_executable(cluster-core core/app/cluster_core_main.c)
target_link_libraries(cluster-core PRIVATE cluster_platform)
target_compile_options(cluster-core PRIVATE ${CLUSTER_WARNINGS})

add_executable(ecu-sim tools/ecu_sim.c)
target_link_libraries(ecu-sim PRIVATE cluster_platform m)
target_compile_options(ecu-sim PRIVATE ${CLUSTER_WARNINGS})

add_executable(cluster-dump tools/cluster_dump.c)
target_link_libraries(cluster-dump PRIVATE cluster_platform)
target_compile_options(cluster-dump PRIVATE ${CLUSTER_WARNINGS})

add_executable(cluster-diag tools/cluster_diag.c)
target_link_libraries(cluster-diag PRIVATE cluster_platform)
target_compile_options(cluster-diag PRIVATE ${CLUSTER_WARNINGS})

# --- Lite display: the cluster screen in plain C, without Qt ----------------------
# Same CAN rules and layout as the Qt display. On QNX it draws into a QNX Screen
# window; elsewhere it runs headless (state log and PPM snapshots), which is how
# the tests use it. The renderer needs only the C library and libm.
option(CLUSTER_BUILD_LITE_DISPLAY "Build cluster-display-lite (plain C display, QNX Screen on QNX)" ON)
if(CLUSTER_BUILD_LITE_DISPLAY)
  add_library(litedisplay STATIC litedisplay/src/lite_model.c litedisplay/src/lite_render.c)
  target_include_directories(litedisplay PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/litedisplay/include)
  target_link_libraries(litedisplay PUBLIC cluster_proto m)
  target_compile_options(litedisplay PRIVATE ${CLUSTER_WARNINGS})

  if(CLUSTER_QNX)
    set(LITE_SCREEN_SRC litedisplay/src/lite_screen_qnx.c)
  else()
    set(LITE_SCREEN_SRC litedisplay/src/lite_screen_none.c)
  endif()
  add_executable(cluster-display-lite litedisplay/app/lite_main.c ${LITE_SCREEN_SRC})
  target_link_libraries(cluster-display-lite PRIVATE litedisplay cluster_canio cluster_platform)
  target_compile_options(cluster-display-lite PRIVATE ${CLUSTER_WARNINGS})
  if(CLUSTER_QNX)
    target_link_libraries(cluster-display-lite PRIVATE screen) # QNX Screen: libscreen
    # Written against the documented Screen API but compile-checked off-target
    # only, so a warning from it must not stop the QNX build (docs/qnx.md).
    set_source_files_properties(litedisplay/src/lite_screen_qnx.c PROPERTIES COMPILE_OPTIONS -Wno-error)
  endif()
  install(TARGETS cluster-display-lite RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

install(TARGETS cluster-core ecu-sim cluster-dump cluster-diag RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(TARGETS cluster_proto ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(FILES core/include/cluster/can_codec.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/cluster)

# --- Tests ---------------------------------------------------------------------
if(CLUSTER_BUILD_TESTS)
  enable_testing()
  # GoogleTest 1.18.0, pinned by checksum. For an offline build, point
  # FETCHCONTENT_SOURCE_DIR_GOOGLETEST at an unpacked copy, or set
  # CLUSTER_USE_SYSTEM_GTEST=ON to use an installed GoogleTest (1.14 or newer).
  option(CLUSTER_USE_SYSTEM_GTEST "Use an installed GoogleTest instead of fetching 1.18.0" OFF)
  if(CLUSTER_USE_SYSTEM_GTEST)
    find_package(GTest 1.14 REQUIRED)
  else()
    if(POLICY CMP0135)
      cmake_policy(SET CMP0135 NEW)
    endif()
    include(FetchContent)
    FetchContent_Declare(googletest
      URL https://github.com/google/googletest/releases/download/v1.18.0/googletest-1.18.0.tar.gz
      URL_HASH SHA256=6e3191c1455468b3fc35a417fb565c1c5071aee1b7e7f85e30cf48a98d37d8b5)
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    set(BUILD_GMOCK ON CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googletest)
  endif()

  add_library(mock_transport STATIC tests/unit/mock_transport.c)
  target_link_libraries(mock_transport PUBLIC cluster_core_lib)

  # C core unit tests, written with GoogleTest/GoogleMock. One binary, so it is
  # easy to copy to and run on a target.
  add_executable(cluster-unit-tests
    tests/unit/test_debounce.cpp
    tests/unit/test_input_mock.cpp
    tests/unit/test_state.cpp
    tests/unit/test_can_codec.cpp
    tests/unit/test_rx_monitor.cpp
    tests/unit/test_transport.cpp
    tests/unit/test_core.cpp
    tests/unit/test_diag.cpp
    tests/unit/test_udpcan.cpp)
  target_link_libraries(cluster-unit-tests PRIVATE cluster_platform mock_transport GTest::gmock_main)
  if(CLUSTER_BUILD_LITE_DISPLAY)
    target_sources(cluster-unit-tests PRIVATE tests/unit/test_lite_model.cpp tests/unit/test_lite_render.cpp)
    target_link_libraries(cluster-unit-tests PRIVATE litedisplay)
  endif()
  # C++20 for designated initializers of the C structs, as in the C tests.
  target_compile_features(cluster-unit-tests PRIVATE cxx_std_20)
  set_target_properties(cluster-unit-tests PROPERTIES CXX_EXTENSIONS OFF)
  # Partly designated initializers zero the remaining fields, as in C.
  target_compile_options(cluster-unit-tests PRIVATE -Wall -Wextra -Wshadow -Wno-missing-field-initializers
    $<$<BOOL:${CLUSTER_WERROR}>:-Werror>)
  if(CMAKE_CROSSCOMPILING AND NOT CMAKE_CROSSCOMPILING_EMULATOR)
    # Can't list the tests on the build host: run the whole binary on the target.
    add_test(NAME unit.core_tests COMMAND cluster-unit-tests)
    set_tests_properties(unit.core_tests PROPERTIES LABELS unit TIMEOUT 120)
  else()
    include(GoogleTest)
    # One ctest entry per test, e.g. unit.Debounce.PressAfterThreshold
    gtest_discover_tests(cluster-unit-tests TEST_PREFIX "unit." PROPERTIES LABELS unit TIMEOUT 30)
  endif()

  if(NOT CLUSTER_QNX)
    add_test(NAME integration.vcan
      COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/vcan_integration.sh $<TARGET_FILE_DIR:cluster-core>)
    set_tests_properties(integration.vcan PROPERTIES LABELS "integration;vcan" SKIP_RETURN_CODE 77 TIMEOUT 120)
    # The POSIX-sh copy that runs on QNX, kept honest on Linux too.
    find_program(CLUSTER_POSIX_SH NAMES dash sh)
    add_test(NAME integration.vcan_posix
      COMMAND ${CLUSTER_POSIX_SH} ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/vcan_check_posix.sh
              $<TARGET_FILE_DIR:cluster-core>)
    set_tests_properties(integration.vcan_posix PROPERTIES LABELS "integration;vcan" SKIP_RETURN_CODE 77 TIMEOUT 120)
    # The same checks on the simulated CAN bus over loopback UDP (no vcan, no root),
    # as used on QNX while QNX's SocketCAN module can't load (docs/qnx.md).
    add_test(NAME integration.udpbus_posix
      COMMAND ${CLUSTER_POSIX_SH} ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/vcan_check_posix.sh
              $<TARGET_FILE_DIR:cluster-core> udp:29700)
    set_tests_properties(integration.udpbus_posix PROPERTIES LABELS "integration;udpbus" TIMEOUT 120)
    # The CANoe CAPL test module's helpers and expectations, checked against the
    # codec and the core logic (no CANoe needed). See tests/canoe/README.md.
    add_test(NAME canoe.capl_helpers
      COMMAND ${CLUSTER_POSIX_SH} ${CMAKE_CURRENT_SOURCE_DIR}/tests/canoe/check_capl_helpers.sh)
    set_tests_properties(canoe.capl_helpers PROPERTIES LABELS "canoe" TIMEOUT 120
      ENVIRONMENT "CC=${CMAKE_C_COMPILER}")
    find_program(CLUSTER_PYTHON3 NAMES python3)
    if(CLUSTER_PYTHON3)
      add_test(NAME canoe.dbc COMMAND ${CLUSTER_PYTHON3} ${CMAKE_CURRENT_SOURCE_DIR}/tests/canoe/check_dbc.py)
      set_tests_properties(canoe.dbc PROPERTIES LABELS "canoe" TIMEOUT 120 SKIP_RETURN_CODE 77
        ENVIRONMENT "CC=${CMAKE_C_COMPILER}")
    endif()
  endif()
endif()

if(CLUSTER_QNX)
  if(CLUSTER_BUILD_DISPLAY STREQUAL "ON" OR CLUSTER_BUILD_SOMEIP STREQUAL "ON")
    message(FATAL_ERROR "The Qt display and SOME/IP service are not ported to QNX (docs/qnx.md); cluster-display-lite is the QNX display")
  endif()
  set(CLUSTER_BUILD_DISPLAY OFF)
  set(CLUSTER_BUILD_SOMEIP OFF)
endif()

# --- Qt/QML display (separate process) --------------------------------------------
if(NOT CLUSTER_BUILD_DISPLAY STREQUAL "OFF")
  if(CLUSTER_BUILD_DISPLAY STREQUAL "ON")
    find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Qml Quick Test)
  else()
    find_package(Qt6 6.4 QUIET COMPONENTS Core Gui Qml Quick Test)
  endif()
  if(Qt6_FOUND)
    add_subdirectory(display)
  else()
    message(STATUS "Qt 6 not found: display not built (set CLUSTER_BUILD_DISPLAY=ON to require it)")
  endif()
endif()

# --- vsomeip SOME/IP service (separate process) ------------------------------------
if(NOT CLUSTER_BUILD_SOMEIP STREQUAL "OFF")
  if(CLUSTER_BUILD_SOMEIP STREQUAL "ON")
    find_package(vsomeip3 3.4 REQUIRED)
  else()
    find_package(vsomeip3 3.4 QUIET)
  endif()
  if(vsomeip3_FOUND)
    add_subdirectory(someip)
  else()
    message(STATUS "vsomeip3 not found: SOME/IP service not built (set CLUSTER_BUILD_SOMEIP=ON to require it)")
  endif()
endif()
