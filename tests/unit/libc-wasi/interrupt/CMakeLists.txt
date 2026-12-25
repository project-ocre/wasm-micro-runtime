# Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

cmake_minimum_required(VERSION 3.14)

project(test-libc-wasi-interrupt)

add_definitions(-DRUN_ON_LINUX)

set(WAMR_BUILD_INTERP 1)
set(WAMR_BUILD_AOT 0)
set(WAMR_BUILD_JIT 0)
set(WAMR_BUILD_LIBC_WASI 1)
# This also enables the thread manager
set(WAMR_BUILD_LIB_WASI_THREADS 1)

# Set it to 0 to test the classic interpreter
if(NOT DEFINED WAMR_BUILD_FAST_INTERP)
  set(WAMR_BUILD_FAST_INTERP 1)
endif()

include(../../unit_common.cmake)

find_program(WAT2WASM wat2wasm PATHS /opt/wabt/bin REQUIRED)

add_custom_command(
  OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/interrupt.wasm
  COMMAND ${WAT2WASM} --enable-all
          ${CMAKE_CURRENT_SOURCE_DIR}/wasm-apps/interrupt.wat
          -o ${CMAKE_CURRENT_BINARY_DIR}/interrupt.wasm
  DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/wasm-apps/interrupt.wat
  VERBATIM
)
add_custom_target(libc_wasi_interrupt_wasm
  DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/interrupt.wasm
)

add_executable(libc_wasi_interrupt_test
  libc_wasi_interrupt_test.cc
  ${WAMR_RUNTIME_LIB_SOURCE}
  ${UNCOMMON_SHARED_SOURCE}
)
add_dependencies(libc_wasi_interrupt_test libc_wasi_interrupt_wasm)

target_link_libraries(libc_wasi_interrupt_test gtest_main -lm -ldl -lpthread)

gtest_discover_tests(libc_wasi_interrupt_test PROPERTIES TIMEOUT 60)
