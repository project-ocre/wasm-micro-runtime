/*
 * Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

#include "test_helper.h"
#include "gtest/gtest.h"

#include "bh_read_file.h"

#include <vector>

static const uint32 PAGE = 65536;

class MultiMemoryTest : public testing::Test
{
  protected:
    void SetUp() override
    {
        char error[128] = {};
        uint32 size = 0;

        file = (uint8 *)bh_read_file_to_buffer("multi_memory.wasm", &size);
        ASSERT_NE(file, nullptr);
        module = wasm_runtime_load(file, size, error, sizeof(error));
        ASSERT_NE(module, nullptr) << error;
        inst = wasm_runtime_instantiate(module, 8192, 0, error, sizeof(error));
        ASSERT_NE(inst, nullptr) << error;
        exec_env = wasm_runtime_create_exec_env(inst, 8192);
        ASSERT_NE(exec_env, nullptr);
    }

    void TearDown() override
    {
        if (exec_env)
            wasm_runtime_destroy_exec_env(exec_env);
        if (inst)
            wasm_runtime_deinstantiate(inst);
        if (module)
            wasm_runtime_unload(module);
        if (file)
            BH_FREE(file);
    }

    bool Call(const char *name, std::vector<uint32> &cells)
    {
        wasm_function_inst_t function =
            wasm_runtime_lookup_function(inst, name);

        wasm_runtime_clear_exception(inst);
        return function
               && wasm_runtime_call_wasm(exec_env, function,
                                         (uint32)cells.size(), cells.data());
    }

    void ExpectStore(uint32 address)
    {
        std::vector<uint32> cells = { address, 42 };

        EXPECT_TRUE(Call("store", cells)) << wasm_runtime_get_exception(inst);
        EXPECT_EQ(cells[0], 42u);
    }

    void ExpectTrap(uint32 address)
    {
        std::vector<uint32> cells = { address, 42 };

        EXPECT_FALSE(Call("store", cells));
    }

    WAMRRuntimeRAII<512 * 1024> runtime;
    uint8 *file = nullptr;
    wasm_module_t module = nullptr;
    wasm_module_inst_t inst = nullptr;
    wasm_exec_env_t exec_env = nullptr;
};

TEST_F(MultiMemoryTest, SecondMemoryGrows)
{
    ExpectStore(PAGE - 4);
    ExpectTrap(PAGE);

    for (uint32 pages = 1; pages < 3; pages++) {
        std::vector<uint32> cells = { 1 };

        ASSERT_TRUE(Call("grow", cells));
        EXPECT_EQ(cells[0], pages);
        ExpectStore(pages * PAGE);
        ExpectStore((pages + 1) * PAGE - 4);
        ExpectTrap((pages + 1) * PAGE);
    }
}
