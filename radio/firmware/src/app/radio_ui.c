/* The radio's main screen and what the controls do.
 *
 * The radio receives 30 kHz .. 30 MHz, 74.8 .. 200 and 400 .. 470 MHz in
 * LSB, USB, CW, RTTY, AM, FM and WFM (drivers/radio.c). The other VFO and
 * RIT are not there yet: those parts show "-". What works:
 *
 *   MAIN dial      a step a detent (4 counts): with TS on the mode's TS
 *                  (SSB, CW, RTTY, AM 1 kHz, FM 20 kHz, WFM 100 kHz at
 *                  first), with TS off 10 Hz (100 Hz turned fast, SET >
 *                  Function > MAIN Dial Auto TS). Past the
 *                  end of what the radio covers it goes on at the next part
 *                  it covers (30 MHz -> 74.8 MHz), and the front end follows.
 *   kHz digits     a touch: TS on/off; held: the TS popup, the mode's step
 *   RIT key        RIT on/off; while on, the MULTI knob moves it 10 Hz a
 *                  click (+-9.99 kHz) and holding MULTI 1 s clears it
 *   AF dial        AF gain, 4 a step; the AF GAIN box beside the knob
 *   AF push        RF GAIN / SQL on the knob, SQL first (a tap picks the other)
 *   MULTI          push: the MULTI column, as stock, the mode's settings;
 *                  touch one, turn to adjust; push again to close
 *   EXIT           closes a popup; with none open, takes the scope away
 *   M.SCOPE        the scope on / off (stock: its mini scope)
 *   MENU, QUICK    the MENU and QUICK MENU pages (menu_ui.h)
 *   mic UP / DN    a step, as a detent of the MAIN dial
 *   the others     a note that they are not there yet
 *   MHz digits     the band popup, as the stock band stacking register: each
 *                  key goes back to where that band was left
 *   MODE soft key, the band/mode chip: the mode popup
 *   FILTER soft key, the filter chip: the filter popup, the filters of the
 *                  mode (each mode keeps its filter); none in WFM. Both
 *                  stay open to try another, until return/EXIT
 *   AGC soft key   FAST -> MID -> SLOW (each mode keeps its own; FM: FAST)
 *   FUNCTION key   the FUNC popup (again: closes it): P.AMP1 -> P.AMP2 -> OFF -> ATT (per
 *                  band, HF only), NB, NR, NOTCH OFF/AUTO; in the digital
 *                  voice modes P.AMP, CALL OFF/LINE/CARD (who is calling,
 *                  call_ui.h) and the RX HISTORY
 *   SPAN soft key  the scope's next span; held: the SPAN popup (any width,
 *                  MULTI turns it; FIX edges by keypad), the key again closes it
 *   CENT/FIX soft key, the scope header's CENTER chip: the window on
 *                  the station, or fixed and moved a span at a time
 *   EXPD/SET soft key: the scope enlarged or not; held, the next view
 *   the scope header's view chip (SP+WF, SPEC, WF, 3D): the view popup,
 *                  the four views to pick from; kept as EXPD/SET's
 *
 * The scope shows the SHARC's sweeps (drivers/scope_rx.c) around the
 * station, a waterfall line per sweep; "ui demo" on the console draws
 * made-up lines instead, to check the drawing. Tuned in USB to one of the
 * FT8 page's TUNE frequencies, it shows the calls of the FT8/FT4 decodes
 * made on that dial in the last slots, each at its RF (ft8_spots).
 *
 * Where things are on the screen is the layout file's (src/ui/layout):
 * this file gives it the values it may show, by name ("bind": "freq"),
 * and the things a tap may do ("tap": "mode"). */
#define LOG_TAG "ui"
#include "dr_ui.h"
#include "FreeRTOS.h"
#include "band_popup.h"
#include "vu_ref.h"
#include "call_log.h"
#include "call_alert_ui.h"
#include "call_ui.h"
#include "task.h"
#include "dials.h"
#include "dsp.h"
#include "errors.h"
#include "freq.h"
#include "ft8_rx.h"
#include "ft8_view.h"
#include "autoid.h"
#include "autoid_rx.h"
#include "cw_ui.h"
#include "dig_rx.h"
#include "p2_cw_align.h"
#include "p2_rxcs.h"
#include "p2_csql.h"
#include "dv_set.h"
#include "../modes/dstar.h"
#include "dig_cfg.h"
#include "dig_tune.h"
#include "hell_strip.h"
#include "shackbox_rxmode.h"
#include "wspr_rx.h"
#include "func_popup.h"
#include "p2_offset.h"
#include "p2_filter.h"
#include "p2_clock_ui.h"
#include "p2_sync.h"
#include "rec.h"
#include "pic.h"
#include "gps.h"
#include "p2_coord.h"
#include "ts_popup.h"
#include "view_popup.h"
#include "keys.h"
#include "lib.h"
#include "log.h"
#include "layout.h"
#include "level_box.h"
#include "meter.h"
#include "press.h"
#include "meters.h"
#include "multi_place.h"
#include "panel_if.h"
#include "voice_set.h"
#include "tx_enable.h"
#include "emg_ui.h"
#include "menu_ui.h"
#include "qso_entry.h"
#include "mode_popup.h"
#include "span_popup.h"
#include "multi_popup.h"
#include "filpreset.h"
#include "passband.h"
#include "popup.h"
#include "radio.h"
#include "cw_key.h"
#include "radio_ui.h"
#include "cp_tune.h"
#include "mem_extra.h"
#include "memory.h"
#include "mpad.h"
#include "vm_core.h"
#include "duplex.h"
#include "ssb_rx.h"
#include "remote.h"
#include "settings.h"
#include "txfreq.h"
#include "tz_clock.h"
#include "utc_clock.h"
#include "scope.h"
#include "scope_scale.h"
#include "scope_view.h"
#include "scan_ui.h"
#include "scope_rx.h"
#include "smeter.h"
#include "status_bar.h"
#include "theme.h"
#include "p2.h"
#include "p2_gate.h"
#include "p2_mail.h"
#include "p2_tools.h"
#include "p2_return.h"
#include "p2_band.h"
#include "p2_edges.h"
#include "hotspot.h"
#include "tx_guard.h"
#include "vox.h"
#include "web_ptt.h"
#include "bt.h"
#include "charger.h"
#include "usb.h"
#include "warn.h"
#include "wifi.h"
#include "replay.h"
#include "p2_voice.h"
#include "../modes/rds.h"     /* (no -Imodes here: not the VFP's) */
#include "sd_paths.h"
#include "lang.h"

#define FM_LO   76000000
#define FM_HI   108000000
/* The scope's spans, kHz across, as the stock SPAN key steps through them
 * (+-2.5k .. +-500k, then round again) [VM, WFM]; with our FPGA on (it
 * sees the whole 0 .. 32.256 MHz, drivers/radio.c) on to +-1M .. +-10M and
 * FULL, the whole of it */
#define SPAN_FULL 32256
static const int spans[] = { 5, 10, 20, 50, 100, 200, 500, 1000,
                             2000, 5000, 10000, 20000, SPAN_FULL };
#define N_SPANS ((int)(sizeof spans / sizeof spans[0]))

static int fusion_home, fusion_hold, fine_hz;
static void p2_home_create(void);
static void p2_home_update(void);
static struct vm vm_state = { 0, -1, 0, 0 };
static struct mem_extra_vfo vm_vfo;
static struct {
    int index;                          /* 0 none, 1..4 144/430 C1/C2 */
    struct p2_slot prior;
    struct mem_extra_vfo saved;
    uint8_t last;
} calling;
static int quarter,dial_lock,star_filter;
static uint8_t stars[(MEM_N+3)/4];
static int call_back(int restore);
int p2_is_mem(void){return vm_state.on_mem || calling.index;}
int p2_call_number(void){return calling.index;}
int p2_memory_mark(int ch)
{
    return (unsigned)ch<MEM_N ? (stars[ch/4]>>(2*(ch%4)))&3:0;
}
static void mark_memory(int ch,int mark)
{
    if ((unsigned)ch>=MEM_N) return;
    int bits=2*(ch%4);
    stars[ch/4]=(uint8_t)((stars[ch/4]&~(3u<<bits))|((mark&3)<<bits));
}
int p2_memory_accept(int ch)
{
    return !star_filter || (star_filter==4?p2_memory_mark(ch)!=0:p2_memory_mark(ch)==star_filter);
}
void p2_memory_erased(int ch) { mark_memory(ch,0); }

static void p2_leave_mem(void)
{
    if(calling.index) call_back(0);
    if(!vm_state.on_mem)return;
    mem_extra_vfo_back(&vm_vfo);
    vm_state.on_mem=0;
}
static int fine_ok(int m)
{
    return m>=0 && m<RADIO_MODES;
}
static lv_obj_t *screen, *scope;       /* the layout's screen; its scope, or 0 */
/* the one-line frequency (EXPD) and its dim leading zeros, a label of their
 * own just left of it, as the large digits' (freq.c) */
static lv_obj_t *freq_line, *freq_zeros, *freq_mark;   /* ... and its step mark */
static int demo;
static int span_shown = -1;             /* the span the scope shows, kHz across */
static void aid_spot_tapped(int tap);   /* a mode label touched (scope_spots) */
static int ft8_spots_n = -1;            /* labels given to the scope (FT8's, the modes'); -1 none yet, or the demo's */
static int ready_shown = -1;            /* what the scope's note last said: */
static uint32_t dsp_seq_shown;          /* the receiver ready, the DSP start-up's step */

/* ------------------------------------------------------------ the bands */

/* The band keys, in the stock screen's order (ui/band_popup.h). Each
 * remembers where it was left, as the stock band stacking register: the
 * last frequency and mode inside its range (GENE: anything outside the
 * others). The defaults are where a first press goes. */
static const struct band_key {
    const char *key, *name;             /* on the key; on the band/mode chip */
    uint32_t lo, hi;                    /* its range */
    uint32_t hz;                        /* the default */
    uint8_t mode;
} keys[UI_BAND_KEYS] = {
    { "1.8",      "160M",  1800000,   2000000,   1840000, RADIO_LSB },
    { "3.5",      "80M",   3500000,   4000000,   3700000, RADIO_LSB },
    { "7",        "40M",   7000000,   7300000,   7100000, RADIO_LSB },
    { "FM RADIO", "BC",    FM_LO,     FM_HI,   RADIO_UI_START_HZ, RADIO_WFM },
    { "10",       "30M",  10100000,  10150000,  10120000, RADIO_CW },
    { "14",       "20M",  14000000,  14350000,  14200000, RADIO_USB },
    { "18",       "17M",  18068000,  18168000,  18130000, RADIO_USB },
    { "AIR BAND", "AIR", 108000000, 137000000, 118100000, RADIO_AM },
    { "21",       "15M",  21000000,  21450000,  21250000, RADIO_USB },
    { "24",       "12M",  24890000,  24990000,  24950000, RADIO_USB },
    { "28",       "10M",  28000000,  29700000,  28500000, RADIO_USB },
    { "GENE",     "GENE",        0,         0,   9500000, RADIO_AM },
    { "50",       "6M",   50000000,  54000000,  50100000, RADIO_USB },
    { "144",      "2M",  144000000, 148000000, 145000000, RADIO_FM },
    { "430",      "70CM", 430000000, 450000000, 433000000, RADIO_FM },
};
#define KEY_GENE 11

static const char *const mode_names[RADIO_MODES] = {
    "LSB", "USB", "CW", "CW-R", "RTTY", "AM", "FM", "WFM",
    "DV", "DMR", "YSF", "P25", "M17", "NXDN-N", "NXDN", "RTTY-R", "FreeDV",
};

int radio_ui_band_key(uint32_t hz)
{
    for (int i = 0; i < UI_BAND_KEYS; i++)
        if (i != KEY_GENE && hz >= keys[i].lo && hz <= keys[i].hi)
            return i;
    return KEY_GENE;
}

/* the stock firmware's mode for a frequency the user did not choose one
 * for: WFM in the FM broadcast band, AM in the air band, FM on V/UHF, else
 * LSB below 10 MHz and USB above */
static int default_mode(uint32_t hz)
{
    if (hz >= FM_LO && hz <= FM_HI)
        return RADIO_WFM;
    if (hz >= 108000000 && hz < 137000000)
        return RADIO_AM;
    if (hz >= 30000000)
        return RADIO_FM;
    return hz < 10000000 ? RADIO_LSB : RADIO_USB;
}

/* ------------------------------------------------------------ the radio */

static uint32_t tuned(void)             /* what the radio is (about to be) on */
{
    return radio_want_hz ? radio_want_hz : radio.hz ? radio.hz : radio_ui_start_hz();
}

static int tuned_mode(void)
{
    return radio_want_mode >= 0 ? radio_want_mode : radio.rx ? radio.mode : radio_ui_start_mode();
}

/* the two read as fields: no struct settings (876 bytes) on the caller's
 * stack, twice over in radio_ui_start_mode (the dsp task's deepest path) */
uint32_t radio_ui_start_hz(void)
{
    uint32_t hz;

    SETTINGS_FIELD(hz, &hz);
    return hz && radio_can_tune(hz) ? hz : RADIO_UI_START_HZ;
}

int radio_ui_start_mode(void)
{
    uint8_t mode;
    uint32_t hz = radio_ui_start_hz();

    SETTINGS_FIELD(mode, &mode);
    return mode && radio_mode_ok(mode - 1, hz) ? mode - 1 : default_mode(hz);
}

void radio_ui_remember(struct settings *s)
{
    int k = radio_ui_band_key(radio.hz);

    if (p2_is_mem()) {
        s->hz = vm_state.on_mem?vm_state.vfo_hz:calling.prior.hz;
        s->mode = (uint8_t)((vm_state.on_mem?vm_state.vfo_mode:calling.prior.mode)+1);
        return;
    }
    s->hz = radio.hz;
    s->mode = (uint8_t)(radio.mode + 1);
    s->band_hz[k] = radio.hz;
    s->band_mode[k] = (uint8_t)(radio.mode + 1);
}

/* The AF gain the AF knob turns: the headset's own while the headset
 * alone has the audio, as stock's (radio_af_is_bt) */
static int volume(void)
{
    if (radio_af_is_bt())
        return radio_want_bt_volume >= 0 ? radio_want_bt_volume : radio.bt_volume;
    return radio_want_volume >= 0 ? radio_want_volume : radio.volume;
}

/* ------------------------------------------------------------ TS */

/* The stock TS steps (its TS screen) [VM]; 8.33 kHz is 25/3 kHz, the air
 * band's channels. Each mode keeps its own, in SETTINGS.BIN; at first 1 kHz,
 * but FM 20 kHz and WFM 100 kHz as stock's, and the digital voice modes
 * 12.5 kHz, their channels (kept only for the 8 stock modes). TS off: 10 Hz. */
static const struct { const char *name; uint32_t num, den; } ts_steps[] = {
    { "0.1k", 100, 1 },     { "0.5k", 500, 1 },     { "1k", 1000, 1 },      { "5k", 5000, 1 },
    { "6.25k", 6250, 1 },   { "8.33k", 25000, 3 },  { "9k", 9000, 1 },      { "10k", 10000, 1 },
    { "12.5k", 12500, 1 },  { "20k", 20000, 1 },    { "25k", 25000, 1 },    { "50k", 50000, 1 },
    { "100k", 100000, 1 },
};
#define N_TS ((int)(sizeof ts_steps / sizeof ts_steps[0]))
#define TS_1K   2
#define TS_12K5 8
#define TS_20K  9
#define TS_100K 12

static int ts_index(int mode)           /* the mode's TS */
{
    struct settings s;

    settings_get(&s);
    if (mode >= 0 && mode < 8 && s.ts[mode] && s.ts[mode] <= N_TS)
        return s.ts[mode] - 1;
    int index=p2_bank_step(mode,0);
    if (index>0 && index<=N_TS) return index-1;
    if (RADIO_MODE_DV(mode))
        return TS_12K5;
    return mode == RADIO_FM ? TS_20K : mode == RADIO_WFM ? TS_100K : TS_1K;
}

void radio_ui_ts(int mode, uint32_t *num, uint32_t *den)
{
    *num = ts_steps[ts_index(mode)].num;
    *den = ts_steps[ts_index(mode)].den;
}

int radio_ui_band_edges(uint32_t hz, uint32_t *lo, uint32_t *hi)
{
    int k = radio_ui_band_key(hz);

    if (k == KEY_GENE)
        return 0;
    *lo = keys[k].lo;
    *hi = keys[k].hi;
    return 1;
}

static int ts_on(void)
{
    struct settings s;

    settings_get(&s);
    return !s.ts_off;
}

/* the MAIN dial's step in @mode, Hz (8.33 kHz: 8333) */
static uint32_t step_of(int mode)
{
    int i = ts_index(mode);

    if (fine_hz && fine_ok(mode))return 1;
    return ts_on() ? ts_steps[i].num / ts_steps[i].den : 10;
}

/* @hz moved @cycles steps of @mode's: onto the step's grid first, so 8.33
 * kHz lands on the air band's channels (118.008.33) */
static int64_t step_from(uint32_t hz, int cycles, int mode)
{
    uint32_t num = 10, den = 1;
    int64_t k;

    if(fine_hz && fine_ok(mode))num=1;
    else if (ts_on()) {
        num = ts_steps[ts_index(mode)].num;
        den = ts_steps[ts_index(mode)].den;
    }
    k = ((int64_t)hz * den + num / 2) / num + cycles;   /* the nearest, then on */
    return (k * num + den / 2) / den;
}

static void ts_toggle(void)
{
    struct settings s;

    settings_get(&s);
    if(fine_hz){fine_hz=0;s.ts_off=0;}
    else s.ts_off = !s.ts_off;
    settings_set(&s);
}

static void ts_chosen(int i)
{
    struct settings s;
    int mode = tuned_mode();

    settings_get(&s);
    if (mode >= 0 && mode < 8)
        s.ts[mode] = (uint8_t)(i + 1);
    else if (mode>=8 && mode<RADIO_MODES && i>=0 && i<N_TS) p2_bank_step(mode,i+1);
    fine_hz=0;
    s.ts_off = 0;                       /* choosing a step means using it */
    settings_set(&s);
}

static const char *where_text(void);

static void open_ts_popup(void)
{
    static const char *names[N_TS];
    static char title[16];
    int mode = tuned_mode();

    for (int i = 0; i < N_TS; i++)
        names[i] = ts_steps[i].name;
    format(title, sizeof title, tr(STR_RADIO_TS), mode_names[mode]);
    ui_ts_popup_open(title, names, N_TS, ts_index(mode), where_text(), ts_chosen);
}

/* ------------------------------------------------------------ RIT */

static int rit_on_now(void)
{
    return radio_want_rit_on >= 0 ? radio_want_rit_on : radio.rit_on;
}

static int rit_now(void)
{
    return radio_want_rit != RADIO_RIT_NONE ? radio_want_rit : radio.rit;
}

/* the shared RIT/dTX offset is the knob's: RIT or dTX on (as stock) */
static int offset_on(void)
{
    return rit_on_now() || txfreq_dtx();
}

/* dTX and SPLIT into the settings (bytes 940..947, txfreq.h) */
static void txfreq_keep(void)
{
    struct settings s;

    settings_get(&s);
    txfreq_store(&s);
    settings_set(&s);
}

/* RIT/dTX pressed: let go within 1 s, RIT on/off; held 1 s, dTX (stock's) */
static TickType_t rit_down;
static int rit_held;
/* MULTI pressed with RIT or dTX on: when, and whether it is still to act on */
static TickType_t multi_down;
static int multi_held;
/* SPEECH / LOCK. On a long press lock only the main tuning dial. */
static TickType_t speech_down;
static int speech_held;
static unsigned replay_seq;             /* the replay's note last shown */

/* where the receiver is: the station plus RIT */
static uint32_t rx_hz(void)
{
    return rit_on_now() ? (uint32_t)((int32_t)tuned() + rit_now()) : tuned();
}

static void rit_by(int clicks)
{
    int v = rit_now() + clicks * (fine_hz && fine_ok(tuned_mode()) ? 1 : 10);

    radio_want_rit = v > RADIO_RIT_MAX ? RADIO_RIT_MAX : v < -RADIO_RIT_MAX ? -RADIO_RIT_MAX : v;
}

/* The next frequency the receiver covers from @hz going up (@up) or down;
 * 0 at the ends. 30 .. 74.8 MHz (4 m included) is covered now
 * (drivers/radio.c radio_can_tune), so @hz itself there; the gap below
 * is jumped only if radio_can_tune ever refuses it again. */
static uint32_t covered(uint32_t hz, int up)
{
    static const uint32_t gap[][2] = { { 30000000, 74800000 } };

    if (radio_can_tune(hz))
        return hz;
    for (unsigned i = 0; i < sizeof gap / sizeof gap[0]; i++)
        if (hz >= gap[i][0] && hz < gap[i][1])
            return up ? gap[i][1] : gap[i][0] - 1;
    return 0;                           /* below 30 kHz, above 470 MHz */
}

/* MAIN dial only. IM 3-3 and 13-6 specify the ratios but do not
 * specify an encoder speed threshold. Retain the 40 ms interval.
 * A change of direction, frequency source, step, mode or dial resets
 * the speed decision. Keep one-quarter tuning deliberately unaccelerated. */
static void tune_by(int cycles,int main_dial)
{
    static TickType_t last;
    static uint32_t previous,grid;
    static int prior_mode=-1,sign;
    TickType_t now=xTaskGetTickCount();
    int mode=tuned_mode();
    uint32_t step=step_of(mode),hz=tuned();
    int64_t to;
    if (!cycles || !radio.rx) return;
    int fast=main_dial && prior_mode==mode && grid==step && previous==hz &&
        sign==(cycles>0) && now-last<pdMS_TO_TICKS(40);
    struct settings s;
    settings_get(&s);
    int factor=panel_step_factor(s.dial_fast_off,step,fast);
    to=step_from(hz,cycles*factor,mode);
    prior_mode=main_dial?mode:-1;
    previous=to<0?0:(uint32_t)to;
    grid=step;
    last=now;
    sign=cycles>0;
    if (to < 0)
        return;
    hz = covered((uint32_t)to, cycles > 0);
    if (!hz)
        return;
    if (!radio_mode_ok(mode, hz))
        mode = default_mode(hz);
    else if (mode == radio.mode)
        mode = -1;                      /* none asked: off a code plug channel the VFO's own (radio.c) */
    radio_request(hz, mode);
}

static int rf_gain(void)
{
    return radio_want_rf_gain >= 0 ? radio_want_rf_gain : radio.rf_gain;
}

static int clamp255(int v)
{
    return v < 0 ? 0 : v > 255 ? 255 : v;
}

static void volume_by(int steps)
{
    int v = clamp255(volume() + steps * 4);

    if (radio_af_is_bt())
        radio_want_bt_volume = v;
    else
        radio_want_volume = v;
}

void radio_ui_volume_only(int steps)
{
    /* Physical AF while POWER has blanked the display. This bypasses
     * the RF/SQL selector even if it is still within its timeout. */
    volume_by(steps);
}

/* ------------------------------------------------------------ AF/RF-SQL knob */

/* As the stock firmware: turning the knob moves the AF gain, and a box
 * beside it (ui/level_box.h) shows AF GAIN. Pushing it brings up RF GAIN
 * and SQL, SQL selected (the stock firmware selects RF GAIN; here SQL, as
 * asked); turning then moves the selected one, a tap on the other selects
 * that. When the box goes (KNOB_RF_MS without a turn, or another push),
 * the knob is back on AF. */
#define KNOB_AF_MS  2000
#define KNOB_RF_MS  3000
enum { KNOB_RF, KNOB_SQL };             /* the cells of the RF/SQL box, top down */

static int knob_rf_sql;                 /* the knob is on RF GAIN / SQL */
static int knob_item = KNOB_SQL;        /* which of the two it moves */

static int percent(int v)               /* 0..255 as the stock screen shows it */
{
    return v * 100 / 255;
}

static void knob_rf_sql_show(void);

static void knob_tapped(int item)
{
    knob_item = item;
    knob_rf_sql_show();
}

static void knob_rf_sql_show(void)
{
    struct ui_level_item items[2] = {
        [KNOB_RF]  = { tr(STR_RADIO_RF_GAIN), percent(rf_gain()) },
        [KNOB_SQL] = { tr(STR_RADIO_SQL),     percent(radio.sql) },
    };

    ui_level_box_show(items, 2, knob_item, KNOB_RF_MS, knob_tapped);
}

static void knob_af_show(void)
{
    struct ui_level_item item = { tr(STR_RADIO_AF_GAIN), percent(volume()) };

    ui_level_box_show(&item, 1, 0, KNOB_AF_MS, 0);
}

static void knob_turn(int steps)
{
    if (knob_rf_sql && !ui_level_box_is_open())
        knob_rf_sql = 0;                /* the box timed out: AF again */
    if (!knob_rf_sql) {
        volume_by(steps);
        knob_af_show();
    } else {
        if (knob_item == KNOB_RF)
            radio_want_rf_gain = clamp255(rf_gain() + steps * 4);
        else
            radio_sql(radio.sql + steps * 4);
        knob_rf_sql_show();
    }
}

static void knob_push(void)
{
    if (knob_rf_sql && ui_level_box_is_open()) {
        ui_level_box_hide();            /* a second push: back to AF */
        knob_rf_sql = 0;
        return;
    }
    knob_rf_sql = 1;   /* re-open on the last RF GAIN or SQL choice */
    knob_rf_sql_show();
}

/* ------------------------------------------------------------ MULTI popup */

/* What stock puts in the MULTI column, mode by mode (the stock screens in
 * the emulator, 2026-12-10). Most are transmit settings: they are kept
 * and saved, but do nothing while transmit is locked. */
/* the places and whether each is live yet: multi_place.h */

static const uint8_t multi_places[RADIO_MODES][UI_MULTI_PLACES] = {
    [RADIO_LSB]  = { M_RF_POWER, M_MIC_GAIN, M_COMP, M_MONITOR },
    [RADIO_USB]  = { M_RF_POWER, M_MIC_GAIN, M_COMP, M_MONITOR },
    [RADIO_CW]   = { M_RF_POWER, M_KEY_SPEED, M_CW_PITCH, M_BKIN_DELAY },
    [RADIO_CWR]  = { M_RF_POWER, M_KEY_SPEED, M_CW_PITCH, M_BKIN_DELAY },
    [RADIO_RTTY] = { M_RF_POWER, M_TPF, M_NONE, M_MONITOR },
    [RADIO_RTTYR] = { M_RF_POWER, M_TPF, M_NONE, M_MONITOR },
    [RADIO_AM]   = { M_RF_POWER, M_MIC_GAIN, M_NONE, M_MONITOR },
    [RADIO_FM]   = { M_RF_POWER, M_MIC_GAIN, M_TONE, M_MONITOR },     /* TONE: ours (tone_sql.h) */
    [RADIO_WFM]  = { M_RF_POWER, M_MIC_GAIN, M_NONE, M_MONITOR },
    [RADIO_DV]     = { M_RF_POWER, M_MIC_GAIN, M_NONE, M_MONITOR },
    [RADIO_DMR]    = { M_RF_POWER, M_MIC_GAIN, M_NONE, M_MONITOR },
    [RADIO_YSF]    = { M_RF_POWER, M_MIC_GAIN, M_NONE, M_MONITOR },
    [RADIO_P25]    = { M_RF_POWER, M_MIC_GAIN, M_NONE, M_MONITOR },
    [RADIO_M17]    = { M_RF_POWER, M_MIC_GAIN, M_NONE, M_MONITOR },
    [RADIO_NXDN48] = { M_RF_POWER, M_MIC_GAIN, M_NONE, M_MONITOR },
    [RADIO_NXDN96] = { M_RF_POWER, M_MIC_GAIN, M_NONE, M_MONITOR },
    [RADIO_FDV]    = { M_RF_POWER, M_MIC_GAIN, M_NONE, M_MONITOR },
};

