# Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

wamr_unit_test_suite_run_modes(libc-wasi/timeouts
  MODES classic-interp fast-interp aot)
if(NOT WAMR_UNIT_TEST_SUITE_ENABLED)
  return()
endif()

set(WAMR_BUILD_LIBC_WASI 1)
# These also enable the thread manager
set(WAMR_BUILD_LIB_WASI_THREADS 1)
set(WAMR_BUILD_SHARED_MEMORY 1)

include(../../unit_common.cmake)

add_executable(libc_wasi_timeouts_test
  libc_wasi_timeouts_test.cc
  ${WAMR_RUNTIME_LIB_SOURCE}
  ${UNCOMMON_SHARED_SOURCE}
)

target_link_libraries(libc_wasi_timeouts_test gtest_main -lm -ldl -lpthread)

# The test has its own clock
foreach(function os_time_get_boot_us os_cond_reltimedwait clock_nanosleep poll)
  target_link_options(libc_wasi_timeouts_test PRIVATE -Wl,--wrap=${function})
endforeach()

wamr_unit_test_compile_wat_to_wasm(
  TARGET libc_wasi_timeouts_test
  SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/wasm-apps/timeouts.wat
  OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/timeouts.wasm
)

if(WAMR_BUILD_AOT EQUAL 1)
  wamr_unit_test_compile_wasm_to_aot(
    TARGET libc_wasi_timeouts_test
    INPUT ${CMAKE_CURRENT_BINARY_DIR}/timeouts.wasm
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/timeouts.aot
    FLAGS --enable-multi-thread
  )
endif()

gtest_discover_tests(libc_wasi_timeouts_test PROPERTIES TIMEOUT 60)
