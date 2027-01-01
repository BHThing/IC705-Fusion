/* A short-lived SNTP client on the normal Wi-Fi task. No listener, join,
 * other-task socket calls or RF control. Only the matching server's reply
 * can set the station clock. The GPS/FT8/JS8 timing paths are unchanged. */
#include "FreeRTOS.h"
#include "task.h"
#include "lib.h"
#include "gps.h"
#include "timeset.h"
#include "p2_clock.h"
#include "qso_ntp.h"
#include "shackbox_sntp.h"
#include <ti/drivers/net/wifi/simplelink.h>

static int fd=-1, sent, bad;
static uint32_t peer, opened;
static struct p2_query job;
static struct qso_ntp_state packet;
static uint8_t rx[128], tx[SBX_SNTP_PACKET_LEN];

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount()*portTICK_PERIOD_MS;
}
static void release(void)
{
    if (fd>=0) sl_Close(fd);
    fd=-1;
    sent=bad=0;
}
static void fail(int status)
{
    p2_clock_finish(&job,now_ms(),status,0,0,0);
    release();
}

static int open_peer(void)
{
    uint32_t ip;
    if (!p2_clock_host(job.host,&ip)) return CT_DNS;
    if (!ip) {
        _u32 addr=0;
        if (sl_NetAppDnsGetHostByName((_i8 *)job.host,(_u16)strlen(job.host),&addr,SL_AF_INET)<0)
            return CT_DNS;
        ip=addr;
    }
    if (!(ip>>24) || (ip>>24)==127u || ip>=0xe0000000u) return CT_DNS;
    if (!p2_clock_current(&job)) return CT_OFF;
    peer=sl_Htonl(ip);
    fd=sl_Socket(SL_AF_INET,SL_SOCK_DGRAM,SL_IPPROTO_UDP);
    if (fd<0) return CT_SOCKET;
    SlSockAddrIn_t local={0};
    SlSockNonblocking_t nb={.NonBlockingEnabled=1};
    local.sin_family=SL_AF_INET;
    local.sin_addr.s_addr=SL_INADDR_ANY;
    if (sl_Bind(fd,(SlSockAddr_t *)&local,sizeof local)<0 ||
        sl_SetSockOpt(fd,SL_SOL_SOCKET,SL_SO_NONBLOCKING,&nb,sizeof nb)<0)
        return CT_SOCKET;
    opened=now_ms();                   /* DNS is not part of network delay */
    return CT_OK;
}

static void transmit(uint32_t now)
{
    SlSockAddrIn_t addr={0};
    addr.sin_family=SL_AF_INET;
    addr.sin_addr.s_addr=peer;
    addr.sin_port=sl_Htons(123);
    uint32_t utc=utc_clock_unix();
    if (!utc) utc=P2_MIN_DATE+now/1000;
    /* Nonzero request timestamp even on a clockless cold start. A reply
     * has to echo all 64 bits. Only elapsed monotonic time is used for
     * flight-time correction, not the old (possibly wrong) wall clock. */
    uint32_t fraction=(uint32_t)(((uint64_t)(now%1000)<<32)/1000);
    packet.sent_tx=sbx_sntp_from_unix(utc,fraction|(now&0x3ffu)|1u);
    if (sbx_sntp_request(tx,sizeof tx,packet.sent_tx)!=(int)sizeof tx) {
        fail(CT_BAD);
        return;
    }
    if (!p2_clock_current(&job)) { release(); return; }
    int r=sl_SendTo(fd,tx,sizeof tx,0,(SlSockAddr_t *)&addr,sizeof addr);
    if (r==SL_ERROR_BSD_EAGAIN || r==SL_ERROR_BSD_ENOBUFS) return;
    if (r!=(int)sizeof tx) { fail(CT_SOCKET); return; }
    sent=1;
    packet.sent_ms=now;
}

static void receive(void)
{
    SlSockAddrIn_t from={0};
    SlSocklen_t len=sizeof from;
    int n=sl_RecvFrom(fd,rx,sizeof rx,0,(SlSockAddr_t *)&from,&len);
    if (n==SL_ERROR_BSD_EAGAIN) return;
    if (n<0) { fail(CT_SOCKET); return; }
    if (len!=(SlSocklen_t)sizeof from || from.sin_family!=SL_AF_INET ||
        from.sin_addr.s_addr!=peer ||
        from.sin_port!=sl_Htons(123)) return;
    uint32_t now=now_ms(), rtt=now-packet.sent_ms;
    if (rtt>P2_CLOCK_DEADLINE) { fail(CT_TIMEOUT); return; }
    struct sbx_sntp_reply reply;
    if (n!=SBX_SNTP_PACKET_LEN || sbx_sntp_parse(rx,(uint32_t)n,&reply) ||
        reply.mode!=SBX_SNTP_MODE_SERVER || (reply.version!=3 && reply.version!=4) ||
        reply.originate!=packet.sent_tx) { bad=1; return; }
    if (!reply.stratum) {
        int kod=sbx_sntp_kiss(&reply,0);
        fail(kod==SBX_SNTP_KISS_DENY || kod==SBX_SNTP_KISS_RSTR?CT_DENY:CT_LIMIT);
        return;
    }
    uint32_t gps_s=p2_clock_gps()?timeset_unix(&gps,now):0;
    if (qso_ntp_reply(&packet,rx,(uint32_t)n,now,gps_s) ||
        !reply.receive || !reply.transmit || reply.stratum>15) {
        bad=1;
        return;
    }
    /* Duration on the server is a difference of 32.32 timestamps. Check
     * it before the multiply, and allow for millisecond tick rounding. */
    uint64_t dt=reply.transmit-reply.receive;
    if ((dt>>32)>3u) { bad=1; return; }
    uint32_t work=(uint32_t)((dt*1000u)>>32);
    if (work>rtt+2u) { bad=1; return; }
    uint32_t flight=work<rtt?(rtt-work)/2u:0;
    uint32_t phase=(uint32_t)(((uint64_t)(uint32_t)reply.transmit*1000u)>>32)+flight;
    uint32_t sample=packet.unix_s+phase/1000;
    /* Do not report a successful network correction while a live GPS
     * sample would immediately cause the same sample to be rejected. */
    if (gps_s && (gps_s>sample?gps_s-sample:sample-gps_s)>3u) {
        bad=1;
        return;
    }
    p2_clock_finish(&job,now,CT_OK,sample,phase%1000,rtt);
    release();
}

void p2_time_wifi(int connected,uint32_t now)
{
    if (connected<=0) {
        if (connected<0) fd=-1;         /* sl_Stop already disposed of it */
        release();
        p2_clock_begin(0,now,&job);
        return;
    }
    if (fd>=0 && !p2_clock_current(&job)) release();
    if (fd<0) {
        if (!p2_clock_begin(1,now,&job)) return;
        int r=open_peer();
        if (r!=CT_OK) { fail(r); return; }
        now=opened;
    }
    if (now-(sent?packet.sent_ms:opened)>=P2_CLOCK_DEADLINE) {
        fail(bad?CT_BAD:CT_TIMEOUT);
        return;
    }
    if (!sent) transmit(now);
    else receive();
}
