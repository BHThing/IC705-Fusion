/* End-to-end native FT8/4 in an RF-free rig: clock, SD site reader,
 * slot scheduler, 16 kHz audio, Rust modems, automatic QSO and TX guards.
 * This TU reuses the established radio/console doubles, not an RF port. */
#include <math.h>
#include <setjmp.h>
#define P2_REAL_SYNC 1
#define main legacy_ft_cases
#include "test_ft8_tx.c"
#undef main
#include "p2_clock.h"
#include "p2_coord.h"
#include "gps.h"
#include "shackbox_audio.h"
#include "timeset.h"

struct gps_state gps;
int gps_pos_valid;
uint32_t gps_pos_ms;
volatile uint32_t radio_want_hz;
int gps_wanted(void) { return gps.on; }
void settings_read(size_t off,void *dst,size_t n)
{
    CHECK(off<=sizeof set && n<=sizeof set-off);
    memcpy(dst,(const uint8_t *)&set+off,n);
}
void radio_audio_use(int who,int on) { (void)who; (void)on; }
int wspr_rx_wanted(void) { return 0; }
void p2_run_receiver(void);

#define EPOCH 1798588800u               /* 2026-12-30 00:00:00 UTC */
#define BASE_TICK 0xffffe100u           /* wraps during every test QSO */
static void base(int m)
{
    reset();
    memset(&gps,0,sizeof gps);
    gps_pos_ms=gps_pos_valid=0;
    host_rtos_ticks=BASE_TICK;
    p2_clock_init(0);
    ft8_rx_set_mode(m);
    radio.hz=m==FT8_M_FT4?14080000:14074000;
    radio.squelch_open=1;
    CHECK_EQ(gen_tx_unlock(kind_of(m),1,1),0);
    set.place=(struct saved_place){.signature=PLACE_SIGNATURE,.lat_e6=35680000,
        .lon_e6=139760000,.origin=PLACE_MANUAL,.use_fixed=0};
}
static void network(uint32_t sec,uint32_t ms,uint32_t rtt)
{
    uint32_t tick=host_rtos_ticks;
    struct p2_query q;
    if (!p2_clock_begin(1,tick,&q)) {
        CHECK_EQ(p2_clock_request(tick),CT_QUEUED);
        CHECK(p2_clock_begin(1,tick,&q));
    }
    p2_clock_finish(&q,tick,CT_OK,sec,ms,rtt);
}
static void clock_cases(void)
{
    struct p2_tick a,b;
    struct p2_query job;
    struct p2_time_info c;
    base(FT8_M_FT4);
    CHECK_EQ(p2_ft_time(FT8_M_FT4,&a),-1);
    CHECK_EQ(ft8_tx_cq(),-1);
    CHECK(!gen_tx_armed(GEN_TX_FT4));
    network(EPOCH-1,890,SYNC_RTT_MAX);
    CHECK_EQ(p2_ft_time(FT8_M_FT8,&a),86399890);
    CHECK_EQ(a.kind,SYNC_NTP);
    CHECK_EQ(p2_ft_time(FT8_M_JT65,0),-1);
    CHECK_EQ(ft8_rx_utc_ms(),-1);
    CHECK_EQ(p2_ft_time(FT8_MODES,0),-1);
    CHECK(!p2_clock_begin(0,host_rtos_ticks,&job));
    p2_clock_info(&c,host_rtos_ticks);
    CHECK(!c.online);
    CHECK_EQ(c.next_s,SYNC_REFRESH/1000);
    host_rtos_ticks+=110u;
    CHECK_EQ(p2_ft_time(FT8_M_FT4,&b),0);
    CHECK(p2_continuous(&a,&b));
    host_rtos_ticks+=7500u;
    CHECK_EQ(p2_ft_time(FT8_M_FT4,&b),7500);
    CHECK_EQ(ft8_slot_late_in(7500,7500),0);
    host_rtos_ticks=BASE_TICK+SYNC_LEASE-1;
    CHECK(p2_ft_time(FT8_M_FT8,&b)>=0);
    CHECK_EQ(b.age_ms,SYNC_LEASE-1);
    CHECK(p2_continuous(&a,&b));
    ++host_rtos_ticks;
    CHECK_EQ(p2_ft_time(FT8_M_FT4,&b),-1);
    CHECK_EQ(b.kind,SYNC_AGED);
    CHECK(!p2_continuous(&a,&b));
    CHECK(p2_clock_net(host_rtos_ticks)!=0);
    CHECK_EQ(ft8_tx_cq(),-1);
    CHECK(!gen_tx_armed(GEN_TX_FT4));
    network(EPOCH+1800u,0,SYNC_RTT_MAX+1);
    CHECK_EQ(p2_ft_time(FT8_M_FT4,&b),-1);
    CHECK_EQ(b.kind,SYNC_SLOW);
    CHECK_EQ(ft8_tx_cq(),-1);
    p2_clock_info(&c,host_rtos_ticks);
    CHECK_EQ(c.next_s,60);
    host_rtos_ticks+=60000;
    network(EPOCH+1860u,0,42);
    CHECK_EQ(p2_ft_time(FT8_M_FT8,&b),1860000);
    CHECK_EQ(b.kind,SYNC_NTP);
    CHECK_EQ(ft8_tx_cq(),0);
    CHECK(p2_clock_manual(host_rtos_ticks,EPOCH+1860u));
    ft8_tx_work();
    CHECK_EQ(p2_ft_time(FT8_M_FT4,&b),-1);
    CHECK_EQ(b.kind,SYNC_MANUAL);
    CHECK_EQ(t.active,0);
    CHECK_EQ(t.slot,-1);
    CHECK_EQ(asks,0);
    CHECK(!gen_tx_armed(GEN_TX_FT4));
    CHECK_EQ(ft8_tx_cq(),-1);
    base(FT8_M_FT8);
    network(EPOCH,100,10);
    struct utc_now display={0};
    p2_clock_select(host_rtos_ticks,EPOCH-10u,&display);
    p2_clock_info(&c,host_rtos_ticks);
    p2_clock_init(&c.cfg);
    display=(struct utc_now){0};
    p2_clock_select(host_rtos_ticks,EPOCH-4u,&display);
    CHECK_EQ(display.src,UTC_CHIP);
    CHECK_EQ(p2_ft_time(FT8_M_FT8,&a),-1);
    CHECK_EQ(ft8_tx_cq(),-1);
    CHECK_EQ(asks,0);
    /* A continuous, qualified GPS/NTP transition preserves timing. */
    base(FT8_M_FT8);
    network(EPOCH,0,10);
    CHECK_EQ(p2_ft_time(FT8_M_FT8,&a),0);
    gps=(struct gps_state){.on=1,.time_ok=1,.year=2026,.month=12,.day=30,.rmc_ms=host_rtos_ticks};
    host_rtos_ticks+=1999;
    CHECK_EQ(p2_ft_time(FT8_M_FT8,&b),1999);
    CHECK_EQ(b.kind,SYNC_GPS);
    CHECK(p2_continuous(&a,&b));
    host_rtos_ticks+=1002;
    CHECK_EQ(p2_ft_time(FT8_M_FT8,&a),3001);
    CHECK_EQ(a.kind,SYNC_NTP);
    CHECK(p2_continuous(&b,&a));
    host_rtos_ticks=BASE_TICK+SYNC_REFRESH-1u;
    CHECK(!p2_clock_begin(1,host_rtos_ticks,&job));
    ++host_rtos_ticks;
    CHECK(p2_clock_begin(1,host_rtos_ticks,&job));
    p2_clock_finish(&job,host_rtos_ticks,CT_OK,EPOCH+SYNC_REFRESH/1000u,250,42);
    CHECK(p2_ft_time(FT8_M_FT8,&b)>=0);
    CHECK(p2_continuous(&a,&b));
    CHECK(p2_clock_set_host("time.lan"));
    CHECK_EQ(p2_ft_time(FT8_M_FT8,&b),-1);
    CHECK_EQ(asks,0);
}

