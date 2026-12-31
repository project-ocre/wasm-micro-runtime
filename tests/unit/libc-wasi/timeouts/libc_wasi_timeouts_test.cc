/*
 * Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

/* The engine divides a long wait into parts of one second, to notice if it has
 * to end. The parts must not add up to more than the timeout, also if the
 * thread does not run for some time, for example because the process is
 * stopped. */

#include <gtest/gtest.h>

#include <cstring>

#include <poll.h>
#include <time.h>
#include <unistd.h>

#include "wasm_export.h"
#include "bh_platform.h"
#include "bh_read_file.h"

#if WASM_ENABLE_AOT != 0
#define FIXTURE "timeouts.aot"
#else
#define FIXTURE "timeouts.wasm"
#endif

static const uint64_t MS = 1000;
static const uint64_t SECOND = 1000 * MS;

/* A clock in microseconds that only goes on in the functions that wait */
static uint64_t now;
/* How often the engine has waited, and for how long the thread is stopped
   during the first time */
static int parts;
static uint64_t stopped_for;

static void
wait_for(uint64_t time)
{
    ASSERT_LT(parts, 100) << "The engine waits forever";
    now += time;
    if (parts++ == 0)
        now += stopped_for;
}

extern "C" {
uint64
__wrap_os_time_get_boot_us(void)
{
    return now;
}

int
__wrap_clock_nanosleep(clockid_t, int, const struct timespec *time,
                       struct timespec *)
{
    wait_for(time->tv_sec * SECOND + time->tv_nsec / 1000);
    return parts < 100 ? 0 : EINVAL;
}

int
__wrap_poll(struct pollfd *, nfds_t, int timeout)
{
    wait_for(timeout * MS);
    return parts < 100 ? 0 : -1;
}

int
__wrap_os_cond_reltimedwait(korp_cond *, korp_mutex *, uint64 time)
{
    wait_for(time);
    return ETIMEDOUT;
}
}

class TimeoutsTest : public ::testing::TestWithParam<const char *>
{
  protected:
    uint8_t *file_buf = nullptr;
    wasm_module_t module = nullptr;
    wasm_module_inst_t inst = nullptr;

    void SetUp() override
    {
        RuntimeInitArgs init_args;
        char error_buf[256] = { 0 };
        uint32_t size = 0;

        now = 1000 * SECOND;
        parts = 0;
        stopped_for = 0;

        memset(&init_args, 0, sizeof(init_args));
        init_args.mem_alloc_type = Alloc_With_System_Allocator;
        ASSERT_TRUE(wasm_runtime_full_init(&init_args));

        file_buf = (uint8_t *)bh_read_file_to_buffer(FIXTURE, &size);
        ASSERT_NE(file_buf, nullptr);
        module =
            wasm_runtime_load(file_buf, size, error_buf, sizeof(error_buf));
        ASSERT_NE(module, nullptr) << error_buf;
        inst = wasm_runtime_instantiate(module, 32768, 0, error_buf,
                                        sizeof(error_buf));
        ASSERT_NE(inst, nullptr) << error_buf;
    }

    void TearDown() override
    {
        if (inst)
            wasm_runtime_deinstantiate(inst);
        if (module)
            wasm_runtime_unload(module);
        if (file_buf)
            BH_FREE(file_buf);
        wasm_runtime_destroy();
    }

    /* Calls the function with a timeout in microseconds, and returns how long
       it has waited */
    uint64_t call(const char *name, uint64_t timeout)
    {
        const uint64_t start = now, ns = timeout * 1000;
        uint32_t argv[2];

        memcpy(argv, &ns, sizeof(ns));
        EXPECT_TRUE(wasm_runtime_call_wasm(
            wasm_runtime_get_exec_env_singleton(inst),
            wasm_runtime_lookup_function(inst, name), 2, argv))
            << wasm_runtime_get_exception(inst);
        EXPECT_EQ(argv[0], strcmp(name, "atomic_wait") == 0 ? 2u : 0u);
        return now - start;
    }
};

TEST_P(TimeoutsTest, waits_for_the_timeout)
{
    EXPECT_EQ(call(GetParam(), 5 * SECOND), 5 * SECOND);
    EXPECT_EQ(parts, 5);
}

TEST_P(TimeoutsTest, ends_if_the_time_is_over_after_a_stop)
{
    stopped_for = 8 * SECOND;
    EXPECT_EQ(call(GetParam(), 5 * SECOND), 9 * SECOND);
    EXPECT_EQ(parts, 1);
}

TEST_P(TimeoutsTest, waits_for_the_rest_after_a_stop)
{
    stopped_for = 2 * SECOND;
    EXPECT_EQ(call(GetParam(), 5 * SECOND), 5 * SECOND);
    EXPECT_EQ(parts, 3);
}

TEST_P(TimeoutsTest, returns_at_once_without_a_timeout)
{
    EXPECT_EQ(call(GetParam(), 0), 0u);
    EXPECT_EQ(parts, 1);
}

INSTANTIATE_TEST_SUITE_P(Functions, TimeoutsTest,
                         ::testing::Values("sleep", "poll_input",
                                           "atomic_wait"),
                         [](const auto &info) {
                             return std::string(info.param);
                         });

/* poll() has a timeout in ms */
TEST_F(TimeoutsTest, poll_does_not_end_too_early)
{
    EXPECT_EQ(call("poll_input", 1500), 2 * MS);
    EXPECT_EQ(parts, 1);
}

/* The error is returned immediately, so there is nothing to wait for */
TEST_F(TimeoutsTest, error_of_a_clock_ends_the_wait)
{
    EXPECT_EQ(call("poll_two_clocks", 5 * SECOND), 0u);
    EXPECT_EQ(parts, 1);
}
