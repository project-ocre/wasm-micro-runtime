/*
 * Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

/* The functions that WASI uses for sockets */

#include <string.h>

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

static struct ip_mreqn multicast;
static int multicast_option;

int
__real_z_impl_zsock_setsockopt(int sock, int level, int optname,
                               const void *optval, socklen_t optlen);

int
__wrap_z_impl_zsock_setsockopt(int sock, int level, int optname,
                               const void *optval, socklen_t optlen)
{
    if (level == IPPROTO_IP
        && (optname == IP_ADD_MEMBERSHIP || optname == IP_DROP_MEMBERSHIP)) {
        zassert_equal(optlen, sizeof(multicast));
        memcpy(&multicast, optval, sizeof(multicast));
        multicast_option = optname;
        return 0;
    }

    return __real_z_impl_zsock_setsockopt(sock, level, optname, optval, optlen);
}

/* So that a variable without a value is not 0 by chance */
static __noinline void
fill_stack(void)
{
    volatile uint8_t data[1024];

    for (size_t i = 0; i < sizeof(data); i++) {
        data[i] = 0xa5;
    }
}

ZTEST(wasi_socket, test_multicast_uses_the_address_of_the_interface)
{
    bh_ip_addr_buffer_t group = { .ipv4 = 0x010000e0 };
    const uint32_t interface = 0x0100007f;
    os_file_handle udp;

    zassert_equal(os_socket_create(&udp, true, false), BHT_OK);

    fill_stack();
    zassert_equal(
        os_socket_set_ip_add_membership(udp, &group, interface, false), BHT_OK);
    zassert_equal(multicast_option, IP_ADD_MEMBERSHIP);
    zassert_equal(multicast.imr_multiaddr.s_addr, group.ipv4);
    zassert_equal(multicast.imr_address.s_addr, interface);
    zassert_equal(multicast.imr_ifindex, 0);

    fill_stack();
    zassert_equal(
        os_socket_set_ip_drop_membership(udp, &group, interface, false),
        BHT_OK);
    zassert_equal(multicast_option, IP_DROP_MEMBERSHIP);
    zassert_equal(multicast.imr_multiaddr.s_addr, group.ipv4);
    zassert_equal(multicast.imr_address.s_addr, interface);
    zassert_equal(multicast.imr_ifindex, 0);

    os_close(udp, false);
}

ZTEST_SUITE(wasi_socket, NULL, NULL, NULL, NULL, NULL);
