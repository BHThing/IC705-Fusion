/* The screen simulator (docs/SIMULATOR.md): the radio's UI code on the PC,
 * 480 x 272 RGB565 as on the radio, for screenshots of UI work.
 *
 *   shackbox-sim [options] [SCRIPT ...]
 *
 *   SCRIPT          lines as the radio's console takes them ("ui key MENU",
 *                   "ui touch X Y [MS]", "ui dial MAIN 3"), and "wait MS",
 *                   "shot NAME.png", "utc ...", "pos ...", "radio HZ [MODE]",
 *                   "scope KHZ [FIX|CENTER]", "fpga ours|stock" (sim_command)
 *   -o DIR          where shots go (default: sim/out in the repository)
 *   -c DIR          the SD card's files (default: sim/card)
 *   -w, --window    a window (with SDL2): the mouse touches, the keys are
 *                   the radio's (docs/SIMULATOR.md), after the scripts
 *   -s N            the window N times the size (default 2)
 *   -v              the log and the console's answers on stderr
 *
 * This file is app/main.c's gui task, the remote task's card work and the
 * dsp task's loop, on one thread: sim_step() is 5 ms of the radio. */
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "FreeRTOS.h"
#include "task.h"
#include "board.h"
#include "host.h"
#include "input.h"
#include "lv_port.h"
#include "remote.h"
#include "settings.h"
#include "web_kbd.h"
#include "web_kbd_lv.h"
#include "sim.h"
#include "menu_nav.h"
#include "radio.h"
#include "bt.h"
#include "aprs_rx.h"
#include "autoid_rx.h"
#include "apo.h"
#include "audio_ui.h"
#include "bbs.h"
#include "call_log.h"
#include "call_ui.h"
#include "dig_rx.h"
#include "dmm.h"
#include "display.h"
#include "display_ui.h"
#include "dtmf.h"
#include "dv_set_ui.h"
#include "dvmode_ui.h"
#include "ft8_rx.h"
#include "home.h"
#include "ids.h"
#include "stn_card.h"
#include "dvdir_card.h"
#include "hs_card.h"
#include "chirp_file.h"
#include "scanner_file.h"
#include "memory.h"
#include "menu_ui.h"
#include "mpad.h"
#include "filpreset.h"
#include "voice_radio.h"
#include "p2_filter.h"
#include "p2_offset.h"
#include "func_popup.h"
#include "ui_inject.h"
#include "passband.h"
#include "pic.h"
#include "radio_region.h"
#include "radio_ui.h"
#include "p2.h"
#include "p2_band.h"
#include "ysf.h"
#include "fat.h"
#include "rec.h"
#include "replay.h"
#include "p2_voice.h"
#include "rpt_file.h"
#include "rptdir_file.h"
#include "aprs_map_card.h"
#include "capture.h"
#include "cfg_file.h"
#include "vmem.h"
#include "sdcard.h"
#include "splash.h"
#include "p2_tools.h"
#include "p2_gate.h"
#include "p2_mail.h"
extern const char *wx_panel_tab(void);
#include "p2_place_ui.h"
#include "p2_coord.h"
#include "p2_sync.h"
#include "p2_charge.h"
#include "p2_clock.h"
#include "sat_trk.h"
#include "tz_clock.h"
#include "panel_if.h"
#include "dv_set.h"
#include "dstar.h"
#include "power.h"
#include "charger.h"
#include "p2_return.h"
#include "keys.h"
#include "menu_ui.h"
#include "lang_card.h"
#include "track_card.h"
#include "emg_card.h"
#include "gps.h"
#include "modes.h"
#include "voc_cmd.h"
#include "tx_guard.h"
#include "tx_enable.h"
#include "cp_call.h"
#include "cp_card.h"
#include "cp_list.h"
#include "cp_tune.h"
#include "duplex.h"
#include "txfreq.h"
#include "dsp_files.h"
#include "fpga_choice.h"
#include "ui_cmd.h"
#include "world_feed.h"
#include "world_file.h"
#include "maiden.h"
#include "heard.h"
#include "heard_run.h"
#include "shackbox_heard.h"
#include "pota_card.h"
#include "contest_card.h"
#include "scout_run.h"
#include "wspr_rx.h"
#include "call_rx.h"
#include "../modes/dstar.h"
#include "sd_paths.h"
#include "hf_ref.h"
#include "theme_card.h"
#include "apps.h"
#include "handover.h"
#include "launch.h"
#include "hc_ui.h"
#include "world_card.h"
#include "timeset.h"
#include "utc_clock.h"
#include "shackbox_lookup.h"
#include "keys.h"
#include "morse_play.h"
#include "needed.h"


/* ------------------------------------------------------------- the card */

/* app/main.c's card_ready(): the remote task, once the card is open */
/* Reproduce a fast or very slow SD card without blocking the GUI. A
 * simulated return carries the same saved page as the ARM handover. */
static uint32_t delayed_language_ms;
static void publish_resources(void)
{
    struct settings s;
    settings_get(&s);
    int rebuild = lang_card_load_if(lang_card_chosen(s.lang_card));
    rebuild |= theme_card_start(&s);
    ui_cmd_started(rebuild);
    p2_return_ready();
    delayed_language_ms = 0;
}

static void card_ready(void)
{
    struct settings s;

    settings_get(&s);
    memcpy(bt_prefer, s.bt_addr, sizeof bt_prefer);
    radio_audio_out = s.bt_out <= 3 ? s.bt_out : 0;
    if (s.bt_off)
        bt_stop();
    display_load(s.lcd_light, s.saver_min);
    radio_ssb_hpf = passband_hpf_hz(s.ssb_hpf);
    radio_ssb_lpf = passband_lpf_hz(s.ssb_lpf);
    radio_rx_soft = s.rx_soft & (PASSBAND_SOFT_SSB | PASSBAND_SOFT_CW);    /* SET > Function */
    p2_filter_load(&s);
    radio_want_passband = 1;
    apo_load(s.apo_min);
    tx_guard_set_tot(tx_guard_tot_of(s.tx_tot_min));
    tx_guard_load_region(s.tx_region);
    tx_enable_load(&s);
    duplex_load(&s);                    /* as main.c card_ready */
    txfreq_load(&s);
    cp_tune_load(&s, 0);
    tx_guard_set_bcl(tx_guard_bcl_of(s.bcl_on));
    if (!getenv("FUSION_BOOT")) tx_enable_remember(&s);  /* cold Fusion boot stays RX */
    dvmode_ui_load(&s);
    /* the FPGA's files as main.c reads them (SET > Function > FPGA): the
     * simulator starts on stock's; script "fpga ours" as if on Open705's */
    dsp_files_load(fpga_choice_try(fpga_choice_decode(s.fpga_choice), 1));
    sdp_start();
    hf_card_load();                     /* the WX app's UTC-stamped propagation reports */
    splash_load();
    p2_return_language(lang_card_chosen(s.lang_card));
    const char *delay = getenv("FUSION_LANG_DELAY_MS");
    if (delay && atoi(delay) > 0)
        delayed_language_ms = (uint32_t)atoi(delay);
    else
        publish_resources();
    call_log_load();
    memory_load();
    p2_bank_init();
    mpad_load();
    dtmf_load();
}

