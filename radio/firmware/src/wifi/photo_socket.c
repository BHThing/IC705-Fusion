/* SSTV.BIN only. Use the kit's otherwise empty network-service slot.
 * No general-purpose console, web or TCI listener. The callbacks run on
 * Wi-Fi's own task. A listener exists only during an armed photo request. */
#include "FreeRTOS.h"
#include "task.h"
#include "netcon.h"
#include "wifi.h"
#include "../app/st4001.h"
#include "../apps/kit/kit_photo.h"
#include <ti/drivers/net/wifi/simplelink.h>

static int listener = -1, peer = -1;

static int nonblocking(int fd)
{
    SlSockNonblocking_t nb = { .NonBlockingEnabled = 1 };
    return sl_SetSockOpt(fd, SL_SOL_SOCKET, SL_SO_NONBLOCKING, &nb, sizeof nb);
}

int photo_socket_on(void)
{
    int on;
    uint32_t ip = wifi_address(&on);
    return ip ? 1 : on ? -1 : 0;
}

int photo_socket_open(void)
{
    SlSockAddrIn_t local = {0};

    listener = sl_Socket(SL_AF_INET, SL_SOCK_STREAM, SL_IPPROTO_TCP);
    if (listener < 0)
        return -1;
    local.sin_family = SL_AF_INET;
    local.sin_port = __builtin_bswap16(ST4001_PORT);
    local.sin_addr.s_addr = SL_INADDR_ANY;
    if (sl_Bind(listener, (SlSockAddr_t *)&local, sizeof local) < 0 ||
        sl_Listen(listener, 1) < 0 || nonblocking(listener) < 0)
        return -1;
    return 0;
}

int photo_socket_accept(uint32_t *addr)
{
    SlSockAddrIn_t remote;
    SlSocklen_t len = sizeof remote;

    peer = sl_Accept(listener, (SlSockAddr_t *)&remote, &len);
    if (peer == SL_ERROR_BSD_EAGAIN)
        return 0;
    if (peer < 0 || nonblocking(peer) < 0)
        return -1;
    *addr = __builtin_bswap32(remote.sin_addr.s_addr);
    sl_Close(listener);
    listener = -1;
    return 1;
}

static int progress(int n)
{
    return n == SL_ERROR_BSD_EAGAIN ? 0 : n > 0 ? n : -1;
}

int photo_socket_read(uint8_t *p, int n)
{
    return progress(sl_Recv(peer, p, (_i16)n, 0));
}

int photo_socket_write(const uint8_t *p, int n)
{
    return progress(sl_Send(peer, p, (_i16)n, 0));
}

void photo_socket_close(int stopped)
{
    if (!stopped) {
        if (peer >= 0)
            sl_Close(peer);
        if (listener >= 0)
            sl_Close(listener);
    }
    listener = peer = -1;
}

/* Strong definitions in place of kit_wifi.c's weak no-ops, linked in
 * SSTV.BIN alone. The console itself remains absent. */
int netcon_poll(int have_ip)
{
    uint32_t ms = (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
    return kit_photo_poll(ms, have_ip ? wifi_address(0) : 0);
}

void netcon_stop(void) { kit_photo_lost(0); }
void netcon_lost(void) { kit_photo_lost(1); }
