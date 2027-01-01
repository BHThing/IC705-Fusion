/* P2.6. A local confirmation arms APRS with the existing bench lock.
 * The display task alone schedules packets. The regular gen_tx / radio.c
 * path, its DIGI automatic packet budget and its timeouts own all keying.
 * A network event can neither enable the transmitter nor change a dial. */
#include "FreeRTOS.h"
#include "task.h"
#include "lib.h"
#include "p2_mail.h"
#include "p2_gate.h"
#include "aprs_tx.h"
#include "dig_cfg2.h"
#include "gen_tx.h"
#include "radio.h"
#include "shackbox_aprs.h"
#include "txfreq.h"
#include "duplex.h"
#define TAKE() taskENTER_CRITICAL()
#define DROP() taskEXIT_CRITICAL()
static struct mail_job job;
static uint8_t owns;
static uint32_t millis(void){return (uint32_t)xTaskGetTickCount()*portTICK_PERIOD_MS;}
void p2_mail_view(struct mail_view *v) {TAKE();mail_read(v);DROP();}
int p2_mail_row(int row,uint32_t key,struct mail_row *out)
{
    TAKE();
    int ok=key?mail_by_key(key,out):mail_get(row,out);
    DROP();return ok;
}
int p2_mail_call(char *out)
{
    struct p2_gate_info state;
    p2_gate_read(&state);
    if (mail_identity(state.cfg.rfcall)) {strcpy(out,state.cfg.rfcall);return 1;}
    if (state.cfg.rfcall[0]) return 0;
    struct dig_cfg2 d;
    char c[sizeof ((struct settings *)0)->ft8_call];
    SETTINGS_FIELD(ft8_call,&c);c[sizeof c-1]=0;
    dig_cfg2_load(&d);
    return !aprs_tx_call_ssid(c,d.aprs.ssid,out) && mail_identity(out);
}
#if SIM
/* Offline FAT/LVGL simulator only. No FFI, radio requests or modulation. */
static int demo;
void p26_test_bench(int allow){demo=allow==1;}
static int channel(void){return demo?M_OK:M_OFF;}
#else
static char path[16];
static volatile int loaded;
static void load_info(void)
{
    /* The socket can have closed or the operator can have cancelled
     * between requesting the carrier and the first modem callback. */
    if (!p2_mail_key(RADIO_FM,TXG_SRC_DIGI)) return;
    if (sbx_aprs_set_call(job.from) || sbx_aprs_set_path(path)) return;
    sbx_aprs_set_deviation(APRS_TX_DEV_HZ);
    sbx_aprs_set_txdelay(APRS_TX_DELAY_FLAGS);
    if (sbx_aprs_send_info((const uint8_t *)job.info,(int)strlen(job.info))) return;
    loaded=1;
    sbx_aprs_tx_start();
}
static int samples(int16_t mic,int16_t *out)
{
    if (!loaded) return 0;
    return sbx_aprs_tx_sample(mic,out);
}
static const struct gen_tx_mode mail_mode={
    .name="APRS message",.kind=GEN_TX_APRS,.src=TXG_SRC_DIGI,
    .carrier=GEN_TX_FREQ,.modes=1u<<RADIO_FM,.ask_s=APRS_TX_ASK_S,
    .start=load_info,.stop=sbx_aprs_tx_stop,.freq=samples
};
static int channel(void)
{
    uint32_t hz=0;
    if (!tx_guard_enabled()) return M_OFF;
    if (gen_tx_locked(GEN_TX_APRS)) return M_LOCK;
    if (!tx_guard_hand() || tx_guard_idle_stop()) return M_IDLE;
    if (duplex_get()!=DUP_SIMPLEX || txfreq_split() || txfreq_dtx() ||
        radio_tx_freq(TXG_SRC_DIGI,&hz,0)!=TXF_OK || hz!=radio.hz ||
        radio_rx_hz(radio.hz)!=radio.hz) return M_BAND;
    return M_OK;
}
#endif
static int current(const struct p2_gate_info *g)
{
    return g->cfg.rx && g->cfg.hz && radio.hz==g->cfg.hz && radio.mode==RADIO_FM &&
        (!radio_want_hz || radio_want_hz==radio.hz) &&
        (radio_want_mode<0 || radio_want_mode==RADIO_FM);
}
int p2_mail_key(int mode,int src)
{
#if SIM
    (void)mode;(void)src;
    return 0;
#else
    if (src!=TXG_SRC_DIGI || mode!=RADIO_FM || gen_tx_now()!=&mail_mode ||
        !gen_tx_armed(GEN_TX_APRS) || p2_tools_blocks_mail()) return 0;
    struct p2_gate_info state;
    TAKE();
    p2_gate_read(&state);
    int ok=owns && job.key && state.manual && current(&state) &&
           mail_live(&job,millis()) && (job.kind!=MAIL_BRIDGE ||
           (state.relay==2 && state.phase==IG_OK && !gen_tx_locked(GEN_TX_DIGI)));
    DROP();
    return ok;
#endif
}
/* Called only by the confirmation button, never by radio/network data. */
int p2_mail_arm(int down)
{
    struct p2_gate_info g;
    char call[12];
    p2_gate_read(&g);
    if (!g.manual || !g.watch || !current(&g)) return M_BAND;
    if (!p2_mail_call(call) || (down && strcmp(call,g.cfg.user))) return M_CALL;
    if (down && (g.phase!=IG_OK || !g.connect)) return M_STOP;
    if (job.key || radio_tx.on || radio.squelch_open) return M_BUSY;
    int why=channel();
    if (why) return why;
#if !SIM
    if (down && gen_tx_locked(GEN_TX_DIGI)) return M_LOCK;
    if (radio_want_tx>=0 || gen_tx_now() || aprs_tx_on_air() || aprs_tx_timer_on() ||
        aprs_tx_smart_on()) return M_BUSY;
    for (int k=0;k<GEN_TX_KINDS;k++)
        if (gen_tx_armed(k) && (!owns || k!=GEN_TX_APRS)) return M_OTHER;
    if (gen_tx_check(&mail_mode,radio.hz,radio.mode)!=TXG_OK ||
        gen_tx_arm(GEN_TX_APRS)!=TXG_OK) return M_LOCK;
#endif
    TAKE();
    why=mail_authorize(call,radio.hz);
    DROP();
    owns=why==M_OK;
    return why;
}
static void release(void)
{
#if !SIM
    if (owns && (!gen_tx_now() || gen_tx_now()==&mail_mode))
        gen_tx_disarm(GEN_TX_APRS);
#endif
    owns=0;
}
static void stop(int reason)
{
    struct p2_gate_info g;
    p2_gate_read(&g);
    TAKE();mail_stop(reason);DROP();
    if (g.relay==2) p2_gate_control(G_RF,g.phase==IG_OK && g.watch?1:0);
    release();
}
void p2_mail_abort(void){stop(M_STOP);}
void p2_mail_poll(void)
{
    if (!owns && !job.key) return;
    uint32_t now=millis();
    struct p2_gate_info g;
    p2_gate_read(&g);
#if !SIM
    if (job.key && gen_tx_now()!=&mail_mode) {
        int ok=gen_tx_result()==GEN_TX_DONE && loaded;
        TAKE();mail_finish(&job,now,ok?M_OK:M_LOCK);DROP();
        job.key=0;
        if (!ok) {stop(M_LOCK);return;}
    }
#endif
    char me[12];
    if (!g.manual || !current(&g) || !p2_mail_call(me)) {stop(M_BAND);return;}
    TAKE();int valid=mail_matches(me,radio.hz),need=mail_needed();DROP();
    if (!valid) {stop(M_STOP);return;}
    if (!need && !job.key) {release();return;}
    int why=channel();
#if !SIM
    if (!gen_tx_armed(GEN_TX_APRS)) why=M_LOCK;
    if (g.relay==2 && gen_tx_locked(GEN_TX_DIGI)) why=M_LOCK;
#endif
    if (why) {stop(why);return;}
    if (job.key) {
        TAKE();int still=mail_live(&job,now);DROP();
        if (!still || (job.kind==MAIL_BRIDGE && (g.phase!=IG_OK || g.relay!=2))) stop(M_STOP);
        return;
    }
    int clear=g.watch && !radio.squelch_open && !radio_tx.on;
#if !SIM
    if (radio_want_tx>=0 || gen_tx_now() || aprs_tx_on_air() || p2_tools_blocks_mail() ||
        aprs_tx_smart_on() || aprs_tx_timer_on()) clear=0;
#endif
    TAKE();int go=mail_pick(now,clear,&job);DROP();
    if (!go) return;
    int relay=job.kind==MAIL_BRIDGE;
    if (relay && (g.phase!=IG_OK || g.relay!=2 || strcmp(job.from,g.cfg.user))) {
        job.key=0;stop(M_STOP);return;
    }
#if SIM
    TAKE();mail_finish(&job,now,M_OK);DROP();job.key=0;
#else
    /* Direct only for IS packets. Local messages follow the operator's
     * configured APRS path. Never import an Internet path into AX.25. */
    path[0]=0;
    if (!relay) {
        struct dig_cfg2 d;
        dig_cfg2_load(&d);
        format(path,sizeof path,"%s",dig_cfg2_aprs_path(d.aprs.path_i));
    }
    loaded=0;
    TAKE();
    int ok=mail_live(&job,now) && current(&g) && !radio_tx.on && !radio.squelch_open &&
           radio_want_tx<0 && !gen_tx_now() && (!relay || !gen_tx_locked(GEN_TX_DIGI));
    DROP();
    if (!ok || gen_tx_start(&mail_mode,job.hz,RADIO_FM)!=TXG_OK) {
        TAKE();mail_finish(&job,now,M_LOCK);DROP();
        job.key=0;stop(M_LOCK);
    }
#endif
}