static int multi_place(int mode,int index)
{
    int place=multi_places[mode][index];
    return place==M_COMP && panel_data_on(mode)?M_NONE:place;
}

static struct ui_multi_item multi[UI_MULTI_PLACES];

/* @r not 0 (cp_tune.h): a code plug channel is being set or left, so what
 * a key would change now is not kept: said */
static int not_now(int r)
{
    if (r)
        menu_ui_note(r == -2 ? tr(STR_CP_TRANSMITTING) : tr(STR_CP_PICK_BUSY));
    return r;
}

static int multi_mode;                  /* the mode the open popup's places are for */

/* the settings, with stock's defaults when none are saved */
static void multi_settings(struct settings *s)
{
    settings_get(s);
    if (!s->multi_saved) {
        s->rf_power = 100, s->mic_gain = 50, s->comp = 5, s->monitor = 50;    /* COMP's level; on/off in FUNCTION, OFF */
        s->key_wpm = 20, s->tpf = 0, s->cw_pitch = 600;
    }
}

/* the band group RF POWER is shown for, as stock's "144M" */
static const char *power_band(uint32_t hz)
{
    return hz < 30000000 ? tr(STR_RADIO_HF) : hz < 74800000 ? "50M" : hz < 200000000 ? "144M" : "430M";
}

static void multi_values(void)
{
    struct settings s;

    multi_settings(&s);
    for (int k = 0; k < UI_MULTI_PLACES; k++) {
        struct ui_multi_item *it = &multi[k];

        it->left[0] = it->value[0] = 0;
        it->level = -1;
        it->amber = false;
        switch (multi_place(multi_mode,k)) {
        case M_NONE:
            it->name = 0;
            break;
        case M_RF_POWER:
            it->name = tr(STR_RADIO_RF_POWER);
            format(it->left, sizeof it->left, "%s", power_band(tuned()));
            {   /* as set, under SET > Function > Max TX Power; and the most
                   that transmits now when less (the battery, tx_guard.h) */
                int most = tx_guard_max_power(), pct = s.rf_power < most ? s.rf_power : most;

                it->level = tx_guard_power(pct);
                if (it->level < pct)
                    format(it->left, sizeof it->left, "%d%% max", it->level);
                format(it->value, sizeof it->value, "%d%%", pct);
            }
            it->amber = true;
            break;
        case M_MIC_GAIN:
            it->name = tr(STR_RADIO_MIC_GAIN);
            format(it->value, sizeof it->value, "%d%%", s.mic_gain);
            it->level = s.mic_gain;
            break;
        case M_COMP:
            it->name = tr(STR_RADIO_COMP);
            format(it->left, sizeof it->left, "%s", s.comp_on == 1 ? "" : tr(STR_RADIO_OFF));    /* FUNCTION's */
            format(it->value, sizeof it->value, "%d", s.comp);
            it->level = s.comp * 10;
            break;
        case M_MONITOR:                 /* the transmit monitor's level (dsp/mon.c); on: SET > Voice Modes */
            it->name = tr(STR_RADIO_MONITOR);
            lv_snprintf(it->left,sizeof it->left,"%s",voice_set_monitor(&s)?"ON":"OFF");
            format(it->value, sizeof it->value, "%d%%", s.monitor);
            it->level = s.monitor;
            break;
        case M_KEY_SPEED:
            it->name = tr(STR_RADIO_KEY_SPEED);
            format(it->value, sizeof it->value, tr(STR_RADIO_WPM), s.key_wpm);
            it->level = (s.key_wpm - 6) * 100 / (48 - 6);
            break;
        case M_CW_PITCH:
            it->name = tr(STR_RADIO_CW_PITCH);
            format(it->value, sizeof it->value, "%dHz", s.cw_pitch);
            it->level = (s.cw_pitch - 300) * 100 / (900 - 300);
            break;
        case M_BKIN_DELAY:              /* the CW keyer's (radio_key), dots */
            it->name = tr(STR_RADIO_BK_IN_DELAY);
            format(it->value, sizeof it->value, "%d.%d", radio_key.delay10 / 10, radio_key.delay10 % 10);
            it->level = (radio_key.delay10 - 20) * 100 / (130 - 20);
            break;
        case M_TPF:                     /* RTTY's twin peak filter (dsp/tpf.c, voice_radio.c) */
            it->name = tr(STR_RADIO_TPF);
            format(it->value, sizeof it->value, "%s", s.tpf == 1 ? tr(STR_RADIO_ON) : tr(STR_RADIO_OFF));
            break;
        case M_TONE:                    /* FM's CTCSS tone, or DTCS's code (tone_sql.h); the mode: FUNCTION */
            it->name = "TONE";
            format(it->left, sizeof it->left, "%s", tone_mode_name(radio_tone.mode));
            if (radio_tone.mode == TONE_DTCS) {
                tone_tag(&radio_tone, it->value, sizeof it->value);
                memmove(it->value, it->value + 5, strlen(it->value + 5) + 1);   /* "DTCS 023N": "023N" */
                it->level = tone_dcs_index(radio_tone.dcs) * 100 / (TONE_DCS_N - 1);
            } else {
                int t = tone_ctcss_dhz[radio_tone.ctcss];

                format(it->value, sizeof it->value, "%d.%dHz", t / 10, t % 10);
                it->level = radio_tone.ctcss * 100 / (TONE_CTCSS_N - 1);
            }
            break;
        }
    }
}

static int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

/* MULTI turned with place @k selected: stock's steps, 1 % (COMP 1, KEY
 * SPEED 1 WPM, CW PITCH 5 Hz), saved */
static int multi_binding, multi_binding_mode, multi_counts, multi_last;
static void multi_release(void);
static void multi_assign(int k);
static int multi_tap(int k);
static void multi_adjust(int k, int steps);
static int agc_now(void);
#include "p2_adjust.inc"

static void multi_adjust(int k, int steps)
{
    if (multi_aux) {
        adjust_by(multi_aux+k,steps);
        adjust_values();
        return;
    }
    struct settings s;

    if (!multi_place_live(multi_place(multi_mode,k)))
        return;                         /* nothing reads it yet: it stays as it is */
    multi_settings(&s);
    switch (multi_place(multi_mode,k)) {
    case M_RF_POWER:  s.rf_power = clamp(s.rf_power + steps, 0, tx_guard_max_power()); break;    /* as set: what holds it now (the battery) is not saved */
    case M_MIC_GAIN:  s.mic_gain = clamp(s.mic_gain + steps, 0, 100); break;
    case M_COMP:      s.comp = clamp(s.comp + steps, 0, 10); break;
    case M_KEY_SPEED: s.key_wpm = cw_key_wpm_clamp(s.key_wpm + steps); break;    /* SEND's range (cw_key.h) */
    case M_CW_PITCH:  s.cw_pitch = clamp(s.cw_pitch + steps * 5, 300, 900); break;
    case M_TPF:       s.tpf = steps > 0 ? 1 : 0; break;     /* ON to the right, OFF to the left */
    case M_MONITOR:   s.monitor = clamp(s.monitor + steps, 0, 100); break;
    case M_BKIN_DELAY:
        radio_key.delay10 = clamp(radio_key.delay10 + steps, 20, 130);
        radio_ui_keyer_save();
        multi_values();
        return;
    case M_TONE: {                      /* the tone, or in DTCS the code: N codes then R */
        struct tone_cfg c = radio_tone;

        if (c.mode == TONE_DTCS) {
            int k = clamp(tone_dcs_index(c.dcs) + (c.dcs_inv ? TONE_DCS_N : 0) + steps, 0, 2 * TONE_DCS_N - 1);

            c.dcs = tone_dcs_codes[k % TONE_DCS_N];
            c.dcs_inv = k >= TONE_DCS_N;
        } else {
            c.ctcss = clamp(c.ctcss + steps, 0, TONE_CTCSS_N - 1);
        }
        not_now(cp_tune_tone(&c, cp_tune_now()));       /* FM's tone squelch: saved, to the DSP; it keys nothing */
        multi_values();
        return;
    }
    default:          return;
    }
    s.multi_saved = 1;
    settings_set(&s);
    radio_mic_gain = s.mic_gain;        /* to the DSP (radio.c, mic_word) */
    radio_comp_level = s.comp;          /* and COMP's level (comp_word) */
    radio_tx_power = s.rf_power;        /* the drive (radio.c tx_drive_of, issue #14) */
    radio_key.wpm = s.key_wpm;          /* the keyer (radio.c radio_key_poll) */
    radio_key.pitch = s.cw_pitch;
    multi_values();
}

void radio_ui_keyer_save(void)
{
    struct settings s;

    settings_get(&s);
    s.keyer_saved = 1;
    s.key_type = (uint8_t)radio_key.type;
    s.key_reverse = (uint8_t)radio_key.reverse;
    s.key_iambic_a = (uint8_t)radio_key.iambic_a;
    s.key_ratio = (uint8_t)radio_key.ratio10;
    s.key_rise = (uint8_t)radio_key.rise_ms;
    s.key_side = (uint8_t)radio_key.side;
    s.key_bkin = (uint8_t)radio_key.bkin;
    s.key_delay = (uint8_t)radio_key.delay10;
    settings_set(&s);
}

/* Short push for the quick panel. A one second hold on a parameter
 * binds it to the dial until the badge is tapped, the knob is held, or
 * the mode changes. Do not silently restore a power assignment on boot. */
static void multi_assign(int k)
{
    int place=multi_aux?multi_aux+k:multi_place(multi_mode,k);
    if (multi_aux?place==X_WIDTH:
        (!multi_place_live(place) || place==M_TPF || place==M_TONE)) return;
    if (multi_mode!=tuned_mode() || offset_on()) {
        menu_ui_note(P2("请先关闭 RIT 和发射微调","Turn RIT and dTX off first"));
        return;
    }
    multi_release();
    multi_binding=place;
    multi_binding_mode=multi_mode;
    ui_popup_close();
}
static void open_multi_popup(void)
{
    multi_mode = tuned_mode();
    multi_aux=0;
    multi_values();
    multi_counts=0;
    ui_multi_popup_open(multi,multi_adjust,multi_assign,multi_tap);
}

/* ------------------------------------------------- mode and filter popups */

/* "2.4k", "500" */
static const char *bw_text(int hz)
{
    static char text[8];

    if (hz >= 1000)
        lv_snprintf(text, sizeof text, "%d.%dk", hz / 1000, hz % 1000 / 100);
    else
        lv_snprintf(text, sizeof text, "%d", hz);
    return text;
}

/* the filter the radio is on, or the one just asked for */
static int filter_now(void)
{
    return radio_want_filter >= 0 ? radio_want_filter : radio.filter;
}

static int agc_now(void)
{
    return radio_want_agc >= 0 ? radio_want_agc : radio.agc;
}

/* "40M  7.100.000": the band and the frequency, top right in the popups */
static const char *where_text(void)
{
    static char where[32];
    uint32_t hz = tuned();

    format(where, sizeof where, "%s  %lu.%03lu.%03lu", keys[radio_ui_band_key(hz)].name,
           (unsigned long)(hz / 1000000), (unsigned long)(hz / 1000 % 1000),
           (unsigned long)(hz % 1000));
    return where;
}

/* the mode's name on the screen: DSB, ISB, ISB-U, ISB-L in LSB and USB
 * with one chosen (ssb_rx.h) */
static const char *mode_label(int mode)
{
    const char *n = ssb_rx_name(mode, dsp_from_sd);

    return n ? n : fusion_home && (RADIO_MODE_DV(mode) || panel_data_on(mode)) ? p2_mode_name(mode) : mode_names[mode];
}

static void open_mode_popup(void)
{
    p2_show(P2_MODE);
}

/* A FIL label always refers to the stock three. The two wider SSB
 * filters are separate eSSB choices, never FIL4 and FIL5. */
static int filter_width(int mode,int f) { return p2_filter_width(mode,f); }

/* the receive filter's shape bit of @mode (passband.h PASSBAND_SOFT_...),
 * 0 where it has none (RTTY, AM: SHARP only) */
static int shape_bit(int mode)
{
    return mode == RADIO_LSB || mode == RADIO_USB ? PASSBAND_SOFT_SSB
           : mode == RADIO_CW || mode == RADIO_CWR ? PASSBAND_SOFT_CW : 0;
}

static int repaint;

void radio_ui_filter_text(char *out, int size)
{
    int mode = radio.mode, f = filter_now(), n;
    struct settings s;

    if (!radio.rx || mode < 0 || mode >= RADIO_MODES || f < 0) {
        format(out, size, "no filter (%s)", radio.rx && mode >= 0 && mode < RADIO_MODES ? mode_names[mode] : "-");
        return;
    }
    settings_get(&s);
    int slot=radio_filter_slot(mode,f);
    n=slot<0?format(out,size,"%s eSSB:",mode_names[mode]):
             format(out,size,"%s FIL%d:",mode_names[mode],slot+1);
    for (int i = radio_filter_count(mode)>3?2:0; i < radio_filter_count(mode) && n < size; i++) {
        int sl = radio_filter_slot(mode, i);

        n += format(out + n, size - n, " %s%s", bw_text(filter_width(mode, i)),
                    sl >= 0 && panel_if_mode(mode)<FILP_MODES && radio_fil_preset[panel_if_mode(mode)][sl] ? "*" : "");
    }
    struct panel_edges e={0};
    int b=panel_if_mode(mode);
    p2_filter_edges(mode,f,&e);
    if (n < size)
        n += format(out + n, size - n, " | %s | BW %d SFT %d | PBT1 %d PBT2 %d", !shape_bit(mode) ? "-"
                    : radio_shape_of(mode) == PASSBAND_SOFT ? "SOFT" : "SHARP",
                    e.width,e.shift,e.a,e.b);
    if (n < size && b>=0 && b < FILP_MODES)
        format(out + n, size - n, " | kept %d %d %d %d %d", s.fil_preset[b][0], s.fil_preset[b][1],
               s.fil_preset[b][2], s.pbt[b], s.pbt2[b]);
}

#ifdef SBX_FREEDV
/* FreeDV's FIL: its three modes, as the TS popup's tiles */
static void fdv_chosen(int i)
{
    radio_set_fdv_mode(i);
    repaint=1;
}

static void open_fdv_popup(void)
{
    static const char *names[RADIO_FDV_MODES];

    for (int i = 0; i < RADIO_FDV_MODES; i++)
        names[i] = radio_fdv_name(i);
    ui_ts_popup_open(tr(STR_RADIO_FDV), names, RADIO_FDV_MODES, radio_fdv_mode(), where_text(), fdv_chosen);
}
#endif

static void filter_action(int hold)
{
    if (!radio.rx) return;
#ifdef SBX_FREEDV
    if (RADIO_MODE_FDV(radio.mode)) { open_fdv_popup(); return; }
#endif
    if (hold || radio.mode==RADIO_WFM) p2_filter_open();
    else p2_filter_cycle();
}

/* ------------------------------------------------------------ FUNC popup */

/* the tiles: in the analog modes P.AMP, NB, NR, NOTCH, then COMP on the
 * second row (in CW BK-IN there instead, upstream's); in the digital voice
 * modes P.AMP, CALL and HISTORY (NB, NR, NOTCH and COMP are not theirs);
 * SPLIT after them outside the DV modes (txfreq.h). In FM and the DV modes
 * DUP and REV after those (drivers/duplex.h): DUP steps SIMPLEX -> DUP- ->
 * DUP+ (saved), REV listens on the input. In FM TONE in COMP's place
 * (drivers/tone_sql.h): OFF -> TONE -> TSQL -> DTCS (saved) */
enum { F_PREAMP, F_NB, F_NR, F_NOTCH, F_COMP, F_CALL, F_HISTORY, F_BKIN, F_SPLIT, F_DUP, F_REV, F_TONE, F_LOG, F_WX, F_QUARTER, F_AGC, F_VOX, F_MON, F_TBW, F_LIMIT, F_DSQL, F_APRS, F_IGATE, F_COUNT };
static void next_agc(void);
static int split_prepare(int quick);
static void split_store(uint32_t hz);
static int key_vox(void);
static int quarter_ok(int mode);
static const uint16_t preamp_names[RADIO_PREAMPS] = { STR_RADIO_P_AMP1, STR_RADIO_P_AMP2, STR_RADIO_OFF, STR_RADIO_ATT };
static int func_state[F_COUNT];         /* what the popup shows */
static int func_tiles[UI_FUNC_MAX], func_n;     /* the popup's tiles: F_* */

static void func_item(int i, struct ui_func_item *it)
{
    static const uint16_t names[F_COUNT] = { STR_RADIO_P_AMP, STR_RADIO_NB, STR_RADIO_NR, STR_RADIO_NOTCH, STR_RADIO_COMP,
                                             STR_RADIO_CALL, STR_RADIO_HISTORY, STR_RADIO_BK_IN, STR_RADIO_SPLIT,
                                             STR_RADIO_DUP, STR_RADIO_REV, STR_NONE, STR_QSO_LOG, STR_RADIO_WX };
    static char comp[24];
    static const int func[F_NOTCH + 1] = { RADIO_FUNC_PREAMP, RADIO_FUNC_NB, RADIO_FUNC_NR,
                                           RADIO_FUNC_NOTCH };
    static char count[8];
    int v = func_state[i];

    it->name = i == F_PREAMP && v == RADIO_ATT ? tr(STR_RADIO_ATT) : tr_id(names[i]);
    if (i==F_APRS || i==F_IGATE) {
        struct p2_gate_info state;
        p2_gate_read(&state);
        it->enabled=radio.rx && !radio_tx.on && radio.mode==RADIO_FM;
        if (i==F_APRS) {
            it->name="APRS";
            it->on=state.watch;
            it->value=!state.cfg.rx?"OFF":!state.watch?P2("暂停","Paused"):state.manual?"RX + TX":"RX";
        } else {
            it->name="iGate";
            it->on=state.phase==IG_OK || state.phase==IG_RX;
            it->value=!state.connect?"OFF":state.phase==IG_RX?"IS RX":
                state.phase!=IG_OK?"...":state.relay==2 && state.watch?"RF <> IS":state.relay && state.watch?"RF > IS":"APRS-IS";
        }
        return;
    }
    if(i==F_DSQL) {
        static char status[16];
        int q=dv_rx_cfg.dsql;
        it->name="D.SQL";
        it->enabled=radio.rx && !radio_tx.on && radio.mode==RADIO_DV && !hotspot_tuned();
        it->on=q!=DV_DSQL_OFF;
        lv_snprintf(status,sizeof status,"CSQL %02d",(int)dstar_csql_code);
        it->value=q==DV_DSQL_CODE?status:q==DV_DSQL_CALLSIGN?"DSQL":"OFF";
        return;
    }
    if(i==F_LIMIT) {
        static char cap[16];
        lv_snprintf(cap,sizeof cap,"%d%%",tx_guard_max_power());
        it->value=cap;it->name="MAX PWR";it->on=tx_guard_max_power()<100;
        it->enabled=radio.rx && !radio_tx.on;
        return;
    }
    if(i==F_VOX || i==F_MON || i==F_TBW) {
        int m=tuned_mode(), valid=m!=RADIO_WFM && m!=RADIO_CW && m!=RADIO_CWR;
        if(i==F_VOX) valid=tx_guard_vox_mode(m,radio_tx_digital);
        if(i==F_TBW) valid=m==RADIO_USB || m==RADIO_LSB;
        it->name=i==F_VOX?"VOX":i==F_MON?"MONI":"TBW";
        it->enabled=valid && radio.rx && dsp_from_sd && !radio_tx.on;
        it->on=it->enabled && (v || i==F_TBW);
        it->value=!it->enabled?"-":i==F_TBW?(v==0?"WIDE":v==1?"MID":"NAR"):v?"ON":"OFF";
        return;
    }
    if (i==F_QUARTER || i==F_AGC) {
        static const char *const names_agc[]={"FAST","MID","SLOW"};
        it->name=i==F_QUARTER?"1/4":"AGC";
        it->value=i==F_QUARTER?(quarter?"ON":"OFF"):names_agc[agc_now()%3];
        it->on=i==F_QUARTER?quarter:1;
        it->enabled=radio.rx && (i==F_QUARTER?quarter_ok(tuned_mode()):radio_func_ok(RADIO_FUNC_AGC,tuned_mode()));
        return;
    }
    if (i == F_CALL) {
        it->enabled = true;
        it->value = call_ui_show_name(v);
        it->on = v != CALL_SHOW_OFF;
        return;
    }
    if (i == F_COMP) {                  /* SSB's, with our DSP (as stock's: SSB only) */
        struct settings s;

        settings_get(&s);
        it->enabled = radio.rx && dsp_from_sd && (radio.mode == RADIO_LSB || radio.mode == RADIO_USB);
        if (v)
            format(comp, sizeof comp, "%s %d", tr(STR_RADIO_ON), s.comp);
        it->value = v ? comp : tr(STR_RADIO_OFF);
        it->on = v;
        return;
    }
    if (i == F_TONE) {                  /* FM, our DSP's tone squelch (tone_sql.h): OFF TONE TSQL DTCS */
        it->name = "TONE";
        it->enabled = radio.rx && dsp_from_sd && radio.mode == RADIO_FM;
        it->value = v ? tone_mode_name(v) : tr(STR_RADIO_OFF);
        it->on = v != TONE_OFF;
        return;
    }
    if (i == F_BKIN) {                  /* CW, our DSP's keyer: semi break-in */
        it->enabled = radio.rx && dsp_from_sd;
        it->value = v ? tr(STR_RADIO_BK_IN) : tr(STR_RADIO_OFF);
        it->on = v;
        return;
    }
    if (i == F_DUP || i == F_REV) {     /* duplex: what a key-up here would do */
        int from_auto, d = duplex_dir_at(tuned_mode(), tuned(), &from_auto);

        static char shift[20];
        it->name=i==F_DUP?"DUP":"REV";
        int enabled=duplex_mode_ok(tuned_mode()) && duplex_band(tuned())>=0;
        it->enabled = radio.rx && !radio_tx.on && !txfreq_split() && !p2_is_mem() &&
                      (enabled || cp_tune_channel()) &&
                      (i == F_DUP || (d != DUP_SIMPLEX && !cp_tune_channel()));
        if (txfreq_split()) it->value="SPLIT";
        else if (!enabled && !cp_tune_channel()) it->value="-";
        else if (i==F_REV) it->value=d==DUP_SIMPLEX?"OFF":duplex_name(d);
        else if (d==DUP_SIMPLEX) it->value="OFF";
        else {
            unsigned off=duplex_offset_at(tuned());
            lv_snprintf(shift,sizeof shift,"%s%c%u.%04u",from_auto?"A":"",
                        d==DUP_MINUS?'-':'+',off/1000000u,(off/100u)%10000u);
            it->value=shift;
        }
        it->on = i == F_DUP && d != DUP_SIMPLEX;
        return;
    }
    if (i == F_SPLIT) {                 /* transmit on the other VFO (txfreq.h) */
        it->enabled = radio.rx && !radio_tx.on && radio.mode != RADIO_WFM &&
                      !p2_is_mem() && !hotspot_tuned() && tx_guard_cp_vfo();
        it->value = v ? tr(STR_RADIO_ON) : tr(STR_RADIO_OFF);
        it->on = v;
        return;
    }
    if (i == F_HISTORY) {
        lv_snprintf(count, sizeof count, "%d", call_log_count());
        it->enabled = true;
        it->value = count;
        it->on = false;
        return;
    }
    if (i == F_LOG) {                   /* the one-touch entry card (qso_entry.c); keys nothing */
        it->enabled = true;
        it->value = tr(STR_QSO_SAVE);
        it->on = false;
        return;
    }
    if (i == F_WX) {                    /* opens the WEATHER page; keys nothing */
        it->enabled = true;
        it->name = P2("天气/传播","WX / PROP");
        it->value = P2("打开","Open");
        it->on = false;
        return;
    }
    it->enabled = radio.rx && radio_func_ok(func[i], radio.mode);
    if (i == F_PREAMP) {
        it->name="P.AMP/ATT";
        it->value = tr_id(preamp_names[v]);
        it->on = v != RADIO_PAMP_OFF;
    } else {
        it->name=i==F_NOTCH?"NOTCH":i==F_NB?"NB":"NR";
        it->value=v ? (i==F_NOTCH?(v==2?"MN":"AN"):"ON") : "OFF";
        it->on = v;
    }
}

/* Short/long taps on DUP mirror the radio. In the spare row show the
 * actual frequency the voice path would request (including dTX).
 * The display never authorises TX. The guard checks again on PTT. */
