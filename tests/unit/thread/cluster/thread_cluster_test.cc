/*
 * Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

#include "gtest/gtest.h"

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
