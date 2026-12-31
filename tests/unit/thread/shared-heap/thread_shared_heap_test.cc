/*
 * Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

/* The threads of a module have their own instances, which need the shared heap
 * of the module too */

#include "thread_test_common.h"
#include "thread_manager.h"

class ThreadSharedHeapTest : public ThreadModuleFixture
{
  protected:
    void SetUp() override
    {
        ThreadModuleFixture::SetUp();
        ASSERT_TRUE(Instantiate("shared_heap"));

        SharedHeapInitArgs args = {};
        args.size = (uint32)os_getpagesize();
        heap = wasm_runtime_create_shared_heap(&args);
        ASSERT_NE(heap, nullptr);
    }

    void Attach()
    {
        ASSERT_TRUE(wasm_runtime_attach_shared_heap(module_inst, heap));
        address = (uint32)wasm_runtime_shared_heap_malloc(module_inst, 4,
                                                          (void **)&number);
        ASSERT_NE(address, 0u);
        *number = 21;
    }

    /* Only possible if no instance has it */
    bool IsUnused() { return wasm_runtime_reset_shared_heap_chain(heap); }

    void WaitForThreads()
    {
        wasm_cluster_wait_for_all_except_self(
            wasm_exec_env_get_cluster(exec_env), exec_env);
    }

    wasm_shared_heap_t heap = NULL;
    uint32 address = 0;
    int32 *number = NULL;
};

TEST_F(ThreadSharedHeapTest, IsUsedByAThread)
{
    Attach();
    ASSERT_EQ(CallI32("double", { address }), 42);

    ASSERT_GT(CallI32("double_in_thread", { address }), 0);
    WaitForThreads();
    EXPECT_EQ(wasm_runtime_get_exception(module_inst), nullptr);
    EXPECT_EQ(*number, 84);
}

TEST_F(ThreadSharedHeapTest, IsUsedByASpawnedExecEnv)
{
    Attach();
    wasm_exec_env_t spawned = wasm_runtime_spawn_exec_env(exec_env);
    ASSERT_NE(spawned, nullptr);
    EXPECT_EQ(
        wasm_runtime_get_shared_heap(wasm_runtime_get_module_inst(spawned)),
        heap);
    wasm_runtime_destroy_spawned_exec_env(spawned);
    wasm_runtime_detach_shared_heap(module_inst);
    EXPECT_TRUE(IsUnused());
}

TEST_F(ThreadSharedHeapTest, IsReleasedWhenAThreadEnds)
{
    Attach();
    ASSERT_GT(CallI32("double_in_thread", { address }), 0);
    WaitForThreads();

    EXPECT_FALSE(IsUnused());
    wasm_runtime_detach_shared_heap(module_inst);
    EXPECT_TRUE(IsUnused());
}

TEST_F(ThreadSharedHeapTest, IsReleasedWithTheInstance)
{
    Attach();
    wasm_runtime_destroy_exec_env(exec_env);
    exec_env = NULL;
    wasm_runtime_deinstantiate(module_inst);
    module_inst = NULL;
    EXPECT_TRUE(IsUnused());
}

TEST_F(ThreadSharedHeapTest, IsNotNeeded)
{
    /* In the linear memory */
    EXPECT_EQ(CallI32("double", { 64 }), 0);
    ASSERT_GT(CallI32("double_in_thread", { 64 }), 0);
    WaitForThreads();
    EXPECT_EQ(wasm_runtime_get_exception(module_inst), nullptr);
}