static int preview_plan(uint32_t hz,int m,struct duplex_tx *d,uint32_t *tx)
{
    duplex_plan(TXG_SRC_MIC,m,hz,hz,d);
    int rit=radio_want_rit==RADIO_RIT_NONE?radio.rit:radio_want_rit;
    return d->ok && txfreq_plan(TXG_SRC_MIC,m,hz,d->tx_hz,rit,tx)==TXF_OK;
}
static void func_preview(void)
{
    if (!ui_func_is_open()) return;
    uint32_t hz=tuned(),tx=0;
    int m=tuned_mode();
    if (!duplex_mode_ok(m) || duplex_band(hz)<0 || txfreq_split() || !tx_guard_cp_vfo() || p2_is_mem() || hotspot_tuned()) {
        ui_func_preview("DUP / OFFSET",txfreq_split()?P2("请先关闭 SPLIT","Turn SPLIT off first"):
                        m==RADIO_FM?P2("请选择中继频段的 VFO","Use VFO in a repeater band"):
                        P2("请在中继频段选择 FM 或数字语音 VFO","Select FM or DV on a repeater band in VFO"),1);
        return;
    }
    struct duplex_tx d;
    int ok=preview_plan(hz,m,&d,&tx);
    char text[64];
    unsigned off=duplex_offset_at(hz);
    if (ok) lv_snprintf(text,sizeof text,m==RADIO_FM?"%s %u.%04u  TX %u.%03u.%03u":"%s  %u.%04u MHz      TX  %u.%03u.%03u",
                      d.dir==DUP_SIMPLEX?"OFF":duplex_name(d.dir),off/1000000u,(off/100u)%10000u,
                      tx/1000000u,(tx/1000u)%1000u,tx%1000u);
    else lv_snprintf(text,sizeof text,"TX  ---");
    int warn=!ok || tx_guard_freq(tx,m,0)!=TXG_OK;
    ui_func_preview(text,warn?P2("预计发射频率超出本机频段","TX outside radio band plan"):
                        m==RADIO_FM?P2("转 MULTI 调频差 · 点按输入 MHz","MULTI or tap to edit MHz"):
                        P2("转动 MULTI 调频差 · 点此输入数值","Turn MULTI for offset or tap here to enter it"),warn);
}
static void func_refresh(void)
{
    if (!ui_func_is_open()) return;
    func_preview();
    func_state[F_DUP]=duplex_get();
    func_state[F_SPLIT]=txfreq_split();
    for (int t=0;t<func_n;t++) {
        struct ui_func_item it;
        func_item(func_tiles[t],&it);
        ui_func_popup_set(t,&it);
    }
}
static void func_held(int tile)
{
    int op=func_tiles[tile];
    if (op==F_DSQL) { p2_csql_open(func_refresh); return; }
    if (op==F_DUP) { p2_offset_open(func_refresh); return; }
    if (!radio.rx || radio_tx.on || radio.mode!=tuned_mode() || !ui_func_is_open()) return;
    multi_mode=tuned_mode();
    if (op==F_PREAMP && radio_func_ok(RADIO_FUNC_PREAMP,radio.mode)) {
        radio_want_preamp=func_state[op]=RADIO_ATT;
        func_refresh();
        return;
    }
    if (op==F_SPLIT && !txfreq_split() && !p2_is_mem() && !hotspot_tuned() &&
        !cp_tune_keying() && tx_guard_cp_vfo() && split_prepare(1)) {
        txfreq_split_from(tuned());
        txfreq_set_split(1);
        txfreq_keep();
        func_refresh();
        return;
    }
    if (!dsp_from_sd) return;
    if (op==F_NB) adjust_open(X_NB);
    else if (op==F_NR) adjust_open(X_NR);
    else if (op==F_NOTCH && (panel_notch_modes(multi_mode)&2)) {
        if (panel_notch_modes(multi_mode)==3) panel_notch_preferred=2;
        radio_want_notch=1;
        adjust_open(X_POS);
    } else if (op==F_AGC) agc_show();
    else if (op==F_VOX) adjust_open(X_GAIN);
    else if (op==F_BKIN) adjust_open(X_BK);
    else if (op==F_TBW) menu_ui_show(P_TONE);
    else if (op==F_MON || op==F_TONE || op==F_COMP) {
        int place=op==F_MON?M_MONITOR:op==F_TONE?M_TONE:M_COMP;
        for(int k=0;k<UI_MULTI_PLACES;k++) if (multi_place(multi_mode,k)==place) {
            open_multi_popup();
            ui_multi_popup_select(k);
            return;
        }
    }
}

/* a touch steps the function on; the radio task carries it out */
static void func_tapped(int tile)
{
    struct ui_func_item it;
    int i = func_tiles[tile];

    if (i==F_APRS || i==F_IGATE) {
        /* Opening these controls must not enable an RF or network service. */
        if (radio.rx && !radio_tx.on && radio.mode==RADIO_FM) {
            ui_popup_close();
            menu_ui_launch(P_APRS_PLUS,i==F_APRS?"setup":"igate");
        }
        return;
    }
    if (i==F_DSQL) { p2_csql_cycle(); func_refresh(); return; }
    if (i==F_VOX || i==F_MON || i==F_TBW || i==F_LIMIT || i==F_NOTCH) {
        if (!radio.rx || radio_tx.on || radio.mode!=tuned_mode()) return;
        if (i==F_VOX) { key_vox(); func_state[i]=vox_on(); }
        else if (i==F_MON) {
            struct adjust_step change={M_MONITOR,1};
            settings_update(adjust_setting,&change);
            struct settings s; settings_get(&s);
            func_state[i]=voice_set_monitor(&s);
        } else if (i==F_TBW) {
            func_state[i]=voice_set_next_tbw(func_state[i]);
            voice_set_req=VOICE_REQ(VOICE_REQ_TBW,0,func_state[i]);
        } else if (i==F_LIMIT) {
            struct settings s; settings_get(&s);
            tx_enable_next_max(&s); settings_set(&s);
        } else {
            int mask=dsp_from_sd?panel_notch_modes(radio.mode):1;
            int k=func_state[i];
            k=mask==3?(k+1)%3:k?0:mask;
            if (mask==3 && k) panel_notch_preferred=k;
            func_state[i]=k;
            radio_want_notch=k!=0;
        }
        func_item(i,&it);
        ui_func_popup_set(tile,&it);
        return;
    }
    if (i==F_AGC || i==F_QUARTER) {
        if (i==F_AGC) next_agc();
        else quarter=!quarter;
        func_item(i,&it);
        ui_func_popup_set(tile,&it);
        return;
    }
    if (i == F_HISTORY) {
        call_ui_history_open();         /* closes the popup */
        return;
    }
    if (i == F_LOG) {                   /* the entry card, filled from the radio; keys nothing */
        qso_offer_from_radio();
        return;
    }
    if (i == F_WX) {                    /* the WEATHER page (closes the popup) */
        menu_ui_show(P_WEATHER);
        return;
    }
    if (i == F_DUP) {                   /* SIMPLEX -> DUP- -> DUP+, saved (duplex_store) */
        if (p2_is_mem()) return;
        if (txfreq_split() || cp_tune_keying() || not_now(cp_tune_stay()))
            return;
        if (cp_tune_channel()) {        /* its own shift, or SIMPLEX by hand: talk around */
            if (duplex_by_hand())
                duplex_clear();
            else
                duplex_set(DUP_SIMPLEX);
            func_refresh();
            return;
        }
        int dir=duplex_dir_at(tuned_mode(),tuned(),0);
        if (hotspot_tuned() || not_now(cp_tune_offset(cp_tune_now(),tuned(),tuned_mode(),
                                    (dir+1)%DUP_N,duplex_offset(duplex_band(tuned()))))) return;
        func_state[i]=duplex_get();
    } else if (i == F_REV) {            /* the input: tuned, the direction swapped; saved with the frequency */
        uint32_t to;
        int d;

        if (!p2_is_mem() && duplex_reverse(tuned_mode(), tuned(), &to, &d) == 0) {
            if (not_now(cp_tune_dup_rev(tuned_mode(), to, d, cp_tune_now())))
                return;
            func_state[F_DUP] = duplex_get();
        }
    } else if (i == F_CALL) {
        func_state[i] = (func_state[i] + 1) % CALL_SHOW_N;
        call_ui_set_show(func_state[i]);
    } else if (i == F_PREAMP) {
        func_state[i] = func_state[i]==RADIO_ATT ? RADIO_PAMP_OFF : (func_state[i]+1)%3;
        radio_want_preamp = func_state[i];
    } else if (i == F_TONE) {           /* OFF -> TONE -> TSQL -> DTCS -> OFF */
        struct tone_cfg c = radio_tone;

        c.mode = (c.mode + 1) % TONE_MODES;
        if (not_now(cp_tune_tone(&c, cp_tune_now())))
            return;
        func_state[i] = c.mode;
    } else {
        if (i==F_SPLIT && (radio_tx.on || !radio.rx || cp_tune_keying() ||
            !tx_guard_cp_vfo() || p2_is_mem() || hotspot_tuned() ||
            (!func_state[i] && !split_prepare(0)))) return;
        if (i == F_SPLIT && not_now(cp_tune_stay()))
            return;
        func_state[i] = !func_state[i];
        if (i == F_NB)
            radio_want_nb = func_state[i];
        else if (i == F_NR)
            radio_want_nr = func_state[i];
        else if (i == F_COMP) {
            struct settings s;

            settings_get(&s);
            s.comp_on = (uint8_t)func_state[i];
            settings_set(&s);
            radio_comp_on = func_state[i];      /* to the DSP (radio.c comp_word) */
        } else if (i == F_BKIN) {
            radio_key.bkin = func_state[i];     /* radio.c radio_key_poll */
            radio_ui_keyer_save();
        } else if (i == F_SPLIT) {
            if (func_state[i])
                txfreq_split_from(tuned());     /* the other VFO: kept in this band, else from here */
            txfreq_set_split(func_state[i]);
            txfreq_keep();
            LOGI("SPLIT %s, TX %lu Hz", func_state[i] ? "on" : "off", (unsigned long)txfreq_split_hz());
        }
    }
    if (i==F_SPLIT || i==F_DUP || i==F_REV) func_refresh();
    else {
        func_item(i,&it);
        ui_func_popup_set(tile,&it);
    }
}

static void open_func_popup(void)
{
    struct ui_func_item items[UI_FUNC_MAX];

    func_state[F_PREAMP] = radio.preamp;
    func_state[F_NB] = radio.nb;
    func_state[F_NR] = radio.nr;
    struct settings s;
    settings_get(&s);
    func_state[F_MON]=voice_set_monitor(&s);
    func_state[F_TBW]=voice_set_tbw(&s);
    func_state[F_VOX]=vox_on();
    func_state[F_NOTCH] = dsp_from_sd?panel_notch_kind(tuned_mode(),radio.notch):radio.notch;
    func_state[F_COMP] = radio_comp_on;
    func_state[F_BKIN] = radio_key.bkin;
    func_state[F_CALL] = call_ui_show();
    func_state[F_DUP] = duplex_get();
    func_state[F_SPLIT] = txfreq_split();
    func_state[F_TONE] = radio_tone.mode;
    func_n = 0;
    if (RADIO_MODE_DV(tuned_mode())) {
        func_tiles[func_n++] = F_PREAMP;
        func_tiles[func_n++] = F_CALL;
        func_tiles[func_n++] = F_HISTORY;
        if(tuned_mode()==RADIO_DV) func_tiles[func_n++]=F_DSQL;
    } else {
        /* IM 2-6, keep the same slots as the mode changes. */
        int m=tuned_mode(),cw=m==RADIO_CW || m==RADIO_CWR;
        func_tiles[func_n++]=F_PREAMP;
        func_tiles[func_n++]=F_AGC;
        func_tiles[func_n++]=F_NOTCH;
        func_tiles[func_n++]=F_NB;
        func_tiles[func_n++]=F_NR;
        func_tiles[func_n++]=F_SPLIT;
        func_tiles[func_n++]=cw?F_BKIN:F_VOX;
        func_tiles[func_n++]=m==RADIO_FM?F_TONE:F_COMP;
        func_tiles[func_n++]=quarter_ok(m)?F_QUARTER:F_TBW;
        func_tiles[func_n++]=F_MON;
    }
    int first2=func_n;
    func_tiles[func_n++] = F_DUP;
    func_tiles[func_n++] = F_REV;
    func_tiles[func_n++] = F_LIMIT;
    func_tiles[func_n++] = F_LOG;
    func_tiles[func_n++] = F_WX;
    if (tuned_mode()==RADIO_FM) {
        func_tiles[func_n++]=F_APRS;
        func_tiles[func_n++]=F_IGATE;
    }
    for (int t = 0; t < func_n; t++)
        func_item(func_tiles[t], &items[t]);
    ui_func_popup_open(items,func_n,first2,where_text(),func_tapped,func_held);
    func_preview();
}

/* the AGC key: FAST -> MID -> SLOW -> FAST */
static void next_agc(void)
{
    if (radio.rx && radio_func_ok(RADIO_FUNC_AGC, radio.mode))
        radio_want_agc = (agc_now() + 1) % 3;
}

/* ------------------------------------------------------------ band popup */

/* a band key: where it was left (SETTINGS.BIN), else its default */
static void keep_band(void)
{
    if (radio.rx && !radio_tx.on && tx_guard_cp_vfo() && !hotspot_tuned() && !p2_is_mem())
        p2_bank_track(tuned(),tuned_mode());
}
void p2_go_register(int k,int slot)
{
    if (k<0 || k>=UI_BAND_KEYS || slot<0 || slot>=P2_SLOTS || radio_tx.on)return;
    keep_band();
    uint32_t hz=keys[k].hz;
    int m=keys[k].mode;
    struct p2_slot s;
    if (p2_bank_get(k,slot,&s)){
        hz=s.hz;
        m=s.mode;
    } else if (radio_ui_band_key(tuned())==k) {
        hz=tuned();
        m=tuned_mode();
    } else if (slot==0) {
        /* Slot 1 starts at the last P1 station, if one was saved. */
        uint32_t saved;
        uint8_t sm;
        SETTINGS_FIELD(band_hz[k],&saved);
        SETTINGS_FIELD(band_mode[k],&sm);
        if(saved && radio_can_tune(saved) && radio_ui_band_key(saved)==k) {
            hz=saved;
            if(sm)m=sm-1;
        }
    }
    if(!radio_mode_ok(m,hz))m=default_mode(hz);
    if(!radio_mode_ok(m,hz))return;
    p2_leave_mem();
    p2_bank_select(k,slot);
    p2_bank_track(hz,m);
    radio_request(hz,m);
}
static void band_chosen(int k)
{
    p2_go_register(k,p2_bank_slot(k));
}
int p2_try_entry(uint32_t hz)
{
    if(radio_tx.on || !radio_can_tune(hz) || !radio_mode_ok(tuned_mode(),hz))return 0;
    keep_band();
    p2_leave_mem();
    if(hz%10 && fine_ok(tuned_mode()))fine_hz=1;
    radio_request(hz,-1);
    return 1;
}
int p2_try_split(int32_t khz)
{
    uint32_t rx=tuned();
    int band=tx_guard_band_of(rx,rx);
    if(p2_is_mem() || !radio.rx || !tx_guard_cp_vfo() || cp_tune_keying() || hotspot_tuned()) return 0;
    if(!khz||khz>9999||khz< -9999||band<0||radio_tx.on||RADIO_MODE_DV(tuned_mode()))return 0;
    int32_t target=(int32_t)rx+khz*1000;
    if(target<=0 || !radio_can_tune(target) || tx_guard_band_of(target,target)!=band ||
        !radio_mode_ok(tuned_mode(),target) || not_now(cp_tune_stay()) || txfreq_set_split_hz(target))return 0;
    txfreq_set_split(1);
    split_store(target);
    txfreq_keep();
    return 1;
}
int p2_try_memory(int ch)
{
    struct mem_ch c;
    if(radio_tx.on||!tx_guard_cp_vfo()||hotspot_tuned()||txfreq_split()||
       ch<1||ch>MEM_N||!memory_get(ch-1,&c)||!radio_can_tune(c.hz)||!radio_mode_ok(c.mode,c.hz))return 0;
    keep_band();
    if(calling.index)call_back(0);
    if(vm_state.on_mem) {
        int prior=vm_vfo.fm_filter;
        mem_extra_vfo_back(&vm_vfo);
        mem_extra_vfo_save(&vm_vfo,&c);
        vm_vfo.fm_filter=prior;
        vm_state.ch=ch-1;
    } else {
        struct vm_act a;
        if(vm_toggle(&vm_state,tuned(),tuned_mode(),1,c.hz,c.mode,ch-1,&a)!=VM_TO_MEM)return 0;
        mem_extra_vfo_save(&vm_vfo,&c);
    }
    radio_request(c.hz,c.mode);
    if(mem_extra_apply(&c))menu_ui_note(tr(STR_MEM_SHIFT_NOT_SET));
    return 1;
}

int radio_ui_band_named(const char *name)
{
    for (int i = 0; i < UI_BAND_KEYS; i++) {
        const char *a = keys[i].name, *b = name;

        while (*a && *b && (*b >= 'a' && *b <= 'z' ? *b - 'a' + 'A' : *b) == *a)
            a++, b++;
        if (!*a && !*b)
            return i;
    }
    return -1;
}

void radio_ui_band_go(int k)
{
    if (k >= 0 && k < UI_BAND_KEYS)
        band_chosen(k);
}

/* Take one snapshot for the whole grid. No fetch, SD I/O or retune
 * takes place in the band picker. The local solar elevation selects
 * N0NBH's row; lack of time, site or fresh data stays grey. */
struct band_report {
    struct hf_ref hf;
    struct vu_ref vu;
    int period, near;
    uint32_t utc;
};

static void band_snapshot(struct band_report *b)
{
    struct settings s;
    struct vu_site here;
    char grid[7];
    struct saved_place site;
    int fix = p2_place_effective(&site) != SITE_NONE;
    int32_t lat = site.lat_e6, lon = site.lon_e6;
    settings_get(&s);
    memcpy(grid, s.ft8_grid, 6);
    grid[6] = 0;
    b->utc = utc_clock_unix();
    b->period = hf_ref_get(&b->hf) && hf_fresh(&b->hf, b->utc)
              ? hf_period(b->utc, fix, lat, lon, grid) : -1;
    b->near = vu_get(&b->vu) && vu_site_of(fix, lat, lon, grid, &here) && vu_near(here, b->vu.site);
}

static int band_level(const struct band_report *b, uint32_t hz, int *source)
{
    int g = hf_group(hz);
    *source = VU_NONE;
    if (g >= 0)
        return b->period >= 0 ? b->hf.level[b->period][g] : HF_UNKNOWN;
    return b->near ? vu_grade(&b->vu, b->utc, vu_band(hz), source) : HF_UNKNOWN;
}

static lv_obj_t *hf_key, *hf_label, *hf_line, *hf_name;
static int hf_last_key;
static uint32_t hf_tick;

void p2_go_report(void)
{
    uint32_t hz=tuned();
    menu_ui_launch(P_WEATHER,hz>=50000000u?"tab=vu":"tab=hf");
}

static void band_panel_update(uint32_t hz)
{
    int key = radio_ui_band_key(hz), src;
    uint32_t tick = lv_tick_get();
    if (!hf_key || (key == hf_last_key && tick - hf_tick < 3000u))
        return;
    hf_tick = tick;
    hf_last_key = key;
    struct band_report b;
    band_snapshot(&b);
    int level = band_level(&b, hz, &src);
    const char *label=level==3?P2("良好","Good"):level==2?P2("一般","Fair"):
                      level==1?P2("较差","Poor"):P2("未知","N/A");
    lv_label_set_text(hf_name,vu_band(hz)==VU_60M?"60M":key==KEY_GENE?P2("通用","GENE"):keys[key].name);
    lv_label_set_text(hf_label,label);
    lv_obj_set_style_text_color(hf_label,level?lv_color_hex(hf_colour(level)):ui_c(F_SUB),0);
    lv_obj_set_style_bg_color(hf_line,lv_color_hex(hf_colour(level)),0);
}

static void open_band_view(int direct)
{
    keep_band();
    struct ui_band_item items[UI_BAND_KEYS];
    struct band_report report;
    int src;
    band_snapshot(&report);

    for (int i = 0; i < UI_BAND_KEYS; i++) {
        items[i].name = keys[i].key;
        items[i].enabled = radio_can_tune(keys[i].hz);
        items[i].level = (uint8_t)band_level(&report, keys[i].hz, &src);
        items[i].colour = i == KEY_GENE || i == 3 || i == 7 ? 0 : hf_colour(items[i].level);
    }
    p2_bands_open(items, radio_ui_band_key(tuned()), tuned(), tuned_mode(), direct);
}
static void open_band_popup(void)
{
    open_band_view(0);
}

/* a touch on the frequency, as stock: the MHz digits, the band popup; the
 * kHz digits, TS on/off, and held, the TS popup */
static void on_freq(lv_event_t *e)
{
    lv_obj_t *f = lv_event_get_target(e);
    lv_point_t p;
    lv_area_t a;
    int x, gesture=ui_press(e);
    if (!gesture) return;
    int held=gesture==UI_PRESS_HOLD;

    lv_indev_get_point(lv_indev_active(), &p);
    lv_obj_get_coords(f, &a);
    x = p.x - a.x1;
    if (x < ui_freq_mhz_width(f) + 4) {
        if (!held)
            open_band_popup();
    } else if (x < ui_freq_khz_end(f) + 4) {
        if (held) {
            open_ts_popup();
        } else {
            ts_toggle();
            repaint=1;
        }
    } else if(held && fusion_home && fine_ok(tuned_mode())) {
        fine_hz=!fine_hz;
        repaint=1;
    }
}

/* in "7.074.00", the index of the digit a tuning step of @step Hz moves
 * (its highest: 8.33 kHz the 1 kHz digit), as freq.c; -1 none (under 10 Hz) */
static int step_digit(const char *text, uint32_t step)
{
    static const uint32_t steps[] = { 1000000, 100000, 10000, 1000, 100, 10 };
    int k = -1, dot1, dot2;

    for (int i = 5; i >= 0; i--)
        if (step >= steps[i])
            k = i;
    if (k < 0 || step > 9999999)
        return -1;
    for (dot1 = 0; text[dot1] && text[dot1] != '.'; dot1++)
        ;
    for (dot2 = dot1 + 1; text[dot2] && text[dot2] != '.'; dot2++)
        ;
    return k == 0 ? dot1 - 1 : k <= 3 ? dot1 + k : dot2 + k - 3;
}

/* "1.1 W" from mW */
static void watts(char *t, int size, int mw)
{
    lv_snprintf(t, size, "%d.%d W", mw / 1000, mw % 1000 / 100);
}

/* The PA's protection on the screen (ui/warn.c): while it holds the power
 * under RF POWER's, a bubble says why and what is left ("SWR 3.2: power
 * reduced", "10 W -> 1.1 W") and a tag says "SWR" or "PA", until a second
 * after it lets go; a transmission it ended, three seconds. A high SWR at
 * a power too low to fold back (SWR_WARN for 0.3 s, until under
 * SWR_CLEAR) is said too: the antenna may be off. */
#define SWR_WARN  30
#define SWR_CLEAR 25
volatile int radio_ui_warn_test;

/* an SWR x 10 as shown: "3.2", "23" from 10 up, ">99" for a total
 * reflection (radio_tx_swr_x10's 999: too much to work out), "?" none */
static const char *swr_text(int swr)
{
    static char t[8];

    if (swr < 0)
        return "?";
    if (swr >= 999)
        return ">99";
    if (swr >= 100)
        lv_snprintf(t, sizeof t, "%d", (swr + 5) / 10);
    else
        lv_snprintf(t, sizeof t, "%d.%d", swr / 10, swr % 10);
    return t;
}

/* the warning's tag: "SWR 3.2" (@swr x 10), or with @swr -2 the PA's
 * current, "PA 2.8A" */
static const char *swr_tag(int swr, int ma)
{
    static char t[16];

    if (swr == -2)
        lv_snprintf(t, sizeof t, tr(STR_RADIO_PA_A), ma / 1000, ma % 1000 / 100);
    else
        lv_snprintf(t, sizeof t, tr(STR_RADIO_SWR), swr_text(swr));
    return t;
}

static void tx_warning(void)
{
    static unsigned trips;
    static TickType_t until;            /* the bubble stays till then */
    static TickType_t high_since;       /* the SWR over SWR_WARN since, 0 not */
    static int high;                    /* ... said */
    TickType_t now = xTaskGetTickCount();
    char a[40], b[40], w1[12], w2[12];
    int swr = radio_tx.on ? radio_tx_swr : -1;

    if (swr >= SWR_WARN) {
        if (!high_since)
            high_since = now;
        if (now - high_since >= pdMS_TO_TICKS(300))
            high = 1;
    } else {
        high_since = 0;
        if (swr < SWR_CLEAR)
            high = 0;
    }

    if (radio_ui_warn_test) {           /* "ui warn": made-up figures */
        radio_ui_warn_test = 0;
        ui_warn_show(tr(STR_RADIO_SWR_3_2_POWER), "10.0 W  ->  1.1 W", tr(STR_RADIO_SWR_3_2));
        until = now + pdMS_TO_TICKS(5000);
        return;
    }
    if (radio_tx_trips != trips) {
        trips = radio_tx_trips;
        lv_snprintf(a, sizeof a, tr(STR_RADIO_TX_STOPPED), (const char *)radio_tx_tripped);
        ui_warn_show(a, tr(STR_RADIO_THE_PA_DREW_TOO), tr(STR_RADIO_PA));
        until = now + pdMS_TO_TICKS(3000);
        return;
    }
    if (radio_tx_fold != RADIO_FOLD_NONE && radio_tx.on) {
        int swr = radio_tx_fold_swr, ma = radio_tx_fold_ma, po = radio_tx_po_mw(radio.band, radio_tx.now[0]);

        if (radio_tx_fold == RADIO_FOLD_SWR) {
            lv_snprintf(a, sizeof a, tr(STR_RADIO_SWR_POWER_REDUCED), swr_text(swr));
        } else {
            lv_snprintf(a, sizeof a, tr(STR_RADIO_PA_A_POWER_REDUCED), ma / 1000, ma % 1000 / 100);
        }
        watts(w1, sizeof w1, tx_guard_power(radio_tx_power) * 100);     /* RF POWER of 10 W, as held */
        if (po >= 0) {
            watts(w2, sizeof w2, po);
            lv_snprintf(b, sizeof b, "%s  ->  %s", w1, w2);
        } else {
            lv_snprintf(b, sizeof b, tr(STR_RADIO_UNDER_THE_ASKED_FOR), w1);
        }
        ui_warn_show(a, b, swr_tag(radio_tx_fold == RADIO_FOLD_SWR ? swr : -2, ma));
        until = now + pdMS_TO_TICKS(1000);
        return;
    }
    if (high) {                         /* high, but the power too low to fold back */
        int po = radio_tx_po_mw(radio.band, radio_tx.now[0]);

        lv_snprintf(a, sizeof a, tr(STR_RADIO_SWR_CHECK_THE_ANTENNA), swr_text(swr));
        if (po >= 0) {
            watts(w2, sizeof w2, po);
            lv_snprintf(b, sizeof b, tr(STR_RADIO_LOW_ENOUGH_NOT_REDUCED), w2);
        } else {
            lv_snprintf(b, sizeof b, tr(STR_RADIO_LOW_POWER_NOT_REDUCED));
        }
        ui_warn_show(a, b, swr_tag(swr, 0));
        until = now + pdMS_TO_TICKS(1000);
        return;
    }
    if (radio_tx.on && web_ptt_keyed()) {   /* the web page's PTT holds the transmitter (web_ptt.h) */
        ui_warn_show(tr(STR_RADIO_WEB_PTT), tr(STR_RADIO_WEB_PTT_NOTE), tr(STR_RADIO_WEB_PTT));
        until = now + pdMS_TO_TICKS(300);
        return;
    }
    if (until && (int32_t)(now - until) >= 0) {
        until = 0;
        ui_warn_hide();
    }
}

/* The filter chip (the layout's "filter_chip"; 0 none) and whether it
 * shows a PBT shift: then its text is longer ("2.4k -1200"), so smaller
 * and without the picture; -1 not set yet */
static lv_obj_t *filter_chip;
static const lv_font_t *chip_font;      /* the layout's for it */
static int chip_shifted = -1;

