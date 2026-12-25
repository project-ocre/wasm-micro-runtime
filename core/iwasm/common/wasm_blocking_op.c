/*
 * Copyright (C) 2023 Midokura Japan KK.  All rights reserved.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

#include "wasm_runtime_common.h"

#include "bh_platform.h"
#include "bh_common.h"
#include "bh_assert.h"

#if WASM_ENABLE_THREAD_MGR != 0

#include "../libraries/thread-mgr/thread_manager.h"

#define LOCK(env) WASM_SUSPEND_FLAGS_LOCK((env)->wait_lock)
#define UNLOCK(env) WASM_SUSPEND_FLAGS_UNLOCK((env)->wait_lock)

#define ISSET(env, bit)                                                       \
    ((WASM_SUSPEND_FLAGS_GET((env)->suspend_flags) & WASM_SUSPEND_FLAG_##bit) \
     != 0)
#define SET(env, bit) \
    WASM_SUSPEND_FLAGS_FETCH_OR((env)->suspend_flags, WASM_SUSPEND_FLAG_##bit)
#define CLR(env, bit) \
    WASM_SUSPEND_FLAGS_FETCH_AND((env)->suspend_flags, ~WASM_SUSPEND_FLAG_##bit)

#endif /* WASM_ENABLE_THREAD_MGR */

#if WASM_ENABLE_THREAD_MGR != 0 && defined(OS_ENABLE_WAKEUP_BLOCKING_OP)

bool
wasm_runtime_begin_blocking_op(wasm_exec_env_t env)
{
    wasm_cluster_wait_while_suspended(env);

    LOCK(env);
    bh_assert(!ISSET(env, BLOCKING));
    SET(env, BLOCKING);
    if (ISSET(env, TERMINATE)) {
        CLR(env, BLOCKING);
        UNLOCK(env);
        return false;
    }
    UNLOCK(env);
    os_begin_blocking_op();
    return true;
}

void
wasm_runtime_end_blocking_op(wasm_exec_env_t env)
{
    int saved_errno = errno;
    LOCK(env);
    bh_assert(ISSET(env, BLOCKING));
    CLR(env, BLOCKING);
    UNLOCK(env);
    os_end_blocking_op();
    /* If it was suspended during the operation, wasm must not notice that this
       has ended */
    wasm_cluster_wait_while_suspended(env);
    errno = saved_errno;
}

void
wasm_runtime_interrupt_blocking_op(wasm_exec_env_t env)
{
    /*
     * ISSET(BLOCKING) here means that the target thread
     * is in somewhere between wasm_begin_blocking_op and
     * wasm_end_blocking_op.
     * keep waking it up until it reaches wasm_end_blocking_op,
     * which clears the BLOCKING bit.
     *
     * this dumb loop is necessary because posix doesn't provide
     * a way to unmask signal and block atomically.
     */

    LOCK(env);
    SET(env, TERMINATE);
    while (ISSET(env, BLOCKING)) {
        UNLOCK(env);
        os_wakeup_blocking_op(env->handle);

        /* relax a bit */
        os_usleep(50 * 1000);
        LOCK(env);
    }
    UNLOCK(env);
}

void
wasm_runtime_abandon_blocking_op(wasm_exec_env_t env)
{
    LOCK(env);
    if (ISSET(env, BLOCKING)) {
        CLR(env, BLOCKING);
        os_end_blocking_op();
    }
    UNLOCK(env);
}

#else /* WASM_ENABLE_THREAD_MGR && OS_ENABLE_WAKEUP_BLOCKING_OP */

bool
wasm_runtime_begin_blocking_op(wasm_exec_env_t env)
{
    return true;
}

void
wasm_runtime_end_blocking_op(wasm_exec_env_t env)
{
}

void
wasm_runtime_abandon_blocking_op(wasm_exec_env_t env)
{
}

#endif /* WASM_ENABLE_THREAD_MGR && OS_ENABLE_WAKEUP_BLOCKING_OP */

#if WASM_ENABLE_THREAD_MGR != 0

/* How often to try to wake up a thread, every 50 ms. Some operations cannot be
   interrupted, and then the function runs when they end. */
#define INTERRUPT_TRIES 20

bool
wasm_runtime_interrupt(wasm_exec_env_t env,
                       wasm_runtime_interrupt_callback_t callback,
                       void *user_data)
{
    LOCK(env);
    if (ISSET(env, INTERRUPT)) {
        UNLOCK(env);
        return false;
    }
    env->interrupt_callback = callback;
    env->interrupt_user_data = user_data;
    SET(env, INTERRUPT);

#ifdef OS_ENABLE_WAKEUP_BLOCKING_OP
    /* See wasm_runtime_interrupt_blocking_op() for the reason of this loop */
    for (int i = 0;
         i < INTERRUPT_TRIES && ISSET(env, INTERRUPT) && ISSET(env, BLOCKING);
         i++) {
        UNLOCK(env);
        os_wakeup_blocking_op(env->handle);
        os_usleep(50 * 1000);
        LOCK(env);
    }
#endif
    UNLOCK(env);

    return true;
}

void
wasm_runtime_handle_interrupt(wasm_exec_env_t env)
{
    wasm_runtime_interrupt_callback_t callback;
    void *user_data;

    /* This is at the end of the calls that wait, or that a program repeats */
    wasm_cluster_wait_while_suspended(env);

    LOCK(env);
    if (!ISSET(env, INTERRUPT) || ISSET(env, TERMINATE)) {
        UNLOCK(env);
        return;
    }
    callback = env->interrupt_callback;
    user_data = env->interrupt_user_data;
    CLR(env, INTERRUPT);
    UNLOCK(env);

    /* If the instance already ends because of an exception, don't execute more
       of it */
    if (!wasm_runtime_get_exception(env->module_inst)) {
        callback(env, user_data);
    }
}

bool
wasm_runtime_is_interrupted(wasm_exec_env_t env)
{
    bool interrupted;

    LOCK(env);
    interrupted = ISSET(env, INTERRUPT);
    UNLOCK(env);

    return interrupted;
}

#else /* WASM_ENABLE_THREAD_MGR */

bool
wasm_runtime_interrupt(wasm_exec_env_t env,
                       wasm_runtime_interrupt_callback_t callback,
                       void *user_data)
{
    return false;
}

void
wasm_runtime_handle_interrupt(wasm_exec_env_t env)
{
}

bool
wasm_runtime_is_interrupted(wasm_exec_env_t env)
{
    return false;
}

#endif /* WASM_ENABLE_THREAD_MGR */
