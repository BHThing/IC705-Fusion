/* A returned menu is on lv_layer_top(), which survives radio_ui_layout().
 * Painting it before LANG.TXT has arrived can leave its buttons in the
 * fallback language for the entire visit. Never guess the saved language. */
#include "p2_return.h"
#include "p2.h"
#include "app_tiles.h"
#include "menu_ui.h"
#include "splash.h"
#include "ui_cmd.h"

static unsigned card_ready, prefer_zh;

/* Settings precede the larger language and font files. Keep this boot's
 * choice stable even when the next boot's preference is edited later. */
void p2_return_language(int chinese)
{
    __atomic_store_n(&prefer_zh, !!chinese, __ATOMIC_RELEASE);
}

int p2_return_chinese(void)
{
    return p2_zh() || (!lang_active() && __atomic_load_n(&prefer_zh, __ATOMIC_ACQUIRE));
}
static struct {
    lv_obj_t *cover;
    int page, group;
    uint32_t since;
    const char *notice;
} back;

void p2_return_ready(void)
{
    /* Publish the table, fonts, theme and any layout request together. */
    __atomic_store_n(&card_ready, 1u, __ATOMIC_RELEASE);
}

int p2_return_active(void)
{
    return back.cover != 0;
}

void p2_return_cancel(void)
{
    if (back.cover)
        lv_obj_delete(back.cover);
    back.cover = 0;
}

void p2_return_begin(uint32_t now, int saved_page, const char *notice)
{
    p2_return_cancel();
    back.page = app_tile_back(saved_page, &back.group);
    back.notice = notice;
    back.since = now;
    /* The language on the SD card may not have been read yet. Use only
     * symbols and the embedded font here. No new dark splash interval. */
    lv_obj_t *v = back.cover = p2_box(lv_layer_top(),0,0,480,272,F_BG,0);
    lv_obj_add_flag(v,LV_OBJ_FLAG_CLICKABLE);
    p2_icon(v,&p2_ic_grid,0,-38,F_ACC);
    p2_label(v,"IC-705   /   Fusion P2.2",22,F_TXT,0,4);
    p2_label(v,"MENU",16,F_SUB,0,39);
    p2_box(v,180,200,120,3,F_DEEP,1);
    p2_box(v,216,200,48,3,F_ACC,1);
}

void p2_return_poll(uint32_t now)
{
    if (!back.cover)
        return;
    if ((!__atomic_load_n(&card_ready,__ATOMIC_ACQUIRE) ||
         ui_layout_state == UI_LAYOUT_WANTED) &&
        (uint32_t)(now - back.since) < SPLASH_WAIT_MS)
        return;
    /* On timeout unlock the UI. menu_ui_update also watches for a late
     * change of language and refreshes the current grid in place. */
    p2_return_cancel();
    if (back.page == P_DIGI)
        menu_ui_ask(P_DIGI,back.group);
    else if (back.page != P_NONE)
        menu_ui_show((enum page)back.page);
    if (back.notice && back.notice[0])
        menu_ui_note(back.notice);
}