static void filter_chip_shifted(int on)
{
    const lv_font_t *font;

    if (!filter_chip || on == chip_shifted)
        return;
    chip_shifted = on;
    font = on ? p2_font(14) : chip_font;
    lv_obj_set_style_text_font(filter_chip, font, 0);
    lv_obj_set_style_pad_left(filter_chip, on ? 2 : 20, 0);
    lv_obj_set_style_pad_right(filter_chip, on ? 2 : 0, 0);
    lv_obj_set_style_pad_top(filter_chip,
                             (lv_obj_get_height(filter_chip) - lv_font_get_line_height(font)) / 2, 0);
    lv_obj_invalidate(filter_chip);
}

/* the filter chip's picture: a passband (a trapezoid) at its left, in
 * the chip's text colour; none with a PBT shift shown */
static void draw_filter_icon(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    lv_draw_line_dsc_t d;
    lv_area_t a;
    int x, y;
    static const int8_t pt[4][2] = { { 0, 9 }, { 4, 0 }, { 12, 0 }, { 16, 9 } };

    if (chip_shifted > 0)
        return;
    lv_obj_get_coords(o, &a);
    x = a.x1 + 8;
    y = (a.y1 + a.y2) / 2 - 4;
    lv_draw_line_dsc_init(&d);
    d.color = lv_obj_get_style_text_color(o, 0);
    d.width = 2;
    d.round_start = d.round_end = 1;
    for (int i = 0; i < 3; i++) {
        d.p1.x = x + pt[i][0], d.p1.y = y + pt[i][1];
        d.p2.x = x + pt[i + 1][0], d.p2.y = y + pt[i + 1][1];
        lv_draw_line(lv_event_get_layer(e), &d);
    }
}

/* the same on the one-line frequency (EXPD), "438.500.00": up to the
 * first dot the MHz, up to the second the kHz */
static void on_freq_line(lv_event_t *e)
{
    lv_obj_t *l = lv_event_get_target(e);
    const char *text = lv_label_get_text(l);
    int gesture=ui_press(e);
    if (!gesture) return;
    int held=gesture==UI_PRESS_HOLD, dots=0;
    lv_point_t p;
    uint32_t at;

    lv_area_t a;

    lv_indev_get_point(lv_indev_active(), &p);
    lv_obj_get_coords(l, &a);
    p.x -= a.x1;                        /* the label's own coordinates */
    p.y = lv_area_get_height(&a) / 2;   /* its line, though touched just above or below */
    at = lv_label_get_letter_on(l, &p, false);
    for (uint32_t i = 0; text[i] && i < at; i++)
        dots += text[i] == '.';
    if (dots == 0) {
        if (!held)
            open_band_popup();
    } else if (dots == 1) {
        if (held) {
            open_ts_popup();
        } else {
            ts_toggle();
            repaint=1;
        }
    } else if (held && fusion_home && fine_ok(tuned_mode())) {
        fine_hz=!fine_hz;
        repaint=1;
    }
}

/* the CENT/FIX key or the scope's CENTER chip: the other one (from what
 * was just asked, if the radio task has not taken it yet) */
static struct {
    int speed,marker,scroll,mini,ref_valid,ref_band,ref2;
    int preset,band,center,restored,outside;
    uint32_t line,lo,hi,prior_lo,prior_hi;
} detail;
static int scope_input(const struct input_event *e);
static void scope_touch(lv_event_t *e);
static int scope_fix_now(void)
{
    if (detail.scroll) return detail.scroll==2;
    return radio_want_scope_fix>=0 ? radio_want_scope_fix : radio.scope_fix;
}
static void scope_publish(int fix,int width,uint32_t lo,uint32_t hi)
{
    taskENTER_CRITICAL();
    radio_want_scope_fix=fix;
    radio_want_scope_clear=hi<=lo;
    radio_want_scope_khz=hi>lo?-1:width;
    radio_want_scope_lo=lo;
    radio_want_scope_hi=hi;
    taskEXIT_CRITICAL();
}
static void scope_pin(uint32_t lo,uint32_t hi)
{
    detail.lo=lo; detail.hi=hi;
    scope_publish(1,-1,lo,hi);
}
static void scope_window_at(uint32_t hz,int khz)
{
    uint32_t span=(uint32_t)clamp(khz,1,radio_scope_max_khz())*1000u;
    uint32_t lo=hz>span/2?hz-span/2:0;
    scope_pin(lo,lo+span);
}
static void scope_center(int khz)
{
    detail.preset=0;
    detail.center=clamp(khz,1,radio_scope_max_khz());
    p2_edge_mode(0,detail.center);
    if (detail.scroll==1) scope_window_at(rx_hz(),detail.center);
    else scope_publish(0,detail.center,0,0);
}
static void scope_edge_apply(int advance)
{
    int k=p2_edge_band(tuned());
    uint32_t l,h;
    int index=p2_edge_read(k,-1,&l,&h);
    if (index<0) {
        detail.preset=0;
        if (detail.scroll==2) scope_window_at(rx_hz(),radio.scope_khz);
        else scope_publish(1,-1,0,0);
        return;
    }
    if (advance) {
        index=(index+1)%P2_EDGE_N;
        if (p2_edge_read(k,index,&l,&h)<0 || !p2_edge_write(k,index,l,h)) return;
    }
    detail.band=k;
    detail.preset=index+1;
    detail.prior_lo=l*1000u;
    detail.prior_hi=h*1000u;
    if (detail.center<1) detail.center=50;
    p2_edge_mode(1,detail.center);
    uint32_t rx=rx_hz();
    if (detail.scroll==2 && (rx<detail.prior_lo || rx>=detail.prior_hi))
        scope_window_at(rx,(int)(h-l));
    else scope_pin(detail.prior_lo,detail.prior_hi);
}
static void scope_reconcile(uint32_t rx)
{
    if (!radio.rx || !rx || radio_tx.on) return;
    if (!detail.restored) {
        int f=p2_edge_last(&detail.center);
        if (f==-2) return;
        detail.restored=1;
        if (f>0) scope_edge_apply(0);
        if (!f) scope_center(detail.center);
        if (f<0) detail.center=radio.scope_khz;
    }
    if (radio_want_scope_hi || radio_want_scope_fix>=0) return;
    if (detail.preset && scope_fix_now() && p2_edge_band(tuned())!=detail.band)
        scope_edge_apply(0);
    else if (detail.scroll && (rx<detail.lo || rx>=detail.hi))
        scope_window_at(rx,radio.scope_khz);
}
static void scroll_end(void)
{
    int was=detail.scroll;
    detail.scroll=0;
    if (was==1) scope_center(detail.center);
    if (was==2) scope_publish(1,-1,detail.prior_lo,detail.prior_hi);
}
static void scope_scroll(void)
{
    if (detail.scroll) { scroll_end(); return; }
    if (scope_fix_now()) {
        detail.scroll=2;
        if (detail.preset) { scope_edge_apply(0); return; }
        detail.prior_hi=radio.scope_hi; detail.prior_lo=radio.scope_lo;
        if (radio.scope_hi>radio.scope_lo) {
            detail.hi=radio.scope_hi; detail.lo=radio.scope_lo;
        } else scope_window_at(rx_hz(),radio.scope_khz);
    } else {
        detail.scroll=1;
        scope_center(radio_want_scope_khz>0?radio_want_scope_khz:radio.scope_khz);
    }
}
static void scope_mode_tapped(void)
{
    if (detail.scroll) { scroll_end(); return; }
    if (scope_fix_now()) scope_center(detail.center>0?detail.center:50);
    else {
        detail.center=radio_want_scope_khz>0?radio_want_scope_khz:radio.scope_khz;
        scope_edge_apply(0);
    }
}

/* The scope on the main screen or not, as stock: M.SCOPE turns it on and
 * off, EXIT (nothing else open) takes it away. Off, the screen shows the
 * frequency and the meter alone. */
static int scope_on = 1;

