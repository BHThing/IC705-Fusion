/* Japanese Advanced Manual 2-30. Long D.SQL changes only the 2-digit
 * squelch code. A short press separately selects OFF, DSQL or CSQL. */
#include "p2_csql.h"
#include "p2.h"
#include "press.h"
#include "popup.h"
#include "../modes/dstar.h"
#include "dv_set.h"
#include "dv_set_ui.h"
#include "radio.h"
#include "settings.h"
#include "hotspot.h"
#include "dials.h"
#include "keys.h"
#include "menu_ui.h"

static struct {
    int id, step[2];
    lv_obj_t *code;
    void (*refresh)(void);
} sql;

static int possible(void)
{
    return radio.rx && !radio_tx.on && radio.mode==RADIO_DV && !hotspot_tuned();
}

static int cycle(struct settings *s, void *arg)
{
    (void)arg;
    s->dv_dsql=(uint8_t)((s->dv_dsql+1)%DV_DSQL_N);
    return 1;
}
void p2_csql_cycle(void)
{
    if (!possible()) return;
    struct settings s;
    settings_update(cycle,0);
    settings_get(&s);
    dv_set_ui_apply(&s);
}

static void csql_closed(void)
{
    void (*fn)(void)=sql.refresh;
    sql.id=0;
    sql.refresh=0;
    if (fn) fn();
}
static void adjust(int n)
{
    if (!sql.id || ui_popup_id()!=sql.id || !possible()) return;
    int v=(dstar_csql_code+n)%100;
    if (v<0) v+=100;
    dstar_csql_code=(uint8_t)v;
    lv_label_set_text_fmt(sql.code,"%02d",v);
    lv_obj_center(sql.code);
}
static void step(lv_event_t *e)
{
    sql.step[0]=sql.step[1]=0;
    adjust(P2_ID(e));
}
static void reset(lv_event_t *e)
{
    int which=ui_press(e);
    if (which==UI_PRESS_HOLD) {
        sql.step[0]=sql.step[1]=0;
        adjust(-dstar_csql_code);
    } else if (which==UI_PRESS_TAP)
        menu_ui_note(P2("长按 DEF 恢复 00","Hold DEF to restore 00"));
}
void p2_csql_open(void (*refresh)(void))
{
    if (!possible()) return;
    lv_obj_t *p=ui_popup_push(46,27,388,218,"",csql_closed);
    if (!p) return;
    lv_obj_set_style_bg_grad_dir(p,LV_GRAD_DIR_NONE,0);
    p2_fill(p,F_TOP,10);
    p2_edge(p,F_EDGE);
    sql.id=ui_popup_id();
    sql.refresh=refresh;
    sql.step[0]=sql.step[1]=0;
    p2_label(p,P2("D-STAR   /   数字码静噪","D-STAR   /   Code squelch"),18,F_TXT,-44,-85);
    p2_button(p,18,51,78,62,F_BTN,"-",22,F_TXT,step,-1);
    p2_button(p,292,51,78,62,F_BTN,"+",22,F_TXT,step,1);
    sql.code=p2_label(p2_box(p,105,51,178,62,F_DEEP,6),"00",26,F_ACC,0,0);
    p2_label(p,P2("转动 MAIN 或 MULTI  ·  00 - 99","Turn MAIN or MULTI  ·  00 - 99"),16,F_SUB,0,28);
    lv_obj_t *def=p2_box(p,18,162,100,42,F_BTN,6);
    p2_label(def,"DEF",18,F_TXT,0,0);
    ui_press_bind(def,reset,0);
    p2_label(p,P2("长按恢复 00","Hold to reset"),16,F_SUB,-1,74);
    ui_popup_place_return(271,162,99,42);
    adjust(0);
}
int p2_csql_input(const struct input_event *e)
{
    if (!sql.id || ui_popup_id()!=sql.id || e->type==INPUT_TOUCH) return 0;
    if (!possible()) { ui_popup_close(); return 1; }
    if (e->type==INPUT_DIAL) {
        if(e->id==DIAL_AF) return 0;
        if(e->id==DIAL_MAIN || e->id==DIAL_MULTI) {
            int *x=&sql.step[e->id==DIAL_MAIN];
            *x+=e->value;
            if (*x/4) adjust(*x/4);
            *x%=4;
        }
    } else if (e->type==INPUT_KEY && e->value &&
              (e->id==KEY_EXIT || e->id==KEY_FUNCTION || e->id==KEY_MULTI_PUSH))
        ui_popup_close();
    return 1;
}
