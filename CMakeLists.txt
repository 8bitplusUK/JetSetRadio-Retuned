cmake_minimum_required(VERSION 3.24)
project(jetsetradio_recomp VERSION 1.1.1 LANGUAGES C CXX)

# Jet Set Radio (Dreamcast, PAL) as a native PC port, built with dreamcomp.
# dreamcomp is the `dreamcomp/` folder in the release kit; a local checkout elsewhere can be used
# instead with -DDREAMCOMP_DIR=<path> (tools/dc.py passes the checkout it lives in).
# Local layout: C:\jetsetradio-project\tools\dreamcomp sits beside this repo; used when no submodule.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/dreamcomp/cmake/DreamcompPort.cmake")
  set(_dreamcomp_default "${CMAKE_CURRENT_SOURCE_DIR}/dreamcomp")
else()
  set(_dreamcomp_default "${CMAKE_CURRENT_SOURCE_DIR}/../tools/dreamcomp")
endif()
set(DREAMCOMP_DIR "${_dreamcomp_default}" CACHE PATH "dreamcomp checkout")
if(NOT EXISTS "${DREAMCOMP_DIR}/cmake/DreamcompPort.cmake")
  message(FATAL_ERROR "dreamcomp not found at ${DREAMCOMP_DIR}")
endif()
add_subdirectory(${DREAMCOMP_DIR} dreamcomp)
add_subdirectory(game)
