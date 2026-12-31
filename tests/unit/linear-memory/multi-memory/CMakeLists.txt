# Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

wamr_unit_test_suite_run_modes(linear-memory/multi-memory MODES classic-interp)
if(NOT WAMR_UNIT_TEST_SUITE_ENABLED)
  return()
endif()

set(WAMR_BUILD_MULTI_MEMORY 1)

include(../../unit_common.cmake)

add_executable(multi_memory_test
  multi_memory_test.cc
  ${WAMR_RUNTIME_LIB_SOURCE}
  ${UNCOMMON_SHARED_SOURCE}
)

target_link_libraries(multi_memory_test gtest_main)

wamr_unit_test_compile_wat_to_wasm(
  TARGET multi_memory_test
  SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/../wasm-apps/multi_memory.wat
  OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/multi_memory.wasm
)

gtest_discover_tests(multi_memory_test)
