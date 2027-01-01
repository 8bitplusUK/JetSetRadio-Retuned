# dream::render — the Vulkan renderer (WP2.3). Optional: the build finds Vulkan and SDL3, and
# without them everything else still builds, so CI runners that lack a GPU stack are unaffected.
# Split in two on purpose:
#   dream_render       device-independent: display-list decoding and texture decoding. No Vulkan,
#                      no window, unit-tested headlessly on every CI runner.
#   dream_render_vk    the Vulkan backend and the SDL3 window. Built only when the dependencies
#                      are present.
add_library(dream_render STATIC
  src/display_list.cpp
  src/texture.cpp
  src/texture_pack.cpp
  src/png.cpp
  src/edges.cpp
  src/framebuffer.cpp
  src/background.cpp
  src/fog.cpp
  src/overlay.cpp
  src/interpolate.cpp src/track.cpp src/frame_tags.cpp
  src/input.cpp
  src/input_menu.cpp
)
target_include_directories(dream_render PUBLIC include)
target_link_libraries(dream_render PUBLIC dream::runtime)
dream_target_defaults(dream_render)
add_library(dream::render ALIAS dream_render)

# The device-independent half is tested on every runner, with or without a GPU.
if(DREAM_BUILD_TESTS)
  add_executable(dream_render_tests tests/test_display_list.cpp tests/test_texture.cpp tests/test_framebuffer.cpp tests/test_tsp.cpp tests/test_background.cpp tests/test_fog.cpp tests/test_overlay.cpp tests/test_input.cpp tests/test_input_menu.cpp tests/test_png.cpp tests/test_edges.cpp tests/test_texture_pack.cpp tests/test_track.cpp ${DREAM_ROOT}/runtime/tests/test_main.cpp)
  target_link_libraries(dream_render_tests PRIVATE dream::render)
  target_include_directories(dream_render_tests SYSTEM PRIVATE ${DREAM_ROOT}/third_party/doctest)
  dream_target_defaults(dream_render_tests)
  add_test(NAME render.unit COMMAND dream_render_tests)
endif()

if(NOT DREAM_RENDERER)
  return()
endif()

find_package(Vulkan QUIET)
find_package(SDL3 QUIET CONFIG)
if(NOT Vulkan_FOUND OR NOT SDL3_FOUND)
  message(STATUS "dream::render: Vulkan ${Vulkan_FOUND} SDL3 ${SDL3_FOUND}; the Vulkan backend is skipped")
  return()
endif()

# Shaders are compiled to SPIR-V at build time and embedded, so a release build carries no shader
# source and needs no compiler at run time. glslc ships with the Vulkan SDK.
# dreamcomp: DREAM_SPIRV_DIR names a folder of headers a glslc build already made (<sym>.h, as
# below), so a machine without the Vulkan SDK can build: a game's first-run installer ships them.
set(DREAM_SPIRV_DIR "" CACHE PATH "Prebuilt SPIR-V headers instead of running glslc")
# Each entry: header symbol, source file, extra glslc arguments (dreamcomp: one source can be
# built twice, as geometry.frag is for the per-pixel translucency path).
set(_dream_shader_builds
  "triangle_vert|triangle.vert|" "triangle_frag|triangle.frag|"
  "geometry_vert|geometry.vert|" "geometry_frag|geometry.frag|"
  "geometry_oit_frag|geometry.frag|-DOIT=1"
  "geometry_bound_frag|geometry.frag|-DBOUND=1"
  "geometry_oit_bound_frag|geometry.frag|-DOIT=1 -DBOUND=1"
  "modvol_bound_frag|modvol.frag|-DBOUND=1" "modvol_flat_frag|modvol.frag|-DFLAT=1"
  "present_vert|present.vert|" "present_frag|present.frag|"
  "modvol_vert|modvol.vert|" "modvol_frag|modvol.frag|"
  "oit_resolve_vert|oit_resolve.vert|" "oit_resolve_frag|oit_resolve.frag|")