static void positions(void)
{
    struct saved_place site;
    char grid[7];
    base(FT8_M_FT8);
    CHECK_EQ(p2_place_effective(&site),SITE_NONE);
    CHECK_EQ(p2_place_operating(&site),SITE_SAVED);
    CHECK_EQ(p2_ft_grid(FT8_M_FT8,"AA00",grid),SITE_SAVED);
    CHECK_STR(grid,"PM95vq");
    gps.on=gps.fix=gps_pos_valid=1;
    gps.lat_e6=51477900; gps.lon_e6=-1500; gps_pos_ms=host_rtos_ticks;
    CHECK_EQ(p2_ft_grid(FT8_M_FT4,"AA00",grid),SITE_GPS);
    CHECK_STR(grid,"IO91xl");
    set.place.use_fixed=PLACE_FIXED;
    CHECK_EQ(p2_ft_grid(FT8_M_FT4,"AA00",grid),SITE_FIXED);
    CHECK_STR(grid,"PM95vq");
    set.place.origin=PLACE_CAPTURE;
    set.place.use_fixed=0;
    host_rtos_ticks+=3001;
    CHECK_EQ(p2_ft_grid(FT8_M_FT4,"AA00",grid),SITE_SAVED);
    CHECK_STR(grid,"PM95vq");
    CHECK_EQ(gps.lat_e6,51477900);
    CHECK_EQ(gps.lon_e6,-1500);
    CHECK(!gps.time_ok);
    set.place.lat_e6=90000001;
    CHECK_EQ(p2_ft_grid(FT8_M_FT8,"AA00",grid),SITE_GRID);
    CHECK_STR(grid,"AA00");
    CHECK_EQ(p2_ft_grid(FT8_M_FT8,"XX00",grid),SITE_NONE);
    CHECK(!*grid);
    CHECK_EQ(p2_place_operating(&site),SITE_NONE);
    set.place.lat_e6=set.place.lon_e6=0;
    CHECK_EQ(p2_ft_grid(FT8_M_FT8,"AA00",grid),SITE_SAVED);
    CHECK_STR(grid,"JJ00aa");
    set.place.signature=0;
    CHECK_EQ(p2_place_operating(&site),SITE_NONE);
}