/* script "fpga ours|stock": as if the start had ended on that FPGA
 * (app/main.c dsp_task), with its note */
static void fpga_started(int ours)
{
    struct settings s;
    const char *note;

    settings_get(&s);
    radio_fpga_ours = ours;
    tx_guard_test_fpga(ours);
    fpga_choice_start(ours ? FPGA_OURS : fpga_choice_decode(s.fpga_choice), 1, ours, 0, &note);
    if (note)
        radio_ui_toast(note);
}

/* app/main.c's card_poll(): the remote task's turn with the card */
static void card_poll(void)
{
    if (delayed_language_ms && sim_ms >= delayed_language_ms)
        publish_resources();
    settings_poll();
    ids_poll();
    stn_card_poll();                    /* the station look-up every page asks (stn_card.h) */
    cp_card_poll();                     /* CODEPLUG.BIN, and MENU > DIGITAL > CODE PLUG's lists, as main.c */
    cp_call_poll();
    cp_list_poll();
    cp_tune_open();
    hs_card_poll();                     /* the hotspot map's STATIONS.CSV and LOOKUP.CSV, when asked (hs_card.h) */
    dvdir_card_poll();                  /* DV GW SETUP's LIST: DVDIR.BIN while the page is open (dvdir_card.h) */
    call_log_poll();
    memory_poll();
    chirp_file_poll();
    theme_card_poll();
    scanner_file_poll(sim_ms);
    mpad_poll();
    rpt_file_poll();
    rptdir_file_poll();
    aprs_map_card_poll();               /* the street map behind the APRS radar (aprs_map_card.h) */
    p2_place_card();
    p2_tools_card();
    p2_gate_sim_service();
    cfg_file_poll();
    capture_poll();                     /* SET > Function > Screen Capture (capture.h) */
    vmem_card_poll();
    dtmf_poll();
    sdcard_poll();
    rec_poll();
    pic_poll();
    bbs_card_poll();
    track_card_poll(sim_ms);
    emg_card_poll();
    home_card_poll();
    dmm_poll();
    world_file_poll();
    pota_card_poll();
    contest_card_poll();
    apps_card_poll();
}

/* ------------------------------------------------------------ the loop */

/* app/main.c's audio_sample(): the receive audio to whoever takes it */
static void audio_sample(int16_t s)
{
    ft8_rx_sample(s);
    dig_rx_sample(s);
    aprs_rx_sample(s);
    audio_ui_sample(s);
    rec_sample(s);
    home_sample(s);                     /* WSPR reads FT8's ring (ft8_rx.h) */
    autoid_rx_sample(s);
    replay_sample(s);
    vmem_sample(s);
}

/* app/main.c's show_input(), without the debugging screen */
static void inputs(void)
{
    struct input_event e;

    while (ui_inject_get(&e)) {
        if (display_ui_input(&e))
            continue;
        if (p2_return_active()) {
            if (e.type == INPUT_KEY && e.id == KEY_EXIT && e.value)
                p2_return_cancel();
            continue;
        }
        if (!p2_start_input(&e))
            radio_ui_input(&e);
        if (e.type == INPUT_TOUCH)
            lv_port_touch(e.id != TOUCH_UP, e.x, e.y);
    }
    web_kbd_lv_poll(xTaskGetTickCount() * portTICK_PERIOD_MS);   /* as the gui task's loop */
}

/* the HamClock app (apps/hamclock/hc_ui.h), shown by the "hamclock" script
 * command. The simulator does not run the real BOOT.BIN -> app path (that
 * is the radio's, docs/APPS.md); it mounts the app's screen on a fresh
 * LVGL screen with made-up data, so its map and LOOKUP view can be
 * screenshotted and EXIT shown to return to ShackBox. */
static int sim_hc_active;
static lv_obj_t *sim_hc_screen, *sim_hc_prev;

/* every 100 ms, as the gui task's */
static void tenth(void)
{
    struct settings set;
    char t[64];

    if (sim_hc_active) {
        sim_hw_poll();                  /* the app's own GPS (when the script switches it on) */
        hc_ui_tick();
        return;                         /* the app owns the screen now */
    }
    sim_hw_poll();
    if (sim_ms % 1000 == 0)
        utc_clock_poll();               /* once a second, as main.c: the clock chip */
    display_ui_tick();
    scout_run_poll();
    splash_poll();
    settings_get(&set);
    dv_set_ui_apply(&set);
    radio_region_poll(sim_ms);
    world_feed_poll();
    switch (ui_request) {
    case UI_REQ_MAIN:   radio_ui_show(); break;
    case UI_REQ_DEMO:   radio_ui_demo(1); break;
    case UI_REQ_NODEMO: radio_ui_demo(0); break;
    case UI_REQ_HISTORY: radio_ui_show(); call_ui_history_open(); break;
    }
    ui_request = UI_REQ_NONE;
    if (ui_layout_state == UI_LAYOUT_WANTED) {
        char *text = ui_layout_text;    /* from the heap (ui_cmd.h); 0 the built-in one */

        theme_card_take();
        radio_ui_layout(text, ui_layout_result, sizeof ui_layout_result);
        ui_layout_text = 0;
        vPortFree(text);
        ui_layout_state = UI_LAYOUT_DONE;
    }
    if (radio_ui_shown()) {
        p2_return_poll(sim_ms);
        radio_ui_update();
        menu_ui_update(RADIO_MODE_DV(radio.mode));
    }
    if (tx_guard_note(t, sizeof t))
        menu_ui_note(t);
}

