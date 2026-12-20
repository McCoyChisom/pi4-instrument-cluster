# CMake toolchain file: QNX SDP 8.0 for the Raspberry Pi 4 (aarch64, little endian).
#
# Run the SDP's environment script first, so QNX_HOST and QNX_TARGET are set:
#   Linux:   source ~/qnx800/qnxsdp-env.sh
#   Windows: %USERPROFILE%\qnx800\qnxsdp-env.bat
# Then, from the repository root:
#   cmake -S . -B build-qnx -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/qnx-aarch64le.cmake \
#         -DCLUSTER_QNX_SOCKETCAN_DIR=<checkout of github.com/qnx/socketcan>
#   cmake --build build-qnx
# See docs/qnx.md for the whole procedure.

foreach(_var QNX_HOST QNX_TARGET)
  if("$ENV{${_var}}" STREQUAL "")
    message(FATAL_ERROR "${_var} is not set: run the QNX SDP environment script "
                        "(qnxsdp-env.sh or qnxsdp-env.bat) in this shell first")
  endif()
endforeach()
file(TO_CMAKE_PATH "$ENV{QNX_HOST}" QNX_HOST)
file(TO_CMAKE_PATH "$ENV{QNX_TARGET}" QNX_TARGET)

set(CMAKE_SYSTEM_NAME QNX)
# The target's QNX version. Projects check it; GoogleTest, for one, links
# QNX's libregex only when it is 7.1 or newer.
set(CMAKE_SYSTEM_VERSION 8.0.0)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_SYSROOT "${QNX_TARGET}")

if(CMAKE_HOST_WIN32)
  set(_qnx_exe ".exe")
else()
  set(_qnx_exe "")
endif()

# qcc/q++ pick the target from -V; CMake passes it from *_COMPILER_TARGET.
set(CMAKE_C_COMPILER "${QNX_HOST}/usr/bin/qcc${_qnx_exe}")
set(CMAKE_CXX_COMPILER "${QNX_HOST}/usr/bin/q++${_qnx_exe}")
set(CMAKE_C_COMPILER_TARGET gcc_ntoaarch64le)
set(CMAKE_CXX_COMPILER_TARGET gcc_ntoaarch64le)
set(CMAKE_AR "${QNX_HOST}/usr/bin/ntoaarch64-ar${_qnx_exe}" CACHE FILEPATH "QNX archiver")
set(CMAKE_RANLIB "${QNX_HOST}/usr/bin/ntoaarch64-ranlib${_qnx_exe}" CACHE FILEPATH "QNX ranlib")

# Headers and libraries only from the SDP (target libraries are in aarch64le/),
# so nothing from the build host (its Qt, vsomeip or GoogleTest) is picked up.
set(CMAKE_FIND_ROOT_PATH "${QNX_TARGET}" "${QNX_TARGET}/aarch64le")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