static void scope_show(int on)
{
    scope_on = !!on;
    if (!scope)
        return;
    if (fusion_home) ui_scope_set_geometry(scope,144,detail.mini?60:86,88);
    if (on)
        lv_obj_remove_flag(scope, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(scope, LV_OBJ_FLAG_HIDDEN);
    ui_layout_update();                 /* the panels that go with its size */
}

void radio_ui_scope(void)
{
    detail.mini=0;
    p2_meters_set(0);
    scope_show(1);
}

/* The scope's size and pictures, kept in the settings: the SCOPE soft key
 * switches normal / enlarged (EXPD, the scope up over the meter, the
 * frequency on one line); held, it goes round both pictures -> the
 * spectrum alone -> the waterfall alone -> the 3D view */
static int scope_expd(void)
{
    struct settings s;

    settings_get(&s);
    return !detail.mini && !p2_meters_active() && s.scope_expd != 0;
}

static enum ui_scope_show scope_view(void)
{
    struct settings s;

    settings_get(&s);
    return s.scope_view < UI_SCOPE_SHOWS ? (enum ui_scope_show)s.scope_view : UI_SCOPE_BOTH;
}

/* The scope's scale (ui/scope_scale.h), kept in the settings: a touch on
 * the header's grid text picks what the MULTI knob sets, REF -> the grid's
 * dB a row -> nothing again; the header shows it highlighted */
static int scope_adj;                   /* UI_SCOPE_ADJ_* */

static void scope_scale_saved(int *ref2, int *db_row)
{
    struct settings s;

    settings_get(&s);
    int k=radio_ui_band_key(tuned());
    int fallback=detail.ref_valid && k==detail.ref_band?detail.ref2:clamp(2*s.scope_ref,-40,40);
    *ref2=p2_band_ref2(k,fallback);
    *db_row = scope_db_row_step(s.scope_db_row, 0);     /* one of the steps */
}

static void save_scope_level(int ref2)
{
    detail.ref_band=radio_ui_band_key(tuned());
    detail.ref2=clamp(ref2,-40,40);
    detail.ref_valid=!p2_band_ref2_set(detail.ref_band,detail.ref2);
}

static void scope_apply(void)
{
    int ref, db_row;

    if (!scope)
        return;
    ui_scope_set_view(scope, scope_expd(), scope_view());
    {
        struct settings s;

        settings_get(&s);
        ui_scope_set_auto(scope, !s.scope3d_plain);
    }
    scope_scale_saved(&ref, &db_row);
    ui_scope_scale_half(scope,ref,db_row);
    ui_scope_set_adjusting(scope, scope_on ? scope_adj : UI_SCOPE_ADJ_NONE);
}

/* the 3D view's AUTO / PEAK chip: the auto look on or off, kept */
static void scope_auto_tapped(void)
{
    struct settings s;

    settings_get(&s);
    s.scope3d_plain = !s.scope3d_plain;
    settings_set(&s);
    scope_apply();
}

static void scope_grid_tapped(void)
{
    scope_adj = (scope_adj + 1) % 3;    /* NONE -> REF -> ROW -> NONE */
    scope_apply();
}

/* MULTI on the header chip and the REF panel use the same half-dB step. */
static void scope_scale_turn(int steps)
{
    int ref, db_row;
    scope_scale_saved(&ref,&db_row);
    if (scope_adj == UI_SCOPE_ADJ_REF) save_scope_level(ref+steps);
    else {
        struct settings s;
        settings_get(&s);
        s.scope_db_row=(uint8_t)scope_db_row_step(db_row,steps);
        settings_set(&s);
    }
    scope_apply();
}

static void scope_toggle_expd(void)
{
    struct settings s;

    settings_get(&s);
    s.scope_expd = !s.scope_expd;
    settings_set(&s);
    if (!scope_on)                      /* EXPD wants the scope there */
        scope_show(1);
    scope_apply();
}

/* the scope's view, kept in the settings */
static void scope_set_view(int view)
{
    struct settings s;

    settings_get(&s);
    s.scope_view = (uint8_t)scope_view_valid(view);
    settings_set(&s);
    scope_apply();
}

/* EXPD/SET held: the next view, round */
static void scope_next_view(void)
{
    scope_set_view(scope_view_next(scope_view()));
}

/* the view chip in the scope's header: the four views in a popup, the
 * one touched shown */
static void scope_view_tapped(void)
{
    static const char *names[SCOPE_VIEWS];

    for (int i = 0; i < SCOPE_VIEWS; i++)
        names[i] = scope_view_name(i);
    ui_view_popup_open(names, SCOPE_VIEWS, scope_view(), scope_set_view);
}

/* ------------------------------------------------------------ RDS */

/* the station's name (@ps) or its text, trimmed, into @buf; "" when not
 * in WFM, none yet, or SET > Function > RDS is OFF. The RDS task writes
 * them as groups come: a copy, so that a line is not read half-written. */
static const char *rds_text(int ps, char *buf, int size)
{
    struct settings s;
    const char *src = ps ? rds.ps : rds.rt;
    int a = 0, z, n;

    settings_get(&s);
    if (s.rds_off || radio.mode != RADIO_WFM || !radio.rx || (ps && !rds.ps_have))
        return "";
    for (n = 0; n < (ps ? 8 : 64) && src[n]; n++)
        ;
    while (a < n && src[a] == ' ')
        a++;
    z = n;
    while (z > a && src[z - 1] == ' ')
        z--;
    if (z - a > size - 1)
        z = a + size - 1;
    memcpy(buf, src + a, (size_t)(z - a));
    buf[z - a] = 0;
    return buf;
}

/* the text, where the layout puts it (after the name's fixed width),
 * ending before RIT when that shows */
static void rds_place(void)
{
    lv_obj_t *rt = ui_layout_find("rds_rt");
    int x, w;

    if (!rt)
        return;
    x = lv_obj_get_x(rt);
    w = (offset_on() ? 392 : 474) - x;
    if (w < 20)
        w = 20;
    if (lv_obj_get_width(rt) != w)
        lv_obj_set_width(rt, w);
}

/* ------------------------------------------------------------ the layout's names */

/* what "bind" may name: the values shown */
enum { B_STATUS, B_SMETER, B_FREQ, B_BAND_MODE, B_FILTER, B_OTHER_VFO, B_OTHER, B_STEP, B_RIT,
       B_KEY_MODE, B_KEY_FILTER, B_KEY_AGC, B_KEY_NBNR, B_KEY_SPAN, B_KEY_VFO, B_KEY_SCOPE,
       B_METER, B_TX_ROW, B_M_PO, B_M_SWR, B_M_ID, B_M_VD, B_M_ALC,
       B_VFO, B_TAG_PAMP, B_TAG_NB, B_TAG_NR, B_TAG_ATT, B_TAG_AGC, B_TAG_SPLIT,
       B_FREQ_TEXT, B_S_TEXT, B_SCOPE_NORMAL, B_SCOPE_EXPD, B_KEY_SCOPE_VIEW, B_BAND, B_MODE_NAME,
       B_RDS_PS, B_RDS_RT, B_TAG_TONE, B_TAG_NOTCH, B_TAG_AUX, B_COUNT };
static const char *const binds[B_COUNT] = {
    "status", "smeter", "freq", "band_mode", "filter", "other_vfo", "other", "step", "rit",
    "key_mode", "key_filter", "key_agc", "key_nbnr", "key_span", "key_vfo", "key_scope",
    "meter", "tx_row", "m_po", "m_swr", "m_id", "m_vd", "m_alc",
    "vfo", "tag_pamp", "tag_nb", "tag_nr", "tag_att", "tag_agc", "tag_split",
    "freq_text", "s_text", "scope_normal", "scope_expd", "key_scope_view", "band", "mode_name",
    "rds_ps", "rds_rt", "tag_tone", "tag_notch", "tag_aux",
};

/* what "tap" (and a soft key's "hold") may name */
enum { A_MODE, A_FILTER, A_SPAN, A_AGC, A_FUNC, A_SCOPE_MODE, A_SCOPE_EXPD, A_SCOPE_VIEW,
       A_SPAN_PANEL, A_FILTER_PANEL, A_OFFSET, A_COUNT };
static const char *const actions[A_COUNT] = { "mode", "filter", "span", "agc", "func", "scope_mode",
                                              "scope_expd", "scope_view", "span_panel", "filter_panel", "dup_offset" };

/* the scope's span, kHz across: the one asked for, else the one sent */
static int span_khz(void)
{
    return radio_want_scope_khz > 0 ? radio_want_scope_khz : radio.scope_khz;
}

/* "±2.5k", "±500k", "±2.5M", "FULL": half the span, as the stock key and
 * scope show it */
static const char *span_text(int khz)
{
    static char text[12];

    if (khz >= SPAN_FULL)
        lv_snprintf(text, sizeof text, tr(STR_RADIO_FULL));
    else if (khz >= 2000 && khz % 2000)
        lv_snprintf(text, sizeof text, "\xC2\xB1%d.%dM", khz / 2000, khz % 2000 / 200);
    else if (khz >= 2000)
        lv_snprintf(text, sizeof text, "\xC2\xB1%dM", khz / 2000);
    else if (khz % 2)
        lv_snprintf(text, sizeof text, "\xC2\xB1%d.5k", khz / 2);
    else
        lv_snprintf(text, sizeof text, "\xC2\xB1%dk", khz / 2);
    return text;
}

/* the SPAN key: the next span, after the widest the narrowest */
static void next_span(void)
{
    int khz = detail.scroll==1?detail.center:span_khz(), i, n = 0;

    while (n < N_SPANS && spans[n] <= radio_scope_max_khz())
        n++;                            /* the spans there are now */

    for (i = 0; i < n && spans[i] != khz; i++)
        ;
    scope_center(spans[i < n - 1 ? i + 1 : 0]);
}

/* ------------------------------------------------------------- SPAN popup */

/* what the SPAN popup shows: the span, the widest there is, CENTER/FIX,
 * and in FIX the window's edges (set by hand, else where it is) */
static struct ui_span_view span_view(void)
{
    struct ui_span_view v;
    uint32_t c = radio_scope_centre(rx_hz()), half;

    v.khz = span_khz();
    v.max_khz = radio_scope_max_khz();
    v.fix = scope_fix_now()!=0;
    half = (uint32_t)v.khz * 500;
    v.lo = radio.scope_hi ? radio.scope_lo : c > half ? c - half : 0;
    v.hi = radio.scope_hi ? radio.scope_hi : c + half;
    return v;
}

static void span_chosen(int khz)
{
    if (scope_fix_now()) { detail.preset=0; radio_want_scope_khz=khz; }
    else scope_center(khz);
}

static void span_fix(bool on)
{
    if (on!=scope_fix_now()) { if (detail.scroll) scroll_end(); scope_mode_tapped(); }
}

/* an edge from the keypad: with the other one as it is, the window */
static void span_edge(int which, uint32_t hz)
{
    struct ui_span_view v = span_view();

    if (which)
        v.hi = hz;
    else
        v.lo = hz;
    if (v.hi > v.lo) {
        detail.preset=0;
        scope_pin(v.lo,v.hi);
    }
}

static void open_span_popup(void)
{
    static const struct ui_span_cbs cbs = { span_chosen, span_fix, span_edge };
    struct ui_span_view v = span_view();

    ui_span_popup_open(spans, SPAN_FULL, &v, &cbs);
}

/* the meters now: while transmitting what the ADC and the sub-CPU read
 * (radio.c), the supply always; -1 what is not known (COMP) */
static struct ui_meter meter_now(void)
{
    struct ui_meter m = { radio_tx.on != 0, UI_METER_S_NONE, -1, -1, -1, -1, -1, radio_vd_mv, -1 };

    if (m.tx) {
        m.po_mw = radio_tx_po_mw(radio.band, radio_tx.now[0]);
        m.id_ma = radio_tx_id_ma(radio_tx.now[2]);
        m.swr_g = radio_tx_gamma(radio.band, radio_tx.now[0], radio_tx.now[1]);
        m.swr_x10 = radio_tx_swr_x10(m.swr_g);
        m.alc = radio_tx_alc_pct(radio.band, radio_tx.alcl);
        if (radio_tx.comp_db10 >= 0)    /* our DSP's, with COMP on in SSB */
            m.comp_db = (radio_tx.comp_db10 + 5) / 10;
    } else if (radio.rx && radio.smeter >= 0) {
        m.s_db = radio_smeter_db(radio.smeter);
    }
    return m;
}

/* "1.15 W", "8.1 V": @milli thousandths, with @decimals figures after
 * the point; "--" when not known */
static const char *milli_text(char *text, int size, int milli, int decimals, const char *unit)
{
    if (milli < 0)
        return "--";
    if (decimals == 1) {
        milli = (milli + 50) / 100;     /* tenths, rounded */
        lv_snprintf(text, size, "%d.%d %s", milli / 10, milli % 10, unit);
    } else {
        milli = (milli + 5) / 10;       /* hundredths */
        lv_snprintf(text, size, "%d.%02d %s", milli / 100, milli % 100, unit);
    }
    return text;
}

/* the status bar's clock: the UTC there is (utc_clock.h) with SET > Time
 * Set's offset, Manual or Auto (GPS) (tz_clock.h) */
static int local_minutes(void)
{
    return utc_clock_local_minutes();
}

/* the status bar's icons (status_bar.h) */
/* the battery and the source for the status bar (charger.c, which
 * charger_poll() reads once a second) */
static void battery_state(struct ui_status *st)
{
    struct settings s;
    int p = charger_percent(), pw = charger_power();

    settings_get(&s);
    st->batt_pct = p;
    st->batt_none = charger_no_battery();
    st->batt_charging = charger.charging;
    st->batt_bars = s.batt_bars;
    st->batt_dim = p >= 0 && p <= 5 && !charger.charging && (xTaskGetTickCount() / pdMS_TO_TICKS(500)) % 2;
    st->power = pw == CHARGER_ON_DC ? UI_PWR_DC : pw == CHARGER_ON_USB ? UI_PWR_USB : UI_PWR_BATTERY;
}

/* Notes when the source comes or goes, and when the battery runs low:
 * BATTERY LOW once under 15 %, BATTERY EMPTY once under 5 % (again
 * after it has been charged over 20 %) */
static void battery_notes(void)
{
    static int power = -1, warned;      /* warned: 15 or 5, the last note's */
    static unsigned polls;
    int p = charger_percent(), pw = charger_power();
    char t[64];                         /* Chinese is longer */

    if (charger.polls == polls || charger.polls < 3)
        return;                         /* a new reading, once it has settled */
    polls = charger.polls;
    if (power >= 0 && pw != power)
        menu_ui_note(pw == CHARGER_ON_DC ? tr(STR_RADIO_DC_POWER) : pw == CHARGER_ON_USB ? tr(STR_RADIO_USB_POWER)
                                          : tr(STR_RADIO_ON_BATTERY));
    power = pw;
    if (p < 0 || charger.charging || pw == CHARGER_ON_DC) {
        if (p > 20)
            warned = 0;
        return;
    }
    if (p <= 5 && warned != 5) {
        warned = 5;
        menu_ui_note_in(tr(STR_RADIO_BATTERY_EMPTY), UI_RED);
    } else if (p <= 15 && !warned) {
        warned = 15;
        lv_snprintf(t, sizeof t, tr(STR_RADIO_BATTERY_LOW), p);
        menu_ui_note_in(t, UI_AMBER);
    } else if (p > 20) {
        warned = 0;
    }
}

static void icon_states(struct ui_status *st)
{
    static struct wifi_status w;        /* static: it holds the scan list */
    enum usb_state u = usb_state();

    st->phones = radio_phones() != 0;
    st->stereo = radio.rx && radio.mode == RADIO_WFM && radio.stereo;
    st->gps = !gps.on ? UI_GPS_OFF : gps.fix ? UI_GPS_FIX : UI_GPS_NO_FIX;
    st->bt = !bt.on ? UI_BT_OFF : bt.connected ? UI_BT_CONNECTED : UI_BT_ON;
    wifi_status(&w);
    switch (w.state) {
    case WIFI_OFF:       st->wifi = UI_WIFI_OFF; break;
    case WIFI_CONNECTED: st->wifi = UI_WIFI_CONNECTED; break;
    case WIFI_FAILED:    st->wifi = UI_WIFI_FAILED; break;
    default:             st->wifi = UI_WIFI_JOINING; break;
    }
    st->wifi_bars = w.rssi >= -60 ? 3 : w.rssi >= -75 ? 2 : 1;
    st->usb = u == USB_NO_CABLE ? UI_USB_NONE :
              u >= USB_CONFIGURED ? UI_USB_CONNECTED : UI_USB_ATTACHING;
    if (ic705_dir)
        st->sd = remote_busy() ? UI_SD_BUSY : UI_SD_OK;
    else
        st->sd = card_result > 0 || card_result == E_NOCARD ? UI_SD_NONE : UI_SD_ERROR;
}

/* SPLIT's place on the tag row (txfreq.h); else FM/DV duplex in force
 * here, manual or the Auto Repeater's (drivers/duplex.h): where a key-up
 * would transmit; "" when neither */
static const char *split_place_text(void)
{
    int from_auto, d;

    if (txfreq_split())
        return offset_on()?"S":tr(STR_RADIO_SPLIT);
    d = radio.rx ? duplex_dir_at(tuned_mode(), tuned(), &from_auto) : DUP_SIMPLEX;
    if (d==DUP_SIMPLEX) return "";
    /* The tag is also a shortcut to the two-dial editor. When RIT or
     * dTX shares its 88 px, leave room for their signed reading. */
    if (offset_on()) return d==DUP_MINUS?"D-":"D+";
    static char dup[20];
    uint32_t off=duplex_offset_at(tuned());
    lv_snprintf(dup,sizeof dup,"%s %u.%04u",duplex_name(d),off/1000000u,(off/100u)%10000u);
    return dup;
}

static int xfc_listening(void)
{
    return radio_want_xfc && panel_monitor(radio.mode,1,radio.rx,radio_tx.on,
            radio.rit_on,txfreq_dtx(),txfreq_split(),duplex_dir_at(radio.mode,radio.hz,0));
}

static void get(int bind, struct ui_value *v)
{
    static char text[32];               /* shown (copied) before the next call */
    static struct ui_status status;

    switch (bind) {
    case B_STATUS:
        status = (struct ui_status){
            .tx = radio_tx.on != 0,
            .fpga_test = radio_fpga_ours != 0 && tx_guard_test_fpga_state() != TXG_FPGA_RELEASE,     /* SET > Function > FPGA (fpga_choice.h) */
            .fpga_tx_refused = radio_fpga_ours != 0 && tx_guard_test_fpga_state() == TXG_FPGA_REFUSED,
            .vox = vox_on() != 0,           /* VOX ON: the mic may key (vox.h) */
            .tx_ok = radio_tx_possible() != 0,
            .minutes = local_minutes(),
        };
        battery_state(&status);
        icon_states(&status);
        v->ptr = &status;
        break;
    /* the functions' tags, as stock: each its text while on, else nothing */
    case B_TAG_PAMP: case B_TAG_NB: case B_TAG_NR: case B_TAG_ATT: case B_TAG_AGC: case B_TAG_SPLIT: {
        static const uint16_t agc_tags[3] = { STR_RADIO_AGC_F, STR_RADIO_AGC_M, STR_RADIO_AGC_S };
        int hf = radio.rx && !RADIO_MODE_DV(radio.mode) && radio.mode!=RADIO_WFM &&
                 radio_func_ok(RADIO_FUNC_PREAMP, radio.mode);

        switch (bind) {
        case B_TAG_PAMP: v->text = !hf || radio.preamp > RADIO_PAMP2 ? ""
                                   : radio.preamp == RADIO_PAMP2 ? tr(STR_RADIO_P_AMP2) : tr(STR_RADIO_P_AMP1); break;
        case B_TAG_NB:   v->text = radio.nb && radio_func_ok(RADIO_FUNC_NB, radio.mode) ? tr(STR_RADIO_NB) : ""; break;
        case B_TAG_NR:   v->text = radio.nr && !xfc_listening() && radio_func_ok(RADIO_FUNC_NR, radio.mode) ? tr(STR_RADIO_NR) : ""; break;
        case B_TAG_ATT:  v->text = hf && radio.preamp == RADIO_ATT ? tr(STR_RADIO_ATT) : ""; break;
        case B_TAG_AGC:  v->text = radio.rx && radio_func_ok(RADIO_FUNC_AGC, radio.mode)
                                   ? (dsp_from_sd && panel_agc_code(tuned_mode(),agc_now())==255?
                                     "AGC-":tr_id(agc_tags[clamp(agc_now(),0,2)])) : ""; break;
        default:         /* SPLIT, else DUP- / DUP+ (split_place_text) */
            v->text = split_place_text();
            break;
        }
        break;
    }
    case B_TAG_NOTCH: {
        int n=radio.rx && !xfc_listening() &&
              !ssb_rx_active(radio.mode,dsp_from_sd) ? panel_notch_kind(radio.mode,radio.notch):0;
        v->text=n==1?"AN":n==2?"MN":"";
        break;
    }
    case B_TAG_AUX: {
        int m=tuned_mode();
        if(m==RADIO_DV && (dstar_active_flags&DV_FLAG_EMR)) v->text="EMR";
        else if(m==RADIO_DV && (dstar_active_flags&DV_FLAG_BK)) v->text="BK";
        else if(m==RADIO_DV && *cs_rx_selected()) v->text="UR";
        else if (!radio.rx || m==RADIO_WFM || RADIO_MODE_DV(m)) v->text="";
        else if ((m==RADIO_CW || m==RADIO_CWR) && radio_key.bkin) v->text="BK";
        else if ((m==RADIO_USB || m==RADIO_LSB) && radio_comp_on) v->text="CP";
        else v->text=radio.rf_gain<255?"RFG":"";
        break;
    }
    case B_TAG_TONE:                    /* FM's tone squelch (tone_sql.h): "T 88.5", "TSQL 88.5", "DTCS 023N" */
        if (radio.rx && tuned_mode() == RADIO_FM) {  /* with stock's DSP too: TSQL / DTCS then stay shut */
            if (split_place_text()[0] || offset_on())   /* DUP/SPLIT or RIT on the row too: the short */
                tone_tag_short(&radio_tone, text, sizeof text);   /* form, "TSQL" (test_tone_wiring) */
            else
                tone_tag(&radio_tone, text, sizeof text);
        } else if (radio.rx && tuned_mode()==RADIO_DV && dv_rx_cfg.dsql==DV_DSQL_CODE) {
            lv_snprintf(text,sizeof text,split_place_text()[0]||offset_on()?"C%02d":"CSQL %02d",(int)dstar_csql_code);
        } else if (radio.rx && tuned_mode()==RADIO_DV && dv_rx_cfg.dsql==DV_DSQL_CALLSIGN) {
            lv_strlcpy(text,"DSQL",sizeof text);
        } else {
            text[0] = 0;
        }
        v->text = text;
        break;
    case B_VFO:                         /* SPLIT: where it transmits (the other VFO), else VFO A */
        if (txfreq_split() && txfreq_split_hz()) {
            uint32_t t = txfreq_split_hz();

            lv_snprintf(text, sizeof text, tr(STR_RADIO_SPLIT_TX), (unsigned long)(t / 1000000),
                        (unsigned long)(t % 1000000 / 10));
            v->text = text;
        } else if (cp_tune_channel()) {
            lv_snprintf(text, sizeof text, tr(STR_CP_ON), cp_tune_channel()->ch);
            v->text = text;
        } else {
            v->text = tr(STR_RADIO_VFO_A);
        }
        break;
    case B_BAND:     v->text = keys[radio_ui_band_key(tuned())].name; break;
    case B_RDS_PS: case B_RDS_RT:       /* WFM's RDS (modes/rds.c), unless SET > Function says OFF */
        v->text = rds_text(bind == B_RDS_PS, text, sizeof text);
        break;
    case B_MODE_NAME: v->text = mode_label(tuned_mode()); break;
    case B_FREQ_TEXT: {                 /* the one-line frequency (EXPD): "438.500.00" */
        uint32_t hz = tuned();

        int fine=fine_hz && fine_ok(tuned_mode());
        lv_snprintf(text,sizeof text,fine?"%lu.%03lu.%03lu":"%lu.%03lu.%02lu",
                    (unsigned long)(hz/1000000),(unsigned long)(hz/1000%1000),
                    (unsigned long)((hz%1000)/(fine?1:10)));
        v->text = text;
        if (freq_zeros) {               /* "0" / "00" before it, up to three MHz digits */
            const lv_font_t *f = lv_obj_get_style_text_font(freq_line, 0);
            const char *z = hz >= 100000000 ? "" : hz >= 10000000 ? "0" : "00";

            if (lv_strcmp(lv_label_get_text(freq_zeros), z))
                lv_label_set_text(freq_zeros, z);
            /* the line's right end does not move (top_right in the layout),
             * even before its new text is laid out: from there back over
             * the figures, then the zeros */
            int x = lv_obj_get_x(freq_line) + lv_obj_get_width(freq_line)
                    - lv_text_get_width(text, lv_strlen(text), f, 0);
            int at = step_digit(text, step_of(tuned_mode()));

            lv_obj_set_pos(freq_zeros, x - lv_text_get_width(z, lv_strlen(z), f, 0),
                           lv_obj_get_y(freq_line));
            /* the step mark over its digit, as on the large frequency */
            if (at < 0) {
                lv_obj_add_flag(freq_mark, LV_OBJ_FLAG_HIDDEN);
            } else {
                x += lv_text_get_width(text, at, f, 0) + ui_freq_digit_middle(f, text[at])
                     - UI_FREQ_MARK_W / 2;      /* over the digit's middle as drawn */
                lv_obj_set_pos(freq_mark, x, lv_obj_get_y(freq_line) + ui_freq_digit_top(f)
                               - UI_FREQ_MARK_H - UI_FREQ_MARK_GAP);
                lv_obj_remove_flag(freq_mark, LV_OBJ_FLAG_HIDDEN);
            }
        }
        break;
    }
    case B_S_TEXT: {                    /* the signal in figures (EXPD): "S7", "S9+20" */
        int db = radio.rx && radio.smeter >= 0 ? radio_smeter_db(radio.smeter) : UI_SMETER_NONE;

        if (db == UI_SMETER_NONE)
            v->text = "";
        else if (db > 0)
            lv_snprintf(text, sizeof text, "S9+%d", (db + 5) / 10 * 10), v->text = text;
        else
            lv_snprintf(text, sizeof text, "S%d", db <= -48 ? 1 : 9 + (db - 3) / 6), v->text = text;
        break;
    }
    case B_SCOPE_NORMAL: v->enabled = !(scope_on && scope_expd()); break;
    case B_SCOPE_EXPD:   v->enabled = scope_on && scope_expd(); break;
    case B_KEY_SCOPE_VIEW: {
        v->text = scope_view_name(scope_view());
        v->active = scope_on && scope_expd();
        break;
    }
    case B_SMETER:   v->num = radio.rx && radio.smeter >= 0 ? radio_smeter_db(radio.smeter) : UI_SMETER_NONE;
                     break;
    case B_FREQ:     v->num = tuned(), v->num2 = step_of(tuned_mode()); break;
    case B_BAND_MODE:
        lv_snprintf(text, sizeof text, "%s \xC2\xB7 %s", keys[radio_ui_band_key(tuned())].name,
                    mode_label(tuned_mode()));
        v->text = text;
        break;
    case B_STEP: {
        uint32_t st = step_of(tuned_mode());

        if (st >= 1000)
            lv_snprintf(text, sizeof text, tr(STR_RADIO_TS_KHZ), (unsigned long)(st / 1000));
        else
            lv_snprintf(text, sizeof text, tr(STR_RADIO_TS_HZ), (unsigned long)st);
        v->text = text;
        break;
    }
    case B_KEY_MODE: v->text = mode_label(tuned_mode()); break;
    case B_FILTER:
    case B_KEY_FILTER:
        if (radio.rx && radio.mode==RADIO_WFM) {
            v->text="200k";
            if (bind==B_FILTER) filter_chip_shifted(0);
            break;
        }
        if (!radio.rx || filter_now() < 0) {
            v->text = bind == B_FILTER ? "" : "-";      /* the chip: hidden */
            v->enabled = false;
            break;
        }
        if (RADIO_MODE_FDV(radio.mode)) {     /* FreeDV: its mode, 700D / 700E / 1600 */
            v->text = radio_fdv_name(radio_fdv_mode());
            if (bind == B_FILTER)
                filter_chip_shifted(0);
            break;
        }
        if (ssb_rx_active(radio.mode, dsp_from_sd)) {
            /* DSB +-3 kHz, ISB 300 .. 3000 Hz each side: fixed, nothing
             * for the FILTER key to choose (ssb_rx.h) */
            v->text = ssb_rx_how() == SSBRX_DSB ? "6.0k" : "2x2.7k";
            v->enabled = bind == B_FILTER;
            if (bind == B_FILTER)
                filter_chip_shifted(0);
            break;
        }
        if (bind==B_FILTER) {
            static char t[24];
            int m=radio.mode,f=filter_now(),sl=radio_filter_slot(m,f);
            struct panel_edges e;
            int shifted=p2_filter_edges(m,f,&e) && (e.a || e.b);
            if (sl<0 && (m==RADIO_LSB || m==RADIO_USB) && (f==0 || f==1))
                lv_snprintf(t,sizeof t,"eSSB %dk",f?4:5);
            else if (sl<0) t[0]=0;      /* switching modes, no valid IF slot yet */
            else lv_snprintf(t,sizeof t,"FIL%d%s %s",sl+1,shifted?"·":"",
                             bw_text(filter_width(m,f)));
            filter_chip_shifted(1);
            v->text=t;
            break;
        }
        v->text = bw_text(filter_width(radio.mode, filter_now()));
        break;
    case B_KEY_AGC: {
        static const uint16_t agc_names[3] = { STR_RADIO_FAST, STR_RADIO_MID, STR_RADIO_SLOW };

        v->text = radio.rx ? tr_id(agc_names[agc_now()]) : "-";
        v->enabled = radio.rx && radio_func_ok(RADIO_FUNC_AGC, radio.mode);
        break;
    }
    case B_KEY_NBNR: {                  /* the FUNC key: what is on */
        int n = 0;

        if (radio.rx && RADIO_MODE_DV(radio.mode)) {    /* the digital modes: CALL */
            v->text = call_ui_show() ? call_ui_show_name(call_ui_show()) : tr(STR_RADIO_OFF);
            v->enabled = true;
            break;
        }
        text[0] = 0;
        if (radio.nb && radio_func_ok(RADIO_FUNC_NB, radio.mode))
            n += lv_snprintf(text + n, sizeof text - n, tr(STR_RADIO_NB_2));
        if (radio.nr && radio_func_ok(RADIO_FUNC_NR, radio.mode))
            n += lv_snprintf(text + n, sizeof text - n, tr(STR_RADIO_NR_2));
        if (radio.notch && radio_func_ok(RADIO_FUNC_NOTCH, radio.mode))
            n += lv_snprintf(text + n, sizeof text - n, tr(STR_RADIO_AN));
        if (n)
            text[n - 1] = 0;
        v->text = n ? text : tr(STR_RADIO_OFF);
        v->enabled = radio.rx;
        break;
    }
    case B_KEY_SPAN: v->text = span_khz() ? span_text(span_khz()) : "-", v->enabled = radio.rx; break;
    case B_KEY_VFO:  v->text = "A", v->enabled = false; break;
    case B_RIT:                         /* "RIT +0.02", "dTX +0.02", both "R+dTX", kHz, as stock; empty when off */
        if (offset_on()) {
            int r = rit_now(), a = r < 0 ? -r : r;
            uint16_t f = !txfreq_dtx() ? STR_RADIO_RIT : !rit_on_now() ? STR_RADIO_DTX : STR_RADIO_RIT_DTX;

            if (fine_hz && fine_ok(tuned_mode()))
                lv_snprintf(text,sizeof text,"%s%c%d.%03d",
                    !txfreq_dtx()?"RIT":rit_on_now()?"R+T":"dTX",r<0?'-':'+',a/1000,a%1000);
            else lv_snprintf(text, sizeof text, tr_id(f), r < 0 ? '-' : '+', a / 1000, a % 1000 / 10);
            v->text = text;
        }
        break;
    case B_KEY_SCOPE: {                 /* what it is now, or was just asked */
        int fix = radio_want_scope_fix >= 0 ? radio_want_scope_fix : radio.scope_fix;

        v->text = fix ? tr(STR_RADIO_FIX) : tr(STR_RADIO_CENTER);
        v->enabled = radio.rx;
        break;
    }
    case B_METER: {
        static struct ui_meter m;

        m = meter_now();
        v->ptr = &m;
        break;
    }
    case B_TX_ROW:   v->enabled = radio_tx.on != 0; break;     /* the meters in figures: transmitting */
    case B_M_PO: case B_M_SWR: case B_M_ID: case B_M_VD: case B_M_ALC: {
        struct ui_meter m = meter_now();

        if (bind == B_M_PO)
            v->text = milli_text(text, sizeof text, m.po_mw, 2, "W");
        else if (bind == B_M_ID)
            v->text = milli_text(text, sizeof text, m.id_ma, 2, "A");
        else if (bind == B_M_VD)
            v->text = milli_text(text, sizeof text, m.vd_mv, 1, "V");
        else if (bind == B_M_SWR && m.swr_x10 >= 999)
            v->text = ">9.9";                   /* total reflection */
        else if (bind == B_M_SWR && m.swr_x10 >= 0)
            lv_snprintf(text, sizeof text, "%d.%d", m.swr_x10 / 10, m.swr_x10 % 10), v->text = text;
        else if (bind == B_M_ALC && m.alc >= 0)
            lv_snprintf(text, sizeof text, "%d%%", m.alc), v->text = text;
        else
            v->text = "--";
        break;
    }
    default:         break;             /* other VFO: none, hidden */
    }
}

/* LVGL callbacks only post a refresh. Running an entire radio / call
 * history layout inside the draw or touch dispatcher can recurse into
 * more event handlers on the 32 KiB GUI stack. Flush once after LVGL. */
void radio_ui_flush(void)
{
    if (!repaint) return;
    repaint=0;
    if (radio_ui_shown()) radio_ui_update();
}
static void act(int action)
{
    if (action == A_SPAN) {
        if (ui_span_popup_is_open())    /* the key again: the popup closed */
            ui_popup_close();
        else
            next_span();
        repaint=1;              /* the key and the scope now, not at the next tenth */
    } else if (action == A_SPAN_PANEL) {
        open_span_popup();
    } else if (action == A_AGC) {
        next_agc();
        repaint=1;
    } else if (action == A_FUNC) {
        open_func_popup();
    } else if (action == A_SCOPE_MODE) {
        scope_mode_tapped();
        repaint=1;
    } else if (action == A_SCOPE_EXPD) {
        scope_toggle_expd();
        repaint=1;
    } else if (action == A_SCOPE_VIEW) {
        scope_next_view();
        repaint=1;
    } else if (action==A_OFFSET) {
        if (radio.rx && !txfreq_split() && duplex_dir_at(tuned_mode(),tuned(),0)!=DUP_SIMPLEX)
            p2_offset_open(0);
    } else if (action==A_FILTER || action==A_FILTER_PANEL) {
        filter_action(action==A_FILTER_PANEL);
    } else {
        open_mode_popup();
    }
}

static const struct ui_layout_app app = {
    binds, B_COUNT, actions, A_COUNT, get, act,
};


/* what the layout does not show by "bind": the scope's touch, the
 * frequency's */
static void setup_scope(void)
{
    lv_obj_t *f;

    ready_shown = -1;                   /* a new scope: its note again */
    freq_line = freq_zeros = freq_mark = 0;    /* the old screen's are gone */
    filter_chip = ui_layout_find("filter_chip");   /* a new screen's: its shift shown again */
    chip_shifted = -1;
    if ((f = filter_chip)) {            /* a passband before the width */
        chip_font = lv_obj_get_style_text_font(f, 0);
        lv_obj_set_style_pad_left(f, 20, 0);
        lv_obj_add_event_cb(f, draw_filter_icon, LV_EVENT_DRAW_MAIN_END, 0);
    }
    if ((f = ui_layout_find("freq"))) {
        lv_obj_add_flag(f, LV_OBJ_FLAG_CLICKABLE);
        ui_press_bind(f,on_freq,0);
    }
    if ((f = ui_layout_find("freq_line"))) {   /* the scope enlarged: the same */
        freq_line = f;
        freq_zeros = ui_text(lv_obj_get_parent(f), lv_obj_get_style_text_font(f, 0), 0x343E4E, "");
        freq_mark = ui_freq_mark_create(lv_obj_get_parent(f));
        lv_obj_add_flag(f, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(f, 6);
        ui_press_bind(f,on_freq_line,0);
    }
    if (!(scope = ui_layout_find("scope")))
        return;
    if (fusion_home) {
        lv_obj_add_flag(scope,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(scope,scope_touch,LV_EVENT_SHORT_CLICKED,0);
    }
    ui_scope_on_mode_tap(scope, scope_mode_tapped);
    ui_scope_on_grid_tap(scope, scope_grid_tapped);
    ui_scope_on_view_tap(scope, scope_view_tapped);
    ui_scope_on_auto_tap(scope, scope_auto_tapped);
    ui_scope_on_spot_tap(scope, aid_spot_tapped);   /* a mode label (scope_spots) */
    span_shown = -1;                    /* its window: radio_ui_update */
    ft8_spots_n = -1;                   /* its labels (scope_spots) */
    scope_apply();                      /* its size and pictures, as last chosen */
    scope_show(scope_on);               /* as M.SCOPE / EXIT left it */
}

/* what the layout does not have: who is calling (call_ui.c) */
static void setup_call(void)
{
    call_ui_attach(screen);
}

/* the code plug channel the radio is on, over the scope's foot; none on
 * the VFO. And one to come back to after a start (cp_tune.h) */
static lv_obj_t *cp_sign;
static char cp_sign_text[64];

static void cp_poll(void)
{
    char t[sizeof cp_sign_text] = "";
    const struct sbx_cp_channel *c;
    unsigned was = (unsigned)cp_tune_homing();
    struct tx_guard_cp_ch g;

    if (cp_tune_home_poll() == CPT_HOME_LOST) {
        char n[160];

        lv_snprintf(n, sizeof n, tr(STR_CP_LOST), was);
        menu_ui_note_in(n, UI_AMBER);
    }
    c = cp_tune_channel();
    if (c && tx_guard_cp_on(&g))
        lv_snprintf(t, sizeof t, g.rx_only ? tr(STR_CP_ON_RX) : tr(STR_CP_ON_NAME), c->ch, c->name);
    if (!strcmp(t, cp_sign_text) && (cp_sign || !t[0]))
        return;
    lv_snprintf(cp_sign_text, sizeof cp_sign_text, "%s", t);
    if (cp_sign)
        lv_obj_delete(cp_sign);
    cp_sign = 0;
    if (!t[0])
        return;
    cp_sign = ui_text(screen, &ui_font_semi_14, UI_FG, t);
    lv_obj_set_style_bg_opa(cp_sign, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(cp_sign, ui_c(UI_PANEL), 0);
    lv_obj_set_style_border_width(cp_sign, 1, 0);
    lv_obj_set_style_border_color(cp_sign, ui_c(UI_EDGE), 0);
    lv_obj_set_style_radius(cp_sign, 4, 0);
    lv_obj_set_style_pad_hor(cp_sign, 6, 0);
    lv_obj_set_style_pad_ver(cp_sign, 1, 0);
    lv_obj_align(cp_sign, LV_ALIGN_BOTTOM_LEFT, 4, -36);        /* over the soft keys */
}

/* a few seconds of a message at the bottom of the screen */
void radio_ui_toast(const char *text)
{
    lv_obj_t *l = ui_text(lv_layer_top(), &ui_font_semi_14, UI_FG, text);

    lv_obj_set_width(l, LV_HOR_RES - 40);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(l, ui_c(0x5A1814), 0);
    lv_obj_set_style_border_width(l, 1, 0);
    lv_obj_set_style_border_color(l, ui_c(UI_RED), 0);
    lv_obj_set_style_radius(l, 6, 0);
    lv_obj_set_style_pad_all(l, 6, 0);
    lv_obj_align(l, LV_ALIGN_BOTTOM_MID, 0, -40);
    lv_obj_delete_delayed(l, 8000);
}

/* ------------------------------------------------------------ public */

void radio_ui_create(void)
{
    char err[96];

    if (radio_ui_layout(0, err, sizeof err))
        LOGE("layout: built-in: %s", err);     /* a mistake in main.jsonc */
}

int radio_ui_layout(const char *text, char *result, int size)
{
    const char *name = text ? LAYOUT_FILE : "built-in";
    char err[80];
    lv_obj_t *scr = ui_layout_build(text ? text : ui_layout_default, &app, err, sizeof err);

    if (!scr) {
        format(result, size, "%s: %s; the layout shown stays", name, err);
        LOGW("layout: %s", result);
        radio_ui_toast(result);
        return -1;
    }
    if (screen) {
        if (lv_screen_active() == screen)
            lv_screen_load(scr);
        lv_obj_delete(screen);
        cp_sign = 0;                    /* went with it: cp_poll's again */
    }
    screen = scr;
    p2_meters_reset();
    hf_key = 0;
    fusion_home = !text;
    fusion_hold = 0;
    if(fusion_home)p2_home_create();
    setup_scope();
    setup_call();
    radio_ui_update();
    format(result, size, "%s layout: ok", name);
    return 0;
}

void radio_ui_show(void)
{
    if (screen)
        lv_screen_load(screen);
}

int radio_ui_shown(void)
{
    return screen && lv_screen_active() == screen;
}

/* ------------------------------------------------------------ the physical keys
 *
 * One function a key, called when it goes down (MULTI with RIT on: when it
 * comes up, see radio_ui_input), with the main screen shown and no MENU or
 * history page open (those take their keys first). Each returns 1 when it
 * used the key. A key without its function yet says so (not_yet); its code
 * goes into its function here. */

static int not_yet(enum key k)
{
    char t[32];

    lv_snprintf(t, sizeof t, tr(STR_RADIO_NOT_YET), key_name(k));
    menu_ui_note(t);
    return 1;
}

static int free_receiver(void);
static struct {
    int active,mode,rit,offset,pitch,lo,hi,fil;
    uint32_t hz,seen;
    TickType_t start;
    struct p2_tone tone;
} align_cw;
static int16_t align_audio[CW_ZERO_N];
static void align_cancel(void)
{
    if (!align_cw.active) return;
    radio_audio_use(RADIO_AUDIO_ALIGN,0);
    align_cw.active=0;
}
static int align_ready(void)
{
    int m=tuned_mode();
    return (m==RADIO_CW || m==RADIO_CWR) && free_receiver() &&
        !p2_is_mem() && dsp_from_sd && !dial_lock && !txfreq_dtx() &&
        !radio_want_xfc && radio.mode==m && radio.hz==tuned() &&
        !ui_popup_is_open() && !menu_ui_is_open() && !scan_ui_running() &&
        !radio_ptt_held() && !p2_voice_busy() && !replay_playing();
}
static void align_start(void)
{
    if (!align_ready() || !radio_rx_passband(&align_cw.lo,&align_cw.hi)) {
        menu_ui_note(P2("请先检查 CW 接收、锁定和频差","Check CW RX, lock and offsets"));
        return;
    }
    align_cw.mode=tuned_mode(); align_cw.hz=tuned();
    align_cw.pitch=radio_key.pitch; align_cw.fil=radio.filter;
    align_cw.rit=rit_on_now(); align_cw.offset=rit_now();
    align_cw.tone=(struct p2_tone){0};
    align_cw.start=xTaskGetTickCount(); align_cw.seen=dig_rx_position();
    align_cw.active=1;
    radio_audio_use(RADIO_AUDIO_ALIGN,1);
    menu_ui_note(P2("CW 自动调谐中","CW auto tune"));
}
static void align_tick(void)
{
    int lo,hi,d,move;
    if (!align_cw.active) return;
    if (!align_ready() || align_cw.mode!=tuned_mode() || align_cw.hz!=tuned() ||
        align_cw.rit!=rit_on_now() || align_cw.offset!=rit_now() || radio_key.pitch!=align_cw.pitch ||
        radio.filter!=align_cw.fil || !radio_rx_passband(&lo,&hi) ||
        lo!=align_cw.lo || hi!=align_cw.hi) { align_cancel(); return; }
    if (xTaskGetTickCount()-align_cw.start>pdMS_TO_TICKS(1600)) {
        align_cancel(); menu_ui_note(P2("未找到稳定的 CW 信号","No stable CW signal")); return;
    }
    if (!dig_rx_snapshot(&align_cw.seen,align_audio,CW_ZERO_N)) return;
    if (!p2_cw_peak(align_audio,align_cw.pitch,align_cw.mode==RADIO_CWR,lo,hi,&d)) {
        align_cw.tone.count=0; return;
    }
    if (!p2_cw_agree(&align_cw.tone,d,fine_hz,&move)) return;
    align_cancel();
    if (!align_ready() || move<lo || move>hi) return;
    if (align_cw.rit) {
        int n=align_cw.offset+move;
        if (n< -RADIO_RIT_MAX || n>RADIO_RIT_MAX) return;
        radio_want_rit=n;
    } else {
        int64_t n=(int64_t)align_cw.hz+move;
        if (n<=0 || n>0xffffffffLL || !radio_mode_ok(align_cw.mode,(uint32_t)n) ||
            radio_ui_band_key((uint32_t)n)!=radio_ui_band_key(align_cw.hz)) return;
        if (move) radio_request((uint32_t)n,-1);
    }
    char text[40];
    lv_snprintf(text,sizeof text,"%s  %s%d Hz",align_cw.rit?"RIT":"CW",move>=0?"+":"",move);
    menu_ui_note(text);
}

/* -- the keys under the screen: MENU FUNCTION M.SCOPE QUICK EXIT */
static int key_menu(void)               /* the MENU screen (menu_ui.h) */
{
    menu_ui_open();
    return 1;
}

static int key_function(void)           /* the FUNC popup, or closed */
{
    if (ui_popup_is_open())
        ui_popup_close();
    else
        open_func_popup();
    return 1;
}

static int key_mscope(void)             /* the scope on / off */
{
    if(p2_meters_active())p2_meters_set(0);
    if (detail.mini && scope_on) {
        detail.mini=0;
        scope_show(0);
    } else {
        detail.mini=1;
        scope_show(1);
    }
    return 1;
}

static int key_quick(void)              /* the QUICK MENU */
{
    menu_ui_quick();
    return 1;
}

static int key_exit(void)               /* a popup closed; none open: the scope goes, as stock */
{
    if (ui_popup_is_open())
        ui_popup_close();
    else if (knob_rf_sql && ui_level_box_is_open()) knob_push();
    else if(p2_meters_active())
        p2_meters_set(0);
    else
        scope_show(0);
    return 1;
}

/* -- the keys beside the screen and on top */
static int key_auto_tune(void)
{
    if (align_cw.active) align_cancel();
    else if (tuned_mode()==RADIO_DV) cs_rx_key(0);
    else if (tuned_mode()==RADIO_CW || tuned_mode()==RADIO_CWR) align_start();
    else menu_ui_note("AUTO TUNE   CW / DV");
    return 1;
}
/* XFC, as stock: while held, the receiver on the transmit frequency
 * (dTX, SPLIT; radio.c xfc_poll) and, with SPLIT on, the MAIN dial moves
 * SPLIT's frequency; let go, back. Receive only. */
static int xfc_held;

static void key_xfc(int down)
{
    xfc_held = down != 0;
    radio_want_xfc = xfc_held;
    dstar_monitor=xfc_held && radio.rx && !radio_tx.on && radio.mode==RADIO_DV &&
                  duplex_get()==DUP_SIMPLEX && !txfreq_split() && !hotspot_tuned();
    if (!down)
        txfreq_keep();                  /* SPLIT's frequency as the dial left it */
}

/* XFC held with SPLIT on: SPLIT's frequency @cycles steps on, in this band
 * (txfreq_plan refuses another band at the key-up; here it just stops) */
static void split_by(int cycles)
{
    int mode = tuned_mode();
    uint32_t hz = txfreq_split_hz();
    int64_t to;

    if (!cycles || !hz)
        return;
    to = step_from(hz, cycles, mode);
    if (to <= 0 || to > TXF_SPLIT_HZ_MAX)
        return;
    int band=tx_guard_band_of(tuned(),tuned());
    if (radio_tx.on || !tx_guard_cp_vfo() || cp_tune_keying() || hotspot_tuned() ||
        band<0 || tx_guard_band_of((uint32_t)to,(uint32_t)to)!=band ||
        !radio_mode_ok(mode,(uint32_t)to) || not_now(cp_tune_stay())) return;
    if (txfreq_set_split_hz((uint32_t)to)==0) split_store((uint32_t)to);
}
/* VOX on / off (#118, drivers/vox.h): ON only with Transmit ON, in SSB,
 * AM or FM with no data page sending (tx_guard_vox_mode); "VOX" on the
 * status bar while ON. OFF at every start; radio.c turns it OFF after any
 * cut or refusal, and radio_ui_update says why */
static int key_vox(void)
{
    if (tuned_mode()==RADIO_CW || tuned_mode()==RADIO_CWR) {
        if (radio.rx && !radio_tx.on && dsp_from_sd && radio.mode==tuned_mode()) {
            radio_key.bkin=!radio_key.bkin;
            radio_ui_keyer_save();
            menu_ui_note(radio_key.bkin?"BK-IN":"BK-IN OFF");
        }
        return 1;
    }
    char t[64];
    int why = vox_set_on(!vox_on(), tx_guard_enabled(), tx_guard_vox_mode(radio.mode, radio_tx_digital));

    if (why) {
        lv_snprintf(t, sizeof t, tr(STR_RADIO_VOX_REFUSED), tx_guard_why_text(why));
        menu_ui_note_in(t, UI_RED);
        LOGW("VOX refused: %s", tx_guard_why_text(why));
    } else {
        menu_ui_note(vox_on() ? tr(STR_RADIO_VOX_ON) : tr(STR_RADIO_VOX_OFF));
        LOGW("VOX %s (the VOX key)", vox_on() ? "ON" : "OFF");
    }
    return 1;
}
static void lock_dial(void)
{
    dial_lock=!dial_lock;
    menu_ui_note(dial_lock?P2("主旋钮已锁定","MAIN DIAL locked"):P2("主旋钮已解锁","MAIN DIAL unlocked"));
}
static void key_speech(int down)
{
    if (down) {
        speech_down=xTaskGetTickCount();
        speech_held=1;
        return;
    }
    if (!speech_held) return;
    speech_held=0;
    if (xTaskGetTickCount()-speech_down>=pdMS_TO_TICKS(1000)) { lock_dial(); return; }
    if (p2_voice_busy()) { p2_voice_stop(); return; }
    char info[58];
    uint32_t f=tuned();
    p2_voice_say(f,tuned_mode(),p2_zh(),fine_hz&&fine_ok(tuned_mode()));
    lv_snprintf(info,sizeof info,"%u.%03u.%03u MHz   %s",(unsigned)(f/1000000),
           (unsigned)(f/1000%1000),(unsigned)(f%1000),memory_mode_name(tuned_mode()));
    menu_ui_note(info);
}
/* For the JP model, see Basic 3-5, 3-10 and 9-2. These are receive
 * recalls. No PTT, no automatic region or TX setting change. */
static int free_receiver(void)
{
    return radio.rx && !radio_tx.on && !cp_tune_keying() &&
        tx_guard_cp_vfo() && !hotspot_tuned() && !txfreq_split();
}
static int call_back(int restore)
{
    if (!calling.index) return 0;
    if (restore && (!free_receiver() || !radio_mode_ok(calling.prior.mode,calling.prior.hz)))
        return 0;
    mem_extra_vfo_back(&calling.saved);
    calling.index=0;
    if (restore) radio_request(calling.prior.hz,calling.prior.mode);
    return 1;
}
int p2_call_select(int index)
{
    static const uint32_t hz[4]={145000000,145300000,433000000,433300000};
    if ((unsigned)index>=4 || !free_receiver() || tx_guard_region()!=TXG_REGION_JP) return 0;
    struct mem_ch ch={.hz=hz[index],.mode=(index&1)?RADIO_DV:RADIO_FM};
    if (!radio_mode_ok(ch.mode,ch.hz)) return 0;
    if (!calling.index) {
        keep_band();
        calling.prior=(struct p2_slot){.hz=tuned(),.mode=tuned_mode()};
        mem_extra_vfo_save(&calling.saved,&ch);
    }
    calling.index=index+1;
    calling.last=index;
    multi_release();
    radio_request(ch.hz,ch.mode);
    mem_extra_apply(&ch);
    return 1;
}
static int key_call(void)
{
    if (calling.index) { call_back(1); return 1; }
    uint32_t hz=tuned();
    int band=hz>=144000000 && hz<148000000?0:hz>=430000000 && hz<450000000?2:-1;
    if (band<0 || !p2_call_select(band+((calling.last&2)==band?(calling.last&1):0)))
        menu_ui_note(P2("请先选择日版 144 或 430 MHz","Select JP 144 or 430 MHz first"));
    return 1;
}
static struct {
    uint32_t seq;
    struct p2_slot from,last;
    int index;
} pad_cycle;
static void memo_write(void)
{
    if (p2_is_mem() || !free_receiver()) {
        menu_ui_note(P2("请先选择 VFO","Select VFO first"));
        return;
    }
    int ok=mpad_write(tuned(),tuned_mode());
    pad_cycle.index=0;
    menu_ui_note(ok?P2("已写入速记","Memo stored"):P2("已在速记首位","Already the newest memo"));
}

static int key_mpad(void)
{
    if (!free_receiver() || p2_is_mem()) {
        menu_ui_note(P2("请先选择 VFO","Select VFO first"));
        return 1;
    }
    if (!mpad_count()) { menu_ui_note(P2("速记为空，长按 MPAD 保存","Hold MPAD to store a memo")); return 1; }
    if (!pad_cycle.index || pad_cycle.seq!=mpad_seq() ||
        tuned()!=pad_cycle.last.hz || tuned_mode()!=pad_cycle.last.mode) {
        pad_cycle.from=(struct p2_slot){.hz=tuned(),.mode=tuned_mode()};
        pad_cycle.index=0;
        pad_cycle.seq=mpad_seq();
    }
    struct p2_slot to;
    if (pad_cycle.index>=mpad_count()) {
        to=pad_cycle.from;
        pad_cycle.index=0;
    } else {
        struct mpad_memo memo;
        if (!mpad_get(pad_cycle.index,&memo)) { pad_cycle.index=0; return 1; }
        to=(struct p2_slot){.hz=memo.hz,.mode=memo.mode};
        ++pad_cycle.index;
    }
    if (!radio_mode_ok(to.mode,to.hz)) { pad_cycle.index=0; return 1; }
    keep_band();
    radio_request(to.hz,to.mode);
    pad_cycle.last=to;
    char t[34];
    if (pad_cycle.index) lv_snprintf(t,sizeof t,"MPAD   %d / %d",pad_cycle.index,mpad_count());
    else lv_snprintf(t,sizeof t,P2("已返回原频率","Original VFO restored"));
    menu_ui_note(t);
    return 1;
}

static int key_scan(void)               /* the SCAN page, as stock */
{
    menu_ui_show(P_SCAN);
    return 1;
}

/* RIT/dTX: let go within 1 s, RIT on / off; held 1 s, dTX on / off
 * (radio_ui_update), saved; a note says which */
static void key_rit(int down)
{
    if (down) {
        rit_down = xTaskGetTickCount();
        rit_held = 1;
        return;
    }
    if (!rit_held)                      /* the hold switched dTX: nothing more */
        return;
    if (xTaskGetTickCount()-rit_down>=pdMS_TO_TICKS(1000)) {
        radio_ui_update();              /* delayed GUI tick, take exactly the same hold */
        return;
    }
    rit_held = 0;
    radio_want_rit_on = !rit_on_now();
    radio_ui_update();
}

/* -- the knobs, pushed */
static void multi_release(void)
{
    multi_binding=0;
    multi_counts=0;
    if (scope_adj) {
        scope_adj=UI_SCOPE_ADJ_NONE;
        scope_apply();
    }
}

const char *radio_ui_multi_role(void)
{
    static const char *const names[M_PLACES]={
        [M_RF_POWER]="RF PWR",[M_MIC_GAIN]="MIC G",[M_COMP]="COMP",[M_MONITOR]="MONI",
        [M_KEY_SPEED]="SPEED",[M_CW_PITCH]="PITCH",[M_BKIN_DELAY]="BKIN D"
    };
    if (multi_binding && (multi_binding_mode!=tuned_mode() ||
        (multi_binding==M_COMP && panel_data_on(tuned_mode())))) multi_binding=0;
    if (offset_on()) return rit_on_now() ? (txfreq_dtx()?"R+T":"RIT") : "dTX";
    if (scope_on && scope_adj) return scope_adj==UI_SCOPE_ADJ_REF?"REF":"dB";
    if (multi_binding>=M_PLACES) return adjust_name(multi_binding);
    if (multi_binding && names[multi_binding]) return names[multi_binding];
    if (cp_tune_channel()) return "CH";
    if (calling.index) return "M-CH";
    return vm_state.on_mem?"M-CH":"kHz";
}
static void multi_badge_tap(lv_event_t *e)
{
    (void)e;
    if (!offset_on()) multi_release();
}

/* Recall only a populated, tunable memory. Skip holes and wrap even
 * after a fast spin. p2_try_memory saves/restores the VFO extras. */
static void multi_memory(int steps)
{
    uint8_t list[MEM_N];
    int n=0, below=0,at=-1;
    struct mem_ch c;
    for (int i=0;i<MEM_N;i++) {
        if (!memory_get(i,&c) || !radio_can_tune(c.hz) || !radio_mode_ok(c.mode,c.hz)) continue;
        if (i<vm_state.ch) below++;
        if (i==vm_state.ch) at=n;
        list[n++]=(uint8_t)i;
    }
    if (!n) return;
    if (at<0) at=steps>0?below-1:below;
    int next=list[((at+steps)%n+n)%n];
    if (next!=vm_state.ch) p2_try_memory(next+1);
}
static void multi_tune(int steps)
{
    if (!radio.rx || cp_tune_keying() || !tx_guard_cp_vfo() || hotspot_tuned()) return;
    if (calling.index) {
        int to=(((calling.index-1+steps)%4)+4)%4;
        if (to!=calling.index-1) p2_call_select(to);
        return;
    }
    if (vm_state.on_mem) { multi_memory(steps); return; }
    /* Independent of the selected MAIN TS. Keep the sub-kHz digits. */
    int mode=tuned_mode();
    int64_t next=(int64_t)tuned()+1000LL*steps;
    if (next<0 || next>0xffffffffLL) return;
    uint32_t hz=covered((uint32_t)next,steps>0);
    if (!hz || !radio_mode_ok(mode,hz)) return;
    radio_request(hz,mode==radio.mode?-1:mode);
}
static void multi_turn(int value)
{
    enum { PANEL=1, RIT, SCALE, ASSIGNED, MEMORY, KHZ };
    if (ui_span_popup_is_open()) { ui_span_popup_turn(value); multi_counts=0; return; }
    if (multi_binding && multi_binding_mode!=tuned_mode()) multi_binding=0;
    int role=ui_multi_popup_is_open()?PANEL:offset_on()?RIT:
             (scope_on && scope_adj)?SCALE:multi_binding?ASSIGNED:p2_is_mem()?MEMORY:KHZ;
    if ((ui_popup_is_open() && role!=PANEL) || role!=multi_last) multi_counts=0;
    multi_last=role;
    if (ui_popup_is_open() && role!=PANEL) return;
    /* The encoder delivers quadrature transitions. Do not lose partial
     * detents or apply a half-turn from a different panel. */
    multi_counts+=clamp(value,-16384,16384);
    int steps=multi_counts/4;
    multi_counts%=4;
    if (!steps) return;
    if (role==PANEL) {
        if (multi_mode==tuned_mode()) ui_multi_popup_turn(steps);
        else ui_popup_close();
    }
    else if (role==RIT) rit_by(steps);
    else if (role==SCALE) scope_scale_turn(steps);
    else if (role==ASSIGNED) {
        multi_mode=tuned_mode();
        if (multi_binding>=M_PLACES) { adjust_note(multi_binding,steps); return; }
        multi_aux=0;
        for (int k=0;k<UI_MULTI_PLACES;k++) if (multi_place(multi_mode,k)==multi_binding) {
            multi_adjust(k,steps);
            char note[52];
            lv_snprintf(note,sizeof note,"%s  %s",radio_ui_multi_role(),multi[k].value);
            menu_ui_note(note);
            break;
        }
    } else multi_tune(steps);
}

static int key_multi_push(void)         /* the MULTI column; a second push closes it */
{
    if (ui_multi_popup_is_open())
        ui_multi_popup_push();
    else
        open_multi_popup();
    return 1;
}

static int key_af_push(void)            /* RF GAIN / SQL on the knob */
{
    knob_push();
    return 1;
}

/* -- the microphone's */
static int key_mic_up(void)             /* a step up, as a detent of the MAIN dial */
{
    tune_by(1,0);
    return 1;
}

static int key_mic_dn(void)
{
    tune_by(-1,0);
    return 1;
}

/* VFO / memory: a quick toggle (vm_core.h). On the VFO it saves the VFO
 * and recalls a memory (the one it last recalled if it still holds a
 * channel, else the lowest non-empty one); on a memory it puts the VFO
 * back, each with its shift, tone and width (mem_extra.h). Receive side
 * only (radio_request; never keys). The MEMORY page is the way to pick a
 * particular channel. */

static int key_mic_vm(void)
{
    struct mem_ch c;
    struct vm_act a;
    char t[40];
    int ch, ok = 0, r;

    if (radio_tx.on || !tx_guard_cp_vfo() || hotspot_tuned() || txfreq_split()) return 1;
    if (calling.index) return call_back(1);
    if (!vm_state.on_mem) {             /* going to a memory: choose one */
        ch = vm_state.ch;
        if (ch < 0 || ch >= MEM_N || !memory_get(ch, &c))
            for (ch = 0; ch < MEM_N; ch++)
                if (memory_get(ch, &c))
                    break;
        ok = ch >= 0 && ch < MEM_N && memory_get(ch, &c) &&
             radio_can_tune(c.hz) && radio_mode_ok(c.mode, c.hz);
    } else {
        ch = -1;
    }
    r = vm_toggle(&vm_state, tuned(), tuned_mode(), ok, ok ? c.hz : 0,
                  ok ? c.mode : 0, ok ? ch : -1, &a);
    if (r == VM_NONE) {
        menu_ui_note(tr(STR_RADIO_VM_NONE));
        return 1;
    }
    if (r == VM_TO_MEM)
        mem_extra_vfo_save(&vm_vfo, &c);
    radio_request(a.hz, a.mode);
    if (r == VM_TO_MEM) {
        lv_snprintf(t, sizeof t, tr(STR_RADIO_VM_MEM), a.ch + 1);
        menu_ui_note(mem_extra_apply(&c) ? tr(STR_MEM_SHIFT_NOT_SET) : t);
    } else {
        mem_extra_vfo_back(&vm_vfo);
        menu_ui_note(tr(STR_RADIO_VM_VFO));
    }
    return 1;
}
static int key_mic_4(void) { return not_yet(KEY_MIC_4); }       /* the fourth level (HM-243: none) */

static int (*const key_fn[KEY_COUNT])(void) = {
    [KEY_MENU] = key_menu,         [KEY_FUNCTION] = key_function, [KEY_MSCOPE] = key_mscope,
    [KEY_QUICK] = key_quick,       [KEY_EXIT] = key_exit,         [KEY_AUTO_TUNE] = key_auto_tune,
    [KEY_VOX] = key_vox,
    [KEY_CALL] = key_call,         [KEY_MPAD] = key_mpad,
    [KEY_SCAN] = key_scan,         [KEY_MULTI_PUSH] = key_multi_push,
    [KEY_AF_PUSH] = key_af_push,   [KEY_MIC_UP] = key_mic_up,     [KEY_MIC_DN] = key_mic_dn,
    [KEY_MIC_VM] = key_mic_vm,     [KEY_MIC_4] = key_mic_4,
};

static __attribute__((noinline)) int panel_dispatch(enum key k)
{
    return k > KEY_NONE && k < KEY_COUNT && key_fn[k] ? key_fn[k]() : 0;
}

static int vm_input(const struct input_event *e);
static struct {
    int key;
    TickType_t at;
} long_key;
static void panel_hold(void)
{
    int key=long_key.key;
    long_key.key=0;
    if (ui_popup_is_open() || menu_ui_is_open() || radio_tx.on) return;
    if (key==KEY_MPAD) memo_write();
    if (key==KEY_CALL) menu_ui_show(P_DR);
    if (key==KEY_MSCOPE) radio_ui_scope();
    if (key==KEY_AUTO_TUNE && tuned_mode()==RADIO_DV) cs_rx_key(1);
}
static int panel_press(const struct input_event *e)
{
    if (e->type!=INPUT_KEY) return 0;
    if (e->value && e->id!=long_key.key) long_key.key=0;
    if (e->id!=KEY_MPAD && e->id!=KEY_CALL && e->id!=KEY_MSCOPE &&
        !(e->id==KEY_AUTO_TUNE && tuned_mode()==RADIO_DV)) return 0;
    if (e->value) {
        if (!ui_popup_is_open()) {
            long_key.key=e->id;
            long_key.at=xTaskGetTickCount();
        }
    } else if (long_key.key==e->id) {
        if (xTaskGetTickCount()-long_key.at>=pdMS_TO_TICKS(1000)) panel_hold();
        else {
            long_key.key=0;
            if (!ui_popup_is_open()) panel_dispatch((enum key)e->id);
        }
    }
    return 1;
}
static int quarter_ok(int mode)
{
    return mode==RADIO_CW || mode==RADIO_CWR || mode==RADIO_RTTY || mode==RADIO_RTTYR ||
           ((mode==RADIO_LSB || mode==RADIO_USB) && panel_data_on(mode));
}
static int quarter_on(void)
{
    return quarter && quarter_ok(tuned_mode()) && (!ts_on() || fine_hz);
}
int radio_ui_input(const struct input_event *e)
{
    static int counts,per_click,prior_mode,be_locked,prior_popup,prior_xfc;
    int modal=ui_popup_id();

    if (!radio_ui_shown())
        return 0;
    /* SET > Function > Emergency Key: its key's presses go to the quick
     * press detector, on every page (emg_ui.h); OFF, the key as ever */
    if (emg_ui_key(e))
        return 1;
    if (e->type==INPUT_KEY && e->value && p2_voice_busy() && e->id!=KEY_SPEECH) {
        p2_voice_stop();
        if (e->id==KEY_EXIT) return 1;
    }
    /* EXIT stops a replay playing first, wherever it is pressed */
    if (e->type == INPUT_KEY && e->id == KEY_EXIT && e->value && replay_playing()) {
        replay_stop();
        return 1;
    }
    if (call_alert_input(e))            /* CALLS TO YOU, over any page */
        return 1;
    /* Discard a partial VFO detent when ownership passes to one of the
     * editors. Their per-wheel remainders live in the popup itself. */
    if (e->type==INPUT_KEY && e->id==KEY_XFC && !e->value && xfc_held) {
        key_xfc(0); return 1;
    }
    if (fusion_home && p2_alert_input(e)) return 1;
    if (modal!=prior_popup || menu_ui_is_open() || p2_offset_active() || p2_filter_bandwidth() || ui_func_is_open() || p2_time_view()) {
        prior_popup=modal;
        counts=0;
        multi_counts=0;
    }
    if (align_cw.active && (e->type==INPUT_TOUCH || (e->type==INPUT_DIAL && e->id!=DIAL_AF) ||
            (e->type==INPUT_KEY && e->value && e->id!=KEY_AUTO_TUNE))) align_cancel();
    if (p2_csql_input(e) || cs_rx_input(e) || agc_input(e) || vm_input(e) || scope_input(e) || p2_time_input(e) || p2_offset_input(e) || p2_filter_input(e) || p2_band_input(e) || p2_sheet_input(e))
        return 1;
    /* From FUNCTION 2, the first complete MULTI detent opens the DUP
     * draft and adjusts it. No step lost and no immediate write. */
    if (e->type==INPUT_DIAL && e->id==DIAL_MULTI && ui_func_is_open() && ui_func_page()==2) {
        int n=ui_func_rotary(e->value);
        if (n) {
            struct input_event turn=*e;
            turn.value=n;
            p2_offset_open(func_refresh);
            if (p2_offset_active()) p2_offset_input(&turn);
        }
        return 1;
    }
    if (menu_ui_is_open()) long_key.key=0;
    if (menu_ui_input(e))               /* a MENU / SET / QUICK page open: its keys */
        return 1;
    if (call_ui_input(e))               /* a history page open: the dial and EXIT are its */
        return 1;
    /* a scan running: any key, or the MAIN dial, stops it where it is */
    if (scan_ui_running() && ((e->type == INPUT_KEY && e->value) ||
                              (e->type == INPUT_DIAL && e->id == DIAL_MAIN))) {
        scan_ui_stop();
        return 1;
    }
    if (panel_press(e)) return 1;
    switch (e->type) {
    case INPUT_DIAL:
        if (e->id == DIAL_MAIN) {
            /* Modal editors consume their dial first. 1/4 reduces pulse
             * rate, not the step itself. XFC still owns split tuning. */
            int n=quarter_on()?16:4;
            if (per_click!=n || prior_mode!=tuned_mode() || dial_lock!=be_locked || prior_xfc!=xfc_held) {
                counts=0; per_click=n; prior_mode=tuned_mode(); be_locked=dial_lock; prior_xfc=xfc_held;
            }
            if ((dial_lock && !(xfc_held && txfreq_split())) || calling.index) { counts=0; return 1; }
            counts += e->value;
            if (xfc_held && txfreq_split())
                split_by(counts / n);   /* XFC held in SPLIT: the TX frequency, as stock */
            else
                tune_by(counts / n,n==4);
            counts %= n;
        } else if (e->id == DIAL_AF) {
            knob_turn(e->value);
        } else if (e->id == DIAL_PBT) {
            p2_pbt_turn(e->value);
        } else if (e->id == DIAL_MULTI) {
            multi_turn(e->value);
        } else {
            return 0;
        }
        return 1;
    case INPUT_KEY:
        if (e->id == KEY_SPEECH) {      /* down and up: speak or lock */
            key_speech(e->value);
            return 1;
        }
        if (e->id==KEY_PBT_PUSH) { p2_pbt_push(e->value); return 1; }
        if (e->id == KEY_RIT) {         /* down and up both: held, dTX */
            key_rit(e->value);
            return 1;
        }
        if (e->id == KEY_XFC) {         /* down and up both: listening while held */
            key_xfc(e->value);
            return 1;
        }
        if (e->id == KEY_MULTI_PUSH && ui_span_popup_is_open()) {
            if (e->value)
                ui_span_popup_push();   /* the width: 1-2-5 or fine */
            return 1;
        }
        /* Delay only when a hold has a distinct meaning. */
        if (e->id==KEY_MULTI_PUSH && !ui_multi_popup_is_open() &&
            (offset_on() || multi_binding || (scope_on && scope_adj) || multi_held)) {
            if (e->value) {
                multi_down = xTaskGetTickCount();
                multi_held = 1;
                return 1;
            }
            if (!multi_held)            /* the hold cleared RIT: nothing more */
                return 1;
            multi_held = 0;
            if (xTaskGetTickCount()-multi_down>=pdMS_TO_TICKS(1000)) {
                if (offset_on()) radio_want_rit=0;
                else multi_release();
                return 1;
            }
        } else if (!e->value) {         /* act on the key going down */
            return 0;
        }
        return panel_dispatch((enum key)e->id);
    default:
        return 0;
    }
}

/* made-up scope data: noise and a few stations, moving a little */
static void demo_line(uint32_t centre)
{
    static uint8_t line[240];
    static uint32_t seed = 1;
    static unsigned t;
    static const struct { int at, width, level; } st[] = {
        { 40, 10, 150 }, { 96, 14, 120 }, { 120, 16, 210 }, { 168, 12, 170 }, { 214, 9, 90 },
    };

    t++;
    for (int i = 0; i < 240; i++) {
        int v;

        seed = seed * 1103515245 + 12345;
        v = 40 + (seed >> 16 & 31);
        for (unsigned k = 0; k < sizeof st / sizeof st[0]; k++) {
            int d = i - st[k].at, w = st[k].width;

            if (d > -w && d < w) {
                int lvl = st[k].level - (int)((t * 7 + k * 40) % 60);

                v += lvl * (w * w - d * d) / (w * w);
            }
        }
        line[i] = v > 255 ? 255 : v;
    }
    ui_scope_push(scope, line, 240);
}

/* The FT8 / FT4 decodes on the scope (ft8_view.h, ft8_marks): the calls
 * heard in the last two slots on this very dial (one of the FT8 page's
 * TUNE frequencies, USB), each at its RF, dial + its audio; CQs green,
 * those with our call red, the rest cyan. Worked out again with each new
 * decode and each second (they age out). The decodes come from the FT8
 * page's receiver, which runs only while that page is open (or FT8 in
 * background): after it closes they show until they age. Into @out (at
 * most @max), how many. */
#define FT8_SPOT_LINES 32               /* the newest decodes looked at */

static int ft8_spots(struct ft8_mark *out, int max)
{
    struct ft8_line l[FT8_SPOT_LINES];
    struct settings set;
    char me[sizeof set.ft8_call];
    uint32_t seq = ft8_rx_seq(), dial = radio_want_hz ? radio_want_hz : radio.hz;
    int n = 0;

    while (n < FT8_SPOT_LINES && seq > (uint32_t)n && !ft8_rx_line(seq - 1 - (uint32_t)n, &l[n]))
        n++;
    if (!n || radio.mode != RADIO_USB || !dial)
        return 0;
    /* Painting a cached spot is not a request for a faster network
     * polling interval. The active decoder owns that request. */
    struct p2_tick tick;
    p2_radio_read(0, &tick);
    int32_t utc = p2_precise(&tick) ? (int32_t)(tick.utc_ms % 86400000) : -1;
    settings_get(&set);
    memcpy(me, set.ft8_call, sizeof me);
    me[sizeof me - 1] = 0;
    return ft8_marks(l, n, 1, dial, utc, me, out, max);
}

/* ---- the mode labels (SET > Function > Mode Labels on Scope, autoid.h):
 * the mode detector (autoid_rx.c) runs while the scope is in sight and the
 * receivers' work area is free; each answer for a signal in the passband
 * becomes a label at its RF, amber, dimmed after AUTOID_FADE_MS, gone
 * after AUTOID_GONE_MS. A touch on one opens its page (autoid_open). */
#define AID_COLOUR      UI_AMBER
#define AID_COLOUR_FADE 0x9C7434        /* amber dimmed */
#define AID_RANK        4000            /* over FT8's calls where they collide (ft8_label_rank < 4000) */
#define AID_RANK_FADE   500             /* ... dimmed: under the CQs */
#define AID_NOTE_RANK   (-1000)         /* "Labels paused": under everything */

static struct autoid_marks aid;
static volatile int aid_touched;        /* a label touched: its slot + 1, for the next update */
static char aid_busy[32];               /* the scope's note while paused, "" none */

static uint32_t aid_now(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

static void aid_spot_tapped(int tap)
{
    aid_touched = tap;                  /* acted on in radio_ui_update, not in LVGL's handler */
}

/* what the detector should do now; its new answers as labels */
static void aid_poll(void)
{
    static uint32_t seq_seen;
    struct settings set;
    struct autoid_in in;
    struct ft8_rx_status fs;
    struct autoid_rx_status st;
    int run;

    settings_get(&set);
    ft8_rx_status(&fs);
    in.setting = set.scope_labels;
    in.scope_shown = scope && scope_on && !demo && radio.rx && !menu_ui_is_open();
    in.radio_mode = radio.mode;
    in.ft8_on = fs.state != FT8_RX_OFF;
    in.wspr_on = wspr_rx_wanted();
    in.owner = sbx_rxmode_owner();
    run = autoid_run(&in);
    autoid_rx_want(run);
    autoid_busy_text(&in, aid_busy, sizeof aid_busy);
    if (run == AID_OFF || run == AID_MODE)
        autoid_clear(&aid);
    autoid_rx_status(&st);
    if (st.seq != seq_seen) {
        seq_seen = st.seq;
        if (run != AID_OFF && autoid_mode_ok(st.mode)) {
            int label = autoid_label(st.code, st.mode == RADIO_USB, st.dial_hz);
            int width = label == AID_RTTY || label == AID_AFSK ? st.shift_hz : 0;

            if (label != AID_NONE &&
                autoid_in_passband(&st.side, st.freq_hz, st.freq_hz + width, st.pb_lo, st.pb_hi))
                autoid_put(&aid, label, &st.side, st.dial_hz, st.freq_hz, st.shift_hz, aid_now());
        }
    }
    autoid_expire(&aid, aid_now());
}

/* HELL's ink tone in the settings, where HELL.BIN reads it at its start;
 * @hz: set to it first (in the page's range, on its step), 0 only read */
static int hell_tone_kept(int hz)
{
    struct dig_cfg d;

    dig_cfg_load(&d);
    if (hz) {
        d.hell.tone = hell_tone(hz);
        dig_cfg_store(&d);
    }
    return d.hell.tone;
}

/* RTTY's and PSK's, for RTTY.BIN and PSK.BIN: the tones of the signal, the
 * rest of the page's choices as saved */
static void rtty_kept(int mark_hz, int shift_hz, int reverse)
{
    struct dig_cfg d;

    dig_cfg_load(&d);
    for (int i = 0; i < DIG_SHIFTS; i++)
        if (dig_shift_hz[i] == shift_hz)
            d.rtty.shift_i = i;
    d.rtty.mark = mark_hz;
    d.rtty.rev = reverse != 0;
    dig_cfg_store(&d);
}

static void psk_kept(int hz, int psk63)
{
    struct dig_cfg d;

    dig_cfg_load(&d);
    d.psk.hz = hz < DIG_CFG_PSK_LO ? DIG_CFG_PSK_LO : hz > DIG_CFG_PSK_HI ? DIG_CFG_PSK_HI : hz;
    d.psk.mode = psk63 != 0;
    dig_cfg_store(&d);
}

/* a label touched: its page, set to the signal (autoid_open). Receive
 * pages only; the dial moves only when the signal is outside the page's
 * tone range. */
static void aid_open_page(int slot)
{
    struct autoid_side side;
    struct autoid_open o;
    const struct autoid_mark *m;

    if (slot < 0 || slot >= AUTOID_MARKS || (m = &aid.m[slot])->label == AID_NONE)
        return;
    if (!radio_rx_side(&side.carrier, &side.lower, &side.bfo))
        return;
    autoid_open(m, radio.mode, rx_hz(), &side, cw_ui_pitch(), hell_tone_kept(0), &o);
    LOGI("mode label %d touched: page %s, tone %d, shift %d%s, dial moved %ld Hz", m->label, menu_nav_name(o.page),
         o.tone_hz, o.shift_hz, o.reverse ? " (reverse)" : "", (long)o.move_hz);
    if (o.page == P_NONE) {
        if (o.note[0])
            menu_ui_note(o.note);       /* a label with no page (AUTOID_NO_DECODER) */
        return;
    }
    if (o.move_hz)
        radio_request((uint32_t)((int64_t)tuned() + o.move_hz), -1);
    switch (o.page) {
    case P_CW: cw_ui_tune(o.tone_hz); break;
    case P_RTTY: rtty_kept(o.tone_hz, o.shift_hz, o.reverse); break;
    case P_PSK: psk_kept(o.tone_hz, o.psk63); break;
    case P_HELL: hell_tone_kept(o.tone_hz); break;
    case P_FT8: ft8_rx_set_ft4(o.ft4); break;
    default: break;
    }
    menu_ui_show(o.page);
    if (o.note[0])
        menu_ui_note(o.note);
}

/* what the scope labels: FT8's calls, the mode labels, the note while
 * they are paused; given to the scope when that changes (each new decode
 * and each second, as the labels age) */
#define SPOT_TEXT 20

static void scope_spots(void)
{
    static TickType_t at;
    static uint32_t seq_seen;
    static struct { uint32_t hz, colour; int rank, tap; char text[SPOT_TEXT]; } shown[UI_SCOPE_SPOTS];
    static char text[UI_SCOPE_SPOTS][SPOT_TEXT];
    struct ft8_mark m[UI_SCOPE_SPOTS];
    struct ui_spot sp[UI_SCOPE_SPOTS];
    uint32_t seq = ft8_rx_seq(), now = aid_now();
    int k, n, same, ft8_seen = 0;

    if (aid_touched) {
        int t = aid_touched;

        aid_touched = 0;
        aid_open_page(t - 1);
    }
    if (seq == seq_seen && xTaskGetTickCount() - at < pdMS_TO_TICKS(200) && ft8_spots_n >= 0)
        return;
    seq_seen = seq;
    at = xTaskGetTickCount();
    aid_poll();
    k = ft8_spots(m, UI_SCOPE_SPOTS);
    for (n = 0; n < k; n++) {
        lv_snprintf(text[n], SPOT_TEXT, "%s", m[n].call);
        sp[n].hz = m[n].hz;
        sp[n].colour = m[n].kind == FT8_ME ? UI_RED : m[n].kind == FT8_CQ ? UI_GREEN : UI_CYAN;
        sp[n].rank = m[n].rank;
        sp[n].tap = 0;
        ft8_seen = 1;
    }
    for (int i = 0; i < AUTOID_MARKS && n < UI_SCOPE_SPOTS; i++) {
        const struct autoid_mark *a = &aid.m[i];
        int age = autoid_age(a, now);

        /* FT8's own calls there: no "FT8" over them */
        if (age == AID_AGE_GONE || (ft8_seen && (a->label == AID_FT8 || a->label == AID_FT4Q)))
            continue;
        autoid_text(a->label, a->shift_hz, text[n], SPOT_TEXT);
        sp[n].hz = a->rf_hz;
        sp[n].colour = age == AID_AGE_FRESH ? AID_COLOUR : AID_COLOUR_FADE;
        sp[n].rank = age == AID_AGE_FRESH ? AID_RANK : AID_RANK_FADE;
        sp[n].tap = i + 1;
        n++;
    }
    if (aid_busy[0] && n < UI_SCOPE_SPOTS) {
        lv_snprintf(text[n], SPOT_TEXT, "%s", aid_busy);
        sp[n].hz = rx_hz();
        sp[n].colour = UI_DIM;
        sp[n].rank = AID_NOTE_RANK;
        sp[n].tap = 0;
        n++;
    }
    same = n == ft8_spots_n;
    for (int i = 0; i < n; i++) {
        sp[i].text = text[i];
        same = same && sp[i].hz == shown[i].hz && sp[i].colour == shown[i].colour && sp[i].rank == shown[i].rank &&
               sp[i].tap == shown[i].tap && !strcmp(text[i], shown[i].text);
    }
    if (same)
        return;
    for (int i = 0; i < n; i++) {
        shown[i].hz = sp[i].hz;
        shown[i].colour = sp[i].colour;
        shown[i].rank = sp[i].rank;
        shown[i].tap = sp[i].tap;
        memcpy(shown[i].text, text[i], SPOT_TEXT);
    }
    ft8_spots_n = n;
    ui_scope_set_spots(scope, sp, n);
}

/* Native soft keys for the built-in layout only. Kept in this translation
 * unit to use the same tuning, V/M, filter, scope and TS handlers as the
 * physical controls. No extra task, RF path or synthetic data source. */
enum { H_BAND=20,H_VFO,H_METER,H_IMAGE,H_TS,H_VM,H_MEM,H_CALL,H_GROUP,H_AB,H_MW,H_CLR,
       H_SELECT,H_TO_VFO,H_BACK,H_DV,H_CONFIRM };
static struct {
    lv_obj_t *role,*role_word,*activity,*source,*overload;
    lv_obj_t *vfo,*vfo_word,*vfo_step,*picture,*digital,*signal,*sword,*svalue,*row[2],*hold,*span_key,*speed_key,*marker_key;
    int page,level,which,expanded,activity_kind,source_kind;
    struct p2_slot v[2];
} home;

#define PANEL_TAG 0x33564b50u
void p2_panel_load(const struct p2_panel *p)
{
    if (!p || p->tag!=PANEL_TAG) return;
    home.which=p->which&1u;
    if (radio_mode_ok(p->other.mode,p->other.hz)) home.v[1-home.which]=p->other;
    ui_meter_settings(p->scale,p->mask);
    unsigned pref=p->other.reserved[0];
    unsigned mn=p->other.reserved[1] | (unsigned)p->other.reserved[2]<<8;
    if ((mn&511)>=10 && (mn&511)<=500 && ((mn>>9)&3)<3) {
        panel_notch_hz=(mn&511)*10;
        panel_notch_width=(mn>>9)&3;
        panel_notch_preferred=(mn&2048u)?2:1;
    }
    detail.speed=pref%4<3?(int)(pref%4):0;
    detail.marker=(pref>>2)%4<3?(int)((pref>>2)%4):0;
    quarter=p->quarter==1;
    fine_hz=p->fine==1;
    calling.last=p->call<4?p->call:0;
    if (!vm_state.on_mem && p->last_ch<=MEM_N) vm_state.ch=(int)p->last_ch-1;
    memcpy(stars,p->select,sizeof stars);
}
void p2_panel_save(struct p2_panel *p)
{
    taskENTER_CRITICAL();
    *p=(struct p2_panel){.tag=PANEL_TAG,.other=home.v[1-home.which],
        .which=home.which,.scale=ui_meter_scale(),.mask=ui_meter_mask(),.quarter=quarter,
        .fine=fine_hz,.last_ch=vm_state.ch+1,.call=calling.last};
    p->other.reserved[0]=(uint8_t)(detail.speed | detail.marker<<2);
    unsigned mn=panel_notch_hz/10 | (unsigned)panel_notch_width<<9 |
                (panel_notch_preferred==2?2048u:0);
    p->other.reserved[1]=(uint8_t)mn;
    p->other.reserved[2]=(uint8_t)(mn>>8);
    memcpy(p->select,stars,sizeof stars);
    taskEXIT_CRITICAL();
}
static void show_obj(lv_obj_t *o,int visible)
{
    if(visible && lv_obj_has_flag(o,LV_OBJ_FLAG_HIDDEN))lv_obj_remove_flag(o,LV_OBJ_FLAG_HIDDEN);
    if(!visible && !lv_obj_has_flag(o,LV_OBJ_FLAG_HIDDEN))lv_obj_add_flag(o,LV_OBJ_FLAG_HIDDEN);
}
static void sync_label(lv_obj_t *o,const char *label)
{
    if(strcmp(lv_label_get_text(o),label))lv_label_set_text(o,label);
}
static const char *const meter_names[UI_METER_LOWER_COUNT]={"Po","SWR","ALC","COMP","Vd","Id"};
static void meter_action(lv_event_t *e)
{
    int what=ui_press(e);
    if (what==UI_PRESS_TAP) {
        ui_meter_cycle();
        lv_obj_invalidate(lv_event_get_current_target(e));
        repaint=1;
    } else if (what==UI_PRESS_HOLD) {
        p2_meters_set(1);
        repaint=1;
    }
}
static lv_obj_t *meter_buttons[UI_METER_LOWER_COUNT];
static void meter_buttons_update(void)
{
    for (int i=0;i<UI_METER_LOWER_COUNT;i++) {
        lv_obj_t *o=meter_buttons[i];
        int on=ui_meter_mask()&(1u<<i);
        p2_fill(o,on?F_DEEP:F_BTN,7);
        p2_edge(o,on?F_ACC:F_EDGE);
        sync_label(lv_obj_get_child(o,-1),on?"ON":"OFF");
        lv_obj_set_style_text_color(lv_obj_get_child(o,-1),ui_c(on?F_ACC:F_SUB),0);
    }
}
static void meter_choice(lv_event_t *e)
{
    if (!ui_meter_toggle(P2_ID(e))) {
        menu_ui_note(P2("请至少保留一个仪表","Keep one meter enabled"));
        return;
    }
    meter_buttons_update();
}
void radio_ui_meter_options(void)
{
    lv_obj_t *p=ui_popup_open(0,51,480,221,"",0);
    if (!p) return;
    lv_obj_set_style_bg_grad_dir(p,LV_GRAD_DIR_NONE,0);
    p2_fill(p,F_TOP,9);p2_edge(p,F_EDGE);
    p2_label(p,P2("仪表切换","Meter Select"),18,F_TXT,0,-88);
    for(int i=0;i<UI_METER_LOWER_COUNT;i++) {
        lv_obj_t *k=meter_buttons[i]=p2_button(p,7+(i%3)*157,42+(i/3)*63,151,57,
                F_BTN,0,0,0,meter_choice,i);
        p2_label(k,meter_names[i],18,F_TXT,0,-11);
        p2_label(k,"",14,F_ACC,0,12);
    }
    p2_label(p,P2("短按切换已启用的表，长按查看全部","Tap to cycle · Hold for all meters"),14,F_SUB,-47,84);
    ui_popup_place_return(384,171,88,41);
    meter_buttons_update();
}
/* The stock VFO/MEMORY panel (3-1, 9-2). Write and erase require a
 * deliberate hold and a second acknowledgement of the exact destination.
 * A changed source, channel, or radio state cancels the acknowledgement. */
static struct {
    int id, edit, op, ch, turns[2];
    uint32_t seq, hz;
    int mode;
    lv_obj_t *target,*buttons[5];
} vm_menu;
static void vm_closed(void) { vm_menu.id=0; }
static void vfo_panel(void);
static void write_label(void)
{
    char t[68];
    struct mem_ch old;
    int ch=vm_menu.ch;
    if (memory_get(ch,&old)) lv_snprintf(t,sizeof t,"M %02d    %u.%06u   %s",ch+1,
            (unsigned)(old.hz/1000000),(unsigned)(old.hz%1000000),memory_mode_name(old.mode));
    else lv_snprintf(t,sizeof t,P2("M %02d    空信道","M %02d    Blank"),ch+1);
    sync_label(vm_menu.target,t);
}
static void write_step(int d)
{
    vm_menu.ch=((vm_menu.ch+d)%MEM_N+MEM_N)%MEM_N;
    write_label();
}
static void write_accept(lv_event_t *e)
{
    int op=P2_ID(e);
    if (op!=H_CONFIRM) { write_step(op); return; }
    int ch=vm_menu.ch;
    struct mem_ch old={0};
    int used=memory_get(ch,&old);
    if (!free_receiver() || calling.index || vm_menu.seq!=memory_seq() ||
        tuned()!=vm_menu.hz || tuned_mode()!=vm_menu.mode) {
        ui_popup_close();
        menu_ui_note(P2("状态已变化，操作已取消","Changed state · Cancelled"));
        return;
    }
    if (vm_menu.op==H_CLR) {
        if (!used) { menu_ui_note(P2("空信道","Blank channel")); return; }
        if (vm_state.on_mem && ch==vm_state.ch) key_mic_vm();
        memory_put(ch,0);
        p2_memory_erased(ch);
    } else {
        old.hz=tuned();
        old.mode=tuned_mode();
        mem_extra_capture(&old);
        memory_put(ch,&old);
        if (!vm_state.on_mem) vm_state.ch=ch;
    }
    ui_popup_close();
    menu_ui_note(vm_menu.op==H_CLR?P2("信道已清除","Memory cleared"):P2("已写入信道","Memory written"));
}
static void memory_confirm(int op)
{
    if (!free_receiver() || calling.index) return;
    int clear=op==H_CLR;
    lv_obj_t *p=ui_popup_open(0,81,480,191,"",vm_closed);
    if (!p) return;
    lv_obj_set_style_bg_grad_dir(p,LV_GRAD_DIR_NONE,0);
    p2_fill(p,F_TOP,9);p2_edge(p,F_EDGE);
    vm_menu.id=ui_popup_id();
    vm_menu.edit=1;
    vm_menu.op=op;
    vm_menu.seq=memory_seq();
    vm_menu.hz=tuned();
    vm_menu.mode=tuned_mode();
    vm_menu.ch=vm_state.ch>=0?vm_state.ch:0;
    vm_menu.turns[0]=vm_menu.turns[1]=0;
    p2_label(p,clear?P2("清除存储信道","Clear memory"):P2("写入存储信道","Write memory"),18,F_TXT,0,-72);
    p2_button(p,9,47,63,45,F_BTN,"-",22,F_TXT,write_accept,-1);
    p2_button(p,407,47,63,45,F_BTN,"+",22,F_TXT,write_accept,1);
    vm_menu.target=p2_label(p,"",18,F_ACC,0,-25);
    write_label();
    char t[68];
    if (clear) lv_snprintf(t,sizeof t,P2("确认后将清除该信道","Clears the selected memory"));
    else lv_snprintf(t,sizeof t,P2("将写入  %u.%06u  %s","Replace with  %u.%06u  %s"),
        (unsigned)(tuned()/1000000),(unsigned)(tuned()%1000000),memory_mode_name(tuned_mode()));
    p2_label(p,t,16,F_WARM,0,17);
    p2_button(p,9,136,304,46,clear?F_RED:F_ACC,clear?P2("确认清除","Confirm clear"):
          P2("确认写入","Confirm write"),16,F_INK,write_accept,H_CONFIRM);
    ui_popup_place_return(321,136,149,46);
}
static void select_filter(lv_event_t *e)
{
    int i=P2_ID(e);
    if ((unsigned)i<=4) star_filter=i;
    ui_popup_close();
}
static void select_menu(void)
{
    lv_obj_t *p=ui_popup_open(0,110,480,162,"",vm_closed);
    if (!p) return;
    vm_menu.id=ui_popup_id();
    vm_menu.edit=0;
    lv_obj_set_style_bg_grad_dir(p,LV_GRAD_DIR_NONE,0);
    p2_fill(p,F_TOP,9);p2_edge(p,F_EDGE);
    const char *names[]={P2("全部","All"),"* 1","* 2","* 3","* 1-3"};
    p2_label(p,P2("选择扫描范围","Memory scan selection"),18,F_TXT,0,-60);
    for (int i=0;i<5;i++) {
        int on=i==star_filter;
        lv_obj_t *o=p2_button(p,7+i*94,44,89,52,on?F_DEEP:F_BTN,names[i],16,
                on?F_ACC:F_TXT,select_filter,i);
        if (on) p2_edge(o,F_ACC);
    }
    p2_label(p,P2("仅影响存储扫描","Applies to memory scan only"),14,F_SUB,-67,47);
    ui_popup_place_return(355,107,114,45);
}
static void split_store(uint32_t hz)
{
    home.v[1-home.which]=(struct p2_slot){.hz=hz,.mode=tuned_mode()};
}
static int split_prepare(int quick)
{
    uint32_t here=tuned();
    int m=tuned_mode(), band=tx_guard_band_of(here,here);
    if (!radio.rx || radio_tx.on || p2_is_mem() || !tx_guard_cp_vfo() ||
        cp_tune_keying() || hotspot_tuned() || band<0 || RADIO_MODE_DV(m) ||
        radio.mode!=m || radio.hz!=here || not_now(cp_tune_stay())) return 0;
    struct p2_slot other=home.v[1-home.which];
    uint32_t to=quick || !other.hz?here:other.hz;
    if ((!quick && other.hz && other.mode!=m) || tx_guard_band_of(to,to)!=band ||
        !radio_mode_ok(m,to) || txfreq_set_split_hz(to)) {
        menu_ui_note(P2("请先将两个 VFO 设为同频段、同模式","Match both VFO bands and modes first"));
        return 0;
    }
    split_store(to);
    return 1;
}
static void match_ab(int match)
{
    if (txfreq_split() && radio.rx && !radio_tx.on && !p2_is_mem() && !cp_tune_keying() &&
        !hotspot_tuned() && tx_guard_cp_vfo() && !not_now(cp_tune_stay())) {
        uint32_t now=tuned(), dst=txfreq_split_hz();
        int m=tuned_mode(), band=tx_guard_band_of(now,now);
        if (band<0 || radio.hz!=now || radio.mode!=m || !radio_mode_ok(m,dst) ||
            tx_guard_band_of(dst,dst)!=band || txfreq_set_split_hz(now)) return;
        home.v[home.which]=(struct p2_slot){.hz=now,.mode=m};
        split_store(match?now:dst);
        txfreq_keep();
        if (!match) { home.which=1-home.which; radio_request(dst,m); }
        return;
    }
    if (!free_receiver() || p2_is_mem()) {
        menu_ui_note(P2("请先返回 VFO 并关闭 SPLIT","Return to VFO and turn SPLIT off"));
        return;
    }
    struct p2_slot here={.hz=tuned(),.mode=tuned_mode()};
    home.v[home.which]=here;
    int to=1-home.which;
    if(match) {
        home.v[to]=here;
        menu_ui_note(P2("两个 VFO 已同步","VFO A and B matched"));
        return;
    }
    if(!home.v[to].hz)home.v[to]=here;
    struct p2_slot dst=home.v[to];
    if(!radio_mode_ok(dst.mode,dst.hz)) {
        menu_ui_note(P2("该模式当前不可用","Mode unavailable"));
        return;
    }
    keep_band();
    home.which=to;
    radio_request(dst.hz,dst.mode);
}
static void vfo_choose(lv_event_t *e)
{
    int press=ui_press(e);
    if (!press) return;
    int op=P2_ID(e),held=press==UI_PRESS_HOLD;
    if (radio_tx.on) return;
    if (op==H_AB) {
        match_ab(held);
        if (!held) ui_popup_close();
        return;
    }
    if (op==H_MW || op==H_CLR) {
        if (held) memory_confirm(op);
        else menu_ui_note(P2("长按约 1 秒选择目标信道","Hold 1 s to select a channel"));
        return;
    }
    if (op==H_SELECT) {
        if (held) { select_menu(); return; }
        if (vm_state.on_mem && !calling.index) {
            mark_memory(vm_state.ch,p2_memory_mark(vm_state.ch)+1);
            ui_popup_close();
        } else menu_ui_note(P2("请先选择存储信道","Select a memory first"));
        return;
    }
    if (op==H_TO_VFO) {
        if (!held) { menu_ui_note(P2("长按约 1 秒复制到 VFO","Hold 1 s to copy to VFO")); return; }
        if (!vm_state.on_mem || calling.index || !free_receiver()) return;
        vm_state.vfo_hz=tuned();
        vm_state.vfo_mode=tuned_mode();
        /* Retain the recalled tone, shift and IF slot when VFO is selected. */
        struct mem_ch c={.hz=tuned(),.mode=tuned_mode()};
        mem_extra_vfo_save(&vm_vfo,&c);
        home.v[home.which]=(struct p2_slot){.hz=tuned(),.mode=tuned_mode()};
        menu_ui_note(P2("已复制，请点 VFO","Copied · Select VFO"));
        return;
    }
    ui_popup_close();
    if (op==H_GROUP) { menu_ui_show(P_MEM); return; }
    if (op==H_CALL) { if (!calling.index) key_call(); return; }
    if (op==H_VM || op==H_MEM) {
        if (!free_receiver()) return;
        if (calling.index) call_back(1);
        if ((op==H_MEM)!=!!vm_state.on_mem) key_mic_vm();
    }
}
static void vfo_panel(void)
{
    lv_obj_t *p=ui_popup_open(0,113,480,159,"",vm_closed);
    if (!p) return;
    vm_menu.id=ui_popup_id();
    vm_menu.edit=0;
    lv_obj_set_style_bg_grad_dir(p,LV_GRAD_DIR_NONE,0);
    p2_fill(p,F_TOP,9);p2_edge(p,F_EDGE);
    p2_label(p,P2("VFO / 存储信道","VFO / MEMORY"),18,F_TXT,0,-60);
    int keys[]={H_VM,H_MEM,H_CALL,H_GROUP,H_AB,H_MW,H_CLR,H_SELECT,H_TO_VFO};
    const char *names[]={"VFO","MEMO","CALL","GROUP","A/B","MW","M-CLR","SELECT","M→VFO"};
    for (int i=0;i<9;i++) {
        int on=keys[i]==(calling.index?H_CALL:vm_state.on_mem?H_MEM:H_VM);
        lv_obj_t *k=p2_button(p,6+(i%5)*94,38+(i/5)*58,89,52,on?F_DEEP:F_BTN,
                              names[i],16,on?F_ACC:F_TXT,0,0);
        if(on)p2_edge(k,F_ACC);
        ui_press_bind(k,vfo_choose,keys[i]);
    }
    ui_popup_place_return(382,96,89,52);
}
static int vm_input(const struct input_event *e)
{
    if (!vm_menu.id || ui_popup_id()!=vm_menu.id || e->type==INPUT_TOUCH) return 0;
    if (e->type==INPUT_DIAL) {
        if (e->id==DIAL_AF) return 0;
        if (vm_menu.edit && (e->id==DIAL_MAIN || e->id==DIAL_MULTI)) {
            int *x=&vm_menu.turns[e->id==DIAL_MAIN];
            *x+=e->value;
            if (*x/4) write_step(*x/4);
            *x%=4;
        }
    } else if (e->type==INPUT_KEY && e->id==KEY_EXIT && e->value) ui_popup_close();
    return 1;
}
#include "p2_scope.inc"
void radio_ui_report(struct radio_ui_report *out)
{
    struct settings s;
    settings_get(&s);
    int m=tuned_mode();
    *out=(struct radio_ui_report){
        .vfo=home.which,.lock=dial_lock,.scale=ui_meter_scale(),
        .memory=vm_state.on_mem?vm_state.ch+1:0,.call=calling.index,
        .fine=fine_hz && fine_ok(m),.quarter=quarter_on(),
        .scope=!scope_on?0:detail.mini?1:scope_expd()?3:2,.speed=detail.speed,
        .marker=detail.marker,.ref2=scope_ref2(),
        .agc=panel_agc_code(m,agc_now()),.notch=panel_notch_kind(m,radio.notch),
        .pos=panel_notch_hz,.width=panel_notch_width,.nb=voice_set_nb_level(&s),
        .depth=voice_set_nb_depth(&s),.blank=voice_set_nb_width(&s),
        .nr=!!radio.nr,.level=voice_set_nr_level(&s)
    };
}
static void home_page(int page)
{
    home.page=page;
    show_obj(home.row[0],!page);
    show_obj(home.row[1],page);
}
static void home_key(lv_event_t *e)
{
    int kind=ui_press(e);
    if (!kind) return;
    int op=P2_ID(e),held=kind==UI_PRESS_HOLD;
    if(held) {
        if(op==H_BAND)p2_go_report();
        if(op==1) {
            if (scope_fix_now()) scope_edge_open();
            else scope_center(5);
        }
        if(op==2 && scope) ui_scope_peak_clear(scope);
        if(op==3) scope_scroll();
        if(op==4 || op==9) scope_settings();
        if(op==H_VFO)open_ts_popup();
        if(op==H_METER)p2_meters_set(1);
        return;
    }
    switch(op) {
    case H_BAND:open_band_popup();break;
    case H_METER:ui_meter_cycle();break;
    case H_IMAGE:p2_show(P2_PICTURE);break;
    case H_DV:p2_show(P2_DV);break;
    case H_VFO:vfo_panel();break;
    case 0:case 5:home_page(!home.page);break;
    case 1:
        if(!scope_on)radio_ui_scope();
        if (scope_fix_now()) scope_edge_apply(1);
        else act(A_SPAN);
        break;
    case 2:
        if(!scope_on)scope_show(1);
        fusion_hold=!fusion_hold;
        p2_fill(home.hold,fusion_hold?F_DEEP:F_BTN,7);
        lv_obj_set_style_border_width(home.hold,fusion_hold?1:0,0);
        lv_obj_set_style_border_color(home.hold,ui_c(F_ACC),0);
        break;
    case 3:if(!scope_on)scope_show(1);act(A_SCOPE_MODE);break;
    case 4:case 9:act(A_SCOPE_EXPD);break;
    case 6:scope_ref_open();break;
    case 7:detail.speed=(detail.speed+1)%3;menu_ui_note(scope_rate());break;
    case 8:detail.marker=(detail.marker+1)%3;menu_ui_note(scope_marker());break;
    default:break;
    }
}
static lv_obj_t *home_button(lv_obj_t *root,int x,int y,int w,int h,int op,const char *label)
{
    lv_obj_t *o=p2_button(root,x,y,w,h,F_BTN,label,16,F_TXT,0,0);
    lv_obj_add_flag(o,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o,LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_set_style_radius(o,7,0);
    lv_obj_set_style_bg_color(o,ui_c(0x325779),LV_STATE_PRESSED);
    ui_press_bind(o,home_key,op);
    return o;
}
static void style_chip(lv_obj_t *o,int on)
{
    if(!o)return;
    lv_obj_set_style_bg_grad_dir(o,LV_GRAD_DIR_NONE,0);
    lv_obj_set_style_border_width(o,0,0);
    p2_fill(o,on?F_DEEP:F_BTN,7);
    lv_obj_set_style_text_color(o,ui_c(on?F_ACC:F_TXT),0);
    lv_obj_set_style_text_font(o,on?&p2_f16:&p2_f14,0);
    lv_obj_set_style_pad_top(o,(30-(on?p2_f16.line_height:p2_f14.line_height))/2,0);
}
static void status_touch(lv_event_t *ev)
{
    if (radio_tx.on || ui_popup_is_open()) return;
    int page=P2_ID(ev);
    if (page==P_TIME) p2_time_open();
    else menu_ui_show((enum page)page);
}
static void status_hit(int x,int w,int page)
{
    lv_obj_t *b=ui_box(screen,x,0,w,23);
    lv_obj_add_flag(b,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b,status_touch,LV_EVENT_SHORT_CLICKED,(void *)(intptr_t)page);
}
static void p2_home_create(void)
{
    lv_obj_t *f=ui_layout_find("freq");
    if(f)ui_freq_face(f,&p2_f54,&p2_f36,F_ACC);
    style_chip(ui_layout_find("mode_chip"),1);
    style_chip(ui_layout_find("filter_chip"),0);
    home.level=-2;home.expanded=-1;
    home.role=home.role_word=home.activity=home.source=0;
    home.source_kind=home.activity_kind=-1;
    if (ui_layout_find("main_status")) {
        /* Same hit targets as the icons drawn in ui/status_bar.c. */
        status_hit(37,89,P_BATT);
        status_hit(198,23,P_GPS);
        /* The two gaps before the GPS icon share no pixels with icons,
         * the test-FPGA notice or clock. VOX owns the first when on. */
        home.source=ui_text(screen,&ui_font_semi_12,UI_DIM,"");
        lv_obj_set_pos(home.source,130,4);
        home.activity=ui_text(screen,&ui_font_semi_12,UI_DIM,"");
        lv_obj_set_pos(home.activity,170,4);
        status_hit(221,23,P_WLAN);
        status_hit(326,53,P_TIME);
        home.role=p2_button(screen,413,0,65,22,F_DEEP,0,0,0,multi_badge_tap,0);
        p2_fill(home.role,F_DEEP,4);
        home.role_word=p2_label(home.role,"kHz",14,F_ACC,0,0);
    }
    home.picture=home_button(screen,89,24,80,30,H_IMAGE,P2("图片","Picture"));
    home.digital=home_button(screen,89,24,80,30,H_DV,"DV");
    p2_icon(home.digital,&p2_ic_next,24,0,F_ACC);
    hf_key=home_button(screen,5,59,61,46,H_BAND,0);
    p2_fill(hf_key,F_TILE,7);
    hf_name=p2_label(hf_key,"",14,F_TXT,0,-11);
    hf_label=p2_label(hf_key,"",14,F_ACC,0,6);
    hf_line=p2_box(hf_key,10,40,41,3,F_SUB,1);
    hf_last_key=-1;
    home.overload=p2_box(hf_key,1,1,59,42,0xae2035,6);
    lv_obj_remove_flag(home.overload,LV_OBJ_FLAG_CLICKABLE);
    p2_label(home.overload,"OVF",18,F_TXT,0,0);
    show_obj(home.overload,0);
    home.vfo=home_button(screen,390,59,84,46,H_VFO,0);
    p2_fill(home.vfo,F_TILE,7);
    p2_alert_create(screen);
    home.vfo_word=p2_label(home.vfo,"",16,F_ACC,0,-9);
    home.vfo_step=p2_label(home.vfo,"",14,F_SUB,0,10);
    ui_meter_actions(ui_layout_find("meter_main"),meter_action);
    ui_meter_actions(ui_layout_find("meter_small"),meter_action);
    home.signal=ui_box(screen,297,107,178,36);
    ui_press_bind(home.signal,meter_action,0);
    home.sword=p2_label(home.signal,"",14,F_TXT,0,-8);
    home.svalue=p2_label(home.signal,"",14,F_MINT,0,9);
    const char *keys[10]={"< 1 >","SPAN","HOLD","CENT/FIX","EXPD/SET",
                           "< 2 >","REF","SPEED","MARKER","EXPD/SET"};
    for(int page=0;page<2;page++) {
        lv_obj_t *r=home.row[page]=ui_box(screen,0,232,480,40);
        for(int i=0;i<5;i++){
            int op=i+page*5;
            lv_obj_t *k=home_button(r,3+i*95,1,92,37,op,keys[op]);
            if(op==1)home.span_key=lv_obj_get_child(k,0);
            if(op==2)home.hold=k;
            if(op==7)home.speed_key=k;
            if(op==8)home.marker_key=k;
        }
    }
    home_page(0);
}
/* Stock IM 2-4/5. Show measured state only. The small REC/SAVE and
 * picture indicators follow the recorder and the receive buffers. */
static void status_detail(int mode,int expanded)
{
    int ovf=radio.rx && !radio_tx.on && radio.ovf;
    show_obj(home.overload,ovf);
    if (!home.source) return;
    struct rec_status rec;
    rec_status(&rec);
    int activity=rec.recording?1:rec.saving?2:0;
    if (!activity && (mode==RADIO_DV || mode==RADIO_YSF)) {
        struct pic_status p;
        pic_status(&p);
        if (p.capturing || p.air_on) activity=3;
        else if (mode==RADIO_DV && p.capture!=PIC_CAP_OFF) activity=4;
    }
    if (!activity) {
        struct p2_gate_info aprs;
        p2_gate_read(&aprs);
        if (aprs.relay && aprs.phase==IG_OK && aprs.watch) activity=aprs.relay==2?9:6;
        else if (aprs.connect && (aprs.phase==IG_OK || aprs.phase==IG_RX)) activity=7;
        else if (aprs.cfg.rx) activity=aprs.watch?5:8;
    }
    if (activity!=home.activity_kind) {
        home.activity_kind=activity;
        sync_label(home.activity,activity==1?"REC":activity==2?"SD":activity==3?"IMG":activity==4?"PIC":
                   activity==9?"2W":activity==6?"IG":activity==7?"IS":activity>=5?"AP":"");
        lv_obj_set_style_text_color(home.activity,ui_c(activity==1?F_RED:activity==2?F_WARM:activity==7?F_BLUE:
            activity==3 || activity==9 || (activity>=5 && activity<7)?F_MINT:F_SUB),0);
    }
    int source=0;
    if (!vox_on()) {
        struct utc_now u;
        int now=utc_clock_get(&u);
        source=expanded && ovf?4:now==UTC_NETWORK?1:now==UTC_NET_HELD?2:now==UTC_MANUAL?3:0;
    }
    if (source!=home.source_kind) {
        home.source_kind=source;
        sync_label(home.source,source==1?"NTP":source==2?"N-H":source==3?"MAN":source==4?"OVF":"");
        lv_obj_set_style_text_color(home.source,ui_c(source==4?F_RED:source==1?F_MINT:source==2?F_WARM:F_SUB),0);
    }
}
static void p2_home_update(void)
{
    int mode=tuned_mode(),expanded=scope_on && scope_expd();
    show_obj(hf_key,!expanded);
    status_detail(mode,expanded);
    p2_alert_update(mode==RADIO_FM && radio_want_tx<=0 && !radio_tx_digital && radio_ui_shown() && !menu_ui_is_open() &&
        !scan_ui_running() && !radio_want_xfc && !p2_voice_busy() && !replay_playing() &&
        !p2_start_active() && !long_key.key && !p2_offset_active() && !p2_filter_active() &&
        !p2_time_view() && !p2_return_active());
    show_obj(home.row[0],scope_on && !detail.mini && !home.page);
    show_obj(home.row[1],scope_on && !detail.mini && home.page);
    static const char *edges[]={"EDGE","EDGE 1","EDGE 2","EDGE 3","EDGE 4"};
    sync_label(home.span_key,scope_fix_now()?edges[detail.preset]:"SPAN");
    if (home.page) {
        sync_label(lv_obj_get_child(home.speed_key,0),detail.speed==1?"SPEED >>":detail.speed==2?"SPEED >":"SPEED");
        sync_label(lv_obj_get_child(home.marker_key,0),detail.marker==1?"MARKER T":detail.marker==2?"MARKER -":"MARKER R");
    }
    if (home.role_word) sync_label(home.role_word,radio_ui_multi_role());
    if (lv_obj_get_x(home.picture)!=(mode==RADIO_DV?174:89))
        lv_obj_set_x(home.picture,mode==RADIO_DV?174:89);
    show_obj(home.picture,mode==RADIO_DV||mode==RADIO_YSF);
    show_obj(home.digital,RADIO_MODE_DV(mode) && mode!=RADIO_DV && mode!=RADIO_YSF);
    show_obj(home.signal,!expanded && !radio_tx.on && !RADIO_MODE_DV(mode) && !p2_meters_active());
    if(!expanded && !radio_tx.on && !RADIO_MODE_DV(mode)) {
        int db=radio.rx&&radio.smeter>=0?radio_smeter_db(radio.smeter):METERS_S_NONE;
        char t[48],snum[20];
        struct mem_ch ch;
        const char *s=meters_s_text(snum,sizeof snum,db);
        if (calling.index) lv_snprintf(t,sizeof t,"CALL CH   %s",s);
        else if (vm_state.on_mem && memory_get(vm_state.ch,&ch) && ch.name[0])
            lv_snprintf(t,sizeof t,"%s",ch.name);
        else if (xfc_listening()) lv_snprintf(t,sizeof t,"MONI   %s",s);
        else if (txfreq_split() && txfreq_split_hz())
            lv_snprintf(t,sizeof t,"TX %u.%03u.%03u",(unsigned)(txfreq_split_hz()/1000000),
                       (unsigned)(txfreq_split_hz()/1000%1000),(unsigned)(txfreq_split_hz()%1000));
        else lv_snprintf(t,sizeof t,"RX   %s",s);
        sync_label(home.sword,t);
        if (quarter_on()) lv_snprintf(t,sizeof t,"1/4    %s",meter_names[ui_meter_scale()]);
        else if (radio_vd_mv>0)
            lv_snprintf(t,sizeof t,"%s    Vd %u.%u V",meter_names[ui_meter_scale()],(unsigned)radio_vd_mv/1000,(unsigned)radio_vd_mv/100%10);
        else lv_snprintf(t,sizeof t,"%s   /   %s",meter_names[ui_meter_scale()],radio_ui_multi_role());
        sync_label(home.svalue,t);
    }
    char top[24],bottom[24];
    if(txfreq_split()&&txfreq_split_hz()){
        uint32_t f=txfreq_split_hz();
        lv_snprintf(top,sizeof top,"TX");
        lv_snprintf(bottom,sizeof bottom,"%u.%05u",(unsigned)(f/1000000),(unsigned)(f/10%100000));
    } else {
        if(cp_tune_channel())lv_snprintf(top,sizeof top,"CH %d",cp_tune_channel()->ch);
        else if(calling.index)lv_snprintf(top,sizeof top,"%s C%d",calling.index>2?"430":"144",1+((calling.index-1)&1));
        else if(vm_state.on_mem)lv_snprintf(top,sizeof top,"M %02d",vm_state.ch+1);
        else lv_snprintf(top,sizeof top,"VFO %c",home.which?'B':'A');
        uint32_t n=step_of(mode);
        if (dial_lock) lv_snprintf(bottom,sizeof bottom,"LOCK");
        else if (vm_state.on_mem && !calling.index && p2_memory_mark(vm_state.ch))
            lv_snprintf(bottom,sizeof bottom,"*%d",p2_memory_mark(vm_state.ch));
        else if(n==8333)lv_snprintf(bottom,sizeof bottom,"8.33 kHz");
        else if(n%1000==0)lv_snprintf(bottom,sizeof bottom,"%u kHz",(unsigned)(n/1000));
        else if(n>1000&&!(n%100))lv_snprintf(bottom,sizeof bottom,"%u.%u kHz",
                                 (unsigned)(n/1000),(unsigned)(n/100%10));
        else lv_snprintf(bottom,sizeof bottom,"%u Hz",(unsigned)n);
    }
    sync_label(home.vfo_word,top);
    sync_label(home.vfo_step,bottom);
    if(home.expanded!=expanded) {
        home.expanded=expanded;
        lv_obj_set_y(home.vfo,expanded?52:59);
        lv_obj_set_height(home.vfo,expanded?36:46);
    }
}

void radio_ui_update(void)
{
    p2_gate_gui();
    p2_mail_poll();
    uint32_t hz = tuned();

    {                                   /* another station: RDS starts again */
        static uint32_t rds_hz;

        if (radio.hz != rds_hz) {
            rds_hz = radio.hz;
            rds_clear();
        }
    }
    /* the scope's size as the settings say, like the panels round it
     * (B_SCOPE_NORMAL / B_SCOPE_EXPD): set once at start-up only, it kept
     * the normal size when the settings came in after it, and the
     * enlarged view had a gap over the scope until EXPD was pressed twice
     * [HW]. Nothing happens while it is right (ui_scope_set_view). */
    scope_apply();

    if (!screen)
        return;
    band_panel_update(hz);
    p2_offset_poll();
    scan_ui_poll();                     /* a scan running: on to its next channel */
    {                                   /* a transmission refused: who we are not set, or the band */
        static unsigned refusals;

        if (radio_tx_refusals != refusals) {
            char t[96];                 /* DR's reasons, and Chinese, need more than 48 */

            refusals = radio_tx_refusals;
            if (radio_tx_refused_band || dr_ui_is_tx_text((const char *)radio_tx_refused))
                lv_snprintf(t, sizeof t, "%s", (const char *)radio_tx_refused);
            else
                lv_snprintf(t, sizeof t, tr(STR_RADIO_NO_SET_DV_MY), (const char *)radio_tx_refused);
            menu_ui_note_in(t, radio_tx_refused_band ? UI_RED : UI_CYAN);
        }
    }
    cp_poll();                          /* the code plug channel the radio is on */
    {                                   /* VOX turned itself OFF (radio.c: a cut, a refusal,
                                           Transmit OFF, no level from the DSP): why */
        static int vox_was;
        int v = vox_on();

        if (vox_was && !v && vox_why()[0]) {
            char t[64];

            lv_snprintf(t, sizeof t, tr(STR_RADIO_VOX_OFF_WHY), vox_why());
            menu_ui_note_in(t, UI_AMBER);
        }
        vox_was = v;
    }
    tx_warning();
    battery_notes();
    if (ui_span_popup_is_open()) {      /* the span and edges as they are now */
        struct ui_span_view v = span_view();

        ui_span_popup_refresh(&v);
    }
    align_tick();
    p2_filter_tick();
    p2_time_tick();
    if (ui_func_is_open() && ui_func_page()==2) func_preview();
    if (long_key.key && xTaskGetTickCount()-long_key.at>=pdMS_TO_TICKS(1000)) panel_hold();
    if (multi_held && xTaskGetTickCount() - multi_down >= pdMS_TO_TICKS(1000)) {
        multi_held=0;
        if (offset_on()) radio_want_rit=0; /* CLR: keep RIT/dTX enabled */
        else multi_release();
    }
    if (rit_held && xTaskGetTickCount() - rit_down >= pdMS_TO_TICKS(1000)) {
        rit_held = 0;                   /* held: dTX on / off, saved */
        if (!not_now(cp_tune_stay())) {
            txfreq_set_dtx(!txfreq_dtx());
            txfreq_keep();
            LOGI("dTX %s (RIT/dTX held)", txfreq_dtx() ? "on" : "off");
        }
    }
    if (speech_held && xTaskGetTickCount() - speech_down >= pdMS_TO_TICKS(1000)) {
        speech_held = 0;
        lock_dial();
    }
    {
        struct replay_status rp;

        replay_status(&rp);
        if (rp.note_seq != replay_seq) {
            char t[sizeof rp.note + 1];  /* "Replay: x" as "Replay:\nx", like the others */
            static const char head[] = "Replay: ";
            int k = 0;

            while (head[k] && rp.note[k] == head[k])
                k++;
            replay_seq = rp.note_seq;
            if (!head[k])
                lv_snprintf(t, sizeof t, "Replay:\n%s", rp.note + k);
            else
                lv_snprintf(t, sizeof t, "%s", rp.note);
            menu_ui_note(t);
        }
    }
    ui_layout_update();
    if(fusion_home) { scope_reconcile(rx_hz()); p2_home_update(); }
    if (p2_meters_active()) {
        struct ui_meter reading=meter_now();
        p2_meters_update(screen,&reading);
    }
    rds_place();
    /* until the receiver is set up, the scope says how the DSP's start-up
     * goes: the step under way, or the one that failed */
    if (scope && !demo && (radio.rx != ready_shown ||
                           (!radio.rx && dsp_status.seq != dsp_seq_shown))) {
        char note[72];

        lv_strlcpy(note, tr(STR_RADIO_DSP_STARTING), sizeof note);
        ready_shown = radio.rx;
        dsp_seq_shown = dsp_status.seq;
        for (int i = 0; i < DSP_LINES; i++)
            if (dsp_status.state[i] == DSP_BAD)
                format(note, sizeof note, tr(STR_RADIO_DSP), dsp_status.line[i]);
        ui_scope_clear(scope, radio.rx ? 0 : note);
    }
    /* the saved view and size: the settings are read from the card (the
     * remote task) after the screen was built, so apply them here, not
     * only at setup_scope(); no change, nothing happens */
    scope_apply();
    /* a new span: its label, and the waterfall cleared (its lines were
     * another width) */
    /* the window: in CENTER on the station; in FIX where radio.c puts it
     * (radio_scope_centre). A new span, mode or FIX window clears the
     * waterfall: its lines were of another window. */
    if (scope) {
        static uint32_t centre_shown;
        static int fix_shown = -1;
        int khz = span_khz() ? span_khz() : 1000, fix = radio.scope_fix;
        uint32_t rx = rx_hz();          /* the marker and the window: the receiver's (RIT) */
        uint32_t centre = radio_scope_centre(rx);   /* CENTER: rx, unless pushed in */

        int changed=khz!=span_shown || fix!=fix_shown || (fix && centre!=centre_shown);
        if (changed) {
            if (span_shown > 0 && !demo && radio.rx)
                ui_scope_clear(scope, 0);
            span_shown = khz;
            fix_shown = fix;
            centre_shown = centre;
        }
        int outside=!scope_delta_ok(centre,rx);
        if (outside!=detail.outside || (outside && changed)) {
            detail.outside=outside;
            ui_scope_clear(scope,outside?P2("超出频谱范围","Outside scope range"):0);
        }
        ui_scope_set_span(scope, centre, (uint32_t)khz * 1000, fix);
        uint32_t tx=0;
        if (detail.marker==1) {
            struct duplex_tx d;
            if (!preview_plan(hz,tuned_mode(),&d,&tx)) tx=0;
        }
        ui_scope_panel(scope,detail.marker,tx,detail.scroll);
        ui_scope_set_tuning(scope, rx);
        /* the receive passband, for the 3D view's lane and its flag */
        {
            int lo, hi, f = filter_now();
            char name[8] = "";

            if (demo || !radio_rx_passband(&lo, &hi))
                lo = hi = 0;
            else if (f >= 0)
                {
                    int slot=radio_filter_slot(radio.mode,f);
                    if (slot<0) lv_snprintf(name,sizeof name,"eSSB");
                    else lv_snprintf(name,sizeof name,tr(STR_RADIO_FIL),slot+1);
                }
            ui_scope_set_passband(scope, lo, hi, name);
        }
    }
    /* each new sweep: the spectrum, and a waterfall line */
    if (scope && !demo && radio.rx) {
        static uint32_t seen;
        uint32_t n = scope_sweeps;

        if (n != seen && !fusion_hold && !detail.outside) {
            seen = n;
            if (!(detail.line++&((1u<<detail.speed)-1)))
                ui_scope_push(scope, scope_line(), SCOPE_BINS);
        }
    }
    if (scope && !demo && !detail.outside)
        scope_spots();                  /* FT8's calls, the mode labels */
    else
        aid_poll();                     /* no scope to label: the detector told so */
    if (scope && demo) {
        const struct ui_spot spots[] = {
            { 0, "DEMO", UI_AMBER, 0, 0 },
        };
        struct ui_spot sp = spots[0];

        sp.hz = hz;
        ui_scope_set_spots(scope, &sp, 1);
        ft8_spots_n = -1;               /* the decodes given again after it */
        demo_line(hz);
    }
    if (ui_multi_popup_is_open()) {
        if (multi_mode!=tuned_mode()) ui_popup_close();
        else {
            if (multi_aux) adjust_values(); else multi_values();
            ui_multi_popup_refresh();
        }
    }
    /* The GUI task commits page changes outside the LVGL handlers. */
    call_ui_update(rx_hz(), radio.rx && (RADIO_MODE_DV(radio.mode) || RADIO_MODE_FDV(radio.mode)),
                   radio.rx && radio.smeter >= 0 ? radio_smeter_db(radio.smeter) : -128);
#ifdef SBX_FREEDV
    call_ui_fdv(radio.rx && RADIO_MODE_FDV(radio.mode));
#endif
    call_alert_update(rx_hz());         /* somebody called us: the note, the beep, the mark */
}

void radio_ui_demo(int on)
{
    if (on == demo)
        return;
    demo = on;
    if (!on && scope) {
        ui_scope_set_spots(scope, 0, 0);
        ui_scope_clear(scope, 0);
        ready_shown = -1;               /* the start-up note, if it is still on */
    }
}