static void discontinuities(int m)
{
    struct ft8_line peer={.text="CQ W9XYZ EM12",.mode=m,.snr_db=-11};
    int kind=kind_of(m);
    base(m);
    network(EPOCH,100,16);
    CHECK_EQ(ft8_tx_answer(&peer),0);
    ft8_tx_work();
    CHECK_EQ(t.slot,1);
    CHECK(has(t.text,"W9XYZ K1ABC PM95"));
    host_rtos_ticks+=30000;
    network(EPOCH+30,351,26);        /* more than 250 ms, missed between polls */
    host_rtos_ticks+=30000;
    network(EPOCH+60,100,26);
    ft8_tx_poll(); ft8_tx_work();
    CHECK_EQ(asks,0);
    CHECK(!gen_tx_armed(kind));
    CHECK(!t.active && t.slot<0);
    CHECK(has(t.note,"UTC changed"));
    base(m);
    network(EPOCH,0,45);
    CHECK_EQ(ft8_tx_cq(),0);
    ft8_tx_work();
    host_rtos_ticks+=SYNC_LEASE;
    ft8_tx_poll(); ft8_tx_work();
    CHECK(!gen_tx_armed(kind) && !t.active && !asks);
    base(m);
    network(EPOCH-1,820,18);
    CHECK_EQ(ft8_tx_cq(),0);
    ft8_tx_work();
    CHECK_EQ(t.slot,0);              /* first slot after midnight */
    host_rtos_ticks+=579;
    ft8_tx_poll();
    CHECK(!asks);
    host_rtos_ticks++;
    ft8_tx_poll();
    CHECK_EQ(asks,1);
    CHECK(ft8_tx_on_air());
    radio_takes(1); gen_tx_poll();
    CHECK_EQ(gen_tx_state(),GEN_TX_ON);
    CHECK(p2_clock_manual(host_rtos_ticks,EPOCH));
    ft8_tx_poll(); ft8_tx_work(); gen_tx_poll();
    CHECK(!gen_tx_armed(kind));
    CHECK(!t.active && t.slot<0);
    radio_takes(0); gen_tx_poll(); ft8_tx_poll();
    CHECK(!radio_tx.on && !ft8_tx_on_air());
    base(m);
    network(EPOCH,0,20);
    tx_guard_set_enabled(0);
    CHECK_EQ(ft8_tx_cq(),-1);
    CHECK(!gen_tx_armed(kind) && !asks);
    tx_guard_set_enabled(1);
    radio.mode=RADIO_FM;
    CHECK_EQ(ft8_tx_cq(),-1);
    CHECK(!gen_tx_armed(kind) && !asks);
}

static int16_t wav[3][15000*16];
static const char *replies[]={"K1ABC W9XYZ EM12","K1ABC W9XYZ R-10","K1ABC W9XYZ 73"};
/* Convert the modulator's actual 24 kHz instantaneous-frequency stream
 * into audio sampled at 16 kHz. Zero noise, one station, no RF. */
