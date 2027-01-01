/* The receive-only apps' screen parts: see rx_ui.h */
#include "rx_ui.h"
#include "kit_legacy.h"

lv_obj_t *rx_ui_label(lv_obj_t *p, const lv_font_t *font, uint32_t colour, int x, int y, int w)
{
    lv_obj_t *l = lv_label_create(p);

    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(colour), 0);
    lv_label_set_text(l, "");
    lv_obj_set_pos(l, x, y);
    if (w > 0) {
        /* DOT is multi-line unless the height is bounded as well. */
        lv_obj_set_size(l, w, lv_font_get_line_height(font));
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    }
    return l;
}

void rx_ui_keys(lv_obj_t *scr, const char *const *names, int n, lv_event_cb_t cb, lv_obj_t **out)
{
    int w = (RX_UI_W - 6 - n * 6) / n;

    for (int k = 0; k < n; k++) {
        lv_obj_t *b = lv_button_create(scr), *l;

        lv_obj_set_size(b, w, RX_UI_KEY_H);
        lv_obj_set_pos(b, 6 + k * (w + 6), RX_UI_KEYS_Y);
        lv_obj_set_style_bg_color(b, lv_color_hex(0x24324A), 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(0x34445C), LV_STATE_PRESSED);
        l = lv_label_create(b);
        lv_obj_set_style_text_font(l, kit_font_14(), 0);
        lv_label_set_text(l, names[k]);
        lv_obj_center(l);
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)(intptr_t)k);
        if (out)
            out[k] = b;
    }
}

void rx_ui_key_text(lv_obj_t *k, const char *t)
{
    lv_label_set_text(lv_obj_get_child(k, 0), t);
}
