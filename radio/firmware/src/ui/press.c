#include "press.h"
#define HOLD_MS 950u

/* The panel has one pointer. Feed only PRESSING and CLICKED into the
 * decision. Press-lost or a new press discards any previous gesture.
 * Use the LVGL clock rather than the number of input or render frames. */
int ui_press(lv_event_t *e)
{
    static lv_obj_t *down;
    static uint32_t start;
    static int held;
    lv_obj_t *o = lv_event_get_current_target(e);
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        down=o;
        start=lv_tick_get();
        held=0;
    } else if (down == o) {
        if (code == LV_EVENT_PRESS_LOST || code == LV_EVENT_DELETE)
            down=0;
        else if (code == LV_EVENT_CLICKED) {
            down=0;
            if (!held) return lv_tick_elaps(start)>=HOLD_MS ? UI_PRESS_HOLD : UI_PRESS_TAP;
        } else if (code == LV_EVENT_PRESSING && !held && lv_tick_elaps(start)>=HOLD_MS) {
            held=1;
            /* A new pop-up may put a number key under this same finger.
             * Do not turn the release into a second touch there. */
            if (lv_indev_active()) lv_indev_wait_release(lv_indev_active());
            return UI_PRESS_HOLD;
        }
    }
    return UI_PRESS_NONE;
}

void ui_press_bind(lv_obj_t *obj, lv_event_cb_t action, int id)
{
    lv_obj_add_flag(obj,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(obj,LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_add_event_cb(obj,action,LV_EVENT_ALL,(void *)(intptr_t)id);
}