static void peer_audio(int m,int j)
{
    int four=m==FT8_M_FT4;
    int16_t samples[LINK_TX_PER];
    const char *msg=replies[j];
    memset(wav[j],0,sizeof wav[j]);
    if (four) {
        CHECK_EQ(sbx_ft4_set_message(msg),0);
        sbx_ft4_set_offset_hz(1240);
        sbx_ft4_tx_start();
    } else {
        CHECK_EQ(sbx_ft8_set_message(msg),0);
        sbx_ft8_set_offset_hz(1240);
        sbx_ft8_tx_start();
    }
    int k=500*16,step=0;
    double phi=0;
    while ((four?sbx_ft4_tx_sample(0,samples):sbx_ft8_tx_sample(0,samples)) && k<cycle_ms(m)*16-5) {
        for (int i=0;i<LINK_TX_PER;i++) {
            for (int n=0;n<2;n++) {
                phi+=6.283185307179586*4000.0*samples[i]/(32768.0*48000);
                if (++step==3) {
                    wav[j][k++]=(int16_t)(sin(phi)*13000);
                    step=0;
                }
            }
        }
    }
    if (four) sbx_ft4_tx_stop(); else sbx_ft8_tx_stop();
    CHECK_EQ(k,16*(500+(four?5040:12640)));
}
static jmp_buf receiver_done;
static int span,elapsed,rf_events,scenario;
static char sent[4][48];
void p2_test_feed(uint32_t ms)
{
    int elapsed_end=scenario==1?span+400:6*span+500;
    if (elapsed>elapsed_end) longjmp(receiver_done,1);
    if (elapsed==elapsed_end) ft8_rx_on(0);
    for (int i=0;i<(int)ms*16;i++) {
        int at=elapsed*16+i;
        int n=at/(span*16);
        int rx=scenario==1 ? (n==0?0:-1) : (n%2?n/2:-1);
        ft8_rx_sample(rx>=0 && rx<3?wav[rx][at%(span*16)]:0);
    }
    elapsed+=(int)ms;
    host_rtos_ticks+=(uint32_t)ms;
    tx_guard_clock((uint32_t)elapsed);
    if (scenario==1 && elapsed==2000) CHECK(p2_clock_manual(host_rtos_ticks,EPOCH+2));
    ft8_tx_poll();
    if (radio_want_tx<=0) return;
    CHECK(rf_events<3);
    if (rf_events>=3) longjmp(receiver_done,1);
    CHECK_EQ(elapsed,2*rf_events*span+400);
    CHECK_EQ(asked_src,span==7500?TXG_SRC_FT4:TXG_SRC_FT8);
    strcpy(sent[rf_events++],t.sent);
    printf("%s %d ms -> %s\n",name_of(t.mode),elapsed,t.sent);
    radio_takes(1);
    gen_tx_poll();
    long lo,hi;
    CHECK_EQ(voc_run(&lo,&hi),span==7500?120960:303360);
    radio_tx_hold=0;
    gen_tx_poll(); radio_takes(0); gen_tx_poll();
    CHECK_EQ(gen_tx_result(),GEN_TX_DONE);
    ft8_tx_poll();
}
static void cable(int m,int loss)
{
    base(m);
    if (m==FT8_M_FT4) {
        set.place.origin=PLACE_CAPTURE;
        set.place.use_fixed=PLACE_FIXED;
    }
    uint32_t first=ft8_rx_seq();
    span=cycle_ms(m);
    scenario=loss;
    for (int j=0;j<3;j++) peer_audio(m,j);
    network(EPOCH,0,40);
    struct p2_query q;
    CHECK(!p2_clock_begin(0,host_rtos_ticks,&q)); /* indoor, Wi-Fi lost */
    CHECK(!gps.on && !gps.fix && !gps.time_ok);
    elapsed=rf_events=0;
    memset(sent,0,sizeof sent);
    ft8_rx_on(1);
    if (!loss) CHECK_EQ(ft8_tx_cq(),0);
    if (!setjmp(receiver_done)) p2_run_receiver();
    sbx_audio_remove(0);
    CHECK(!radio_tx.on && !ft8_tx_on_air());
    CHECK(!gen_tx_armed(kind_of(m)));
    CHECK(!t.active);
    if (loss) {
        CHECK_EQ(ft8_rx_seq(),first);
        CHECK(!rf_events);
        return;
    }
    CHECK_EQ(ft8_rx_seq()-first,3);
    for (int j=0;j<3;j++) {
        struct ft8_line l={0};
        CHECK_EQ(ft8_rx_line(first+j,&l),0);
        CHECK_STR(l.text,replies[j]);
        CHECK_EQ(l.mode,m);
        CHECK_EQ(l.slot_s,(unsigned)((2*j+1)*span/1000));
    }
    CHECK_EQ(rf_events,3);
    CHECK_STR(sent[0],"CQ K1ABC PM95");
    CHECK(has(sent[1],"W9XYZ K1ABC "));
    CHECK_STR(sent[2],"W9XYZ K1ABC RR73");
    CHECK(sbx_ft8q_done_waiting());
    char call[16],grid[8],report[8],rcvd[8];
    if (sbx_ft8q_result(call,sizeof call,grid,sizeof grid,report,rcvd)==1) {
        CHECK_STR(call,"W9XYZ");
        CHECK_STR(grid,"EM12");
        CHECK_STR(rcvd,"-10");
    } else CHECK(0);
    sbx_ft8q_done_drop();
}
int main(void)
{
    clock_cases(); positions();
    for (int m=FT8_M_FT8;m<=FT8_M_FT4;m++) {
        discontinuities(m);
        cable(m,0);
        cable(m,1);
    }
    return check_done("test_p2_sync");
}
