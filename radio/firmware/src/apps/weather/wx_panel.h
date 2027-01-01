#ifndef WX_PANEL_H
#define WX_PANEL_H
#include "lvgl.h"
#include "hf_fetch.h"
#include "shackbox_weather.h"

struct wx_fetch;
int wx_panel_back(void);
const char *wx_panel_tab(void);
void wx_panel_turn(int steps);
void wx_panel_make(lv_obj_t *detail, int top, struct hf_fetch *fetch, struct wx_fetch *wx, int *dirty);
/* Nonzero when an overview is visible and detail labels can be skipped. */
int wx_panel_draw(uint32_t now, void *wx, const struct sbx_wx_status *st, int joined, const char *why);
const char *wx_reason(int code);
const char *wx_resource(int code);
#endif
