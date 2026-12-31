/*
 * Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

/* wasm_runtime_interrupt() and wasm_runtime_suspend(), with functions that call
 * WASI */

#include <gtest/gtest.h>

#include <chrono>
#include <cstring>
#include <future>
#include <thread>

#include <sys/mman.h>
#include <unistd.h>

#include "wasm_export.h"
#include "bh_read_file.h"
#include "wasm_runtime_common.h"

extern "C" {
#include "blocking_op.h"
}

#if WASM_ENABLE_AOT != 0
#define FIXTURE "interrupt.aot"
#define SKIP_WITHOUT_CALLS() \
    GTEST_SKIP() << "Compiled code does not look at the flags"
#else
#define FIXTURE "interrupt.wasm"
#define SKIP_WITHOUT_CALLS() (void)0
#endif

static const uint32_t WASI_ESUCCESS = 0;
static const uint32_t WASI_EINTR = 27;
static const uint32_t SIGNAL = 15;

static uint8_t *
memory_of(wasm_module_inst_t inst)
{
    return (uint8_t *)wasm_runtime_addr_app_to_native(inst, 0);
}

static void
call_handler(wasm_exec_env_t exec_env, void *user_data)
{
    uint32_t argv[1] = { SIGNAL };
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    wasm_function_inst_t func =
        wasm_runtime_lookup_function(inst, (const char *)user_data);

#if WASM_DISABLE_HW_BOUND_CHECK != 0
    /* The memory cannot grow where it is, so it has to move */
    wasm_memory_inst_t memory = wasm_runtime_get_default_memory(inst);
    uint8_t *start = memory_of(inst);
    uint8_t *end = start
                   + wasm_memory_get_cur_page_count(memory)
                         * wasm_memory_get_bytes_per_page(memory);
    size_t page = (size_t)sysconf(_SC_PAGESIZE);
    void *next = mmap(end, page, PROT_NONE,
                      MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
#endif

    /* if it fails, there is an exception in the instance */
    if (wasm_runtime_call_wasm(exec_env, func, 1, argv)) {
#if WASM_DISABLE_HW_BOUND_CHECK != 0
        EXPECT_NE(memory_of(inst), start);
#endif
    }

#if WASM_DISABLE_HW_BOUND_CHECK != 0
    if (next != MAP_FAILED)
        munmap(next, page);
#endif
}

static bool interrupts_before_blocking;

extern "C" bool
__real_wasm_runtime_begin_blocking_op(wasm_exec_env_t exec_env);

extern "C" bool
__wrap_wasm_runtime_begin_blocking_op(wasm_exec_env_t exec_env)
{
    if (interrupts_before_blocking) {
        interrupts_before_blocking = false;
        EXPECT_TRUE(
            wasm_runtime_interrupt(exec_env, call_handler, (void *)"handler"));
    }
    return __real_wasm_runtime_begin_blocking_op(exec_env);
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

        interrupts_before_blocking = false;

        memset(&init_args, 0, sizeof(init_args));
        init_args.mem_alloc_type = Alloc_With_System_Allocator;
        ASSERT_TRUE(wasm_runtime_full_init(&init_args));

        ASSERT_EQ(pipe(input), 0);
        ASSERT_EQ(pipe(output), 0);

        file_buf = (uint8_t *)bh_read_file_to_buffer(FIXTURE, &size);
        ASSERT_NE(file_buf, nullptr);
        module =
            wasm_runtime_load(file_buf, size, error_buf, sizeof(error_buf));
        ASSERT_NE(module, nullptr) << error_buf;
        wasm_runtime_set_wasi_args_ex(module, nullptr, 0, nullptr, 0, nullptr,
                                      0, nullptr, 0, input[0], output[1],
                                      output[1]);
        /* the heap is for the stacks of the threads */
        inst = wasm_runtime_instantiate(module, 32768, 16384, error_buf,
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

/* The last check of the flag was before, and nobody wakes the thread up. There
   is something to read, so that this does not wait forever if it fails. */
TEST_F(InterruptTest, exactly_before_waiting)
{
    uint32_t value = 0;

    ASSERT_EQ(write(input[1], "abcde", 5), 5);
    interrupts_before_blocking = true;
    ASSERT_TRUE(call("read", value));
    ASSERT_EQ(value, WASI_EINTR);
    EXPECT_EQ(get_signal(), SIGNAL);

    ASSERT_TRUE(call("read", value));
    EXPECT_EQ(value, WASI_ESUCCESS);
}

TEST_F(InterruptTest, exactly_before_writing)
{
    char text[6] = { 0 };
    uint32_t value = 0;

    interrupts_before_blocking = true;
    ASSERT_TRUE(call("write", value));
    EXPECT_EQ(value, WASI_ESUCCESS);
    EXPECT_EQ(get_signal(), SIGNAL);
    ASSERT_EQ(read(output[0], text, 5), 5);
    EXPECT_STREQ(text, "hello");
}

/* All the operations that wait, without a module. There is nothing to wait for,
   so without the interruption they fail with another error, or with none. */
TEST_F(InterruptTest, exactly_before_each_operation)
{
    char buffer[1];
    struct __wasi_iovec_t iov = { (uint8_t *)buffer, sizeof(buffer) };
    size_t size;
    bh_socket_t socket;
    bh_sockaddr_t address;
    os_poll_file_handle file = { input[0], POLLIN, 0 };
    int count;

    auto interrupt = [this] {
        wasm_runtime_handle_interrupt(exec_env);
        interrupts_before_blocking = true;
        errno = 0;
    };

    interrupt();
    EXPECT_EQ(blocking_op_readv(exec_env, -1, &iov, 1, &size), WASI_EINTR);
    interrupt();
    EXPECT_EQ(blocking_op_preadv(exec_env, -1, &iov, 1, 0, &size), WASI_EINTR);
    interrupt();
    EXPECT_EQ(blocking_op_poll(exec_env, &file, 1, 0, &count), WASI_EINTR);
    interrupt();
    EXPECT_EQ(blocking_op_socket_accept(exec_env, -1, &socket, NULL, NULL), -1);
    EXPECT_EQ(errno, EINTR);
    interrupt();
    EXPECT_EQ(
        blocking_op_socket_recv_from(exec_env, -1, buffer, 1, 0, &address), -1);
    EXPECT_EQ(errno, EINTR);
    wasm_runtime_handle_interrupt(exec_env);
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

/* wasm_runtime_suspend() */

static const auto SHORT_TIME = std::chrono::milliseconds(300);
static const auto LONG_TIME = std::chrono::seconds(10);

class SuspendTest : public InterruptTest
{
  protected:
    std::future<bool> result;
    uint32_t value = 0;

    /* If a test fails, the function must end anyway */
    void TearDown() override
    {
        if (result.valid())
            wasm_runtime_terminate(inst);
        if (result.valid())
            result.wait();
        InterruptTest::TearDown();
    }

    /* In another thread */
    void start(const char *name)
    {
        result = std::async(std::launch::async, [this, name] {
            wasm_runtime_init_thread_env();
            bool success = call(name, value);
            wasm_runtime_destroy_thread_env();
            return success;
        });
        std::this_thread::sleep_for(SHORT_TIME);
    }

    bool ends_in(std::chrono::milliseconds time)
    {
        return result.wait_for(time) == std::future_status::ready;
    }

    uint32_t counter()
    {
        return *(volatile uint32_t *)wasm_runtime_addr_app_to_native(inst, 256);
    }

    bool is_counting()
    {
        uint32_t before = counter();
        std::this_thread::sleep_for(SHORT_TIME);
        return counter() != before;
    }
};

TEST_F(SuspendTest, between_calls)
{
    start("yield");
    EXPECT_TRUE(is_counting());

    ASSERT_TRUE(wasm_runtime_suspend(inst));
    std::this_thread::sleep_for(SHORT_TIME);
    EXPECT_FALSE(is_counting());

    ASSERT_TRUE(wasm_runtime_resume(inst));
    std::this_thread::sleep_for(SHORT_TIME);
    EXPECT_TRUE(is_counting());
}

TEST_F(SuspendTest, without_calls)
{
    SKIP_WITHOUT_CALLS();

    start("count");
    EXPECT_TRUE(is_counting());

    ASSERT_TRUE(wasm_runtime_suspend(inst));
    std::this_thread::sleep_for(SHORT_TIME);
    EXPECT_FALSE(is_counting());

    ASSERT_TRUE(wasm_runtime_resume(inst));
    std::this_thread::sleep_for(SHORT_TIME);
    EXPECT_TRUE(is_counting());
}

TEST_F(SuspendTest, blocked_in_read)
{
    start("read");
    ASSERT_TRUE(wasm_runtime_suspend(inst));
    ASSERT_EQ(write(input[1], "abcde", 5), 5);
    EXPECT_FALSE(ends_in(SHORT_TIME));

    /* It does not notice anything, and gets the data */
    ASSERT_TRUE(wasm_runtime_resume(inst));
    ASSERT_TRUE(ends_in(LONG_TIME));
    EXPECT_TRUE(result.get());
    EXPECT_EQ(value, WASI_ESUCCESS);
    EXPECT_EQ(memcmp(wasm_runtime_addr_app_to_native(inst, 16), "abcde", 5), 0);
}

TEST_F(SuspendTest, before_it_starts)
{
    ASSERT_TRUE(wasm_runtime_suspend(inst));
    start("write");
    EXPECT_FALSE(ends_in(SHORT_TIME));
    ASSERT_TRUE(wasm_runtime_resume(inst));
    ASSERT_TRUE(ends_in(LONG_TIME));
    EXPECT_TRUE(result.get());
    EXPECT_EQ(value, WASI_ESUCCESS);
}

TEST_F(SuspendTest, terminated)
{
    for (const char *name : { "count", "yield", "read" }) {
#if WASM_ENABLE_AOT != 0
        if (!strcmp(name, "count"))
            continue;
#endif
        start(name);
        ASSERT_TRUE(wasm_runtime_suspend(inst));
        if (!strcmp(name, "read"))
            ASSERT_EQ(write(input[1], "abcde", 5), 5);
        EXPECT_FALSE(ends_in(SHORT_TIME)) << name;
        wasm_runtime_terminate(inst);
        ASSERT_TRUE(ends_in(LONG_TIME)) << name;
        EXPECT_FALSE(result.get()) << name;
        wasm_runtime_resume(inst);
        wasm_runtime_clear_exception(inst);
    }
}

TEST_F(SuspendTest, interrupted)
{
    start("yield");
    ASSERT_TRUE(wasm_runtime_suspend(inst));
    std::this_thread::sleep_for(SHORT_TIME);
    ASSERT_TRUE(
        wasm_runtime_interrupt(exec_env, call_handler, (void *)"handler"));
    EXPECT_FALSE(ends_in(SHORT_TIME));
    ASSERT_TRUE(wasm_runtime_resume(inst));
    ASSERT_TRUE(ends_in(LONG_TIME));
    EXPECT_TRUE(result.get());
    EXPECT_EQ(value, SIGNAL);
}

TEST_F(SuspendTest, many_times)
{
    /* A signal that is lost would stop it forever */
    start("yield");
    for (int i = 0; i < 20000; i++) {
        ASSERT_TRUE(wasm_runtime_suspend(inst));
        /* The thread can be at any point between looking at the flag and
           waiting */
        for (volatile int n = 0; n < i % 500; n++)
            ;
        ASSERT_TRUE(wasm_runtime_resume(inst));

        const uint32_t before = counter();
        const auto end = std::chrono::steady_clock::now() + LONG_TIME;
        while (counter() == before)
            ASSERT_LT(std::chrono::steady_clock::now(), end) << i;
    }
}

TEST_F(SuspendTest, all_the_threads)
{
    wasm_exec_env_t other = wasm_runtime_spawn_exec_env(exec_env);
    ASSERT_NE(other, nullptr);
    wasm_module_inst_t other_inst = wasm_runtime_get_module_inst(other);
    volatile uint32_t *other_counter =
        (volatile uint32_t *)wasm_runtime_addr_app_to_native(other_inst, 256);

    std::thread thread([other, other_inst] {
        uint32_t result;
        wasm_runtime_init_thread_env();
        wasm_runtime_call_wasm(
            other, wasm_runtime_lookup_function(other_inst, "yield"), 0,
            &result);
        wasm_runtime_destroy_thread_env();
    });
    start("yield");

    ASSERT_TRUE(wasm_runtime_suspend(inst));
    std::this_thread::sleep_for(SHORT_TIME);
    uint32_t before = *other_counter;
    EXPECT_NE(before, 0u);
    EXPECT_FALSE(is_counting());
    EXPECT_EQ(*other_counter, before);

    ASSERT_TRUE(wasm_runtime_resume(inst));
    std::this_thread::sleep_for(SHORT_TIME);
    EXPECT_TRUE(is_counting());
    EXPECT_NE(*other_counter, before);

    wasm_runtime_terminate(inst);
    thread.join();
    ASSERT_TRUE(ends_in(LONG_TIME));
    result.get();
    wasm_runtime_destroy_spawned_exec_env(other);
}