void sim_step(void)
{
    inputs();
    lv_timer_handler();
    radio_ui_flush();
    if (sim_ms % 2 == 0)
        morse_play_tick();              /* as main.c's dsp_task, every 2 ms */
    if (sim_ms % 10 == 0) {
        struct settings set;

        sim_radio_poll();
        settings_get(&set);
        p2_voice_poll();
        replay_poll(set.replay_len);    /* as main.c's dsp_task */
        morse_play_poll();
        vmem_poll();
    }
    if (sim_ms % 20 == 0)
        card_poll();
    if (sim_ms % 100 == 0)
        tenth();
    {   /* a receive-only page's listener in a digital voice mode: the
           discriminator at 24 kHz (120 samples in 5 ms), noise of about
           1 kHz RMS (5 units a Hz), as the vocoders' task would hand it */
        static const struct dv_listen *started;     /* its receiver started, as voc_cmd.c's listen_run() does */
        const struct dv_listen *l = voc_link_listener();

        if (!l)
            started = 0;
        if (l && RADIO_MODE_DV(radio.mode)) {
            static uint32_t seed = 12345;
            int16_t x[120];

            if (l != started) {
                started = l;
                l->rx_start();
            }

            for (int i = 0; i < 120; i++) {
                seed = seed * 1103515245u + 12345u;
                x[i] = (int16_t)((int32_t)(seed >> 16 & 0x3FFF) - 0x2000);
            }
            l->rx_samples(x, 120);
        }
    }
    if (sim_audio_on()) {               /* 16 kHz: 80 samples in 5 ms */
        int32_t utc = ft8_rx_utc_ms();

        for (uint32_t i = 0; i < 80; i++)
            audio_sample(sim_next_sample(i, utc));
    }
    sim_tasks_run();
    sim_ms += 5;
}

void sim_run(uint32_t ms)
{
    for (uint32_t until = sim_ms + ms; (int32_t)(sim_ms - until) < 0; )
        sim_step();
}

/* --------------------------------------------------------- the script */

/* EXIT from the HamClock app: back to ShackBox's screen */
static void sim_hc_exit(void)
{
    if (sim_hc_prev)
        lv_screen_load(sim_hc_prev);
    if (sim_hc_screen) {
        hc_ui_closed();
        lv_obj_delete(sim_hc_screen);
        sim_hc_screen = 0;
    }
    sim_hc_active = 0;
    {
        struct handover back;

        handover_take(HANDOVER, &back); /* ShackBox's way back takes it */
    }
    printf("app EXIT: back to ShackBox\n");
}

/* made-up stations and a made-up cached lookup record, so the map and the
 * LOOKUP view show something without a card (fictional calls and places,
 * repo convention) */
static const char sim_hc_stations[] =
    "K1ABC,FN42\n"
    "W1AW,FN31pr\n"
    "VK3ABC,QF22\n"
    "JA1ABC,PM95\n"
    "G0ABC,IO91\n"
    "ZL1ABC,RF73\n"
    "LU1ABC,GF05\n";
static uint8_t sim_hc_lookup[SBX_LOOKUP_CACHE_LEN];
/* WORLD.MAP from the simulator's card, into buffers of its own as the
   app's (hamclock_app.c read_map) */
static uint8_t sim_hc_map_file[WCARD_ROOM] __attribute__((aligned(4)));
static uint8_t sim_hc_map_px[WMAP_BYTES];
static struct wmap_info sim_hc_map_info;

static void sim_hc_open(void)
{
    struct sbx_lookup_rec r;
    struct handover h;
    uint32_t map_size;
    int len, m;

    /* as APPS START (app/apps_ui.c, apps.c): the hand-over with
       ShackBox's UTC; then, as the app's start (hamclock_app.c), a new
       program whose own GPS has no time yet (the script's "gps on" is
       that GPS getting it), the clock from the hand-over */
    handover_put(HANDOVER, 14074000, 2, 69, SDP_APP_HAMCLOCK, timeset_unix(&gps, lv_tick_get()));
    gps_set_on(0);
    if (!handover_peek(HANDOVER, &h))
        h.utc = 0;
    hc_ui_set_start_utc(h.utc, lv_tick_get());
    /* the card's files: on the radio the remote task's card_ready may hand
       them over before the GUI task builds the screen, so here before */
    hc_ui_set_stations(sim_hc_stations);
    m = wcard_load(sim_hc_map_file, sizeof sim_hc_map_file, sim_hc_map_px, &sim_hc_map_info, &map_size);
    hc_ui_set_land(m == WCARD_OK ? sim_hc_map_px : 0, &sim_hc_map_info, wcard_note(m));

    memset(&r, 0, sizeof r);
    r.source = SBX_LOOKUP_QRZ;
    r.fetched = h.utc ? h.utc - 2 * 3600 : 0;     /* UTC (Unix seconds), as the cache keeps it: 2 h ago */
    strcpy(r.call, "K1ABC");
    strcpy(r.name, "Example Ham");
    strcpy(r.qth, "Anytown");
    strcpy(r.state, "RI");
    strcpy(r.country, "United States");
    strcpy(r.grid, "FN42");
    r.dxcc = 291;
    r.cq = 5;
    r.itu = 8;
    len = sbx_lookup_cache_pack(&r, sim_hc_lookup, sizeof sim_hc_lookup);
    hc_ui_set_lookup(sim_hc_lookup, len > 0 ? (uint32_t)len : 0);
    hc_ui_lookup_call("");              /* as the app: no call until a station is tapped */

    sim_hc_prev = lv_screen_active();
    sim_hc_screen = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(sim_hc_screen, lv_color_hex(0x0A0E16), 0);
    hc_ui_build(sim_hc_screen, sim_hc_exit);
    lv_screen_load(sim_hc_screen);
    sim_hc_active = 1;
    hc_ui_tick();
}

