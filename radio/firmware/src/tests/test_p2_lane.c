/* Drive the installed mail adapter, generator, AX.25 encoder and decoder.
 * Only radio_takes is simulated. All audio stays in this process. */
#define main older_beacons
#include "test_aprs_tx.c"
#undef main
#include "p2_mail.h"
#include "p2_gate.h"
#include "txfreq.h"
#include "duplex.h"
#ifdef APRS_FAKE_LIB
#error The P2.6 loopback needs the real shackbox-modes host library
#endif

volatile uint32_t radio_want_hz;
volatile int radio_want_mode=-1;
static int page_lock,duplex,split,rit;
static struct p2_gate_info state;
void p2_gate_read(struct p2_gate_info *s){*s=state;}
int p2_gate_control(int which,int value)
{
    CHECK_EQ(which,G_RF);
    state.relay=value;
    return G_GOOD;
}
void settings_read(size_t off,void *out,size_t len){memcpy(out,(uint8_t *)&set+off,len);}
int p2_tools_blocks_mail(void){return page_lock;}
int duplex_get(void){return duplex;}
int txfreq_split(void){return split;}
int txfreq_dtx(void){return 0;}
uint32_t radio_rx_hz(uint32_t hz){return hz+rit;}
int radio_tx_freq(int src,uint32_t *hz,struct duplex_tx *unused)
{
    CHECK_EQ(src,TXG_SRC_DIGI);*hz=radio.hz;return TXF_OK;
}
static void receive(const char *s,int net)
{
    struct mail_event evt;
    CHECK(mail_parse(s,(int)strlen(s),net,&evt));
    evt.time=host_rtos_ticks;
    evt.hz=net?0:radio.hz;evt.permit=mail_ticket();
    mail_observe(&evt,host_rtos_ticks,radio.hz);
}
static void frame(const char *payload,int via_is)
{
    CHECK_EQ(asked_src,TXG_SRC_DIGI);
    CHECK_EQ(asked_s,APRS_TX_ASK_S);
    CHECK_EQ(radio_tx_digital,1);
    CHECK(!p2_mail_key(RADIO_FM,TXG_SRC_MIC));
    CHECK(!p2_mail_key(RADIO_USB,TXG_SRC_DIGI));
    CHECK(p2_mail_key(RADIO_FM,TXG_SRC_DIGI));
    page_lock=1;CHECK(!p2_mail_key(RADIO_FM,TXG_SRC_DIGI));page_lock=0;
    radio_takes(1);gen_tx_poll();
    CHECK_EQ(gen_tx_state(),GEN_TX_ON);
    const struct dv_mode *d=gen_tx_voc_mode();
    CHECK(d!=NULL);
    if (!d) return;
    d->tx_start();radio_tx_hold=1;gen_tx_poll();p2_mail_poll();
    static int16_t disc[24000*4+4800];
    int n=2400;
    while(n+LINK_TX_PER<=24000*4+2400) {
        int16_t out[LINK_TX_PER];
        int more=d->tx_sample(0,out);
        for(int k=0;k<LINK_TX_PER;k++) disc[n++]=(int16_t)((long)out[k]*4000/32768*5);
        if (!more) break;
    }
    CHECK(n>7200 && n<24000*3);
    memset(disc+n,0,2400*sizeof *disc);n+=2400;
    n_heard=0;heard[0]=0;
    sbx_aprs_on_frame(on_frame);sbx_aprs_rx_start();
    for (int i=0;i<n;i+=240) sbx_aprs_rx_samples(disc+i,n-i<240?n-i:240);
    sbx_aprs_on_frame(0);
    printf("Offline APRS %.2f s  %s\n",(n-4800)/24000.0,heard);
    CHECK_EQ(n_heard,1);
    char expected[245];
    snprintf(expected,sizeof expected,"K1ABC-9>APZ705%s:%s",via_is?"":",WIDE1-1,WIDE2-1",payload);
    CHECK_STR(heard,expected);
    radio_tx_hold=0;gen_tx_poll();CHECK_EQ(radio_want_tx,0);
    radio_takes(0);gen_tx_poll();
    CHECK_EQ(gen_tx_result(),GEN_TX_DONE);p2_mail_poll();
    CHECK_EQ(radio_want_tx,-1);
}
int main(void)
{
    reset();mail_reset();
    host_rtos_ticks=1000;
    radio.hz=144640000;
    state.cfg.hz=radio.hz;
    state.cfg.rx=state.watch=state.manual=1;
    strcpy(state.cfg.rfcall,"K1ABC-9");strcpy(state.cfg.user,"K1ABC-9");
    CHECK_EQ(p2_mail_arm(1),M_STOP);
    state.phase=IG_OK;state.connect=1;
    CHECK_EQ(p2_mail_arm(1),M_LOCK);
    CHECK_EQ(gen_tx_unlock(GEN_TX_DIGI,1,1),0);
    state.manual=0;CHECK_EQ(p2_mail_arm(0),M_BAND);state.manual=1;
    tx_guard_set_enabled(0);CHECK_EQ(p2_mail_arm(0),M_OFF);tx_guard_set_enabled(1);
    tx_guard_operator();tx_guard_clock(1);
    radio.squelch_open=1;CHECK_EQ(p2_mail_arm(0),M_BUSY);radio.squelch_open=0;
    duplex=DUP_PLUS;CHECK_EQ(p2_mail_arm(0),M_BAND);duplex=0;
    split=1;CHECK_EQ(p2_mail_arm(0),M_BAND);split=0;
    rit=100;CHECK_EQ(p2_mail_arm(0),M_BAND);rit=0;
    CHECK_EQ(asks,0);
    CHECK_EQ(p2_mail_arm(1),M_OK);
    CHECK_EQ(mail_gateway(1,state.cfg.user),M_OK);state.relay=2;
    CHECK_EQ(mail_ack(1),M_OK);
    uint32_t key;
    char data[150];
    struct mail_row m;
    CHECK_EQ(mail_send("W8TEST-9","TEST 123",host_rtos_ticks,1700000000,&key),M_OK);
    CHECK(mail_get(0,&m));
    page_lock=1;p2_mail_poll();CHECK_EQ(asks,0);page_lock=0;
    p2_mail_poll();CHECK_EQ(asks,1);
    snprintf(data,sizeof data,":W8TEST-9 :TEST 123{%s",m.id);
    frame(data,0);
    host_rtos_ticks+=MAIL_WAIT-1;p2_mail_poll();CHECK_EQ(asks,1);
    host_rtos_ticks++;p2_mail_poll();CHECK_EQ(asks,2);
    frame(data,0);
    snprintf(data,sizeof data,"W8TEST-9>APRS::K1ABC-9  :ack%s",m.id);
    receive(data,0);
    CHECK(mail_get(0,&m));CHECK_EQ(m.state,M_ACKED);CHECK_EQ(m.tries,2);
    host_rtos_ticks+=MAIL_GAP;
    receive("W8TEST-9>APRS::K1ABC-9  :QSL{X4",0);
    p2_mail_poll();CHECK_EQ(asks,3);
    frame(":W8TEST-9 :ackX4",0);
    host_rtos_ticks+=MAIL_GAP;
    receive("K8NET>APRS,TCPIP*,qAC,T2TEST::W8TEST-9 :HELLO{Ab123",1);
    p2_mail_poll();CHECK_EQ(asks,4);
    frame("}K8NET>APRS,TCPIP,K1ABC-9*::W8TEST-9 :HELLO{Ab123",1);
    struct mail_view v;
    mail_read(&v);CHECK_EQ(v.down,1);CHECK_EQ(v.acks,1);
    host_rtos_ticks+=MAIL_GAP;
    receive("K8NET>APRS,TCPIP*,qAC,T2TEST::W8TEST-9 :ackAb123",1);
    p2_mail_poll();CHECK_EQ(asks,5);
    state.relay=1;mail_gateway(0,0);
    CHECK(!p2_mail_key(RADIO_FM,TXG_SRC_DIGI));
    p2_mail_poll();
    CHECK(!gen_tx_armed(GEN_TX_APRS));
    CHECK(!p2_mail_key(RADIO_FM,TXG_SRC_DIGI));
    return check_done("test_p2_lane");
}
