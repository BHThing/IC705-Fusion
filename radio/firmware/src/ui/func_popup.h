/* FUNCTION: pages 1/2, a 5 by 2 grid. A disabled item never keys
 * anything. The user can reach DUP on the first tile of page 2. */
#ifndef UI_FUNC_POPUP_H
#define UI_FUNC_POPUP_H
#include <stdbool.h>
#include "lvgl.h"
#define UI_FUNC_MAX 20
#define UI_FUNC_PAGE 10
struct ui_func_item {
    const char *name, *value;
    bool on, enabled;
};
void ui_func_popup_open(const struct ui_func_item *items, int n, int first2, const char *where,
                        void (*tapped)(int i), void (*held)(int i));
void ui_func_popup_set(int i, const struct ui_func_item *item);
bool ui_func_is_open(void);
int ui_func_page(void);
int ui_func_rotary(int delta);
void ui_func_preview(const char *text,const char *hint,int warn);
#endif
