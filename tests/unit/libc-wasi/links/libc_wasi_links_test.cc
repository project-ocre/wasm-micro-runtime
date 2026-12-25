/*
 * Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

#include <gtest/gtest.h>

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>

#include "wasm_export.h"
#include "bh_read_file.h"

static const uint32_t WASI_EBADF = 8;

static size_t
count_descriptors()
{
    size_t count = 0;
    for (auto &entry : std::filesystem::directory_iterator("/proc/self/fd")) {
        (void)entry;
        count++;
    }
    return count;
}

class LinksTest : public ::testing::Test
{
  protected:
    char dir[32] = "/tmp/wasi-links-XXXXXX";
    uint8_t *file_buf = nullptr;
    wasm_module_t module = nullptr;
    wasm_module_inst_t inst = nullptr;

    void SetUp() override
    {
        RuntimeInitArgs init_args;
        char error_buf[256] = { 0 };
        uint32_t size = 0;

        memset(&init_args, 0, sizeof(init_args));
        init_args.mem_alloc_type = Alloc_With_System_Allocator;
        ASSERT_TRUE(wasm_runtime_full_init(&init_args));

        ASSERT_NE(mkdtemp(dir), nullptr);
        std::filesystem::create_directories(std::string(dir) + "/sub");
        std::ofstream(std::string(dir) + "/sub/file") << "x";

        const char *dirs[] = { dir };
        file_buf = (uint8_t *)bh_read_file_to_buffer("links.wasm", &size);
        ASSERT_NE(file_buf, nullptr);
        module =
            wasm_runtime_load(file_buf, size, error_buf, sizeof(error_buf));
        ASSERT_NE(module, nullptr) << error_buf;
        wasm_runtime_set_wasi_args(module, dirs, 1, nullptr, 0, nullptr, 0,
                                   nullptr, 0);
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
        std::filesystem::remove_all(dir);
    }

    uint32_t call(const char *name)
    {
        uint32_t value = 0;
        EXPECT_TRUE(wasm_runtime_call_wasm(
            wasm_runtime_get_exec_env_singleton(inst),
            wasm_runtime_lookup_function(inst, name), 0, &value))
            << wasm_runtime_get_exception(inst);
        return value;
    }
};

TEST_F(LinksTest, refused_symlink_releases_the_path)
{
    ASSERT_EQ(call("symlink"), WASI_EBADF);
    size_t before = count_descriptors();
    for (int i = 0; i < 100; i++)
        ASSERT_EQ(call("symlink"), WASI_EBADF);
    EXPECT_EQ(count_descriptors(), before);
}

TEST_F(LinksTest, refused_link_releases_the_paths)
{
    /* The check of the engine looks for "file" in the current directory */
    std::ofstream("file") << "x";
    uint32_t error = call("link");
    size_t before = count_descriptors();
    for (int i = 0; error == WASI_EBADF && i < 100; i++)
        error = call("link");
    std::filesystem::remove("file");
    ASSERT_EQ(error, WASI_EBADF);
    EXPECT_EQ(count_descriptors(), before);
}
