/* Drive the production wifi/photo_socket.c and the SimpleLink API from
 * separate host processes. Only the module is replaced. Bind exclusively
 * to loopback even when a test selects the real service port. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <signal.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include "FreeRTOS.h"
#include "kit_photo.h"
#include "netcon.h"
#include "sstv_pic.h"
#include "sstv_jpeg.h"
#include "st4001.h"
#include <ti/drivers/net/wifi/simplelink.h>

static int server = -1, peer = -1, port;
static int nonblocking, closed, reads, writes, accepts;
TickType_t host_rtos_ticks;
static struct sstv_source source;
static uint32_t screen[(SSTV_BMP_BYTES+3)/4];
static uint8_t original[ST4001_MAX+1];

uint32_t wifi_address(int *on)
{
    if (on)
        *on = 1;
    return INADDR_LOOPBACK;
}

_i16 sl_Socket(_i16 domain, _i16 type, _i16 proto)
{
    if (domain != SL_AF_INET || type != SL_SOCK_STREAM || proto != SL_IPPROTO_TCP || server != -1)
        return -1;
    server = socket(AF_INET, SOCK_STREAM, 0);
    int reuse = 1;
    if (server < 0 || setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof reuse))
        return -1;
    return server;
}

_i16 sl_Bind(_i16 fd, const SlSockAddr_t *addr, _i16 len)
{
    const SlSockAddrIn_t *p = (const SlSockAddrIn_t *)addr;
    struct sockaddr_in local = {0};

    if (fd != server || len != sizeof *p || p->sin_family != SL_AF_INET ||
        p->sin_addr.s_addr != SL_INADDR_ANY || ntohs(p->sin_port) != 60000)
        return -1;
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    local.sin_port = htons(port);
    return bind(fd, (struct sockaddr *)&local, sizeof local);
}

_i16 sl_Listen(_i16 fd, _i16 backlog)
{
    struct sockaddr_in local;
    socklen_t len = sizeof local;
    if (fd != server || backlog != 1 || listen(fd, backlog) ||
        getsockname(fd, (struct sockaddr *)&local, &len))
        return -1;
    printf("%u\n", (unsigned)ntohs(local.sin_port));
    fflush(stdout);
    return 0;
}

_i16 sl_SetSockOpt(_i16 fd, _i16 level, _i16 opt, const void *value, SlSocklen_t len)
{
    const SlSockNonblocking_t *nb = value;
    if (level != SL_SOL_SOCKET || opt != SL_SO_NONBLOCKING || len != sizeof *nb ||
        !nb->NonBlockingEnabled || fcntl(fd, F_SETFL, O_NONBLOCK) < 0)
        return -1;
    nonblocking++;
    return 0;
}

_i16 sl_Accept(_i16 fd, SlSockAddr_t *addr, SlSocklen_t *len)
{
    SlSockAddrIn_t *p = (SlSockAddrIn_t *)addr;
    struct sockaddr_in remote;
    socklen_t n = sizeof remote;
    if (fd != server || *len < sizeof *p || nonblocking != 1)
        return -1;
    if (!accepts++)
        return SL_ERROR_BSD_EAGAIN;
    peer = accept(fd, (struct sockaddr *)&remote, &n);
    if (peer < 0)
        return errno == EAGAIN ? SL_ERROR_BSD_EAGAIN : -1;
    int fast = 1;
    if (ntohl(remote.sin_addr.s_addr) != INADDR_LOOPBACK ||
        setsockopt(peer, IPPROTO_TCP, TCP_NODELAY, &fast, sizeof fast))
        return -1;
    memset(p, 0, sizeof *p);
    p->sin_family = SL_AF_INET;
    p->sin_addr.s_addr = remote.sin_addr.s_addr;
    p->sin_port = remote.sin_port;
    *len = sizeof *p;
    return peer;
}

_i16 sl_Recv(_i16 fd, void *p, _i16 n, _i16 flags)
{
    if (fd != peer || nonblocking != 2 || flags || n <= 0 || n > 1024)
        return -1;
    if (reads++ % 17 == 0)
        return SL_ERROR_BSD_EAGAIN;
    int k = recv(peer, p, n > 97 ? 97 : n, 0);
    return k < 0 && errno == EAGAIN ? SL_ERROR_BSD_EAGAIN : k;
}

_i16 sl_Send(_i16 fd, const void *p, _i16 n, _i16 flags)
{
    if (fd != peer || nonblocking != 2 || flags || n <= 0 || n > 12)
        return -1;
    if (writes++ % 9 == 0)
        return SL_ERROR_BSD_EAGAIN;
    /* The independent SQ5T sender runs with a normal local write. Exercise
     * short writes on every one of the fragment-tolerant test senders. */
    int k = send(peer, p, port || n < 7 ? n : 7, 0);
    return k < 0 && errno == EAGAIN ? SL_ERROR_BSD_EAGAIN : k;
}

_i16 sl_Close(_i16 fd)
{
    if (fd < 0 || (fd != peer && fd != server))
        return -1;
    if (fd == server)
        server = -1;
    else
        peer = -1;
    closed++;
    return close(fd);
}

int main(int argc, char **argv)
{
    if (argc != 4)
        return 2;
    alarm(12);
    signal(SIGPIPE,SIG_IGN);
    FILE *in = fopen(argv[1],"rb");
    if (!in)
        return 2;
    uint32_t n = fread(original,1,sizeof original,in);
    fclose(in);
    int ok = atoi(argv[2]);
    port = atoi(argv[3]);
    if (n > ST4001_MAX || n < 4 || !kit_photo_start())
        return 2;
    for (unsigned ms = 0; ms < 15000; ms++) {
        struct photo_status s;
        host_rtos_ticks = ms;
        if (!netcon_poll(1))
            usleep(300);
        kit_photo_get(&s);
        if (s.state == PHOTO_ASK) {
            /* The operator responds locally in this test, after the first
             * acknowledgement. In the app this is a physical touch. */
            if (s.peer != INADDR_LOOPBACK || s.bytes || s.total != n)
                return 3;
            kit_photo_allow();
        }
        if (s.state == PHOTO_COMPLETE) {
            if (server != -1 || peer != -1 || closed != 2 || nonblocking != 2 || accepts < 2)
                return 10;
            uint32_t len = 0;
            const uint8_t *p = kit_photo_take(&len);
            if (!p || len != n || memcmp(p,original,n))
                return 4;
            int k = sstv_jpeg(p,len,(uint8_t *)screen,&source);
            if (k != !!ok)
                return 5;
            if (k && (source.w != (unsigned)ok || source.h * 4 != source.w * 3 ||
                      ((const uint8_t *)screen)[0] != 'B' ||
                      ((const uint8_t *)screen)[1] != 'M'))
                return 6;
            if (!k && source.w)
                return 7;
            if (k) {
                /* Fixed sample points in both planes. The driver compares
                 * them with an independent libjpeg decode of the input. */
                const uint16_t *native = sstv_source_row(&source, source.h / 2);
                const uint16_t *shown = sstv_row((uint8_t *)screen, 128);
                for (int i = 1; i < 16; i += 2)
                    printf("%04x %04x ", native[source.w * i / 16], shown[SSTV_W * i / 16]);
                puts("");
            }
            kit_photo_finish(k ? PHOTO_SAVED : PHOTO_JPEG,0);
            printf("%u bytes matched, %u x %u\n",n,(unsigned)source.w,(unsigned)source.h);
            return 0;
        }
        if (s.state >= PHOTO_OFF)
            return 8;
    }
    return 9;
}
