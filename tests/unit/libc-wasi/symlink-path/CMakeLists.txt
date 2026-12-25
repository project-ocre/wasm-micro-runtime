# Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

wamr_unit_test_suite_run_modes(libc-wasi/symlink-path MODES classic-interp)
if(NOT WAMR_UNIT_TEST_SUITE_ENABLED)
  return()
endif()

set(WAMR_BUILD_LIBC_WASI 1)

include(../../unit_common.cmake)

add_executable(libc_wasi_symlink_path_test
  libc_wasi_symlink_path_test.cc
  ${WAMR_RUNTIME_LIB_SOURCE}
  ${UNCOMMON_SHARED_SOURCE}
)

target_link_libraries(libc_wasi_symlink_path_test ${LLVM_AVAILABLE_LIBS} gtest_main -lm -ldl -lpthread)

wamr_unit_test_compile_wat_to_wasm(
  TARGET libc_wasi_symlink_path_test
  SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/wasm-apps/symlink_path.wat
  OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/symlink_path.wasm
)

gtest_discover_tests(libc_wasi_symlink_path_test PROPERTIES TIMEOUT 60)
