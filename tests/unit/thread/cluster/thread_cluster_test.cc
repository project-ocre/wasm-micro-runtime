/*
 * Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

#include "gtest/gtest.h"

#include <semaphore.h>

#include "bh_platform.h"
#include "thread_manager.h"
#include "wasm_export.h"

/* Each instance has its own cluster, with a list of its threads. The threads of
   the other instances also read this list, to look for an exec_env. So nothing
   may change it without the lock of the cluster. */

static WASMCluster *watched;
static int removed;
static int removed_without_lock;

extern "C" bh_list_status
__real_bh_list_remove(bh_list *list, void *elem);

extern "C" bh_list_status
__wrap_bh_list_remove(bh_list *list, void *elem)
{
    if (watched && list == &watched->exec_env_list) {
        removed++;

        if (pthread_mutex_trylock(&watched->lock) == 0) {
            pthread_mutex_unlock(&watched->lock);
            removed_without_lock++;
        }
    }

    return __real_bh_list_remove(list, elem);
}

class ThreadClusterTest : public testing::Test
{
  protected:
    void SetUp() override
    {
        ASSERT_TRUE(wasm_runtime_init());

        module = wasm_runtime_load(empty_module, sizeof(empty_module), error,
                                   sizeof(error));
        ASSERT_NE(module, nullptr) << error;

        instance =
            wasm_runtime_instantiate(module, 8192, 0, error, sizeof(error));
        ASSERT_NE(instance, nullptr) << error;

        watched = NULL;
        removed = 0;
        removed_without_lock = 0;
    }

    void TearDown() override
    {
        watched = NULL;

        if (instance)
            wasm_runtime_deinstantiate(instance);
        if (module)
            wasm_runtime_unload(module);
        wasm_runtime_destroy();
    }

    /* Only the magic number and the version */
    uint8 empty_module[8] = { 0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00 };
    char error[128] = "";
    wasm_module_t module = NULL;
    wasm_module_inst_t instance = NULL;
};

TEST_F(ThreadClusterTest, RemovesTheLastThreadWithTheLock)
{
    wasm_exec_env_t exec_env = wasm_runtime_create_exec_env(instance, 8192);
    ASSERT_NE(exec_env, nullptr);

    watched = wasm_exec_env_get_cluster(exec_env);
    ASSERT_NE(watched, nullptr);
    ASSERT_EQ(wasm_clusters_search_exec_env(instance), exec_env);

    wasm_runtime_destroy_exec_env(exec_env);

    EXPECT_EQ(removed, 1);
    EXPECT_EQ(removed_without_lock, 0);
    EXPECT_EQ(wasm_clusters_search_exec_env(instance), nullptr);
}

static sem_t endless_started;

static void
started_native(wasm_exec_env_t exec_env)
{
    sem_post(&endless_started);
}

static void *
terminate_endless(void *arg)
{
    sem_wait(&endless_started);
    wasm_runtime_terminate((wasm_module_inst_t)arg);
    return NULL;
}

/* A start function that does not return can only be ended if somebody knows the
   instance while it runs */
TEST_F(ThreadClusterTest, TerminatesAnEndlessStartFunction)
{
    /* (module (import "env" "started" (func)) (start 1)
         (func (call 0) (loop (br 0)))) */
    uint8 endless[] = { 0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01,
                        0x04, 0x01, 0x60, 0x00, 0x00, 0x02, 0x0f, 0x01, 0x03,
                        'e',  'n',  'v',  0x07, 's',  't',  'a',  'r',  't',
                        'e',  'd',  0x00, 0x00, 0x03, 0x02, 0x01, 0x00, 0x08,
                        0x01, 0x01, 0x0a, 0x0b, 0x01, 0x09, 0x00, 0x10, 0x00,
                        0x03, 0x40, 0x0c, 0x00, 0x0b, 0x0b };
    NativeSymbol symbols[] = { { "started", (void *)started_native, "()",
                                 NULL } };
    struct InstantiationArgs2 *args = NULL;
    pthread_t thread;

    ASSERT_TRUE(wasm_runtime_register_natives("env", symbols, 1));
    ASSERT_EQ(sem_init(&endless_started, 0, 0), 0);

    wasm_module_t endless_module =
        wasm_runtime_load(endless, sizeof(endless), error, sizeof(error));
    ASSERT_NE(endless_module, nullptr) << error;

    ASSERT_TRUE(wasm_runtime_instantiation_args_create(&args));
    wasm_runtime_instantiation_args_set_default_stack_size(args, 8192);
    wasm_runtime_instantiation_args_set_defer_start_functions(args, true);

    wasm_module_inst_t endless_instance = wasm_runtime_instantiate_ex2(
        endless_module, args, error, sizeof(error));
    wasm_runtime_instantiation_args_destroy(args);
    ASSERT_NE(endless_instance, nullptr) << error;

    /* The thread uses the exec_env of the instance */
    ASSERT_NE(wasm_runtime_get_exec_env_singleton(endless_instance), nullptr);
    ASSERT_EQ(
        pthread_create(&thread, NULL, terminate_endless, endless_instance), 0);

    EXPECT_FALSE(wasm_runtime_execute_start_functions(endless_instance));
    pthread_join(thread, NULL);

    ASSERT_NE(wasm_runtime_get_exception(endless_instance), nullptr);
    EXPECT_STREQ("Exception: terminated by user",
                 wasm_runtime_get_exception(endless_instance));

    wasm_runtime_deinstantiate(endless_instance);
    wasm_runtime_unload(endless_module);
    wasm_runtime_unregister_natives("env", symbols);
    sem_destroy(&endless_started);
}

