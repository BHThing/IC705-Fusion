/* The shipping SNTP client and Rust codec. TI API calls below model DNS,
 * socket state, network responses and time. No Wi-Fi or public service. */
#include "FreeRTOS.h"
#include "host.h"
#include "lib.h"
#include "p2_clock.h"
#include "shackbox_sntp.h"
#include "gps.h"
#include "qso_ntp.h"
#include "timeset.h"
#include <ti/drivers/net/wifi/simplelink.h>

struct gps_state gps;
static uint32_t live_gps,return_ip,server=1798632000u;
static int lookups,sends,opens,closes,reply,inject,hook;
static uint8_t last[48];
enum { GOOD,OTHER_IP,OTHER_PORT,OTHER_TYPE,SHORT,STALE,CLIENT,LI_BAD,DENIED,RATE,DELAY,STRATUM,NO_TX,ZERO_RX };
enum { DONE,NO_DNS,NO_SOCK,NO_BIND,NO_NONBLOCK,SEND_BUSY,SEND_SHORT,STOP_LOOKUP };
uint32_t timeset_unix(const struct gps_state *g,uint32_t now) { return live_gps; }
uint32_t utc_clock_unix(void) { return 0; }

_i16 sl_Socket(_i16 domain,_i16 type,_i16 protocol)
{
    CHECK_EQ(domain,SL_AF_INET); CHECK_EQ(type,SL_SOCK_DGRAM); CHECK_EQ(protocol,SL_IPPROTO_UDP);
    if (hook==NO_SOCK) return -1;
    CHECK_EQ(opens,closes); ++opens;
    return 7;
}
_i16 sl_Close(_i16 fd)
{
    CHECK_EQ(fd,7); ++closes; CHECK_EQ(opens,closes); return 0;
}
_i16 sl_Bind(_i16 fd,const SlSockAddr_t *a,_i16 n)
{
    const SlSockAddrIn_t *b=(const SlSockAddrIn_t *)a;
    CHECK_EQ(fd,7); CHECK_EQ(b->sin_port,0); CHECK_EQ(n,sizeof *b);
    return hook==NO_BIND?-1:0;
}
_i16 sl_SetSockOpt(_i16 fd,_i16 lev,_i16 opt,const void *v,SlSocklen_t n)
{
    CHECK_EQ(lev,SL_SOL_SOCKET); CHECK_EQ(opt,SL_SO_NONBLOCKING);
    CHECK_EQ(((const SlSockNonblocking_t *)v)->NonBlockingEnabled,1);
    return hook==NO_NONBLOCK?-1:0;
}
_i16 sl_NetAppDnsGetHostByName(_i8 *name,_u16 n,_u32 *ip,uint8_t f)
{
    CHECK_EQ(f,SL_AF_INET);
    CHECK_EQ(n,strlen((char *)name));
    ++lookups;
    *ip=0x0a000002;
    if (hook==STOP_LOOKUP) p2_clock_auto(0);
    return hook==NO_DNS?-1:0;
}
_i16 sl_SendTo(_i16 fd,const void *p,_i16 n,_i16 f,const SlSockAddr_t *to,SlSocklen_t tn)
{
    const SlSockAddrIn_t *a=(const SlSockAddrIn_t *)to;
    CHECK_EQ(fd,7); CHECK_EQ(n,48); CHECK_EQ(a->sin_port,123);
    CHECK_EQ(((const uint8_t *)p)[0]&7,3);
    if (hook==SEND_BUSY) return SL_ERROR_BSD_EAGAIN;
    if (hook==SEND_SHORT) return 8;
    ++sends;
    return_ip=a->sin_addr.s_addr;
    memcpy(last,p,48);
    uint8_t zero[8]={0};
    CHECK(memcmp(zero,last+40,8)!=0);
    return 48;
}
static void put(uint8_t *p,uint64_t ts)
{
    for (int i=0;i<8;i++) p[i]=(uint8_t)(ts>>(56-8*i));
}
_i16 sl_RecvFrom(_i16 fd,void *buf,_i16 n,_i16 f,SlSockAddr_t *from,SlSocklen_t *len)
{
    if (!reply) return SL_ERROR_BSD_EAGAIN;
    reply=0;
    SlSockAddrIn_t *a=(SlSockAddrIn_t *)from;
    a->sin_family=inject==OTHER_TYPE?0:SL_AF_INET;
    a->sin_addr.s_addr=return_ip+(inject==OTHER_IP);
    a->sin_port=123+(inject==OTHER_PORT);
    *len=sizeof *a;
    uint8_t *p=buf;
    CHECK(n>=48); memset(p,0,48);
    p[0]=0x24;
    if (inject==CLIENT) p[0]=0x23;
    if (inject==LI_BAD) p[0]|=192;
    p[1]=inject==STRATUM?16:2;
    if (inject==DENIED || inject==RATE) {
        p[1]=0; memcpy(p+12,inject==RATE?"RATE":"DENY",4);
    }
    memcpy(p+24,last+40,8);
    if (inject==STALE) p[30]^=1;
    uint64_t stamp=sbx_sntp_from_unix(server,0x80000000u);
    put(p+16,stamp);
    put(p+32,inject==ZERO_RX?0:stamp);
    put(p+40,inject==NO_TX?0:stamp+((uint64_t)(inject==DELAY)<<32));
    return inject==SHORT?44:48;
}