int sim_command(char *line)
{
    char *argv[12], *p;
    int argc;

    for (p = line; *p; p++)
        if (*p == '\r' || *p == '\n' || *p == '#') {
            *p = 0;
            break;
        }
    /* "webkbd TEXT": keys from the web keyboard's page (web_kbd.h), the
     * rest of the line, with \r Enter, \b Backspace, \e Esc, \l and \R
     * the cursor, \\ itself */
    if (!strncmp(line, "webkbd ", 7)) {
        uint8_t k[WEB_KBD_PUT_MAX];
        int n = 0;

        for (p = line + 7; *p && n < WEB_KBD_PUT_MAX; p++) {
            int c = (uint8_t)*p;

            if (c == '\\' && p[1]) {
                p++;
                c = *p == 'r' ? WK_ENTER : *p == 'b' ? WK_BACK : *p == 'e' ? WK_ESC
                    : *p == 'l' ? WK_LEFT : *p == 'R' ? WK_RIGHT : (uint8_t)*p;
            }
            k[n++] = (uint8_t)c;
        }
        if (web_kbd_put(k, n, xTaskGetTickCount() * portTICK_PERIOD_MS)) {
            fprintf(stderr, "sim: webkbd: no room\n");
            return -1;
        }
        sim_step();
        return 0;
    }
    if (!(argc = sim_split(line, argv, 12)))
        return 0;
    if (same_text(argv[0], "fit") && argc == 2 && same_text(argv[1], "dots")) {
        sim_fit_dots();
        return 0;
    }
    if (same_text(argv[0], "cptexts") && argc <= 2) {
        sim_cp_texts(argc == 2 ? argv[1] : 0);
        return 0;
    }
    if (same_text(argv[0], "cpch") && argc == 2) {
        if (sim_cp_channel(atoi(argv[1]))) {
            fprintf(stderr, "sim: cpch: not picked\n");
            return -1;
        }
        sim_step();
        return 0;
    }
    if (same_text(argv[0],"p21dc") && (argc==3 || argc==4)) {
        charger.vbus_mv=atoi(argv[1]);
        charger.vbat_mv=atoi(argv[2]);
        charger.source=!!charger.vbus_mv;
        charger.ok=charger.vbat_mv>=0;
        charger.sample_valid=charger.ok;
        sim_usb_cable(argc==4?atoi(argv[3]):charger.source && charger.vbus_mv<=CHARGER_DC_MV);
        charger.polls+=2;
        return 0;
    }
    /* Read-only simulator diagnostics. Not in the radio or its USB
     * console. No network or register emulation in the GUI tests. */
    if (same_text(argv[0],"p24ntp") && argc==5) {
        /* No packets, sockets or RF. Backdate a verified sample to
         * exercise lease expiry without waiting half an hour in LVGL. */
        uint32_t then=(uint32_t)xTaskGetTickCount()*portTICK_PERIOD_MS-(uint32_t)strtoul(argv[4],0,10);
        struct p2_query q;
        if (!p2_clock_begin(1,then,&q)) return -1;
        p2_clock_finish(&q,then,CT_OK,(uint32_t)strtoul(argv[1],0,10),
                        (uint32_t)strtoul(argv[2],0,10),(uint32_t)strtoul(argv[3],0,10));
        return 0;
    }
    if (same_text(argv[0],"p24ref") && argc==1) {
        struct p2_tick tick;
        struct sat_status orbit;
        sat_trk_get(&orbit);
        char grid[7]={0},saved[6];
        SETTINGS_FIELD(ft8_grid,&saved);
        int m=ft8_rx_mode(),site=p2_ft_grid(m,saved,grid);
        int32_t utc=p2_ft_time(m,&tick);
        printf("P24 precision=%d ms=%d ft=%d loc=%d grid=%.4s preview=%d satclock=%d site=%d "
               "track=%d tuning=%d down=%u heard=%u hz=%u\n",tick.kind,utc,m,site,
               grid[0]?grid:"----",orbit.preview,orbit.time_kind,orbit.from_grid,
               orbit.track,orbit.tuning,orbit.sel_down_hz,orbit.heard_hz,radio.hz);
        return 0;
    }
    if (same_text(argv[0],"p23sample") && argc==3) {
        /* Simulator fixture for switching clocks during pass estimation.
         * The ARM integration test covers actual UDP data and validation. */
        uint32_t now=(uint32_t)xTaskGetTickCount()*portTICK_PERIOD_MS;
        uint32_t utc=(uint32_t)strtoul(argv[2],0,10);
        if (same_text(argv[1],"manual")) return p2_clock_manual(now,utc)?0:-1;
        struct p2_query q;
        if (!same_text(argv[1],"ntp") || !p2_clock_begin(1,now,&q)) return -1;
        p2_clock_finish(&q,now,CT_OK,utc,0,20);
        return 0;
    }
    if (same_text(argv[0],"p23diag") && argc==1) {
        struct p2_time_info z;
        struct sat_status orbit;
        sat_trk_get(&orbit);
        struct utc_now u;
        p2_clock_info(&z,(uint32_t)xTaskGetTickCount()*portTICK_PERIOD_MS);
        utc_clock_get(&u);
        printf("P23 auto=%d gps=%d source=%d ntp=%s zone=%d utc=%u dsql=%u code=%u data=%d hz=%u fix=%d lo=%u hi=%u span=%d preview=%d passes=%d tracking=%d tuning=%d\n",
               z.cfg.automatic,z.cfg.gps,(int)u.src,z.cfg.host,tz_clock_offset_min(),
               (unsigned)u.unix_s,(unsigned)dv_rx_cfg.dsql,(unsigned)dstar_csql_code,
               panel_data_on(radio.mode),(unsigned)radio.hz,radio.scope_fix,(unsigned)radio.scope_lo,
               (unsigned)radio.scope_hi,radio.scope_khz,orbit.preview,orbit.n_rows,orbit.track,orbit.tuning);
        return 0;
    }
    if (same_text(argv[0],"p21live") && argc==1) {
        int saved=sim_verbose;
        sim_verbose=1;
        p2_live_capture();
        p2_live_info();
        sim_verbose=saved;
        return 0;
    }
    if (same_text(argv[0],"p22key") && argc==3) {
        for (int k=1;k<KEY_COUNT;k++) {
            if (ui_inject_same_name(argv[1],key_name(k))) {
                ui_inject_put(INPUT_KEY,k,!!atoi(argv[2]),0,0);
                return 0;
            }
        }
        return -1;
    }
    if (same_text(argv[0],"p22reload") && argc==1) {
        struct settings s;
        /* Use the actual Settings A/B reader and the boot-time decoders.
         * Do not silently save a change that was only on the keypad. */
        settings_load();
        settings_get(&s);
        duplex_init();
        duplex_load(&s);
        txfreq_load(&s);
        radio_rx_soft=s.rx_soft & (PASSBAND_SOFT_SSB|PASSBAND_SOFT_CW);
        p2_filter_load(&s);
        voice_radio_keep(&s);
        printf("CARD version=%04x dir=%02x offset=%u fil=%d\n",s.if_version,s.dup_dir,
               duplex_offset_at(radio.hz),radio_mode_filter(radio.mode));
        if (radio_mode_filter(radio.mode)>=0) radio_filter(radio_mode_filter(radio.mode));
        return 0;
    }
    if (same_text(argv[0],"p22panel") && argc==1) {
        int m=radio.mode,f=radio.filter;
        struct panel_edges e={0};
        struct duplex_tx d;
        uint32_t tx=0;
        duplex_plan(TXG_SRC_MIC,m,radio.hz,radio.hz,&d);
        int ok=d.ok && txfreq_plan(TXG_SRC_MIC,m,radio.hz,d.tx_hz,radio.rit,&tx)==TXF_OK;
        p2_filter_edges(m,f,&e);
        printf("PANEL hz=%u mode=%s fil=%d nominal=%d width=%d low=%d high=%d shift=%d pbt1=%d pbt2=%d select=%d soft=%d if=%d bw=%d "
               "role=%s rit=%d riton=%d dtx=%d mem=%d func=%d dup=%d stored=%u tx=%u band=%d offset=%d draft=%u step=%u preview=%u guard=%d on_air=%d free=%lu\n",
               radio.hz,p2_mode_name(m),radio_filter_slot(m,f)+1,p2_filter_width(m,f),e.width,e.lo,e.hi,e.shift,
               e.a,e.b,p2_pbt_selected()+1,radio_shape_of(m),p2_filter_active(),p2_filter_bandwidth(),
               radio_ui_multi_role(),radio.rit,radio.rit_on,txfreq_dtx(),p2_is_mem(),ui_func_page(),d.dir,
               duplex_offset_at(radio.hz),ok?tx:0,ok && tx_guard_freq(tx,m,0)==TXG_OK,
               p2_offset_active(),p2_offset_draft(),p2_offset_step(),p2_offset_preview(),
               !!menu_ui_tx_missing(m,TXG_SRC_MIC),radio_tx.on,(unsigned long)xPortGetFreeHeapSize());
        return 0;
    }
    if (same_text(argv[0],"p22power") && argc==1) {
        printf("DC sense=%d wake=%04x auto=1\n",power_dc_present(),POWER_WAKE_NORMAL);
        return 0;
    }
    if (same_text(argv[0],"p21reload") && argc==1) {
        settings_load();               /* read the on-card copies again */
        return 0;
    }
    if (same_text(argv[0],"p21site") && argc==1) {
        struct saved_place active,saved,live;
        char grid[7] = "-";
        int site=p2_place_effective(&active);
        int valid=p2_place_saved(&saved);
        int fresh=p2_place_live(&live);
        if (site)
            p2_coord_grid(active.lat_e6,active.lon_e6,grid);
        printf("SITE src=%d active=%d,%d height=%d grid=%s valid=%d saved=%d,%d origin=%u fixed=%d live=%d raw=%d,%d\n",
               site,active.lat_e6,active.lon_e6,active.alt_dm,grid,valid,saved.lat_e6,saved.lon_e6,
               saved.origin,!!saved.use_fixed,fresh,gps.lat_e6,gps.lon_e6);
        return 0;
    }
    if (same_text(argv[0],"p21state") && argc==1) {
        printf("UI ms=%u lang=%s pending=%d rx_only=%d guard=%d on_air=%d hz=%u free=%lu page=%s\n",
               (unsigned)sim_ms,p2_zh() ? "zh" : "en",p2_return_active(),p2_tools_rx_only(),
               !!menu_ui_tx_missing(radio.mode,TXG_SRC_MIC),radio_tx.on,(unsigned)radio.hz,
               (unsigned long)xPortGetFreeHeapSize(),menu_ui_page());
        if (!strcmp(menu_ui_page(),"WEATHER"))
            printf("tab=%s\n",wx_panel_tab());
        return 0;
    }
    if (same_text(argv[0],"p25wifi") && argc==2) {
        p2_gate_sim_peer(atoi(argv[1]));return 0;
    }
    if (same_text(argv[0],"p26bench") && argc==2) {
        extern void p26_test_bench(int);
        p26_test_bench(atoi(argv[1]));return 0;
    }
    if (same_text(argv[0],"p26receipt") && argc==2) {
        struct mail_row row;
        char s[120];
        if (!p2_mail_row(0,0,&row)) return -1;
        snprintf(s,sizeof s,"%s>APRS::%-9s:%s%s",same_text(argv[1],"wrong")?"N0BAD":row.to,
                 row.own,same_text(argv[1],"rej")?"rej":"ack",row.id);
        p2_gate_rf(s,(int)strlen(s));return 0;
    }
    if (same_text(argv[0],"p25state")) {
        extern void p25_map_state(void);
        extern const char *p25_aprs_view(int *text);
        int nch;
        const char *view=p25_aprs_view(&nch);
        struct p2_gate_info v;
        p2_gate_read(&v);
        printf("P25 page=%s viewid=%s textlen=%d bind=%u rx=%d watch=%d manual=%d rf=%u is=%u phase=%d relay=%d nearby=%d pass=%d posts=%u up=%u dup=%u auto=%d km=%u\n",
            menu_ui_page(),view,nch,v.cfg.hz,v.cfg.rx,v.watch,v.manual,v.rf,v.net,v.phase,v.relay,v.near,v.pass,v.posted,v.relayed,v.discard,v.minutes,v.cfg.km);
        extern int p26_popup(void),p26_badge(void);
        struct mail_view m;
        struct mail_row row={0};
        p2_mail_view(&m);
        int n=0;
        while (n<MAIL_ROWS && p2_mail_row(n,0,&row)) n++;
        if (n) p2_mail_row(0,0,&row);
        printf("P26 box=%d mstate=%d tries=%d retry=%d ack=%d acks=%u down=%u mfilt=%u dupmsg=%u waiting=%d popup=%d arrow=%d unread=%u local=%u pend=%u alert=%u loc=%u id=%s\n",
            n,n?row.state:-1,row.tries,m.retry,m.ack,m.acks,m.down,m.filter,m.duplicate,m.waiting,
            p26_popup(),p26_badge(),v.unread,v.local,v.pend,v.cfg.alert,v.location,n?row.id:"-");
        p25_map_state();
        return 0;
    }
    if (same_text(argv[0],"p25rx") && argc>=3) {
        char packet[514]={0};
        for (int i=2;i<argc;i++) {
            size_t k=strlen(packet);
            if (k+strlen(argv[i])+2>=sizeof packet) return -1;
            snprintf(packet+k,sizeof packet-k,"%s%s",i==2?"":" ",argv[i]);
        }
        if (same_text(argv[1],"IS")) p2_gate_sim_is(packet);
        else p2_gate_rf(packet,(int)strlen(packet));
        return 0;
    }
    if (same_text(argv[0],"p2state") && argc==1) {
        printf("Fusion boot=%d off=%d TX=%d %u %s FT=%d meters=%d\n",
               p2_start_active(),p2_start_off(),tx_guard_enabled(),radio.hz,
               p2_mode_name(radio.mode),ft8_rx_mode(),p2_meters_active());
        return 0;
    }
    if (same_text(argv[0],"p2line") && argc>=5) {
        extern void sim_ft_line(const struct ft8_line *);
        struct ft8_line l = {0};
        l.mode = ft8_rx_mode();
        l.slot_s = (uint32_t)atoi(argv[1]);
        l.hz = (uint16_t)atoi(argv[2]);
        l.snr_db = (int16_t)atoi(argv[3]);
        l.dial_hz = radio.hz;
        for(int i=4;i<argc;i++) {
            size_t used=strlen(l.text);
            if(used+strlen(argv[i])+2>sizeof l.text)return -1;
            snprintf(l.text+used,sizeof l.text-used,"%s%s",i==4?"":" ",argv[i]);
        }
        sim_ft_line(&l);
        return 0;
    }
    if (same_text(argv[0],"p2air") && argc>=2) {
        /* Synthetic Data FR after FICH and DCH validation. RAM FAT only. */
        if (argc==2 && same_text(argv[1],"report")) {
            struct pic_status ps;
            pic_status(&ps);
            printf("C4FM RX %d, bytes %u/%u, saved %u %s, bad %u, err %d\n",
                   ps.air_on,ps.air_bytes,ps.air_total,ps.air_good,ps.air_name,ps.air_bad,ps.air_error);
            printf("PICTURE view %d %s %dx%d, %s\n",ps.view,ps.view_name,ps.pic_w,ps.pic_h,ps.note);
        } else if (argc==6 && ysf_picture_tap && strlen(argv[5])==80) {
            uint8_t dch[2][20];
            for(int i=0;i<40;i++) {
                char hex[3]={argv[5][i*2],argv[5][i*2+1],0};
                dch[i/20][i%20]=(uint8_t)strtoul(hex,0,16);
            }
            ysf_picture_tap(atoi(argv[1]),atoi(argv[2]),atoi(argv[3]),atoi(argv[4]),dch);
            pic_poll();
        } else return -1;
        return 0;
    }
    if (same_text(argv[0], "p2bank") && argc >= 2) {
        if (same_text(argv[1],"save"))p2_bank_flush();
        else if (same_text(argv[1],"reload"))p2_bank_init();
        else if (same_text(argv[1],"truncate") && argc==3) {
            uint32_t dir,word=1234;
            if(sdp_new_dir(SDP_CONFIG,&dir) ||
               fat_done(fat_write(dir,argv[2][0]=='A'?SDP_FUSION_REG_A:SDP_FUSION_REG_B,
                                  (uint8_t*)&word,sizeof word,0x5d9d,0)))return -1;
        }
        else if (same_text(argv[1],"get") && argc==4) {
            struct p2_slot s;
            int k=atoi(argv[2]),j=atoi(argv[3]);
            if (p2_bank_get(k,j,&s))printf("register %d/%d = %u %u, active %d\n",k,j,s.hz,s.mode,p2_bank_slot(k));
            else printf("register %d/%d empty\n",k,j);
        } else return -1;
        return 0;
    }
    if (same_text(argv[0], "card") && argc == 2 &&
        (same_text(argv[1],"gone") || same_text(argv[1],"back"))) {
        /* Only the legacy aliases belong here. Forward error injection
         * (card writefail, readfail etc.) to sim_common. */
        static uint32_t dir;

        if (!dir)
            dir = ic705_dir;
        ic705_dir = same_text(argv[1], "gone") ? 0 : dir;
        return 0;
    }
    {
        int r = sim_common(argc, argv);     /* wait, shot, utc, pos, gps, radio, audio ... (sim_common.c) */

        if (r <= 0)
            return r;
    }
    if (same_text(argv[0], "dprs") && argc == 3) {    /* dprs AE5PL $$CRCCE3E,AE5PL-T>...: a D-STAR position */
        if (dstar_pos_text(same_text(argv[1], "-") ? "" : argv[1], argv[2]) < 1) {
            fprintf(stderr, "sim: dprs: no position taken (CRC or format)\n");
            return -1;
        }
        sim_step();
        return 0;
    }
    if (same_text(argv[0], "ft8done") && argc == 1) {  /* a finished FT8 contact for the LOG path (ft8_ui.c) */
        void fake_ft8q_done(void);

        fake_ft8q_done();
        sim_step();
        return 0;
    }
    if (same_text(argv[0], "needsound")) {              /* needsound: SET's Needed Sound ON; needsound ?: what it played */
        struct settings st;

        if (argc == 1) {
            settings_get(&st);
            st.needed_sound = NEEDED_SAVED_ON;
            settings_set(&st);
        }
        fprintf(stderr, "sim: needed sound %lu\n", (unsigned long)morse_play_stats.texts);
        return 0;
    }
    if (same_text(argv[0], "dvheard") && argc >= 2) {  /* dvheard K1ABC [RPT1 [RPT2]]: a D-STAR call ended (RX HISTORY) */
        struct call_entry e;
        struct settings st;

        memset(&e, 0, sizeof e);
        settings_get(&st);
        e.start = st.starts;
        e.at_s = world_feed_now();
        e.mode = CALL_DSTAR;
        e.len_s = 5;
        snprintf(e.text[CALL_T_SRC], sizeof e.text[CALL_T_SRC], "%s", argv[1]);
        for (int i = 2; i < argc && i < 4; i++)
            snprintf(e.text[i == 2 ? CALL_T_RPT1 : CALL_T_RPT2], sizeof e.text[0], "%s", argv[i]);
        call_log_add(&e);
        sim_step();
        return 0;
    }
    if (same_text(argv[0], "heard") && argc == 1) {   /* made-up "who heard my call" spots on the CLOCK map */
        /* receiver call, grid, source; all invented (our own call W1BAW
         * is allowed in the repo, grids are made up) */
        static const struct { const char *call, *grid; int src; } r[] = {
            { "K9XYZ", "EM59", SBX_HEARD_SRC_WSPR_LIVE },   { "G0ABC", "IO91", SBX_HEARD_SRC_PSKREPORTER },
            { "DL1ABC", "JO62", SBX_HEARD_SRC_PSKREPORTER }, { "JA1ABC", "PM95", SBX_HEARD_SRC_WSPR_LIVE },
            { "VK3ABC", "QF22", SBX_HEARD_SRC_PSKREPORTER }, { "PY2ABC", "GG66", SBX_HEARD_SRC_WSPR_LIVE },
        };
        sbx_heard_spot sp[6];
        int32_t own_lat, own_lon;
        int64_t as_of = 1766412000;     /* a fixed "fetched at" so the spots are fresh */
        int i, n = 0;

        for (i = 0; i < (int)(sizeof r / sizeof r[0]); i++) {
            int32_t lat, lon;

            if (maiden_pos(r[i].grid, &lat, &lon))
                continue;
            memset(&sp[n], 0, sizeof sp[n]);
            sp[n].lat_e6 = lat;
            sp[n].lon_e6 = lon;
            sp[n].time_utc = as_of - (int64_t)i * 60;   /* newest first */
            sp[n].has_time = 1;
            sp[n].source = (uint8_t)r[i].src;
            sp[n].freq_hz = 14074000;
            snprintf(sp[n].call, sizeof sp[n].call, "%s", r[i].call);
            snprintf(sp[n].grid, sizeof sp[n].grid, "%s", r[i].grid);
            n++;
        }
        if (maiden_pos("FN42", &own_lat, &own_lon))
            own_lat = 42000000, own_lon = -71500000;
        heard_run_feed(sp, n, 1, own_lat, own_lon, as_of);
        sim_step();
        return 0;
    }
    if (same_text(argv[0], "busy") && argc >= 2) {  /* busy 155100000 ...: the squelch open there only; busy all */
        uint32_t hz[8];
        int n = 0;

        if (same_text(argv[1], "all")) {
            sim_busy(-1, hz);
            return 0;
        }
        for (int i = 1; i < argc && n < 8; i++)
            if (!same_text(argv[i], "none"))
                hz[n++] = (uint32_t)atol(argv[i]);
        sim_busy(n, hz);
        return 0;
    }
    if (same_text(argv[0], "dvcall") && (argc == 2 || argc >= 3)) {  /* dvcall SRC DST [group] [crypt]; dvcall off */
        int group = 0, crypt = 0;

        if (argc == 2) {
            sim_dvcall(0, 0, 0, 0, 0);
            return 0;
        }
        for (int i = 3; i < argc; i++) {
            group |= same_text(argv[i], "group");
            crypt |= same_text(argv[i], "crypt");
        }
        sim_dvcall(1, (uint32_t)atol(argv[1]), (uint32_t)atol(argv[2]), group, crypt);
        return 0;
    }
    if (same_text(argv[0], "callme") && argc >= 2) {  /* callme dstar Q0ABC [crypt] [net]; callme off: call alert */
        static const struct { const char *name; int mode; } M[] = {
            { "dstar", CALL_DSTAR }, { "dmr", CALL_DMR }, { "ysf", CALL_YSF }, { "p25", CALL_P25 },
            { "nxdn", CALL_NXDN96 }, { "m17", CALL_M17 },
        };
        int crypt = 0, net = 0;

        if (same_text(argv[1], "off")) {
            sim_dvcall(0, 0, 0, 0, 0);
            return 0;
        }
        for (int i = 3; i < argc; i++) {
            crypt |= same_text(argv[i], "crypt");
            net |= same_text(argv[i], "net");
        }
        for (unsigned i = 0; argc >= 3 && i < sizeof M / sizeof M[0]; i++)
            if (same_text(argv[1], M[i].name)) {
                sim_callme(M[i].mode, argv[2], crypt, net);
                return 0;
            }
        goto usage;
    }
    if (same_text(argv[0], "detect") && (argc == 3 || argc == 4)) {   /* detect 3 1000 170 */
        sim_detect(atoi(argv[1]), atoi(argv[2]), argc == 4 ? atoi(argv[3]) : 0);
        return 0;
    }
    if (same_text(argv[0], "ptt") && argc == 1) {     /* the mic PTT pressed: what tx_guard says */
        tx_guard_set_ptt_lock(0);
        radio_tx_ask(1, TXG_SRC_MIC);
        sim_run(20);
        return 0;
    }
    if (same_text(argv[0], "sub") && argc == 2) {     /* sub E|J|none: before 1 s */
        if (same_text(argv[1], "none"))
            sim_sub_region(0);
        else if (same_text(argv[1], "E") || same_text(argv[1], "J"))
            sim_sub_region(argv[1][0] & ~0x20);
        else
            goto usage;
        return 0;
    }
    /* "nav": for the all-pages test (tools/test_sim_all_pages.py), from the
     * radio's own table (app/menu_nav.c), on stderr: a "nav name NAME|PAGE|
     * BACK" line for each name `ui open` takes (PAGE: the page it opens,
     * BACK: where EXIT goes from it), then a "nav page PAGE" line for each
     * page there is, so a page without a name to open it by shows */
    /* "hamclock [open|map|lookup|exit]": the HamClock app's screen, with
     * made-up data (no BOOT.BIN here; docs/cloud/hamclock-app.md) */
    if (same_text(argv[0], "hamclock")) {
        const char *w = argc >= 2 ? argv[1] : "open";

        if (same_text(w, "open")) {
            if (!sim_hc_active)
                sim_hc_open();
        } else if (!sim_hc_active) {
            fprintf(stderr, "sim: hamclock: open it first\n");
            return -1;
        } else if (same_text(w, "map")) {
            hc_ui_view(0);
        } else if (same_text(w, "lookup")) {
            hc_ui_view(1);
        } else if (same_text(w, "toobig") && argc == 3) {
            /* as the app's card_ready finding a STATIONS.CSV too big */
            hc_ui_set_stations(0);
            hc_ui_stations_too_big((uint32_t)atol(argv[2]), 8191);
        } else if (same_text(w, "nomap")) {
            /* as the app's card_ready finding no WORLD.MAP */
            hc_ui_set_land(0, 0, wcard_note(WCARD_NOFILE));
        } else if (same_text(w, "state")) {
            char t[600];

            hc_ui_state(t, sizeof t);
            printf("hamclock: %s\n", t);
        } else if (same_text(w, "exit")) {
            struct input_event e = { .type = INPUT_KEY, .id = KEY_EXIT, .value = 1 };

            if (!hc_ui_input(&e))
                sim_hc_exit();
        } else {
            goto usage;
        }
        return 0;
    }
    if (same_text(argv[0], "nav") && argc == 1) {
        for (int i = 0; menu_nav_open_name(i); i++) {
            int digi;
            enum page p = menu_nav_find(menu_nav_open_name(i), &digi);

            fprintf(stderr, "nav name %s|%s|%s\n", menu_nav_open_name(i), menu_nav_name(p),
                    menu_nav_name(menu_nav_back(p)));
        }
        for (int p = P_NONE + 1; p < P_N; p++)
            fprintf(stderr, "nav page %s\n", menu_nav_name((enum page)p));
        return 0;
    }
    if (same_text(argv[0], "fpga") && argc == 2) {    /* fpga ours|stock: what the start ended on */
        if (same_text(argv[1], "ours") || same_text(argv[1], "stock"))
            fpga_started(same_text(argv[1], "ours"));
        else
            goto usage;
        return 0;
    }
    /* the radio's own commands (app/ui_cmd.c): ui, call, ft8 ... */
    for (int i = 0; i < ui_n_commands; i++)
        if (same_text(argv[0], ui_commands[i].name)) {
            /* its answer onto stderr with -v, as the console would show it */
            if (argc - 1 < ui_commands[i].min_args ||
                ui_commands[i].run(argc - 1, argv + 1) == CMD_USAGE) {
                fprintf(stderr, "sim: usage: %s %s\n", ui_commands[i].name, ui_commands[i].args);
                return -1;
            }
            sim_step();                 /* the gui task takes it */
            return 0;
        }
usage:
    fprintf(stderr, "sim: not understood: %s (docs/SIMULATOR.md, Scripts)\n", argv[0]);
    return -1;
}

