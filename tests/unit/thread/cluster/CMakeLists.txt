# Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

wamr_unit_test_suite_run_modes(thread/cluster MODES classic-interp fast-interp)
if(NOT WAMR_UNIT_TEST_SUITE_ENABLED)
  return()
endif()

set(WAMR_BUILD_THREAD_MGR 1)

include(../../unit_common.cmake)

add_executable(thread_cluster_test
  thread_cluster_test.cc
  ${WAMR_RUNTIME_LIB_SOURCE}
  ${UNCOMMON_SHARED_SOURCE}
)

target_link_libraries(thread_cluster_test ${LLVM_AVAILABLE_LIBS} gtest_main -lm -ldl -lpthread)

# The test looks at the lock each time that something is removed from a list
target_link_options(thread_cluster_test PRIVATE -Wl,--wrap=bh_list_remove)

# and decides when another thread runs, and how long everything takes
foreach(function os_thread_create os_cond_reltimedwait os_time_get_boot_us)
  target_link_options(thread_cluster_test PRIVATE -Wl,--wrap=${function})
endforeach()

gtest_discover_tests(thread_cluster_test PROPERTIES TIMEOUT 60)