static struct p2_time_info state(void)
{
    struct p2_time_info i;
    p2_clock_info(&i,host_rtos_ticks);
    return i;
}
static void go(int online,uint32_t elapsed)
{
    host_rtos_ticks+=elapsed;
    p2_time_wifi(online,host_rtos_ticks);
}
static void setup(void)
{
    go(0,0);
    hook=inject=reply=0;
    live_gps=0;
    p2_clock_init(0);
    go(0,0);
    CHECK_EQ(opens,closes);
}
static void answer(int code)
{
    inject=code;
    reply=1;
    go(1,100);
}
static void addresses(void)
{
    uint32_t ip;
    const char *bad[]={"","a..b",".x","1.2.3.4:123","1.2.3.4.","127.0.0.1",
        "0.0.0.0","255.255.255.255","224.2.3.4","01.2.3.4","256.0.0.8",
        "a-","a-.b","a.-b","0xa8.0.0.1:12","1.2.3",":"," pool","@host","a/path","https://ntp"};
    for (unsigned i=0;i<sizeof bad/sizeof *bad;i++) CHECK(!p2_clock_host(bad[i],&ip));
    CHECK(p2_clock_host("time.lan",&ip)&&!ip);
    CHECK(p2_clock_host("10.2.3.4",&ip)&&ip==0x0a020304u);
    char h[66];
    memset(h,'a',65); h[2]='.';h[65]=0;
    CHECK(!p2_clock_host(h,0));
    h[64]=0; CHECK(p2_clock_host(h,0));
}
static void regular(void)
{
    setup();
    CHECK_EQ(p2_clock_request(host_rtos_ticks),CT_WAIT);
    CHECK(!lookups&&!sends); CHECK_STR(state().cfg.host,P2_HOST_DEFAULT);
    go(1,1);
    CHECK_EQ(state().state,CT_ASK);
    CHECK_EQ(lookups,1); CHECK_EQ(sends,1);
    answer(GOOD);
    CHECK_EQ(state().state,CT_OK);
    CHECK_EQ(state().rtt,100);
    CHECK_EQ(p2_clock_net(host_rtos_ticks),server);
    CHECK_EQ(qso_net_time(host_rtos_ticks),server);
    CHECK_EQ(p2_clock_net(host_rtos_ticks+449),server);
    CHECK_EQ(p2_clock_net(host_rtos_ticks+450),server+1);
    CHECK_EQ(p2_clock_request(host_rtos_ticks),CT_LIMIT);
    go(1,P2_CLOCK_HOUR-1); CHECK_EQ(sends,1);
    go(1,1); CHECK_EQ(sends,2);
    go(1,3000); CHECK_EQ(state().state,CT_TIMEOUT);
    CHECK_EQ(p2_clock_net(host_rtos_ticks),server+3603);
    go(1,59999); CHECK_EQ(sends,2);
    go(1,1); CHECK_EQ(sends,3);
    p2_clock_auto(0);
    answer(GOOD); CHECK_EQ(opens,closes);
    CHECK_EQ(state().state,CT_OFF);
    go(1,P2_CLOCK_HOUR); CHECK_EQ(sends,3);
    CHECK_EQ(p2_clock_request(host_rtos_ticks),CT_QUEUED);
    go(1,2); CHECK_EQ(sends,4); answer(GOOD);
    CHECK_EQ(state().state,CT_OK); CHECK(!state().cfg.automatic);
    go(0,3000);
    CHECK_EQ(p2_clock_net(host_rtos_ticks),server+3);
    CHECK_EQ(p2_clock_net(host_rtos_ticks+P2_CLOCK_FRESH),0);
    p2_clock_auto(1);
    go(1,1); CHECK_EQ(sends,4);
    go(1,16000); CHECK_EQ(sends,5);
    answer(GOOD); CHECK_EQ(state().state,CT_OK);
}
static void refusal(void)
{
    int corrupt[]={OTHER_IP,OTHER_PORT,OTHER_TYPE,SHORT,STALE,CLIENT,LI_BAD,DELAY,STRATUM,NO_TX,ZERO_RX};
    for (unsigned i=0;i<sizeof corrupt/sizeof *corrupt;i++) {
        setup(); go(1,1);
        answer(corrupt[i]);
        CHECK(!p2_clock_net(host_rtos_ticks));
        CHECK_EQ(state().state,CT_ASK);
        answer(GOOD);
        CHECK_EQ(p2_clock_net(host_rtos_ticks),server);
        CHECK_EQ(state().state,CT_OK);
    }
    setup(); go(1,1);
    live_gps=server-90000u;
    answer(GOOD); go(1,3000);
    CHECK_EQ(state().state,CT_BAD);
    CHECK(!p2_clock_net(host_rtos_ticks));
    setup(); go(1,1);
    live_gps=server+4; answer(GOOD); go(1,3000);
    CHECK_EQ(state().state,CT_BAD);
    CHECK(!p2_clock_net(host_rtos_ticks));
    setup(); go(1,1);
    live_gps=server-3; answer(GOOD);
    CHECK_EQ(state().state,CT_OK);
    setup(); go(1,1); answer(RATE);
    p2_clock_auto(0);
    go(1,P2_CLOCK_HOUR);
    CHECK_EQ(state().state,CT_OFF);
    CHECK_EQ(p2_clock_request(host_rtos_ticks),CT_QUEUED);
    go(1,1); answer(GOOD);
    CHECK_EQ(state().state,CT_OK);
    setup(); go(1,1); answer(RATE);
    int n=sends;
    go(1,61000); CHECK_EQ(sends,n);
    p2_clock_auto(0); p2_clock_auto(1);
    CHECK_EQ(p2_clock_request(host_rtos_ticks),CT_LIMIT);
    go(1,P2_CLOCK_HOUR); CHECK_EQ(sends,n+1);
    answer(DENIED);
    go(1,2*P2_CLOCK_HOUR);
    CHECK_EQ(p2_clock_request(host_rtos_ticks),CT_DENY);
    CHECK_EQ(sends,n+1);
    CHECK(p2_clock_set_host("192.168.1.1"));
    int dns=lookups;
    go(1,1); CHECK_EQ(lookups,dns); CHECK_EQ(sends,n+2);
    CHECK_EQ(return_ip,0xc0a80101u); answer(GOOD);
    CHECK_EQ(state().state,CT_OK);
    for (int i=NO_DNS;i<=STOP_LOOKUP;i++) {
        setup(); hook=i;
        go(1,1); go(1,3100);
        CHECK_EQ(state().state,i==NO_DNS?CT_DNS:i==STOP_LOOKUP?CT_OFF:i==SEND_BUSY?CT_TIMEOUT:CT_SOCKET);
        CHECK_EQ(opens,closes);
    }
}
static void sources(void)
{
    setup();
    host_rtos_ticks=0xffffffdfu;
    go(1,1); answer(GOOD);
    CHECK_EQ(state().rtt,100);
    struct utc_now u={0};
    p2_clock_select(host_rtos_ticks,server+900,&u);
    CHECK_EQ(u.src,UTC_NETWORK); CHECK_EQ(u.unix_s,server);
    struct p2_clock_prefs saved=state().cfg;
    p2_clock_init(&saved);
    u=(struct utc_now){0};
    p2_clock_select(100,0,&u); CHECK_EQ(u.src,UTC_NONE);
    p2_clock_select(200,server+899,&u); CHECK_EQ(u.src,UTC_NONE);
    p2_clock_select(300,server+933,&u);
    CHECK_EQ(u.src,UTC_CHIP); CHECK_EQ(u.unix_s,server+33);
    CHECK(!p2_clock_manual(3,0));
    CHECK(p2_clock_manual(33,server+100));
    p2_clock_select(29,0,&u); CHECK_EQ(u.unix_s,server+100);
    p2_clock_select(1300,server,&u);
    CHECK_EQ(u.src,UTC_MANUAL); CHECK_EQ(u.unix_s,server+101);
    CHECK(!state().cfg.automatic && !state().cfg.gps);
    CHECK(!p2_clock_net(2000));
    p2_clock_set_gps(1);
    u=(struct utc_now){UTC_GPS,server,0};
    p2_clock_select(3000,server+1,&u);
    CHECK_EQ(u.src,UTC_GPS); CHECK_EQ(u.unix_s,server);
    CHECK(!state().cfg.source);
    setup(); go(1,1); answer(GOOD);
    p2_clock_select(host_rtos_ticks+P2_CLOCK_FRESH,0,&u);
    /* A real GPS fix must stay ahead of a network response. */
    CHECK_EQ(u.src,UTC_GPS);
    CHECK(!p2_clock_net(host_rtos_ticks+P2_CLOCK_FRESH));
    setup(); go(1,1); answer(GOOD);
    u=(struct utc_now){UTC_GPS,server,0};
    p2_clock_select(host_rtos_ticks,server+900,&u);
    CHECK_EQ(u.src,UTC_GPS);
    CHECK_EQ(p2_clock_net(host_rtos_ticks+1000),server+1);
    u=(struct utc_now){UTC_HELD,server+1,1};
    p2_clock_select(host_rtos_ticks+1000,server+901,&u);
    CHECK_EQ(u.src,UTC_NETWORK);
    CHECK_EQ(u.unix_s,server+1);
    u=(struct utc_now){UTC_GPS,server+888,0};
    p2_clock_select(host_rtos_ticks+2000,server+902,&u);
    CHECK_EQ(u.src,UTC_GPS);
    CHECK(!p2_clock_net(host_rtos_ticks+2000));
    u=(struct utc_now){UTC_HELD,server+889,1};
    p2_clock_select(host_rtos_ticks+3000,server+903,&u);
    CHECK_EQ(u.src,UTC_HELD);
    setup(); go(1,1); answer(GOOD);
    u=(struct utc_now){UTC_NONE,0,0};
    p2_clock_select(host_rtos_ticks+P2_CLOCK_FRESH,0,&u);
    CHECK_EQ(u.src,UTC_NET_HELD);
    setup(); go(1,1); go(0,2);
    CHECK_EQ(opens,closes);
    go(1,1000); CHECK_EQ(state().state,CT_QUEUED);
    go(1,16000); CHECK_EQ(state().state,CT_ASK);
    CHECK(p2_clock_set_host("test.local"));
    answer(GOOD);
    CHECK(!p2_clock_net(host_rtos_ticks));
    setup();
    server=2147483648u; go(1,1); answer(GOOD);
    CHECK_EQ(p2_clock_net(host_rtos_ticks),server);
}

int main(void)
{
    addresses(); regular(); refusal(); sources();
    return check_done("test_p2_clock");
}
