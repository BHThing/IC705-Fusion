/* SSTV's modal mode list. Native LVGL dragging, momentum and row snapping.
 * The only result is a mode index or cancellation. No command to the radio. */
#include "kit_page.h"
#include "lang.h"
#include "sstv_picker.h"
#include "sstv_tx.h"
#include "theme.h"
#include "p2.h"

enum { CARD_W = 380, CARD_H = 242, LIST_W = 364, ROW_W = 352, ROW_H = 38,
       VISIBLE = 5, DRAG_PX = 8 };
_Static_assert(SSTV_TX_MODES >= VISIBLE, "a full mode list");

/* One object per snap point. Only draw text for rows in the viewport,
 * without allocating four LVGL labels for every profile. */
static void column(lv_layer_t *layer, const lv_area_t *a, int x, int w, const lv_font_t *font,
                   uint32_t colour, lv_text_align_t align, const char *text)
{
    lv_draw_label_dsc_t d;
    int y = a->y1 + (ROW_H - font->line_height) / 2;
    lv_area_t box = { a->x1 + x, y, a->x1 + x + w - 1, y + font->line_height - 1 };

    lv_draw_label_dsc_init(&d);
    d.font = font;
    d.color = ui_c(colour);
    d.align = align;
    d.text = text;
    d.text_local = 1;
    lv_draw_label(layer, &d, &box);
}

static void draw_row(lv_event_t *e)
{
    struct sstv_picker *p = lv_event_get_user_data(e);
    lv_obj_t *row = lv_event_get_target(e);
    int i = lv_obj_get_index(row);
    int current = i == p->current;
    const struct sstv_tx_mode *m = sstv_tx_modes + i;
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_draw_rect_dsc_t bg;
    lv_area_t a;
    char t[24];

    lv_obj_get_coords(row, &a);
    lv_draw_rect_dsc_init(&bg);
    bg.radius = 3;
    int pressed = i == p->pressed_row && lv_obj_has_state(p->list, LV_STATE_PRESSED);
    bg.bg_color = ui_c(pressed ? UI_PRESSED :
                       current ? F_DEEP : (i & 1) ? F_TILE : F_TOP);
    a.y2--;
    lv_draw_rect(layer, &bg, &a);
    if (current) {
        lv_area_t mark = { a.x1, a.y1 + 3, a.x1 + 3, a.y2 - 3 };
        bg.bg_color = ui_c(UI_CYAN);
        lv_draw_rect(layer, &bg, &mark);
    }
    lv_snprintf(t, sizeof t, "%02d", i + 1);
    column(layer, &a, 8, 27, &p2_f14, current ? UI_FG : UI_DIM, LV_TEXT_ALIGN_CENTER, t);
    column(layer, &a, 43, 149, &p2_f16, current?F_ACC:F_TXT, LV_TEXT_ALIGN_LEFT, m->name);
    lv_snprintf(t, sizeof t, "%d×%d", (int)m->width, (int)m->height);
    column(layer, &a, 194, 78, &p2_f14, UI_FG, LV_TEXT_ALIGN_RIGHT, t);
    lv_snprintf(t, sizeof t, tr(STR_REPLAY_S), sstv_frame_seconds(i, current && p->alternate));
    column(layer, &a, 274, 66, &p2_f14, current ? UI_FG : UI_CYAN, LV_TEXT_ALIGN_RIGHT, t);
}

/* Only the viewport accepts input. The thumb and the portion of a row
 * outside the viewport never count as a selection. */
static int row_at(struct sstv_picker *p, lv_point_t at)
{
    lv_area_t a;
    lv_obj_get_coords(p->list, &a);
    if (at.x < a.x1 || at.x >= a.x1 + ROW_W || at.y < a.y1 || at.y > a.y2)
        return -1;
    int y = at.y - a.y1 + lv_obj_get_scroll_y(p->list);
    return y >= 0 && y < SSTV_TX_MODES * ROW_H ? y / ROW_H : -1;
}

static void list_event(lv_event_t *e)
{
    struct sstv_picker *p = lv_event_get_user_data(e);
    lv_event_code_t code = lv_event_get_code(e);
    lv_point_t at;

    if (!p->active)
        return;
    if (code == LV_EVENT_SCROLL) {
        p->pressed_row = -1;
        p->activity();
        return;
    }
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        lv_obj_invalidate(p->list);
        return;
    }
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING && code != LV_EVENT_CLICKED)
        return;
    lv_indev_t *indev = lv_indev_active();
    if (!indev)
        return;
    lv_indev_get_point(indev, &at);
    if (code == LV_EVENT_PRESSED) {
        p->press = at;
        p->pressed_row = lv_obj_is_scrolling(p->list) ? -1 : row_at(p, at);
        lv_obj_invalidate(p->list);
        p->activity();
        return;
    }
    /* A drag at an end stop, or sideways, may not start an LVGL scroll.
     * Never treat the release of such a gesture as choosing the row. */
    if (p->pressed_row < 0)
        return;
    if (LV_ABS(at.y - p->press.y) >= DRAG_PX || LV_ABS(at.x - p->press.x) >= DRAG_PX ||
        p->pressed_row != row_at(p, at)) {
        p->pressed_row = -1;
        lv_obj_invalidate(p->list);
    } else if (code == LV_EVENT_CLICKED) {
        p->finish(p->pressed_row);
    }
}

