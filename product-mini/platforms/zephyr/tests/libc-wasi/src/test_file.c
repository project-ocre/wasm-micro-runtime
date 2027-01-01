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
#include "wasmtime_ssp.h"
#include "posix.h"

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

/* As on FAT, a position behind the end is an error */
static bool is_like_fat;

int
__wrap_fs_seek(struct fs_file_t *file, off_t offset, int whence)
{
    off_t before = fs_tell(file);
    int rc = __real_fs_seek(file, offset, whence);

    if (is_like_fat && rc == 0) {
        off_t position = fs_tell(file);

        zassert_ok(__real_fs_seek(file, 0, FS_SEEK_END));
        if (position > fs_tell(file)) {
            position = before;
            rc = -EINVAL;
        }
        zassert_ok(__real_fs_seek(file, position, FS_SEEK_SET));
    }

    run_other_thread();
    return rc;
}

int
__real_fs_stat(const char *path, struct fs_dirent *entry);

int
__wrap_fs_stat(const char *path, struct fs_dirent *entry)
{
    int rc = __real_fs_stat(path, entry);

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

static void
remove_files(void)
{
    struct fs_dir_t dir;
    struct fs_dirent entry;
    char path[sizeof(ROOT) + MAX_FILE_NAME + 1];

    fs_dir_t_init(&dir);
    zassert_ok(fs_opendir(&dir, ROOT));
    while (fs_readdir(&dir, &entry) == 0 && entry.name[0]) {
        snprintf(path, sizeof(path), ROOT "/%s", entry.name);
        zassert_ok(fs_unlink(path));
        fs_closedir(&dir);
        fs_dir_t_init(&dir);
        zassert_ok(fs_opendir(&dir, ROOT));
    }
    fs_closedir(&dir);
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

    /* Also if there is an error, or nothing to read */
    zassert_not_equal(os_preadv(file, &iov, 1, UINT64_MAX, &size),
                      __WASI_ESUCCESS);
    zassert_equal(os_preadv(file, &iov, 1, UINT32_MAX, &size), __WASI_ESUCCESS);
    zassert_equal(size, 0);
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

#define ROOT_FD 3

/* Lists the root directory as the C library of a module does it: with a buffer
   for a few names, and the cookie of the last complete entry for the next
   call. Returns the number of files, after it has checked their names. */
static int
list_root(struct fd_table *table)
{
    __wasi_dircookie_t cookie = __WASI_DIRCOOKIE_START;
    int count = 0;

    while (true) {
        __wasi_dirent_t entry;
        char buffer[100];
        size_t used = 0, offset = 0;

        zassert_equal(wasmtime_ssp_fd_readdir(NULL, table, ROOT_FD, buffer,
                                              sizeof(buffer), cookie, &used),
                      __WASI_ESUCCESS);

        while (offset + sizeof(entry) <= used) {
            char expected[16];

            memcpy(&entry, buffer + offset, sizeof(entry));
            offset += sizeof(entry);
            if (offset + entry.d_namlen > used) {
                break;
            }
            snprintf(expected, sizeof(expected), "file%02d", count++);
            zassert_equal(entry.d_namlen, strlen(expected));
            zassert_mem_equal(buffer + offset, expected, entry.d_namlen);
            offset += entry.d_namlen;
            cookie = entry.d_next;
        }

        if (used < sizeof(buffer)) {
            return count;
        }
    }
}

ZTEST(wasi_file, test_list_a_directory_several_times)
{
    struct fd_table table;
    char name[16];

    remove_files();
    zassert_true(fd_table_init(&table));
    zassert_true(fd_table_insert_existing(&table, ROOT_FD, root, false));
    root = NULL;

    zassert_equal(list_root(&table), 0);

    zassert_equal(os_open_preopendir(ROOT, &root), __WASI_ESUCCESS);
    for (int i = 0; i < 10; i++) {
        snprintf(name, sizeof(name), "file%02d", i);
        zassert_equal(os_close(open_file(name, __WASI_O_CREAT, 0), false),
                      __WASI_ESUCCESS);
    }

    zassert_equal(list_root(&table), 10);
    zassert_equal(list_root(&table), 10);
    fd_table_destroy(&table);

    /* With one that was opened before the files were created */
    zassert_true(fd_table_init(&table));
    zassert_true(fd_table_insert_existing(&table, ROOT_FD, root, false));
    root = NULL;
    zassert_equal(list_root(&table), 10);
    fd_table_destroy(&table);
}

/* Each one has a descriptor in a table that is not large */
ZTEST(wasi_file, test_list_does_not_lose_descriptors)
{
    for (int i = 0; i < 2 * CONFIG_ZVFS_OPEN_MAX; i++) {
        struct fd_table table;
        os_file_handle handle;

        zassert_equal(os_open_preopendir(ROOT, &handle), __WASI_ESUCCESS);
        zassert_true(fd_table_init(&table));
        zassert_true(fd_table_insert_existing(&table, ROOT_FD, handle, false));
        list_root(&table);
        fd_table_destroy(&table);
    }
}

/* The name has to stay until the caller has copied it */
ZTEST(wasi_file, test_each_directory_has_its_own_names)
{
    static const char *const directories[] = { ROOT "/one", ROOT "/two" };
    static const char *const files[] = { ROOT "/one/first",
                                         ROOT "/two/second" };
    os_dir_stream streams[2];
    const char *names[2];

    remove_files();
    for (int i = 0; i < 2; i++) {
        struct fs_file_t file;
        os_file_handle handle;

        zassert_ok(fs_mkdir(directories[i]));
        fs_file_t_init(&file);
        zassert_ok(fs_open(&file, files[i], FS_O_CREATE | FS_O_WRITE));
        zassert_ok(fs_close(&file));
        zassert_equal(os_open_preopendir(directories[i], &handle),
                      __WASI_ESUCCESS);
        zassert_equal(os_fdopendir(handle, &streams[i]), __WASI_ESUCCESS);
    }

    for (int i = 0; i < 2; i++) {
        __wasi_dirent_t entry;

        zassert_equal(os_readdir(streams[i], &entry, &names[i]),
                      __WASI_ESUCCESS);
    }
    zassert_str_equal(names[0], "first");
    zassert_str_equal(names[1], "second");

    for (int i = 0; i < 2; i++) {
        zassert_equal(os_closedir(streams[i]), __WASI_ESUCCESS);
        zassert_ok(fs_unlink(files[i]));
        zassert_ok(fs_unlink(directories[i]));
    }
}

static int created;

static void
create_exclusively(void)
{
    os_file_handle file;
    __wasi_errno_t err =
        os_openat(root, "exclusive", __WASI_O_CREAT | __WASI_O_EXCL, 0, 0,
                  WASI_LIBC_ACCESS_MODE_READ_WRITE, &file);

    if (err == __WASI_ESUCCESS) {
        created++;
        os_close(file, false);
    }
    else {
        zassert_equal(err, __WASI_EEXIST);
    }
}

ZTEST(wasi_file, test_only_one_thread_creates_a_file)
{
    remove_files();
    created = 0;

    /* The second one starts when the first one knows that there is no file */
    other_function = create_exclusively;
    other_is_expected = true;
    create_exclusively();
    zassert_false(other_is_expected);
    zassert_ok(k_thread_join(&other_thread, K_SECONDS(1)));

    zassert_equal(created, 1);
}

static void
check_append(os_file_handle file, bool expected)
{
    __wasi_fdflags_t flags = 0;

    zassert_equal(os_file_get_fdflags(file, &flags), __WASI_ESUCCESS);
    zassert_equal(flags, expected ? __WASI_FDFLAG_APPEND : 0);
}

ZTEST(wasi_file, test_change_append)
{
    __wasi_filesize_t position = 0;
    os_file_handle file;

    remove_files();
    file = open_file("append", __WASI_O_CREAT, 0);
    check_append(file, false);
    write_text(file, "abc");

    zassert_equal(os_file_set_fdflags(file, __WASI_FDFLAG_APPEND),
                  __WASI_ESUCCESS);
    check_append(file, true);
    zassert_equal(os_lseek(file, 0, __WASI_WHENCE_SET, &position),
                  __WASI_ESUCCESS);
    write_text(file, "de");

    zassert_equal(os_file_set_fdflags(file, 0), __WASI_ESUCCESS);
    check_append(file, false);
    zassert_equal(os_lseek(file, 0, __WASI_WHENCE_SET, &position),
                  __WASI_ESUCCESS);
    write_text(file, "X");
    zassert_equal(os_close(file, false), __WASI_ESUCCESS);
    check_content("append", "Xbcde");

    /* Also if the file is opened with the flag */
    file = open_file("append", 0, __WASI_FDFLAG_APPEND);
    check_append(file, true);
    write_text(file, "f");
    zassert_equal(os_file_set_fdflags(file, 0), __WASI_ESUCCESS);
    zassert_equal(os_lseek(file, 1, __WASI_WHENCE_SET, &position),
                  __WASI_ESUCCESS);
    write_text(file, "Y");
    zassert_equal(os_close(file, false), __WASI_ESUCCESS);
    check_content("append", "XYcdef");
}

/* After this, the position is behind the end */
static void
shorten(os_file_handle file)
{
    __wasi_filesize_t position = 0;

    zassert_equal(os_ftruncate(file, 0), __WASI_ESUCCESS);
    zassert_equal(os_lseek(file, 0, __WASI_WHENCE_SET, &position),
                  __WASI_ESUCCESS);
    write_text(file, "0123456789");
    zassert_equal(os_ftruncate(file, 5), __WASI_ESUCCESS);
}

ZTEST(wasi_file, test_shorten_a_file)
{
    os_file_handle file;
    char buffer[8] = "";
    struct __wasi_iovec_t iov = { buffer, 2 };
    __wasi_filesize_t position = 0;
    size_t size = 0;

    file = open_file("short", __WASI_O_CREAT, 0);

    for (int i = 0; i < 2; i++) {
        is_like_fat = i == 0;

        /* Each of them is the first one that uses the position */
        shorten(file);
        zassert_equal(os_lseek(file, 1, __WASI_WHENCE_SET, &position),
                      __WASI_ESUCCESS);
        zassert_equal(position, 1);

        shorten(file);
        zassert_equal(os_lseek(file, -1, __WASI_WHENCE_END, &position),
                      __WASI_ESUCCESS);
        zassert_equal(position, 4);

        shorten(file);
        zassert_equal(os_lseek(file, -7, __WASI_WHENCE_CUR, &position),
                      __WASI_ESUCCESS);
        zassert_equal(position, 3);
        zassert_not_equal(os_lseek(file, -4, __WASI_WHENCE_CUR, &position),
                          __WASI_ESUCCESS);
        zassert_not_equal(
            os_lseek(file, INT64_MAX, __WASI_WHENCE_CUR, &position),
            __WASI_ESUCCESS);
        zassert_equal(os_readv(file, &iov, 1, &size), __WASI_ESUCCESS);
        zassert_str_equal(buffer, "34");

        shorten(file);
        size = 99;
        zassert_equal(os_readv(file, &iov, 1, &size), __WASI_ESUCCESS);
        zassert_equal(size, 0);

        write_text(file, "X");
        iov.buf_len = 7;
        zassert_equal(os_preadv(file, &iov, 1, 4, &size), __WASI_ESUCCESS);
        zassert_equal(size, 7);
        zassert_mem_equal(buffer, "4\0\0\0\0\0X", 7);
        iov.buf_len = 2;
        memset(buffer, 0, sizeof(buffer));
    }

    is_like_fat = false;
    zassert_equal(os_close(file, false), __WASI_ESUCCESS);
}

/* The caller passes a variable without a value */
ZTEST(wasi_file, test_flags_have_a_value)
{
    __wasi_fdflags_t flags = 0xffff;
    os_file_handle file;

    zassert_equal(os_file_get_fdflags(root, &flags), __WASI_ESUCCESS);
    zassert_equal(flags, 0);

    file = open_file("flags", __WASI_O_CREAT, 0);
    flags = 0xffff;
    zassert_equal(os_file_get_fdflags(file, &flags), __WASI_ESUCCESS);
    zassert_equal(flags, 0);
    zassert_equal(os_close(file, false), __WASI_ESUCCESS);

    file = open_file("flags", 0, __WASI_FDFLAG_APPEND);
    flags = 0xffff;
    zassert_equal(os_file_get_fdflags(file, &flags), __WASI_ESUCCESS);
    zassert_equal(flags, __WASI_FDFLAG_APPEND);
    zassert_equal(os_close(file, false), __WASI_ESUCCESS);
}
