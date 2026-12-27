# Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

cmake_minimum_required(VERSION 3.14)

project(test-thread-cluster)

add_definitions(-DRUN_ON_LINUX)

set(WAMR_BUILD_INTERP 1)
set(WAMR_BUILD_FAST_INTERP 1)
set(WAMR_BUILD_AOT 0)
set(WAMR_BUILD_JIT 0)
set(WAMR_BUILD_THREAD_MGR 1)

include(../../unit_common.cmake)

add_executable(thread_cluster_test
  thread_cluster_test.cc
  ${WAMR_RUNTIME_LIB_SOURCE}
  ${UNCOMMON_SHARED_SOURCE}
)

target_link_libraries(thread_cluster_test gtest_main -lm -ldl -lpthread)

# The test looks at the lock each time that something is removed from a list
target_link_options(thread_cluster_test PRIVATE -Wl,--wrap=bh_list_remove)

gtest_discover_tests(thread_cluster_test PROPERTIES TIMEOUT 60)
