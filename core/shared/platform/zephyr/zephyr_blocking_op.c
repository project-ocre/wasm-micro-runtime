/*
 * Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

#include "platform_api_extension.h"
#include "platform_api_vmcore.h"

#include <unistd.h>

/*
 * Zephyr has no pthread_kill(), so there is no way to interrupt a thread which
 * is blocked in a system call. Instead, we never block in the system call: we
 * poll() until it is ready, together with an eventfd which is private to the
 * waiting thread. Writing to this eventfd wakes the thread up.
 */

#ifdef OS_ENABLE_WAKEUP_BLOCKING_OP

#include <zephyr/zvfs/eventfd.h>

struct poll_waiter {
    struct poll_waiter *next;
    korp_tid tid;
    int wakeup_fd; /* or -1 */
    bool woken;
};

/* How long to wait at a time if there is no eventfd, in milliseconds */
#define POLL_SLICE_MS 50

static bool g_blocking_op_inited = false;
static zmutex_t g_waiters_lock;
static struct poll_waiter *g_waiters = NULL;

/* See zephyr_wait_and_lock_fd(). Never held while waiting. */
static zmutex_t g_ready_lock;

int
os_blocking_op_init()
{
    if (!g_blocking_op_inited) {
        zmutex_init(&g_waiters_lock);
        zmutex_init(&g_ready_lock);
        g_blocking_op_inited = true;
    }
    return BHT_OK;
}

void
os_begin_blocking_op()
{
    /* The thread can only be woken up while it is in os_poll(). The caller of
     * os_wakeup_blocking_op() retries until the operation ends. */
}

void
os_end_blocking_op()
{
    /* Nothing to do, see os_begin_blocking_op() */
}

int
os_wakeup_blocking_op(korp_tid tid)
{
    int ret = BHT_ERROR;

    zmutex_lock(&g_waiters_lock, K_FOREVER);
    for (struct poll_waiter *w = g_waiters; w != NULL; w = w->next) {
        if (w->tid == tid) {
            w->woken = true;
            if (w->wakeup_fd < 0 || zvfs_eventfd_write(w->wakeup_fd, 1) == 0) {
                ret = BHT_OK;
            }
            break;
        }
    }
    zmutex_unlock(&g_waiters_lock);

    return ret;
}

static void
add_waiter(struct poll_waiter *waiter)
{
    zmutex_lock(&g_waiters_lock, K_FOREVER);
    waiter->next = g_waiters;
    g_waiters = waiter;
    zmutex_unlock(&g_waiters_lock);
}

static void
remove_waiter(struct poll_waiter *waiter)
{
    zmutex_lock(&g_waiters_lock, K_FOREVER);
    for (struct poll_waiter **p = &g_waiters; *p != NULL; p = &(*p)->next) {
        if (*p == waiter) {
            *p = waiter->next;
            break;
        }
    }
    zmutex_unlock(&g_waiters_lock);
}

/* Wait without an eventfd, checking often if we have to stop */
static int
poll_in_slices(os_poll_file_handle *fds, os_nfds_t nfds, int timeout)
{
    struct poll_waiter waiter = { .tid = os_self_thread(), .wakeup_fd = -1 };
    int64_t start = k_uptime_get();
    int64_t left;
    bool woken = false;
    int ret, saved_errno;

    add_waiter(&waiter);

    do {
        left = timeout < 0 ? POLL_SLICE_MS : timeout - (k_uptime_get() - start);
        ret = zsock_poll(fds, nfds, (int)CLAMP(left, 0, POLL_SLICE_MS));
        saved_errno = errno;

        zmutex_lock(&g_waiters_lock, K_FOREVER);
        woken = waiter.woken;
        zmutex_unlock(&g_waiters_lock);
    } while (ret == 0 && !woken && (timeout < 0 || left > POLL_SLICE_MS));

    remove_waiter(&waiter);

    if (ret == 0 && woken) {
        errno = EINTR;
        return -1;
    }

    errno = saved_errno;
    return ret;
}

