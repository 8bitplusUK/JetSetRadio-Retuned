# dream_runtime: the host-side Dreamcast. Memory, scheduler, HLE and hardware cores land here in
# Phase 2 (WP2.1 to WP2.7): the floating-point environment layer from ADR 16, the SH-4 ABI and FPU
# helpers emitted code calls, and the address space (mem/).
add_library(dream_runtime STATIC
  src/fenv.cpp
  src/sh4/abi_bare.cpp
  src/sh4/fsca.cpp
  src/mem/dc_memory.cpp
  src/sched/scheduler.cpp
  src/sh4/intc.cpp
  src/sh4/tmu.cpp
  src/holly/intc.cpp
  src/holly/sysblock.cpp
  src/holly/g2dma.cpp
  src/sh4/dmac.cpp
  src/pvr/spg.cpp
  src/pvr/core.cpp
  src/system.cpp
  src/extra_pass.cpp
  src/gdrom/disc.cpp
  src/gdrom/mod_disc.cpp
  src/hle/flash.cpp
  src/hle/bios.cpp
  src/maple/maple.cpp
  src/aica/arm7.cpp
  src/aica/aica.cpp
  src/aica/mixer.cpp
  src/net/bba.cpp
  src/net/rtl8139c.cpp
  src/net/frame_log.cpp
  src/net/isp_flash.cpp
  src/net/picoppp.cpp
  src/net/dns.cpp
  src/net/flycast_shims.cpp
)
# rtl8139c.cpp is Flycast's copy of QEMU's RTL8139 model, kept as close to it as possible: built
# without warnings rather than edited for them. The same for Flycast's gateway (picoppp.cpp,
# dns.cpp), which also see the stand-ins for Flycast's core in src/net/flycast/.
set(_dream_flycast_net src/net/rtl8139c.cpp src/net/picoppp.cpp src/net/dns.cpp)
if(MSVC)
  set_source_files_properties(${_dream_flycast_net} PROPERTIES COMPILE_OPTIONS "/W0")
else()
  set_source_files_properties(${_dream_flycast_net} PROPERTIES COMPILE_OPTIONS "-w")
endif()

# Broadband Adapter gateway (online play): Flycast's copy of picoTCP (third_party/picotcp, GPL-2.0)
# and asio (Boost licence; header-only, fetched pinned at configure time -- the commit Flycast uses).
# An installer can supply the asio tree with -DFETCHCONTENT_SOURCE_DIR_DREAM_ASIO=<dir>.
include(FetchContent)
FetchContent_Declare(dream_asio
  URL https://github.com/chriskohlhoff/asio/archive/d3402006e84efb6114ff93e4f2b8508412ed80d5.zip
  URL_HASH SHA256=333e5eb6b568c27f2c1a0beb5d0147dcd1df62d4c03f28a56c30ff005506d953)
FetchContent_GetProperties(dream_asio)
if(NOT dream_asio_POPULATED)
  FetchContent_Populate(dream_asio)
endif()
set(_dream_picotcp ${DREAM_ROOT}/third_party/picotcp)
add_library(dream_picotcp STATIC
  ${_dream_picotcp}/modules/pico_arp.c
  ${_dream_picotcp}/modules/pico_dev_ppp.c
  ${_dream_picotcp}/modules/pico_dhcp_common.c
  ${_dream_picotcp}/modules/pico_dhcp_server.c
  ${_dream_picotcp}/modules/pico_dns_client.c
  ${_dream_picotcp}/modules/pico_dns_common.c
  ${_dream_picotcp}/modules/pico_ethernet.c
  ${_dream_picotcp}/modules/pico_fragments.c
  ${_dream_picotcp}/modules/pico_icmp4.c
  ${_dream_picotcp}/modules/pico_ipv4.c
  ${_dream_picotcp}/modules/pico_socket_tcp.c
  ${_dream_picotcp}/modules/pico_socket_udp.c
  ${_dream_picotcp}/modules/pico_strings.c
  ${_dream_picotcp}/modules/pico_tcp.c
  ${_dream_picotcp}/modules/pico_udp.c
  ${_dream_picotcp}/stack/pico_device.c
  ${_dream_picotcp}/stack/pico_frame.c
  ${_dream_picotcp}/stack/pico_md5.c
  ${_dream_picotcp}/stack/pico_protocol.c
  ${_dream_picotcp}/stack/pico_socket.c
  ${_dream_picotcp}/stack/pico_socket_multicast.c
  ${_dream_picotcp}/stack/pico_stack.c
  ${_dream_picotcp}/stack/pico_tree.c)
target_include_directories(dream_picotcp SYSTEM PUBLIC ${_dream_picotcp}/include ${_dream_picotcp}/modules)
if(MSVC)
  target_compile_options(dream_picotcp PRIVATE /W0)
  target_compile_definitions(dream_picotcp PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
  target_compile_options(dream_picotcp PRIVATE -w)
endif()
set_source_files_properties(src/net/picoppp.cpp src/net/dns.cpp src/net/flycast_shims.cpp
  PROPERTIES INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/src/net/flycast")
target_include_directories(dream_runtime SYSTEM PRIVATE ${dream_asio_SOURCE_DIR}/asio/include)
target_compile_definitions(dream_runtime PRIVATE ASIO_STANDALONE)
target_link_libraries(dream_runtime PRIVATE dream_picotcp)
if(WIN32)
  target_compile_definitions(dream_runtime PRIVATE _WIN32_WINNT=0x0A00)
  target_link_libraries(dream_runtime PUBLIC ws2_32 mswsock iphlpapi)
endif()
target_include_directories(dream_runtime PUBLIC include)
# libchdr (BSD-3, third_party) for CHD disc images; the static target avoids a runtime DLL search.
target_include_directories(dream_runtime SYSTEM PUBLIC ${DREAM_ROOT}/third_party/libchdr/include)
target_link_libraries(dream_runtime PUBLIC chdr-static)
dream_target_defaults(dream_runtime)
add_library(dream::runtime ALIAS dream_runtime)

# WP2.7 / ADR 2: the interpreter fallback exists only in the development configuration. It reuses
# the translator's decoder; the release runtime never links it.
if(DREAM_DEV_INTERPRETER)
  target_sources(dream_runtime PRIVATE src/devinterp/interpreter.cpp src/devinterp/replay.cpp)
  target_link_libraries(dream_runtime PRIVATE dream::sh4dec)
endif()

if(DREAM_BUILD_TESTS)
  add_subdirectory(tests)
endif()
