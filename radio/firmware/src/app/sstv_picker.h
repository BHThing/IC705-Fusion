/* Scrollable mode chooser owned by the SSTV page. Selecting a row only
 * returns a profile index. The operating page owns all TX decisions. */
#ifndef SSTV_PICKER_H
#define SSTV_PICKER_H

#include "lvgl.h"

struct sstv_picker {
    lv_obj_t *shade, *list;
    void (*finish)(int index);          /* -1 cancels */
    void (*activity)(void);             /* refresh the page's idle deadline */
    lv_point_t press;
    int active, current, alternate, pressed_row;
};

void sstv_picker_build(struct sstv_picker *p, lv_obj_t *parent,
                       void (*finish)(int), void (*activity)(void));
void sstv_picker_show(struct sstv_picker *p, int index, int alternate);
void sstv_picker_turn(struct sstv_picker *p, int steps);
void sstv_picker_hide(struct sstv_picker *p);

#endif
