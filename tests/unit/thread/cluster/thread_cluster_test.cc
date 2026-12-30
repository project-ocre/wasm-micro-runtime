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
