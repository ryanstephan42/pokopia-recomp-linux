# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.25)
project(pokopia_android_graphics LANGUAGES C CXX)

if(WIN32)
  message(FATAL_ERROR "Use the normal runtime graphics build on Windows")
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(runtime "${CMAKE_CURRENT_LIST_DIR}/../../runtime")
set(NXRT_DEPS_DIR "${CMAKE_BINARY_DIR}/downloads" CACHE PATH "Isolated pinned graphics archives")
set(NXRT_GFX_WITH_SDL OFF CACHE BOOL "" FORCE)
set(NXRT_GFX_WITH_IMGUI OFF CACHE BOOL "" FORCE)
include("${runtime}/cmake/gfx_deps.cmake")
add_subdirectory(../core core)

# Production device, swapchain, NVN presentation and masked-clear implementations.
# This is not yet the complete NVN guest entrypoint/command replay target.
add_library(nxrt_android_graphics STATIC
  platform_window.cpp
  slice.cpp
  "${runtime}/src/diag/ftrace.cpp"
  "${runtime}/src/gfx/vk_device.cpp"
  "${runtime}/src/gfx/vk_renderer.cpp"
  "${runtime}/src/gfx/vma_impl.cpp"
  "${runtime}/src/gfx/frame_limiter.cpp"
  "${runtime}/src/gfx/extras/extras_state.cpp"
  "${runtime}/src/gfx/extras/hdr_math.cpp"
  "${runtime}/src/gfx/extras/lowlat.cpp"
  "${runtime}/src/gfx/nvn/nvn_present_pass.cpp"
  "${runtime}/src/gfx/nvn/nvn_mask_clear.cpp")
target_include_directories(nxrt_android_graphics PUBLIC "${runtime}/include" "${CMAKE_CURRENT_LIST_DIR}"
  PRIVATE "${runtime}/src/gfx" "${runtime}/src/gfx/nvn")
target_compile_definitions(nxrt_android_graphics PRIVATE NXRT_GFX_NO_PNG
  VMA_STATIC_VULKAN_FUNCTIONS=0 VMA_DYNAMIC_VULKAN_FUNCTIONS=1)
target_link_libraries(nxrt_android_graphics PUBLIC nxrt_android_core nxrt_volk nxrt_vma)
target_compile_options(nxrt_android_graphics PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
if(ANDROID)
  target_link_libraries(nxrt_android_graphics PUBLIC android log)
  add_library(pokopia_graphics SHARED jni.cpp)
  target_link_libraries(pokopia_graphics PRIVATE nxrt_android_graphics)
  target_link_options(pokopia_graphics PRIVATE "-Wl,--no-undefined" "-Wl,-z,max-page-size=16384")
else()
  add_executable(pokopia_graphics_probe probe.cpp)
  target_link_libraries(pokopia_graphics_probe PRIVATE nxrt_android_graphics)
  enable_testing()
  add_test(NAME android_production_nvn_graphics COMMAND pokopia_graphics_probe)
  set_tests_properties(android_production_nvn_graphics PROPERTIES TIMEOUT 30)
endif()