set(_spv_dir ${CMAKE_CURRENT_BINARY_DIR}/shaders)
file(MAKE_DIRECTORY ${_spv_dir})
set(_spv_headers)
if(DREAM_SPIRV_DIR)
  foreach(_entry ${_dream_shader_builds})
    string(REPLACE "|" ";" _parts "${_entry}")
    list(GET _parts 0 _sym)
    if(NOT EXISTS ${DREAM_SPIRV_DIR}/${_sym}.h)
      message(FATAL_ERROR "DREAM_SPIRV_DIR: ${DREAM_SPIRV_DIR}/${_sym}.h is missing")
    endif()
    configure_file(${DREAM_SPIRV_DIR}/${_sym}.h ${_spv_dir}/${_sym}.h COPYONLY)
    list(APPEND _spv_headers ${_spv_dir}/${_sym}.h)
  endforeach()
  message(STATUS "dream::render: prebuilt SPIR-V from ${DREAM_SPIRV_DIR}")
else()
find_program(DREAM_GLSLC NAMES glslc HINTS ${Vulkan_GLSLC_EXECUTABLE} "$ENV{VULKAN_SDK}/bin")
if(NOT DREAM_GLSLC)
  message(STATUS "dream::render: no glslc; the Vulkan backend is skipped")
  return()
endif()

foreach(_entry ${_dream_shader_builds})
  string(REPLACE "|" ";" _parts "${_entry}")
  list(GET _parts 0 _sym)
  list(GET _parts 1 _shader)
  list(LENGTH _parts _nparts)
  set(_defs)
  if(_nparts GREATER 2)
    list(GET _parts 2 _defs)
    separate_arguments(_defs)
  endif()
  set(_out ${_spv_dir}/${_sym}.h)
  # glslc -mfmt=c emits a bare initialiser list; wrap it in a declaration so the header can just
  # be included. glslc picks the stage from the extension, so a variant keeps its source's name.
  add_custom_command(
    OUTPUT ${_out}
    COMMAND ${DREAM_GLSLC} --target-env=vulkan1.1 -O ${_defs}
            -mfmt=c -o ${_out}.inc ${CMAKE_CURRENT_SOURCE_DIR}/shaders/${_shader}
    COMMAND ${CMAKE_COMMAND} -DIN=${_out}.inc -DOUT=${_out} -DSYM=${_sym}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/wrap_spirv.cmake
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/shaders/${_shader}
            ${CMAKE_CURRENT_SOURCE_DIR}/cmake/wrap_spirv.cmake
    COMMENT "glslc ${_shader} ${_defs}"
    VERBATIM)
  list(APPEND _spv_headers ${_out})
endforeach()
endif()
add_custom_target(dream_render_shaders DEPENDS ${_spv_headers})

add_library(dream_render_vk STATIC
  src/vk/context.cpp
  src/vk/window.cpp
  src/vk/resources.cpp
  src/vk/renderer.cpp
  src/vk/texture_cache.cpp
  src/vk/offscreen.cpp
  src/vk/present.cpp
  src/vk/dxgi_present.cpp
)
add_dependencies(dream_render_vk dream_render_shaders)
target_include_directories(dream_render_vk PUBLIC include PRIVATE ${_spv_dir})
target_link_libraries(dream_render_vk PUBLIC dream::render Vulkan::Vulkan SDL3::SDL3)
if(WIN32)
  # dreamcomp: DXGI flip-model presentation (src/vk/dxgi_present.cpp).
  target_link_libraries(dream_render_vk PRIVATE d3d11 dxgi)
endif()
dream_target_defaults(dream_render_vk)
add_library(dream::render_vk ALIAS dream_render_vk)

# A standalone check that the whole graphics stack works on this machine: opens a window and draws
# a triangle. Not a test (it needs a display); run it by hand.
add_executable(dream_render_probe src/probe_main.cpp)
add_dependencies(dream_render_probe dream_render_shaders)
target_include_directories(dream_render_probe PRIVATE ${_spv_dir})
target_link_libraries(dream_render_probe PRIVATE dream::render_vk)
dream_target_defaults(dream_render_probe)
# Draws a captured display list in a window: the fastest way to see whether the decoder and the
# renderer agree with the hardware. Capture one with `crazytaxi_boot --dump-ta FILE`.
add_executable(dream_render_view src/view_main.cpp)
add_dependencies(dream_render_view dream_render_shaders)
target_include_directories(dream_render_view PRIVATE ${_spv_dir})
target_link_libraries(dream_render_view PRIVATE dream::render_vk)
dream_target_defaults(dream_render_view)

message(STATUS "dream::render: Vulkan backend enabled (glslc ${DREAM_GLSLC})")
