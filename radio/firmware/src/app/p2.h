/* IC-705 Fusion. Native UI shared by APP.BIN and the Linux simulator. */
#ifndef APP_P2_H
#define APP_P2_H
#include "theme.h"
#include "lang.h"
#include "input.h"
#include "p2_icons.h"
extern const lv_font_t p2_f14, p2_f16, p2_f18, p2_f22, p2_f36, p2_f54;
enum { F_BG=0x080f19,F_TOP=0x0c1622,F_TILE=0x142232,F_BTN=0x1b2c40,F_EDGE=0x30455c,
       F_TXT=0xeff5fc,F_SUB=0xb7c9dc,F_BLUE=0x94baff,F_ACC=0x4fe0f6,F_DEEP=0x0d3949,
       F_INK=0x052133,F_MINT=0x5beab0,F_WARM=0xffc258,F_RED=0xff9f94 };
static inline int p2_zh(void) { return lang_is_zh(tr(STR_LANG_NAME)); }
#define P2(zh,en) (p2_zh() ? (zh) : (en))
#define P2_ID(e) ((int)(intptr_t)lv_event_get_user_data(e))
const lv_font_t *p2_font(int size);
void p2_fill(lv_obj_t *o, uint32_t color, int radius);
lv_obj_t *p2_box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color, int radius);
lv_obj_t *p2_label(lv_obj_t *parent, const char *s, int px, uint32_t color, int center_x, int center_y);
lv_obj_t *p2_button(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color,
                     const char *s, int px, uint32_t fg, lv_event_cb_t event, int id);
lv_obj_t *p2_icon(lv_obj_t *parent, const lv_image_dsc_t *src, int cx, int cy, uint32_t color);
void p2_edge(lv_obj_t *o, uint32_t color);
enum p2_sheet { P2_NONE, P2_MODE, P2_DV, P2_NXDN, P2_FDV, P2_DATA, P2_PICTURE, P2_FORECAST };
const char *p2_mode_name(int m);
void p2_show(enum p2_sheet kind);
int p2_sheet_input(const struct input_event *e);
int p2_sheet_active(void);
struct ui_meter;
void p2_meters_set(int on);
int p2_meters_active(void);
void p2_meters_reset(void);
void p2_meters_update(lv_obj_t *screen,const struct ui_meter *m);
void p2_start_open(int en);
int p2_start_active(void);
int p2_start_off(void);
int p2_start_input(const struct input_event *e);
#endif
