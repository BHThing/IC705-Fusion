/* These fake TI calls test the actual socket adapter and connection
 * state machine, including short reads/writes. Never contacts APRS-IS. */
#include "FreeRTOS.h"
#include "host.h"
#include "lib.h"
#include "p2_gate.h"
#include "p2_coord.h"
#include "p2_mail.h"
#include "aprs_rx.h"
#include "radio.h"
#include <ti/drivers/net/wifi/simplelink.h>

struct radio_state radio;
struct radio_tx_state radio_tx;
volatile uint32_t radio_want_hz;
volatile int radio_want_mode=-1;
static struct settings set;
static struct ax_packet history[148];
static struct saved_place site={39900000,116400000,0,PLACE_MANUAL,PLACE_FIXED,PLACE_SIGNATURE};
static int pos=1,demand,opn,opened,closed,connects,offline,used,stall;
static char sent[4096];
static const char *input;

int p2_mail_call(char *out){strcpy(out,set.packet.rfcall);return out[0]!=0;}
void *page_mem_take(size_t n,const char *label) {CHECK(n<=sizeof history);return history;}
void settings_update(int (*fn)(struct settings *s,void *a),void *a){fn(&set,a);}
int settings_ready(void){return 1;}
void settings_read(size_t off,void *to,size_t n){memcpy(to,((uint8_t *)&set)+off,(unsigned)n);}
int radio_can_tune(uint32_t hz){return hz>=10000000 && hz<=470000000;}
int radio_mode_ok(int mode,uint32_t hz){return mode==RADIO_FM && radio_can_tune(hz);}
void aprs_rx_use(unsigned who,int on){CHECK_EQ(who,APRS_RX_MONITOR);demand=on;}
int aprs_rx_no_mem(void){return 0;}
uint32_t aprs_rx_pos_seq(void){return 0;}
int aprs_rx_pos(uint32_t i,struct aprs_pos *p){return -1;}
uint32_t utc_clock_unix(void){return 1798600000u+host_rtos_ticks/1000u;}
int p2_place_operating(struct saved_place *p){*p=site;return pos?SITE_FIXED:0;}
int p2_place_effective(struct saved_place *p){return p2_place_operating(p);}
_i16 sl_NetAppDnsGetHostByName(_i8 *name,_u16 n,_u32 *ip,uint8_t family){
    CHECK_EQ(family,SL_AF_INET);CHECK_EQ(n,strlen((char *)name));
    CHECK_STR((char *)name,"rotate.aprs2.net");
    *ip=0xc0000201;return offline?-1:0;
}
_i16 sl_Socket(_i16 domain,_i16 type,_i16 protocol){
    CHECK_EQ(domain,SL_AF_INET);CHECK_EQ(type,SL_SOCK_STREAM);CHECK_EQ(protocol,SL_IPPROTO_TCP);
    CHECK_EQ(opn,0);opn=1;opened++;connects=0;return 5;
}
_i16 sl_Close(_i16 fd){CHECK_EQ(fd,5);CHECK(opn);opn=0;closed++;return 0;}
_i16 sl_SetSockOpt(_i16 fd,_i16 level,_i16 opt,const void *v,SlSocklen_t n){
    CHECK_EQ(fd,5);CHECK_EQ(level,SL_SOL_SOCKET);CHECK_EQ(opt,SL_SO_NONBLOCKING);
    CHECK_EQ(((const SlSockNonblocking_t *)v)->NonBlockingEnabled,1);return 0;
}
_i16 sl_Connect(_i16 fd,const SlSockAddr_t *addr,_i16 n){
    CHECK_EQ(fd,5);CHECK_EQ(((const SlSockAddrIn_t *)addr)->sin_port,14580);
    return ++connects==1?SL_ERROR_BSD_EALREADY:0;
}
_i16 sl_Send(_i16 fd,const void *data,_i16 n,_i16 flags){
    CHECK_EQ(fd,5);CHECK(n>0);CHECK(opn);
    if(stall) return SL_ERROR_BSD_EAGAIN;
    if(n>11)n=11;
    CHECK(used+n<(int)sizeof sent);
    if(used+n>=(int)sizeof sent)return -1;
    memcpy(sent+used,data,(unsigned)n);used+=n;sent[used]=0;return n;
}
_i16 sl_Recv(_i16 fd,void *data,_i16 n,_i16 flags){
    CHECK_EQ(fd,5);CHECK(opn);
    if(!input || !input[0])return SL_ERROR_BSD_EAGAIN;
    int k=(int)strlen(input);if(k>n)k=n;if(k>13)k=13;
    memcpy(data,input,k);input+=k;return k;
}
static void tick(int n){
    while(n-->0){host_rtos_ticks+=50;p2_gate_gui();p2_gate_card();p2_gate_wifi(1,host_rtos_ticks);}
}
static void rf(const char *s){p2_gate_rf(s,(int)strlen(s));tick(18);}
static void reset(void){sent[0]=0;used=0;}
static struct p2_gate_info state(void){struct p2_gate_info s;p2_gate_read(&s);return s;}
static int gate(const char *s,uint32_t *id){
    char out[AX_LINE+1];
    return ax_gate(s,(int)strlen(s),"K1ABC-9",out,id,1);
}
static void packets(void){
    struct ax_packet p;
    uint32_t a,b;
    CHECK(ax_call("K1ABC-15",1));CHECK(!ax_call("TEST",1));CHECK(!ax_call("K1ABC-16",1));
    CHECK(!ax_call("N0CALL-2",1));CHECK(!ax_call("K1ABC\n",1));
    const char *s="K9ABC-2>APRS:!3954.00NR11624.00E&relay";
    CHECK(ax_parse(s,(int)strlen(s),&p));CHECK_EQ(p.lat,39900000);CHECK_EQ(p.lon,116400000);
    CHECK_EQ(p.kind,AX_IGATE);CHECK_STR(p.comment,"relay");
    s="K9ABC>APRS::K1ABC-9  :hello{03";
    CHECK(ax_parse(s,(int)strlen(s),&p));CHECK_EQ(p.kind,AX_MESSAGE);CHECK_STR(p.to,"K1ABC-9");
    CHECK_STR(p.comment,"hello{03");
    s="K9ABC>APRS:/120345z3559.99S/17959.99W>";
    CHECK(ax_parse(s,(int)strlen(s),&p));CHECK(p.lat<0 && p.lon<0);
    s="K9ABC>APRS:!9060.00N/18101.00E-";
    CHECK(ax_parse(s,(int)strlen(s),&p));CHECK(!p.located);
    s="K9ABC>APRS:!/5L!!<*e7>7P[";
    CHECK(ax_parse(s,(int)strlen(s),&p));CHECK(p.located);CHECK_EQ(p.symbol[1],'>');
    const char *bad[]={"","A>","BAD:raw","K1ABC-9>APRS:!mine","W9ABC>APRS,TCPIP*:!a",
        "W9ABC>APRS,NOGATE:!a","W9ABC>APRS,WIDE1-1,RFONLY*:!b","W9ABC>APRS,TCPXX:!a",
        "W9ABC>APRS,qAR,W1ABC:!x","W9ABC>APRS:}W1X>APRS,TCPIP*:=abc","W9ABC>APRS:?APRS?",
        "W9ABC>APRS:x\r\ny","W9ABC>APRS,,WIDE1-1:abc","K1ABC-17>APRS:abc","W9ABC>APRS,:\t"};
    for(unsigned i=0;i<sizeof bad/sizeof bad[0];i++)CHECK_EQ(gate(bad[i],&a),0);
    CHECK(gate("W9ABC>APRS:>good",&a)>0);
    CHECK(gate("W9ABC>APRS,WIDE1-1*:>good  ",&b)>0);CHECK_EQ(a,b);
    CHECK_EQ(ax_verified("# logresp K1XYZ verified, server","K1ABC"),0);
    CHECK_EQ(ax_verified("# logresp K1ABC unverified, server","K1ABC"),-1);
    CHECK_EQ(ax_verified("# logresp K1ABC verifiedno","K1ABC"),0);
    char out[AX_LINE+1];CHECK(ax_beacon(out,"K1ABC-1",-39900000,-116400000,1));
    CHECK_STR(out,"K1ABC-1>APRS,TCPIP*:!3954.00SR11624.00W&Fusion P2.6 RX iGate\r\n");
}
static void messages(void)
{
    CHECK_EQ(p2_gate_control(G_RF,0),0);reset();
    CHECK_EQ(p2_gate_control(G_RF,2),G_RF_ID);
    CHECK_EQ(p2_gate_identity(2,"K1ABC-9"),0);
    CHECK_EQ(p2_gate_control(G_MANUAL,1),0);
    CHECK_EQ(mail_authorize("K1ABC-8",radio.hz),M_OK);
    CHECK_EQ(p2_gate_control(G_RF,2),G_RF_ID);
    CHECK_EQ(mail_authorize("K1ABC-9",radio.hz),M_OK);
    CHECK_EQ(p2_gate_control(G_RF,2),0);
    CHECK_EQ(state().relay,2);
    rf("B1STA>APRS:>OK");
    CHECK_STR(sent,"B1STA>APRS,qAR,K1ABC-9:>OK\r\n");
    reset();
    struct mail_job job;
    input="N1NET>APRS,TCPIP*,qAC,T2::B1STA    :ONLINE{12\r\n";
    tick(10);CHECK(!used);
    CHECK(mail_pick(host_rtos_ticks,1,&job));CHECK_EQ(job.kind,MAIL_BRIDGE);
    CHECK_STR(job.info,"}N1NET>APRS,TCPIP,K1ABC-9*::B1STA    :ONLINE{12");
    CHECK_EQ(p2_gate_control(G_RF,1),0);
    CHECK(!mail_live(&job,host_rtos_ticks));
    input="N1NET>APRS,TCPIP*,qAC,T2::B1STA    :STALE{13";
    tick(9);
    CHECK_EQ(p2_gate_control(G_RF,2),0);
    input="\r\n";tick(4);
    CHECK(!mail_pick(host_rtos_ticks,1,&job));
    input="N1NET>APRS,TCPIP*,qAC,T2::B1STA    :ack12\r\n";
    tick(9);CHECK(mail_pick(host_rtos_ticks,1,&job));
    CHECK_STR(job.info,"}N1NET>APRS,TCPIP,K1ABC-9*::B1STA    :ack12");
    CHECK_EQ(p2_gate_control(G_MANUAL,0),0);
    CHECK_EQ(state().relay,1);CHECK(!mail_live(&job,host_rtos_ticks));
    CHECK_EQ(p2_gate_control(G_RF,0),0);
    /* RX only: independent of any transmit permission. */
    struct ax_packet got,second;
    input="N1NET>APRS,TCPIP*,qAC,T2::K1ABC-9  :NETWORK{1\r\n";
    tick(9);CHECK_EQ(state().unread,1);CHECK_EQ(state().pend,1);
    CHECK(p2_gate_notice(NOTICE_AUTO,&got));CHECK(got.net);
    CHECK_EQ(state().unread,1);CHECK_EQ(state().pend,0);
    rf("N1NET>APRS::K1ABC-9  :NETWORK{1");
    CHECK_EQ(state().local,1);CHECK_EQ(state().pend,0);
    CHECK(!p2_gate_notice(NOTICE_AUTO,&second));
    CHECK(p2_gate_notice(NOTICE_TAP,&second));CHECK(!second.net);
    CHECK_EQ(second.seq,got.seq);CHECK_STR(second.comment,"NETWORK");
    CHECK(p2_gate_unread(second.seq,0));CHECK_EQ(state().unread,0);
    rf("W8TEST-9>APRS::K1ABC-8  :OTHER{AB");
    rf("W8TEST-9>APRS::K1ABC-9  :ack999");
    rf("W8TEST-9>APRS::K1ABC-9  :rej998");
    rf("W8TEST-9>APRS::K1ABC-9  :BAD{123456789");
    CHECK_EQ(state().unread,0);
    CHECK_EQ(p2_gate_control(G_ALERT,6),G_NOT_READY);
    CHECK_EQ(p2_gate_control(G_ALERT,G_MUTE),0);
    rf("W8TEST-9>APRS::K1ABC-9  :QUIET");
    rf("W8TEST-9>APRS::K1ABC-9  :QUIET");
    CHECK_EQ(state().local,2);CHECK_EQ(state().unread,1);
    CHECK(!p2_gate_notice(NOTICE_AUTO,&second));
    CHECK_EQ(p2_gate_control(G_ALERT,G_POSITION),0);CHECK_EQ(set.packet.alert,G_POSITION);
    rf("W8TEST-9>APRS:!3954.50N/11624.10E>MAP");
    rf("W8TEST-9>APRS::K1ABC-9  :A{02");
    rf("W8TEST-9>APRS::K1ABC-9  :B{03");
    CHECK(p2_gate_notice(NOTICE_AUTO,&second));CHECK_STR(second.comment,"A");
    CHECK(p2_gate_notice(NOTICE_AUTO,&second));CHECK_STR(second.comment,"B");
    CHECK(p2_gate_notice(NOTICE_AUTO,&second));CHECK(second.located);
    CHECK(!p2_gate_notice(NOTICE_AUTO,&second));
    CHECK(p2_gate_notice(NOTICE_TAP,&second));CHECK_STR(second.comment,"QUIET");
    CHECK_EQ(state().unread,3);
    rf("W8TEST-9>APRS::K1ABC-9  :WAIT{04");
    CHECK_EQ(state().pend,1);
    CHECK_EQ(p2_gate_control(G_ALERT,G_MUTE),0);
    CHECK_EQ(p2_gate_control(G_ALERT,0),0);
    CHECK(!p2_gate_notice(NOTICE_AUTO,&second));
    for (int j=0;j<10;j++) {
        char s[80];
        format(s,sizeof s,"W8TEST-9>APRS::K1ABC-9  :M%d{%d",j,j+10);rf(s);
    }
    CHECK_EQ(state().local,P2_LOCAL);CHECK_EQ(state().unread,P2_LOCAL);
    CHECK(!p2_gate_unread(got.seq,0)); /* old reply cannot mark a new message */
    CHECK(p2_gate_letter(0,&got));CHECK_STR(got.comment,"M9");
    CHECK(!p2_gate_letter(P2_LOCAL,&got));CHECK(!used);
    CHECK_EQ(p2_gate_control(G_ALERT,0),0);
}
int main(void){
    packets();
    radio.mode=RADIO_FM;radio.hz=144640000;
    tick(10);CHECK(!demand);CHECK(!opened);
    CHECK_EQ(state().cfg.alert,0);
    for (int n=-1;n<=255;n++) {
        int valid=n>=0 && n<=15 && (n&7)<=5;
        int previous=state().cfg.alert;
        CHECK_EQ(p2_gate_control(G_ALERT,n),valid?G_GOOD:G_NOT_READY);
        CHECK_EQ(state().cfg.alert,valid?n:previous);
        CHECK(!state().manual && !state().relay && !state().connect && !state().pass);
    }
    CHECK_EQ(p2_gate_control(G_ALERT,0),G_GOOD);
    CHECK_EQ(p2_gate_control(G_NET,1),G_NO_CALL);
    CHECK_EQ(p2_gate_control(G_MANUAL,1),G_NOT_BOUND);
    CHECK_EQ(p2_gate_identity(2,"B1ABC-9"),0);
    CHECK_STR(set.packet.rfcall,"B1ABC-9");
    CHECK_EQ(p2_gate_identity(2,"BAD"),G_NO_CALL);
    CHECK_STR(set.packet.rfcall,"B1ABC-9");
    CHECK_EQ(p2_gate_identity(2,""),0);
    CHECK_STR(set.packet.rfcall,"");
    CHECK_EQ(p2_gate_identity(0,"K1ABC-9"),0);
    CHECK_EQ(p2_gate_control(G_BIND,1),0);CHECK(demand);
    CHECK_EQ(p2_gate_control(G_MANUAL,1),0);CHECK(state().manual);
    p2_gate_control(G_RX,0);CHECK(!state().manual);CHECK(!demand);
    CHECK_EQ(p2_gate_control(G_RX,1),0);CHECK(demand);
    radio.hz=145000000;tick(1);CHECK(!demand);
    radio.hz=144640000;tick(1);CHECK(demand);
    CHECK_EQ(p2_gate_control(G_NET,1),0);tick(17);
    CHECK_STR(sent,"user K1ABC-9 pass -1 vers IC705Fusion 2.6\r\n");
    reset();input="# logresp K1ABC-9 unverified, server FOO\r\n";tick(8);
    CHECK_EQ(state().phase,IG_RX);CHECK_EQ(p2_gate_control(G_RF,1),G_NEED_VERIFY);
    CHECK_EQ(p2_gate_control(G_POST,1),G_NEED_VERIFY);
    rf("B1STA>APRS:!3955.00N/11624.00E>moving");CHECK(!used);
    CHECK_EQ(p2_gate_identity(1,"123456"),G_BAD_PASS);
    CHECK_EQ(p2_gate_identity(1,"12345"),0);
    CHECK_EQ(p2_gate_control(G_NET,1),0);tick(17);
    input="# logresp K1ABC-9 unverified, server FOO\r\n";tick(7);
    CHECK_EQ(state().phase,IG_DENIED);CHECK(!state().connect);CHECK(!state().pass);
    reset();p2_gate_identity(1,"12345");p2_gate_control(G_NEAR,1);p2_gate_control(G_NET,1);tick(20);
    CHECK_STR(sent,"user K1ABC-9 pass 12345 vers IC705Fusion 2.6 filter r/39.900/116.400/50\r\n");
    input="# logresp K1ABC-9 verified, server FOO\r\n";tick(10);CHECK_EQ(state().phase,IG_OK);
    CHECK_EQ(p2_gate_control(G_RF,1),0);reset();
    input="K1NET-2>APRS,TCPIP*,qAC,TEST:!3954.10N/11625.50E&net\r\n";tick(14);
    CHECK_EQ(state().net,1);CHECK_EQ(used,0); /* no IS bounce */
    struct ax_packet p;
    CHECK(p2_gate_history(1,0,&p));CHECK_STR(p.call,"K1NET-2");CHECK(p.net);CHECK(p.metres>0);
    rf("W8SRC>APRS,WIDE1-1:>OK");CHECK_STR(sent,"W8SRC>APRS,WIDE1-1,qAO,K1ABC-9:>OK\r\n");
    CHECK_EQ(state().relayed,1);reset();rf("W8SRC>APRS,WIDE1-1*:>OK");CHECK(!used);
    rf("W8SRC>APRS,TCPIP*:>No");rf("W8SRC>APRS,NOGATE:>No");CHECK(!used);CHECK_EQ(state().discard,3);
    radio.hz=144800000;rf("W8SRC>APRS:>wrong channel");CHECK(!used);radio.hz=144640000;
    tick(2);pos=0;CHECK_EQ(p2_gate_control(G_POST,1),G_NEED_POSITION);
    pos=1;CHECK_EQ(p2_gate_control(G_POST,1),0);tick(15);
    CHECK_STR(sent,"K1ABC-9>APRS,TCPIP*:!3954.00NR11624.00E&Fusion P2.6 RX iGate\r\n");
    CHECK_EQ(p2_gate_control(G_POST,1),G_COOLDOWN);CHECK_EQ(state().posted,1);
    reset();CHECK_EQ(p2_gate_control(G_NEAR,0),0);tick(10);CHECK_STR(sent,"#filter default\r\n");
    reset();p2_gate_control(G_NEAR,1);site.lat_e6=40400000;host_rtos_ticks+=30000;tick(14);
    CHECK_STR(sent,"#filter r/40.400/116.400/50\r\n");
    messages();
    p2_gate_wifi(0,host_rtos_ticks);CHECK_EQ(state().phase,IG_WIFI);CHECK(!opn);
    offline=1;tick(2);CHECK_EQ(state().phase,IG_RETRY);offline=0;
    reset();host_rtos_ticks+=30001;tick(20);CHECK(opn);CHECK_EQ(state().phase,IG_LOGIN);
    input="# logresp K1ABC-9 verified, server FOO\r\n";tick(9);reset();
    CHECK_EQ(p2_gate_control(G_AUTO,11),G_NOT_READY);
    CHECK_EQ(p2_gate_control(G_AUTO,10),0);tick(3);
    for (int i=0;i<9;i++){
        host_rtos_ticks+=60000;input="# keepalive\r\n";tick(3);
        CHECK(!used);
    }
    host_rtos_ticks+=60000;input="# keepalive\r\n";tick(15);
    CHECK_EQ(state().posted,2);
    CHECK_EQ(p2_gate_control(G_AUTO,0),0);
    CHECK_EQ(state().minutes,0);reset();
    stall=1;rf("W8SRC>APRS:>cancel");p2_gate_control(G_NET,0);stall=0;tick(10);
    CHECK(!opn);CHECK(!used);CHECK(!state().pass);CHECK(!state().relay);CHECK_EQ(opened,closed);
    /* Revocation while a location-bearing login or filter is waiting to
     * be written must not flush the old location when the socket unblocks. */
    stall=1;CHECK_EQ(p2_gate_control(G_NEAR,1),0);
    CHECK_EQ(p2_gate_control(G_NET,1),0);tick(6);CHECK(!used);
    CHECK_EQ(p2_gate_control(G_NEAR,0),0);stall=0;tick(8);
    CHECK(!used);CHECK(!opn);CHECK_EQ(state().phase,IG_RETRY);
    CHECK_EQ(p2_gate_control(G_RECONNECT,1),0);tick(18);
    CHECK_STR(sent,"user K1ABC-9 pass -1 vers IC705Fusion 2.6\r\n");
    reset();input="# logresp K1ABC-9 unverified, server FOO\r\n";tick(7);
    CHECK_EQ(state().phase,IG_RX);
    stall=1;CHECK_EQ(p2_gate_control(G_NEAR,1),0);tick(6);CHECK(!used);
    CHECK_EQ(p2_gate_control(G_NEAR,0),0);stall=0;tick(8);
    CHECK(!used);CHECK(!opn);CHECK_EQ(state().phase,IG_RETRY);
    CHECK_EQ(p2_gate_control(G_NET,0),0);tick(2);CHECK_EQ(opened,closed);
    for (int i=0;i<70;i++){char line[32];format(line,sizeof line,"W1TEST>APRS:>test%02d",i);rf(line);}
    CHECK(p2_gate_history(0,63,&p));CHECK_STR(p.comment,">test06");CHECK(!p2_gate_history(0,64,&p));
    CHECK(p2_gate_history(0,0,&p));CHECK_STR(p.comment,">test69");CHECK_EQ(p2_gate_generation(),state().rf+state().net);
    CHECK(p2_gate_letter(0,&p));CHECK_STR(p.comment,"M9");
    return check_done("test_p2_gate");
}
