/* APRS-IS filtered connection. Plain TCP per APRS-IS. No listener and no
 * sharing of the one-shot SNTP/HTTP or Winlink stream handles. */
#include "lib.h"
#include <ti/drivers/net/wifi/simplelink.h>
static int gate_fd=-1;
static SlSockAddrIn_t peer;
void ig_socket_end(int lost)
{
    if (gate_fd>=0 && !lost) sl_Close(gate_fd);
    gate_fd=-1;
}
int ig_socket_start(const char *host)
{
    _u32 addr=0;
    ig_socket_end(0);
    if (sl_NetAppDnsGetHostByName((_i8 *)host,(_u16)strlen(host),&addr,SL_AF_INET)<0 ||
        !(addr>>24) || (addr>>24)==127u || addr>=0xe0000000u) return -1;
    gate_fd=sl_Socket(SL_AF_INET,SL_SOCK_STREAM,SL_IPPROTO_TCP);
    if (gate_fd<0) return -1;
    SlSockNonblocking_t nb={.NonBlockingEnabled=1};
    if (sl_SetSockOpt(gate_fd,SL_SOL_SOCKET,SL_SO_NONBLOCKING,&nb,sizeof nb)<0) {
        ig_socket_end(0);return -1;
    }
    peer.sin_family=SL_AF_INET;peer.sin_addr.s_addr=sl_Htonl(addr);peer.sin_port=sl_Htons(14580);
    return 0;
}
int ig_socket_link(void)
{
    if (gate_fd<0) return -1;
    int r=sl_Connect(gate_fd,(SlSockAddr_t *)&peer,sizeof peer);
    return r==SL_ERROR_BSD_EALREADY ? 0 : r<0 ? -1 : 1;
}
int ig_socket_read(uint8_t *dst,int n)
{
    if (gate_fd<0) return -1;
    int r=sl_Recv(gate_fd,dst,(_i16)n,0);
    return r==SL_ERROR_BSD_EAGAIN ? 0 : r<=0 ? -1 : r;
}
int ig_socket_send(const uint8_t *data,int n)
{
    if (gate_fd<0) return -1;
    int r=sl_Send(gate_fd,data,(_i16)n,0);
    return r==SL_ERROR_BSD_EAGAIN || r==SL_ERROR_BSD_ENOBUFS ? 0 : r<=0 ? -1 : r;
}
