# Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

wamr_unit_test_suite_run_modes(thread/shared-heap
  MODES classic-interp fast-interp aot)
if(NOT WAMR_UNIT_TEST_SUITE_ENABLED)
  return()
endif()

set(WAMR_BUILD_LIB_WASI_THREADS 1)
set(WAMR_BUILD_SHARED_MEMORY 1)
set(WAMR_BUILD_SHARED_HEAP 1)

include(../../unit_common.cmake)

include_directories(${CMAKE_CURRENT_SOURCE_DIR}/..)

add_executable(thread_shared_heap_test
  thread_shared_heap_test.cc
  ${WAMR_RUNTIME_LIB_SOURCE}
  ${UNCOMMON_SHARED_SOURCE}
)

target_link_libraries(thread_shared_heap_test ${LLVM_AVAILABLE_LIBS} gtest_main -lm -ldl -lpthread)

target_compile_definitions(thread_shared_heap_test PRIVATE
  THREAD_TEST_FIXTURE_DIR="${CMAKE_CURRENT_BINARY_DIR}"
  THREAD_TEST_AOT=${WAMR_BUILD_AOT})

wamr_unit_test_compile_wat_to_wasm(
  TARGET thread_shared_heap_test
  SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/wasm-apps/shared_heap.wat
  OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/shared_heap.wasm
)

if(WAMR_BUILD_AOT EQUAL 1)
  wamr_unit_test_compile_wasm_to_aot(
    TARGET thread_shared_heap_test
    INPUT ${CMAKE_CURRENT_BINARY_DIR}/shared_heap.wasm
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/shared_heap.aot
    FLAGS --enable-multi-thread --enable-shared-heap
  )
endif()

gtest_discover_tests(thread_shared_heap_test PROPERTIES TIMEOUT 60)
