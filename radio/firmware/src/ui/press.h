/* One physical touch, one choice: tap, or a one second hold. Only
 * controls that opt into a hold use this, leaving other LVGL delays alone. */
#ifndef UI_PRESS_H
#define UI_PRESS_H
#include "lvgl.h"
enum { UI_PRESS_NONE, UI_PRESS_TAP, UI_PRESS_HOLD };
int ui_press(lv_event_t *ev);
void ui_press_bind(lv_obj_t *obj, lv_event_cb_t action, int id);
#endif
