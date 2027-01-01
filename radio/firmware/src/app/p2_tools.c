/* Native, receive-only pages. Keep the current scheduler, SD owner,
 * sub-CPU, Wi-Fi, DSP, display, font and menu history throughout. */
#include <string.h>
#include "FreeRTOS.h"
#include "p2_tools.h"
#include "p2_gate.h"
#include "p2_mail.h"
#include "p2_charge.h"
#include "p2.h"
#include "menu_ui.h"
#include "page_mem.h"
#include "dials.h"
#include "keys.h"
#include "radio.h"
#include "hf_ref.h"
#include "sat_ui.h"
#include "sat_trk.h"
#include "p2_sync.h"
#include "utc_clock.h"
#include "wifi.h"
#include "wifi_roots.h"
#include "wx_host.h"
#include "wx_panel.h"
#include "wx_ui.h"

static enum page active;
static unsigned rx_only;
static const char *tab;
static uint16_t *weather_bg;

int p2_tools_tracking(void) { return active==P_SAT?sat_trk_activity():0; }

int p2_tools_rx_only(void)
{
    return __atomic_load_n(&rx_only,__ATOMIC_ACQUIRE) != 0;
}

/* Other native pages are always RX only. On the APRS page only the
 * locally authorized packet job has an exception, checked at key-up. */
int p2_tools_blocks_mail(void)
{
    return __atomic_load_n(&rx_only,__ATOMIC_ACQUIRE)==1u;
}

/* The illustrated sky is optional. Lend space for it after the required
 * weather state has been allocated. Do not retain it after LVGL deletion. */
uint16_t *wx_host_pixels(void)
{
    if (!weather_bg)
        weather_bg = page_mem_take(WX_PIXELS * sizeof *weather_bg,"weather sky");
    return weather_bg;
}
void wx_host_net(int *on,int *joined,int *checked)
{
    struct wifi_status net;
    struct wifi_roots_status roots;
    wifi_status(&net);
    wifi_roots_status(&roots);
    *on = net.on;
    *joined = net.on && net.state == WIFI_CONNECTED;
    *checked = roots.result != WIFI_ROOTS_DISABLED;
}
uint32_t wx_host_utc(void) { return utc_clock_unix(); }

/* The native satellite page shares the precise clock with FT8/4.
 * A separate card application has no access to the active Wi-Fi task. */
void sat_host_clock(struct p2_tick *tick)
{
    p2_radio_read(1,tick);
}
const char *wx_host_tab(void) { return tab; }
void wx_host_note(const char *text) { menu_ui_note(text); }

void p2_tools_open(enum page p, lv_obj_t *root, int bar, const char *arg, void (*back)(void))
{
    __atomic_store_n(&rx_only,1u,__ATOMIC_RELEASE);
    if (radio_tx.on) {
        p2_label(root,P2("发射中，请先停止发射","Stop transmitting first"),18,F_WARM,0,0);
        return;                         /* EXIT is still the ordinary menu back */
    }
    active = p;
    if (p==P_APRS_PLUS) __atomic_store_n(&rx_only,2u,__ATOMIC_RELEASE);
    if (p == P_DC) {
        p2_charge_open(root,back);
    } else if (p == P_WEATHER) {
        tab = arg && !strncmp(arg,"tab=",4) ? arg + 4 : 0;
        wx_ui_build(root,bar,back);
        tab = 0;
    } else if (p == P_SAT) {
        sat_ui_build(root,bar,back);
    } else if (p == P_APRS_PLUS) {
        p2_aprs_open(root,arg,back);
    } else if (p == P_MAP) {
        p2_map_open(root,back);
    }
}

void p2_tools_tick(void)
{
    if (active == P_DC)
        p2_charge_update();
    else if (active == P_WEATHER)
        wx_ui_update();
    else if (active == P_SAT)
        sat_ui_update();
    else if (active == P_APRS_PLUS)
        p2_aprs_tick();
    else if (active == P_MAP)
        p2_map_tick();
}

void p2_tools_closed(void)
{
    if (active == P_DC) {
        p2_charge_close();
    } else if (active == P_WEATHER) {
        wx_ui_closed();
        if (weather_bg)
            vPortFree(weather_bg);
        weather_bg = 0;
    } else if (active == P_SAT) {
        sat_ui_closed();                /* TRACK stops before the RX guard is released */
    } else if (active == P_APRS_PLUS) {
        p2_aprs_closed();
    } else if (active == P_MAP) {
        p2_map_closed();
    }
    active = P_NONE;
    __atomic_store_n(&rx_only,0u,__ATOMIC_RELEASE);
}

int p2_tools_input(const struct input_event *e)
{
    if (active == P_APRS_PLUS)
        return p2_aprs_input(e);
    if (active == P_MAP)
        return p2_map_input(e);
    if (e->type == INPUT_KEY && e->id == KEY_EXIT && e->value) {
        if (active == P_WEATHER)
            return wx_panel_back();
        if (active == P_SAT)
            return sat_ui_back();
    }
    if (e->type == INPUT_DIAL && e->id == DIAL_MULTI) {
        if (active == P_WEATHER)
            wx_panel_turn(e->value);
        else if (active == P_SAT)
            sat_ui_turn(e->value);
        return 1;
    }
    return 0;
}

void p2_tools_card(void)
{
    /* These functions check their own requests. In particular a forecast
     * save posted just before EXIT should finish after the page is gone. */
    sat_file_poll();
    hf_card_poll();
    p2_gate_card();
    p2_map_card();
}
