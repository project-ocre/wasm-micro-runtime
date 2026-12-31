/*
 * Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

/* The functions that WASI uses for files, on littlefs */

#include <string.h>

#include <zephyr/fs/fs.h>
#include <zephyr/fs/littlefs.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/ztest.h>

#include "wasm_export.h"
#include "platform_api_extension.h"

#define ROOT "/lfs"

FS_LITTLEFS_DECLARE_DEFAULT_CONFIG(storage);
static struct fs_mount_t mount = {
    .type = FS_LITTLEFS,
    .fs_data = &storage,
    .storage_dev = (void *)FIXED_PARTITION_ID(storage_partition),
    .mnt_point = ROOT,
};

static os_file_handle root;

/* Another thread that runs while the first one is in the middle of an
   operation. If it has to wait for the first one, it gets some time to show
   that it does not. */
static void (*other_function)(void);
static bool other_is_expected;
static K_THREAD_STACK_DEFINE(other_stack, 8192);
static struct k_thread other_thread;

static void
other_entry(void *p1, void *p2, void *p3)
{
    other_function();
}

static void
run_other_thread(void)
{
    if (other_is_expected && k_current_get() != &other_thread) {
        other_is_expected = false;
        k_thread_create(&other_thread, other_stack,
                        K_THREAD_STACK_SIZEOF(other_stack), other_entry, NULL,
                        NULL, NULL, K_PRIO_PREEMPT(0), 0, K_NO_WAIT);
        k_thread_join(&other_thread, K_MSEC(100));
    }
}

int
__real_fs_seek(struct fs_file_t *file, off_t offset, int whence);

int
__wrap_fs_seek(struct fs_file_t *file, off_t offset, int whence)
{
    int rc = __real_fs_seek(file, offset, whence);

    run_other_thread();
    return rc;
}

static void *
setup(void)
{
    const struct flash_area *area;

    zassert_ok(flash_area_open(FIXED_PARTITION_ID(storage_partition), &area));
    zassert_ok(flash_area_erase(area, 0, area->fa_size));
    flash_area_close(area);
    zassert_ok(fs_mount(&mount));
    zassert_true(wasm_runtime_init());
    return NULL;
}

static void
before(void *fixture)
{
    zassert_equal(os_open_preopendir(ROOT, &root), __WASI_ESUCCESS);
}

static void
after(void *fixture)
{
    if (root)
        os_close(root, false);
    root = NULL;
}

static os_file_handle
open_file(const char *name, __wasi_oflags_t oflags, __wasi_fdflags_t fd_flags)
{
    os_file_handle file = NULL;

    zassert_equal(os_openat(root, name, oflags, fd_flags, 0,
                            WASI_LIBC_ACCESS_MODE_READ_WRITE, &file),
                  __WASI_ESUCCESS);
    return file;
}

static void
write_text(os_file_handle file, const char *text)
{
    struct __wasi_ciovec_t iov = { text, strlen(text) };
    size_t size = 0;

    zassert_equal(os_writev(file, &iov, 1, &size), __WASI_ESUCCESS);
    zassert_equal(size, strlen(text));
}

/* Reads all of the file with a descriptor of its own */
static void
check_content(const char *name, const char *text)
{
    char buffer[64] = "";
    struct __wasi_iovec_t iov = { buffer, sizeof(buffer) - 1 };
    os_file_handle file = open_file(name, 0, 0);
    size_t size = 0;

    zassert_equal(os_readv(file, &iov, 1, &size), __WASI_ESUCCESS);
    zassert_equal(os_close(file, false), __WASI_ESUCCESS);
    zassert_str_equal(buffer, text);
}

ZTEST_SUITE(wasi_file, NULL, setup, before, after, NULL);

ZTEST(wasi_file, test_pwrite_keeps_the_position)
{
    os_file_handle file = open_file("pwrite", __WASI_O_CREAT, 0);
    const struct __wasi_ciovec_t iov = { "AB", 2 };
    size_t size = 0;

    write_text(file, "0123456789");
    zassert_equal(os_pwritev(file, &iov, 1, 1, &size), __WASI_ESUCCESS);
    zassert_equal(size, 2);
    write_text(file, "xyz");
    zassert_equal(os_close(file, false), __WASI_ESUCCESS);

    check_content("pwrite", "0AB3456789xyz");
}

ZTEST(wasi_file, test_pread_keeps_the_position)
{
    os_file_handle file = open_file("pread", __WASI_O_CREAT, 0);
    char buffer[3] = "";
    struct __wasi_iovec_t iov = { buffer, 2 };
    __wasi_filesize_t position = 0;
    size_t size = 0;

    write_text(file, "0123456789");
    zassert_equal(os_lseek(file, 5, __WASI_WHENCE_SET, &position),
                  __WASI_ESUCCESS);
    zassert_equal(os_preadv(file, &iov, 1, 1, &size), __WASI_ESUCCESS);
    zassert_str_equal(buffer, "12");
    zassert_equal(os_readv(file, &iov, 1, &size), __WASI_ESUCCESS);
    zassert_str_equal(buffer, "56");

    /* Also if there is an error: this offset is too large for littlefs */
    zassert_not_equal(os_preadv(file, &iov, 1, UINT32_MAX, &size),
                      __WASI_ESUCCESS);
    zassert_equal(os_readv(file, &iov, 1, &size), __WASI_ESUCCESS);
    zassert_str_equal(buffer, "78");
    zassert_equal(os_close(file, false), __WASI_ESUCCESS);
}

static os_file_handle shared_file;
static char other_buffer[3];

static void
pread_in_other_thread(void)
{
    struct __wasi_iovec_t iov = { other_buffer, 2 };
    size_t size = 0;

    os_preadv(shared_file, &iov, 1, 6, &size);
}

ZTEST(wasi_file, test_pread_in_two_threads)
{
    char buffer[3] = "";
    struct __wasi_iovec_t iov = { buffer, 2 };
    size_t size = 0;

    shared_file = open_file("threads", __WASI_O_CREAT, 0);
    write_text(shared_file, "0123456789");

    /* The second one starts when the first one has moved the position */
    other_function = pread_in_other_thread;
    other_is_expected = true;
    zassert_equal(os_preadv(shared_file, &iov, 1, 1, &size), __WASI_ESUCCESS);
    zassert_false(other_is_expected);
    zassert_ok(k_thread_join(&other_thread, K_SECONDS(1)));

    zassert_str_equal(buffer, "12");
    zassert_str_equal(other_buffer, "67");
    zassert_equal(os_close(shared_file, false), __WASI_ESUCCESS);
}
