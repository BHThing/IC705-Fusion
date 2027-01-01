/* Native pages in the main program. The raw .BIN catalogue is kept for
 * handovers from older builds and explicit standalone launches. */
#ifndef APP_P2_TOOLS_H
#define APP_P2_TOOLS_H
#include "menu_nav.h"
#include "lvgl.h"
#include "input.h"

static inline int p2_resident(enum page p)
{
    return p == P_DC || p == P_WEATHER || p == P_SAT || p == P_MAP || p == P_APRS_PLUS;
}
int p2_tools_rx_only(void);
int p2_tools_tracking(void);
void p2_tools_open(enum page p, lv_obj_t *root, int bar, const char *arg, void (*back)(void));
void p2_tools_tick(void);
void p2_tools_closed(void);
int p2_tools_input(const struct input_event *e);
void p2_tools_card(void);

void p2_aprs_open(lv_obj_t *root,const char *arg,void (*back)(void));
void p2_aprs_tick(void);
void p2_alert_create(lv_obj_t *screen);
int p2_alert_input(const struct input_event *e);
void p2_alert_update(int idle);
void p2_aprs_handoff(void);
void p2_aprs_closed(void);
int p2_aprs_input(const struct input_event *e);
void p2_map_target(int32_t lat,int32_t lon,const char *call);
void p2_map_open(lv_obj_t *root, void (*back)(void));
void p2_map_tick(void);
void p2_map_closed(void);
int p2_map_input(const struct input_event *e);
void p2_map_card(void);
#endif