/* In the threads of WASI, a program can know that a thread has ended while the
   engine still removes it. Here, such a thread waits until something else
   waits for it. */

static bool has_own_clock;
static uint64 now;
static bool releases_ending_thread;
static bool no_native_thread;
static int waits;
static int native_threads;
static sem_t is_ending, can_end;

extern "C" {
uint64
__real_os_time_get_boot_us(void);

uint64
__wrap_os_time_get_boot_us(void)
{
    return has_own_clock ? now : __real_os_time_get_boot_us();
}

int
__real_os_cond_reltimedwait(korp_cond *cond, korp_mutex *mutex, uint64 time);

int
__wrap_os_cond_reltimedwait(korp_cond *cond, korp_mutex *mutex, uint64 time)
{
    if (!has_own_clock)
        return __real_os_cond_reltimedwait(cond, mutex, time);

    waits++;
    if (!releases_ending_thread) {
        now += time;
        return ETIMEDOUT;
    }
    if (waits == 1)
        sem_post(&can_end);
    return __real_os_cond_reltimedwait(cond, mutex, time);
}

int
__real_os_thread_create(korp_tid *tid, thread_start_routine_t start, void *arg,
                        unsigned int stack_size);

int
__wrap_os_thread_create(korp_tid *tid, thread_start_routine_t start, void *arg,
                        unsigned int stack_size)
{
    native_threads++;
    if (no_native_thread && waits == 0)
        return BHT_ERROR;
    return __real_os_thread_create(tid, start, arg, stack_size);
}
}

class EndingThreadTest : public ThreadClusterTest
{
  protected:
    void SetUp() override
    {
        ThreadClusterTest::SetUp();
        ASSERT_EQ(sem_init(&is_ending, 0, 0), 0);
        ASSERT_EQ(sem_init(&can_end, 0, 0), 0);
        exec_env = wasm_runtime_create_exec_env(instance, 8192);
        ASSERT_NE(exec_env, nullptr);

        now = 0;
        waits = 0;
        native_threads = 0;
        releases_ending_thread = false;
        no_native_thread = false;
    }

    void TearDown() override
    {
        has_own_clock = false;
        sem_post(&can_end);
        if (exec_env) {
            wasm_cluster_wait_for_all_except_self(
                wasm_exec_env_get_cluster(exec_env), exec_env);
            wasm_runtime_destroy_exec_env(exec_env);
        }
        wasm_runtime_set_max_thread_num(CLUSTER_MAX_THREAD_NUM);
        sem_destroy(&is_ending);
        sem_destroy(&can_end);
        ThreadClusterTest::TearDown();
    }

    static void *is_ending_routine(void *)
    {
        sem_post(&is_ending);
        while (sem_wait(&can_end) != 0)
            ;
        return NULL;
    }

    static void *short_routine(void *) { return NULL; }

    int create_thread(void *(*routine)(void *))
    {
        wasm_module_inst_t thread_instance =
            wasm_runtime_instantiate(module, 8192, 0, error, sizeof(error));
        EXPECT_NE(thread_instance, nullptr) << error;

        int ret = wasm_cluster_create_thread(exec_env, thread_instance, false,
                                             0, 0, routine, NULL);
        if (ret != 0)
            wasm_runtime_deinstantiate(thread_instance);
        return ret;
    }

    void create_ending_thread()
    {
        ASSERT_EQ(create_thread(is_ending_routine), 0);
        while (sem_wait(&is_ending) != 0)
            ;
        native_threads = 0;
        has_own_clock = true;
    }

    wasm_exec_env_t exec_env = NULL;
};

TEST_F(EndingThreadTest, IsReplacedByANewOne)
{
    wasm_runtime_set_max_thread_num(1);
    create_ending_thread();

    releases_ending_thread = true;
    EXPECT_EQ(create_thread(short_routine), 0);
    EXPECT_GE(waits, 1);
}

/* The platform can have less threads than the cluster */
TEST_F(EndingThreadTest, ReleasesTheThreadOfThePlatform)
{
    create_ending_thread();

    no_native_thread = true;
    releases_ending_thread = true;
    EXPECT_EQ(create_thread(short_routine), 0);
    EXPECT_EQ(native_threads, 2);
}

TEST_F(EndingThreadTest, IsNotWaitedForForever)
{
    wasm_runtime_set_max_thread_num(1);
    create_ending_thread();

    EXPECT_NE(create_thread(short_routine), 0);
    EXPECT_GT(now, 0u);
    EXPECT_LE(now, 1000000u);
    EXPECT_EQ(native_threads, 0);
}

TEST_F(EndingThreadTest, IsNotExpectedWithoutOtherThreads)
{
    has_own_clock = true;
    no_native_thread = true;
    EXPECT_NE(create_thread(short_routine), 0);
    EXPECT_EQ(waits, 0);
    EXPECT_EQ(native_threads, 1);
}