/* ----------------------------------------------------------------- main */

static void usage(void)
{
    fprintf(stderr, "usage: shackbox-sim [-o DIR] [-c CARD] [-w] [-s SCALE] [-v] [-l] [SCRIPT ...]\n"
                    "  (docs/SIMULATOR.md)\n");
    exit(2);
}

int main(int argc, char **argv)
{
    char root[512], card[600];
    const char *scripts[16];
    int n_scripts = 0, window = 0, scale = 2, bad = 0;

    sim_root(root, sizeof root);
    snprintf(sim_out, sizeof sim_out, "%s/sim/out", root);
    snprintf(card, sizeof card, "%s/sim/card", root);
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-o") && i + 1 < argc)
            snprintf(sim_out, sizeof sim_out, "%s", argv[++i]);
        else if (!strcmp(argv[i], "-c") && i + 1 < argc)
            snprintf(card, sizeof card, "%s", argv[++i]);
        else if (!strcmp(argv[i], "-s") && i + 1 < argc)
            scale = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-w") || !strcmp(argv[i], "--window"))
            window = 1;
        else if (!strcmp(argv[i], "-v"))
            sim_verbose = 1;
        else if (!strcmp(argv[i], "-l"))
            sim_card_lang = 1;
        else if (argv[i][0] == '-' || n_scripts == 16)
            usage();
        else
            scripts[n_scripts++] = argv[i];
    }
    if (scale < 1 || scale > 8)
        usage();
    sim_mkdirs(sim_out);

    /* the frame buffer where the radio has it (board.h, RAM_FB): lv_port.c
     * as it is draws into it */
    sim_fb = mmap((void *)RAM_FB, LCD_W * LCD_H * 2, PROT_READ | PROT_WRITE,
                  MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (sim_fb != (void *)RAM_FB) {
        fprintf(stderr, "sim: the frame buffer's address 0x%08lx is taken\n", (unsigned long)RAM_FB);
        return 1;
    }
    sim_set_position(41714000, -72727000);      /* FN31pr */

    /* the remote task's start: the card, the settings, the files */
    radio_region_begin();               /* as main.c: no keying until known */
    sim_card_load(card, root);
    card_open();
    settings_load();
    sim_choose_lang();
    card_ready();
    /* the gui task's: the main screen first */
    lv_port_init();
    radio_ui_create();
    radio_ui_show();
    splash_poll();                      /* as main.c: the start screen over the first frame */
    if (getenv("FUSION_RETURN")) {
        int g;
        enum page saved = menu_nav_find(getenv("FUSION_RETURN"),&g);
        if (!saved) {
            fprintf(stderr,"No such saved page\n");
            return 1;
        }
        p2_return_begin(sim_ms,saved,0);
    } else if (getenv("FUSION_BOOT")) {
        tx_guard_set_enabled(0);
        p2_start_open(!strcmp(getenv("FUSION_BOOT"), "en"));
    }
    lv_refr_now(0);
    splash_lit();
    /* the other tasks, the radio where it was left */
    pic_init();
    ft8_rx_init();
    sim_radio_start();
    sim_run(500);                       /* the first frames, the layout from the card */

    for (int i = 0; i < n_scripts && !bad; i++)
        bad = sim_script(scripts[i]) != 0;
    if (window && !bad)
        bad = sim_window(scale) != 0;
    else if (!n_scripts && !window)
        fprintf(stderr, "sim: nothing to do: give a script, or -w for the window\n");
    return bad;
}
