# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.25)
project(pokopia_lifted_ipc LANGUAGES CXX)

if(ANDROID AND NOT ANDROID_ABI STREQUAL "arm64-v8a")
  message(FATAL_ERROR "The synthetic app targets arm64-v8a only")
endif()
find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_program(NX_GUEST_CLANG NAMES clang REQUIRED NO_CMAKE_FIND_ROOT_PATH)
set(NX_PYTHON "${Python3_EXECUTABLE}" CACHE FILEPATH "Host Python with nxrecomp requirements")
include(../../recomp/cmake/NxRecomp.cmake)

set(guest "${CMAKE_CURRENT_BINARY_DIR}/ipc_guest.elf")
add_custom_command(
  OUTPUT "${guest}"
  COMMAND "${NX_GUEST_CLANG}" --target=aarch64-none-elf -nostdlib -fuse-ld=lld
          -Wl,--image-base=0 -Wl,-Ttext=0x20000 -Wl,-e,test_main -Wl,--build-id=none
          "${CMAKE_CURRENT_SOURCE_DIR}/ipc_guest.S" -o "${guest}"
  DEPENDS ipc_guest.S
  VERBATIM)
nxrecomp_add_module(ipc_guest INPUT "${guest}" KIND static_elf NAME ipc SHARDS 1 JOBS 1)
set_target_properties(ipc_guest PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(pokopia_lifted_core STATIC lifted_ipc.cpp ../../runtime/src/ipc/hipc.cpp)
target_include_directories(pokopia_lifted_core PRIVATE ../../runtime/include ../../runtime/tests)
target_link_libraries(pokopia_lifted_core PUBLIC ipc_guest)
target_compile_features(pokopia_lifted_core PUBLIC cxx_std_20)
target_compile_options(pokopia_lifted_core PRIVATE -Wall -Wextra -Werror)
set_target_properties(pokopia_lifted_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_executable(pokopia_lifted_probe probe_main.cpp)
target_link_libraries(pokopia_lifted_probe PRIVATE pokopia_lifted_core)
if(ANDROID)
  add_library(pokopia_lifted SHARED jni.cpp)
  target_link_libraries(pokopia_lifted PRIVATE pokopia_lifted_core)
endif()
enable_testing()
if(NOT CMAKE_CROSSCOMPILING)
  add_test(NAME lifted_upstream_ipc COMMAND pokopia_lifted_probe)
endif()
