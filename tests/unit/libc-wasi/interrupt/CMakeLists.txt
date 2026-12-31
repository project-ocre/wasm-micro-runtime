# Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

wamr_unit_test_suite_run_modes(libc-wasi/interrupt
  MODES classic-interp fast-interp aot)
if(NOT WAMR_UNIT_TEST_SUITE_ENABLED)
  return()
endif()

set(WAMR_BUILD_LIBC_WASI 1)
# This also enables the thread manager
set(WAMR_BUILD_LIB_WASI_THREADS 1)

include(../../unit_common.cmake)

add_executable(libc_wasi_interrupt_test
  libc_wasi_interrupt_test.cc
  ${WAMR_RUNTIME_LIB_SOURCE}
  ${UNCOMMON_SHARED_SOURCE}
)

target_link_libraries(libc_wasi_interrupt_test gtest_main -lm -ldl -lpthread)

# To interrupt a thread exactly before it starts to wait
target_link_options(libc_wasi_interrupt_test PRIVATE
  -Wl,--wrap=wasm_runtime_begin_blocking_op)

wamr_unit_test_compile_wat_to_wasm(
  TARGET libc_wasi_interrupt_test
  SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/wasm-apps/interrupt.wat
  OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/interrupt.wasm
)

# The compiled code calls the functions of WASI directly
if(WAMR_BUILD_AOT EQUAL 1)
  wamr_unit_test_compile_wasm_to_aot(
    TARGET libc_wasi_interrupt_test
    INPUT ${CMAKE_CURRENT_BINARY_DIR}/interrupt.wasm
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/interrupt.aot
  )
endif()

gtest_discover_tests(libc_wasi_interrupt_test PROPERTIES TIMEOUT 60)