int
os_poll(os_poll_file_handle *fds, os_nfds_t nfds, int timeout)
{
    struct zsock_pollfd pfds[CONFIG_ZVFS_POLL_MAX];
    struct poll_waiter waiter = { 0 };
    int ret, saved_errno;

    /* No need for the eventfd if we don't have to wait */
    ret = zsock_poll(fds, nfds, 0);
    if (ret != 0 || timeout == 0) {
        return ret;
    }

    if (nfds >= CONFIG_ZVFS_POLL_MAX) {
        /* There is no entry left for the eventfd */
        return poll_in_slices(fds, nfds, timeout);
    }

    waiter.tid = os_self_thread();
    waiter.wakeup_fd = zvfs_eventfd(0, ZVFS_EFD_NONBLOCK);
    if (waiter.wakeup_fd < 0) {
        return -1;
    }

    memcpy(pfds, fds, nfds * sizeof(*fds));
    pfds[nfds] =
        (struct zsock_pollfd){ .fd = waiter.wakeup_fd, .events = POLLIN };

    add_waiter(&waiter);
    ret = zsock_poll(pfds, nfds + 1, timeout);
    saved_errno = errno;
    remove_waiter(&waiter);
    close(waiter.wakeup_fd);

    if (ret > 0 && pfds[nfds].revents != 0) {
        errno = EINTR;
        return -1;
    }

    if (ret < 0 && saved_errno == EINVAL) {
        /* Some offloaded sockets can't be polled together with the eventfd.
         * This wait can't be interrupted. */
        return zsock_poll(fds, nfds, timeout);
    }

    memcpy(fds, pfds, nfds * sizeof(*fds));
    errno = saved_errno;
    return ret;
}

int
zephyr_wait_fd(int fd, short events, int timeout)
{
    struct zsock_pollfd pfd = { .fd = fd, .events = events };
    int ret;

    /* Let the operation itself fail if it would block */
    ret = zsock_fcntl(fd, ZVFS_F_GETFL, 0);
    if (ret >= 0 && (ret & ZVFS_O_NONBLOCK) != 0) {
        return 0;
    }

    /* Not everything can be polled. For example, the standard input and output
     * of Zephyr, but these never block. */
    if (zsock_poll(&pfd, 1, 0) < 0) {
        return 0;
    }

    ret = os_poll(&pfd, 1, timeout);
    if (ret == 0) {
        errno = EAGAIN;
        return -1;
    }

    return ret < 0 ? -1 : 1;
}

int
zephyr_wait_and_lock_fd(int fd, short events, bool *locked)
{
    struct zsock_pollfd pfd = { .fd = fd, .events = events };
    int ret;

    *locked = false;

    while ((ret = zephyr_wait_fd(fd, events, -1)) > 0) {
        zmutex_lock(&g_ready_lock, K_FOREVER);
        if (zsock_poll(&pfd, 1, 0) != 0) {
            *locked = true;
            return 0;
        }
        /* Another thread was faster, wait again */
        zmutex_unlock(&g_ready_lock);
    }

    return ret;
}

void
zephyr_unlock_fd(bool locked)
{
    if (locked) {
        zmutex_unlock(&g_ready_lock);
    }
}

#else /* else of OS_ENABLE_WAKEUP_BLOCKING_OP */

int
os_poll(os_poll_file_handle *fds, os_nfds_t nfds, int timeout)
{
    return zsock_poll(fds, nfds, timeout);
}

int
zephyr_wait_fd(int fd, short events, int timeout)
{
    /* The operation itself will block */
    return 0;
}

int
zephyr_wait_and_lock_fd(int fd, short events, bool *locked)
{
    *locked = false;
    return 0;
}

void
zephyr_unlock_fd(bool locked)
{
    /* Never locked */
}

#endif /* end of OS_ENABLE_WAKEUP_BLOCKING_OP */
