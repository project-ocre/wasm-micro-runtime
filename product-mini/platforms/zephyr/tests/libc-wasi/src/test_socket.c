/*
 * Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

/* The functions that WASI uses for sockets */

#include <zephyr/net/socket.h>
#include <zephyr/ztest.h>

#include "wasm_export.h"
#include "platform_api_extension.h"

static void
check_type(bh_socket_t socket, __wasi_filetype_t type)
{
    struct __wasi_filestat_t stat;

    zassert_equal(os_fstat(socket, &stat), __WASI_ESUCCESS);
    zassert_equal(stat.st_filetype, type);
}

ZTEST(wasi_socket, test_type)
{
    struct sockaddr_in address = { .sin_family = AF_INET,
                                   .sin_addr = INADDR_LOOPBACK_INIT };
    socklen_t length = sizeof(address);
    os_file_handle udp, server, client, accepted;

    zassert_equal(os_socket_create(&udp, true, false), BHT_OK);
    check_type(udp, __WASI_FILETYPE_SOCKET_DGRAM);
    os_close(udp, false);

    zassert_equal(os_socket_create(&server, true, true), BHT_OK);
    check_type(server, __WASI_FILETYPE_SOCKET_STREAM);

    zassert_ok(zsock_bind(server->fd, (struct sockaddr *)&address, length));
    zassert_ok(zsock_listen(server->fd, 1));
    zassert_ok(
        zsock_getsockname(server->fd, (struct sockaddr *)&address, &length));
    zassert_equal(os_socket_create(&client, true, true), BHT_OK);
    zassert_ok(zsock_connect(client->fd, (struct sockaddr *)&address, length));
    zassert_equal(os_socket_accept(server, &accepted, NULL, NULL), BHT_OK);
    check_type(accepted, __WASI_FILETYPE_SOCKET_STREAM);

    os_close(accepted, false);
    os_close(client, false);
    os_close(server, false);
}

ZTEST_SUITE(wasi_socket, NULL, NULL, NULL, NULL, NULL);
