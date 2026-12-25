/*
 * Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

/* wasm_runtime_interrupt(), with functions that call WASI */

#include <gtest/gtest.h>

#include <chrono>
#include <cstring>
#include <future>
#include <thread>

#include <unistd.h>

#include "wasm_export.h"
#include "bh_read_file.h"

static const uint32_t WASI_ESUCCESS = 0;
static const uint32_t WASI_EINTR = 27;
static const uint32_t SIGNAL = 15;

static void
call_handler(wasm_exec_env_t exec_env, void *user_data)
{
    uint32_t argv[1] = { SIGNAL };
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    wasm_function_inst_t func =
        wasm_runtime_lookup_function(inst, (const char *)user_data);

    /* if it fails, there is an exception in the instance */
    wasm_runtime_call_wasm(exec_env, func, 1, argv);
}

class InterruptTest : public ::testing::Test
{
  protected:
    int input[2] = { -1, -1 };
    int output[2] = { -1, -1 };
    uint8_t *file_buf = nullptr;
    wasm_module_t module = nullptr;
    wasm_module_inst_t inst = nullptr;
    wasm_exec_env_t exec_env = nullptr;

    void SetUp() override
    {
        RuntimeInitArgs init_args;
        char error_buf[256] = { 0 };
        uint32_t size = 0;

        memset(&init_args, 0, sizeof(init_args));
        init_args.mem_alloc_type = Alloc_With_System_Allocator;
        ASSERT_TRUE(wasm_runtime_full_init(&init_args));

        ASSERT_EQ(pipe(input), 0);
        ASSERT_EQ(pipe(output), 0);

        file_buf = (uint8_t *)bh_read_file_to_buffer("interrupt.wasm", &size);
        ASSERT_NE(file_buf, nullptr);
        module =
            wasm_runtime_load(file_buf, size, error_buf, sizeof(error_buf));
        ASSERT_NE(module, nullptr) << error_buf;
        wasm_runtime_set_wasi_args_ex(module, nullptr, 0, nullptr, 0, nullptr,
                                      0, nullptr, 0, input[0], output[1],
                                      output[1]);
        inst = wasm_runtime_instantiate(module, 32768, 0, error_buf,
                                        sizeof(error_buf));
        ASSERT_NE(inst, nullptr) << error_buf;
        exec_env = wasm_runtime_get_exec_env_singleton(inst);
        ASSERT_NE(exec_env, nullptr);
    }

    void TearDown() override
    {
        if (inst)
            wasm_runtime_deinstantiate(inst);
        if (module)
            wasm_runtime_unload(module);
        if (file_buf)
            BH_FREE(file_buf);
        close(input[1]);
        close(output[0]);
        wasm_runtime_destroy();
    }

    bool call(const char *name, uint32_t &value)
    {
        wasm_function_inst_t func = wasm_runtime_lookup_function(inst, name);
        uint32_t argc = strcmp(name, "sleep") == 0 ? 1 : 0;

        return wasm_runtime_call_wasm(exec_env, func, argc, &value);
    }

    uint32_t get_signal()
    {
        uint32_t value = 0;
        EXPECT_TRUE(call("get_signal", value));
        return value;
    }

    /* Interrupt from another thread, while this one is in the function */
    std::future<bool> interrupt_later(const char *handler = "handler")
    {
        return std::async(std::launch::async, [this, handler] {
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            return wasm_runtime_interrupt(exec_env, call_handler,
                                          (void *)handler);
        });
    }
};

TEST_F(InterruptTest, between_two_calls)
{
    uint32_t value = 0;
    auto interrupted = interrupt_later();

    ASSERT_TRUE(call("yield", value)) << wasm_runtime_get_exception(inst);
    EXPECT_EQ(value, SIGNAL);
    EXPECT_TRUE(interrupted.get());
}

TEST_F(InterruptTest, blocked_in_read)
{
    uint32_t value = 0;
    auto interrupted = interrupt_later();

    ASSERT_TRUE(call("read", value)) << wasm_runtime_get_exception(inst);
    EXPECT_EQ(value, WASI_EINTR);
    EXPECT_TRUE(interrupted.get());
    EXPECT_EQ(get_signal(), SIGNAL);

    /* It was only once */
    ASSERT_EQ(write(input[1], "abcde", 5), 5);
    ASSERT_TRUE(call("read", value));
    EXPECT_EQ(value, WASI_ESUCCESS);
}

TEST_F(InterruptTest, sleeping)
{
    uint32_t value = 30;
    auto start = std::chrono::steady_clock::now();
    auto interrupted = interrupt_later();

    ASSERT_TRUE(call("sleep", value)) << wasm_runtime_get_exception(inst);
    EXPECT_EQ(value, WASI_EINTR);
    EXPECT_TRUE(interrupted.get());
    EXPECT_EQ(get_signal(), SIGNAL);
    EXPECT_LT(std::chrono::steady_clock::now() - start,
              std::chrono::seconds(10));
}

TEST_F(InterruptTest, before_waiting)
{
    uint32_t value = 0;

    /* Nobody wakes it up later, so it must not start to wait */
    ASSERT_TRUE(
        wasm_runtime_interrupt(exec_env, call_handler, (void *)"handler"));
    ASSERT_TRUE(call("read", value));
    EXPECT_EQ(value, WASI_EINTR);
    EXPECT_EQ(get_signal(), SIGNAL);
}

TEST_F(InterruptTest, does_not_lose_output)
{
    char text[6] = { 0 };
    uint32_t value = 0;

    ASSERT_TRUE(
        wasm_runtime_interrupt(exec_env, call_handler, (void *)"handler"));
    ASSERT_TRUE(call("write", value));
    EXPECT_EQ(value, WASI_ESUCCESS);
    EXPECT_EQ(get_signal(), SIGNAL);
    ASSERT_EQ(read(output[0], text, 5), 5);
    EXPECT_STREQ(text, "hello");
}

TEST_F(InterruptTest, only_one_at_a_time)
{
    uint32_t value = 0;

    EXPECT_TRUE(
        wasm_runtime_interrupt(exec_env, call_handler, (void *)"handler"));
    EXPECT_FALSE(
        wasm_runtime_interrupt(exec_env, call_handler, (void *)"handler"));
    ASSERT_TRUE(call("yield", value));
    EXPECT_TRUE(
        wasm_runtime_interrupt(exec_env, call_handler, (void *)"handler"));
}

TEST_F(InterruptTest, exception_in_the_function)
{
    uint32_t value = 0;
    auto interrupted = interrupt_later("bad_handler");

    EXPECT_FALSE(call("yield", value));
    EXPECT_TRUE(interrupted.get());
    ASSERT_NE(wasm_runtime_get_exception(inst), nullptr);
    EXPECT_NE(strstr(wasm_runtime_get_exception(inst), "unreachable"), nullptr);
}

TEST_F(InterruptTest, terminated_before)
{
    uint32_t value = 0;

    ASSERT_TRUE(
        wasm_runtime_interrupt(exec_env, call_handler, (void *)"handler"));
    wasm_runtime_terminate(inst);
    EXPECT_FALSE(call("read", value));
}
