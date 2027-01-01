#include "func_popup.h"
#include "popup.h"
#include "../app/p2.h"
#include "press.h"
#include <string.h>

static struct {
    lv_obj_t *tile[UI_FUNC_MAX], *name[UI_FUNC_MAX], *value[UI_FUNC_MAX];
    lv_obj_t *tab[2], *label[2], *tip, *offset, *row, *note;
    int count, first2, page, id, rotary;
    void (*tap)(int), (*hold)(int);
} fn;

static void closed(void)
{
    memset(&fn,0,sizeof fn);
}

bool ui_func_is_open(void) { return fn.id && ui_popup_id()==fn.id; }
int ui_func_page(void) { return fn.id ? fn.page+1 : 0; }

static void select_page(int page)
{
    fn.page=page;
    fn.rotary=0;
    if (fn.offset) {
        if (page) lv_obj_remove_flag(fn.offset,LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(fn.offset,LV_OBJ_FLAG_HIDDEN);
    }
    for (int i=0;i<fn.count;i++) {
        if ((i>=fn.first2)==page) lv_obj_remove_flag(fn.tile[i],LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(fn.tile[i],LV_OBJ_FLAG_HIDDEN);
    }
    for (int i=0;i<2;i++) {
        p2_fill(fn.tab[i],i==page?F_ACC:F_BTN,8);
        lv_obj_set_style_text_color(fn.label[i],ui_c(page==i?F_INK:F_TXT),0);
    }
    lv_label_set_text(fn.tip,page?P2("长按 DUP 设频差","Hold DUP to edit"):P2("第 2 页 · 频差","DUP on page 2"));
}
static void page_clicked(lv_event_t *e)
{
    select_page(P2_ID(e));
}

static void tile_clicked(lv_event_t *e)
{
    int which=ui_press(e), i=P2_ID(e);
    if (!which || !ui_func_is_open() || i<0 || i>=fn.count || fn.tile[i]!=lv_event_get_current_target(e))
        return;
    if (which==UI_PRESS_HOLD) {
        if (fn.hold) fn.hold(i);
    } else if (fn.tap) fn.tap(i);
}

void ui_func_popup_set(int i,const struct ui_func_item *it)
{
    if (i<0 || i>=fn.count) return;
    bool lit=it->enabled && it->on;
    lv_obj_t *t=fn.tile[i];
    p2_fill(t,lit?F_DEEP:it->enabled?F_TILE:F_TOP,7);
    lv_obj_set_style_border_width(t,lit?2:1,0);
    lv_obj_set_style_border_color(t,ui_c(lit?F_ACC:F_EDGE),0);
    if (it->enabled) lv_obj_add_flag(t,LV_OBJ_FLAG_CLICKABLE);
    else lv_obj_remove_flag(t,LV_OBJ_FLAG_CLICKABLE);
    lv_label_set_text(fn.name[i],it->name);
    lv_obj_set_style_text_color(fn.name[i],ui_c(it->enabled?F_TXT:0x8496ab),0);
    lv_label_set_text(fn.value[i],it->value && *it->value?it->value:"-");
    lv_obj_set_style_text_color(fn.value[i],ui_c(!it->enabled?0x8496ab:lit?F_ACC:F_SUB),0);
}
static void offset_clicked(lv_event_t *e)
{
    (void)e;
    if (ui_func_is_open() && fn.page && fn.hold) fn.hold(fn.first2);
}
void ui_func_preview(const char *text, const char *hint, int warn)
{
    if (!ui_func_is_open() || !fn.offset) return;
    if (strcmp(lv_label_get_text(fn.row),text)) lv_label_set_text(fn.row,text);
    if (strcmp(lv_label_get_text(fn.note),hint)) lv_label_set_text(fn.note,hint);
    lv_color_t c=ui_c(warn?F_WARM:F_ACC);
    if (!lv_color_eq(lv_obj_get_style_text_color(fn.row,0),c)) lv_obj_set_style_text_color(fn.row,c,0);
}
int ui_func_rotary(int delta)
{
    if (!ui_func_is_open() || !fn.page || !fn.offset) return 0;
    fn.rotary+=delta>32768?32768:delta< -32768?-32768:delta;
    if (fn.rotary>-4 && fn.rotary<4) return 0;
    int n=fn.rotary>32767?32767:fn.rotary< -32768?-32768:fn.rotary;
    fn.rotary=0;
    return n;
}
void ui_func_popup_open(const struct ui_func_item *items,int n,int first2,const char *where,
                        void (*tapped)(int), void (*held)(int))
{
    if (n>UI_FUNC_MAX || first2<0 || first2>UI_FUNC_PAGE || n-first2>UI_FUNC_PAGE) return;
    lv_obj_t *card=ui_popup_open(3,29,474,240,"FUNCTION",closed);
    lv_obj_set_style_bg_grad_dir(card,LV_GRAD_DIR_NONE,0);
    p2_fill(card,F_BG,10);
    fn.id=ui_popup_id();
    fn.tap=tapped; fn.hold=held;
    fn.count=n; fn.first2=first2;
    /* FM retains the original DUP tile and a directly tappable offset
     * preview. Occupy just the two rightmost slots with the APRS shortcuts. */
    const int compact=n-first2==7;
    if (where) lv_obj_align(p2_label(card,where,14,F_SUB,0,0),LV_ALIGN_TOP_RIGHT,-13,7);
    for (int i=0;i<n;i++) {
        int pos=i<first2?i:i-first2;
        if (compact && i>=first2+5) pos+=3;
        lv_obj_t *t=fn.tile[i]=p2_box(card,8+pos%5*92,33+pos/5*72,88,68,F_TILE,7);
        ui_press_bind(t,tile_clicked,i);
        lv_obj_set_style_bg_color(t,ui_c(0x2d4561),LV_STATE_PRESSED);
        fn.name[i]=p2_label(t,"",16,F_TXT,0,-13);
        fn.value[i]=p2_label(t,"",14,F_SUB,0,13);
        ui_func_popup_set(i,&items[i]);
    }
    if (first2<n && (n-first2<=5 || compact)) {
        fn.offset=p2_button(card,8,105,compact?272:456,68,F_TOP,0,0,0,offset_clicked,0);
        fn.row=p2_label(fn.offset,"",compact?16:18,F_ACC,0,-12);
        fn.note=p2_label(fn.offset,"",14,F_SUB,0,14);
    }
    fn.tip=p2_label(card,"",14,F_SUB,0,0);
    lv_obj_align(fn.tip,LV_ALIGN_BOTTOM_LEFT,14,-20);
    for (int i=0;i<2;i++) {
        fn.tab[i]=p2_button(card,163+i*77,184,71,46,F_BTN,0,0,0,page_clicked,i);
        fn.label[i]=p2_label(fn.tab[i],i?"2":"1",18,F_TXT,0,0);
    }
    ui_popup_place_return(377,184,86,46);
    select_page(0);
}
