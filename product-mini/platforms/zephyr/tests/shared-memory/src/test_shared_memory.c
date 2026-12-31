/*
 * Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

#include <zephyr/kernel.h>
#include <zephyr/ztest.h>

#include "wasm_export.h"
#include "wasm_shared_memory.h"

/*
 * (module
 *   (import "env" "loaded" (func $loaded))
 *   (memory 1 2 shared)
 *   (func (export "load") (param i32)
 *     local.get 0
 *     i32.load
 *     drop
 *     call $loaded)
 *   (func (export "grow") (result i32)
 *     i32.const 1
 *     memory.grow))
 */
static const uint8_t wasm_shared_memory[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0c, 0x03,
    0x60, 0x00, 0x00, 0x60, 0x01, 0x7f, 0x00, 0x60, 0x00, 0x01, 0x7f,
    0x02, 0x0e, 0x01, 0x03, 0x65, 0x6e, 0x76, 0x06, 0x6c, 0x6f, 0x61,
    0x64, 0x65, 0x64, 0x00, 0x00, 0x03, 0x03, 0x02, 0x01, 0x02, 0x05,
    0x04, 0x01, 0x03, 0x01, 0x02, 0x07, 0x0f, 0x02, 0x04, 0x6c, 0x6f,
    0x61, 0x64, 0x00, 0x01, 0x04, 0x67, 0x72, 0x6f, 0x77, 0x00, 0x02,
    0x0a, 0x13, 0x02, 0x0a, 0x00, 0x20, 0x00, 0x28, 0x02, 0x00, 0x1a,
    0x10, 0x00, 0x0b, 0x06, 0x00, 0x41, 0x01, 0x40, 0x00, 0x0b,
};

#define PAGE_SIZE_WASM 65536
#define STACK_SIZE 8192

static uint8_t wasm_file[sizeof(wasm_shared_memory)];
static wasm_module_t module;
static wasm_module_inst_t instance;
static wasm_exec_env_t exec_env;

static K_THREAD_STACK_DEFINE(other_stack, 2048);
static struct k_thread other_thread;
static K_SEM_DEFINE(locked, 0, 1);
static K_SEM_DEFINE(finished, 0, 1);
static bool finished_with_lock;

static void
loaded(wasm_exec_env_t unused)
{
    ARG_UNUSED(unused);
    k_sem_give(&finished);
}

static NativeSymbol native_symbols[] = {
    { "loaded", loaded, "()", NULL },
};

static void *
setup(void)
{
    char error[128] = { 0 };

    /* The loader can change the file */
    memcpy(wasm_file, wasm_shared_memory, sizeof(wasm_file));
    zassert_true(wasm_runtime_init());
    zassert_true(wasm_runtime_register_natives("env", native_symbols,
                                               ARRAY_SIZE(native_symbols)));
    module =
        wasm_runtime_load(wasm_file, sizeof(wasm_file), error, sizeof(error));
    zassert_not_null(module, "%s", error);
    instance =
        wasm_runtime_instantiate(module, STACK_SIZE, 0, error, sizeof(error));
    zassert_not_null(instance, "%s", error);
    exec_env = wasm_runtime_create_exec_env(instance, STACK_SIZE);
    zassert_not_null(exec_env);
    return NULL;
}

static void
teardown(void *fixture)
{
    ARG_UNUSED(fixture);

    wasm_runtime_destroy_exec_env(exec_env);
    wasm_runtime_deinstantiate(instance);
    wasm_runtime_unload(module);
    wasm_runtime_destroy();
}

static bool
call(const char *name, uint32_t argc, uint32_t *argv)
{
    wasm_function_inst_t function =
        wasm_runtime_lookup_function(instance, name);

    zassert_not_null(function);
    wasm_runtime_clear_exception(instance);
    return wasm_runtime_call_wasm(exec_env, function, argc, argv);
}

static void
hold_lock(void *p1, void *p2, void *p3)
{
    ARG_UNUSED(p1);
    ARG_UNUSED(p2);
    ARG_UNUSED(p3);

    os_mutex_lock(&g_shared_memory_lock);
    k_sem_give(&locked);
    finished_with_lock = k_sem_take(&finished, K_SECONDS(3)) == 0;
    os_mutex_unlock(&g_shared_memory_lock);
}

/* All the containers and threads use the same lock. A normal access that needs
   it has to wait for whoever has it. The end of a call needs it for the
   exception, so the program itself tells when the access is done. */
ZTEST(shared_memory, test_access_needs_no_lock)
{
    uint32_t argv[1] = { 0 };
    bool ret;

    k_sem_reset(&finished);
    k_thread_create(&other_thread, other_stack,
                    K_THREAD_STACK_SIZEOF(other_stack), hold_lock, NULL, NULL,
                    NULL, K_PRIO_PREEMPT(5), 0, K_NO_WAIT);
    zassert_ok(k_sem_take(&locked, K_SECONDS(3)));
    ret = call("load", 1, argv);
    zassert_ok(k_thread_join(&other_thread, K_SECONDS(5)));

    zassert_true(ret, "%s", wasm_runtime_get_exception(instance));
    zassert_true(finished_with_lock, "the access has waited for the lock");
}

ZTEST(shared_memory, test_size_after_grow)
{
    uint32_t argv[1] = { PAGE_SIZE_WASM - 4 };

    zassert_true(call("load", 1, argv));
    argv[0] = PAGE_SIZE_WASM - 3;
    zassert_false(call("load", 1, argv));

    zassert_true(call("grow", 0, argv));
    zassert_equal(argv[0], 1);

    argv[0] = 2 * PAGE_SIZE_WASM - 4;
    zassert_true(call("load", 1, argv));
    argv[0] = 2 * PAGE_SIZE_WASM - 3;
    zassert_false(call("load", 1, argv));
}

ZTEST_SUITE(shared_memory, NULL, setup, NULL, NULL, teardown);