static void cancel(lv_event_t *e)
{
    struct sstv_picker *p = lv_event_get_user_data(e);
    if (p->active)
        p->finish(-1);
}

void sstv_picker_build(struct sstv_picker *p, lv_obj_t *parent,
                       void (*finish)(int), void (*activity)(void))
{
    *p = (struct sstv_picker){ .finish = finish, .activity = activity };
    lv_obj_t *shade = p->shade = ui_box(parent, 0, 0, LV_HOR_RES, LV_VER_RES - KIT_PAGE_TOP);
    lv_obj_add_flag(shade, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_opa(shade, LV_OPA_70, 0);
    lv_obj_set_style_bg_color(shade, ui_c(UI_BG0), 0);
    lv_obj_t *card = ui_box(shade, (LV_HOR_RES - CARD_W) / 2, 3, CARD_W, CARD_H);
    p2_fill(card,F_TOP,11);p2_edge(card,F_EDGE);
    lv_obj_set_pos(ui_text(card, &p2_f18, UI_CYAN, tr(STR_SSTV_MODE_SELECT)), 14, 11);
    lv_obj_align(ui_text(card, &p2_f14, UI_FG, tr(STR_SSTV_MODE_SWIPE)),
                 LV_ALIGN_TOP_MID, 10, 13);
    lv_obj_t *back = ui_box(card, 296, 4, 75, 35);
    p2_fill(back,F_BTN,8);
    lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(back, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_event_cb(back, cancel, LV_EVENT_CLICKED, p);
    lv_obj_center(ui_text(back, &p2_f16, UI_FG, tr(STR_SSTV_PHONE_CANCEL)));

    /* The columns end just left of SEND. The full-screen shade absorbs all
     * other touches, including the operating page's confirmation key. */
    lv_obj_t *list = p->list = ui_box(card, 7, 44, LIST_W, VISIBLE * ROW_H);
    lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(list, LV_OBJ_FLAG_SCROLL_CHAIN | LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scroll_snap_y(list, LV_SCROLL_SNAP_START);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_ON);
    lv_obj_set_style_width(list, 5, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(list, 3, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(list, LV_OPA_COVER, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(list, ui_c(UI_CYAN), LV_PART_SCROLLBAR);
    lv_obj_add_event_cb(list, list_event, LV_EVENT_ALL, p);
    for (int i = 0; i < SSTV_TX_MODES; ++i) {
        lv_obj_t *row = ui_box(list, 0, i * ROW_H, ROW_W, ROW_H);
        /* Even a fast flick must end with five complete rows on screen. */
        if (i > SSTV_TX_MODES - VISIBLE)
            lv_obj_remove_flag(row, LV_OBJ_FLAG_SNAPPABLE);
        lv_obj_add_event_cb(row, draw_row, LV_EVENT_DRAW_MAIN, p);
    }
}

static void scroll_to(struct sstv_picker *p, int first)
{
    if (first < 0)
        first = 0;
    if (first > SSTV_TX_MODES - VISIBLE)
        first = SSTV_TX_MODES - VISIBLE;
    lv_obj_scroll_to_y(p->list, first * ROW_H, LV_ANIM_OFF);
}

void sstv_picker_show(struct sstv_picker *p, int index, int alternate)
{
    p->current = index;
    p->alternate = alternate;
    p->pressed_row = -1;
    p->active = 1;
    lv_obj_remove_flag(p->shade, LV_OBJ_FLAG_HIDDEN);
    lv_obj_update_layout(p->list);
    scroll_to(p, index - VISIBLE / 2);
}

void sstv_picker_turn(struct sstv_picker *p, int steps)
{
    int first = (lv_obj_get_scroll_y(p->list) + ROW_H / 2) / ROW_H;
    scroll_to(p, first + steps);
}

void sstv_picker_hide(struct sstv_picker *p)
{
    if (p->active) {
        p->active = 0;
        lv_obj_add_flag(p->shade, LV_OBJ_FLAG_HIDDEN);
    }
}
