/* AUTO TUNE / RX>CS in DV. Save only a checked station UR through
 * the ordinary MENU > CS path. Never import the sender's repeater
 * commands, change MY, key the radio or enable automatic replies. */
#include <string.h>
#include "call_log.h"
#include "cs_ui.h"
#include "dv_cs.h"
#include "p2_rxcs.h"
#include "p2.h"
#include "radio.h"
#include "cp_tune.h"
#include "tx_guard.h"
#include "hotspot.h"
#include "menu_ui.h"
#include "keys.h"
#include "dials.h"
#include "popup.h"

#define MAX_CALLS 4
static struct {
    int id, count, sel, steps[2], saved;
    char target[MAX_CALLS][DV_CS_LEN+1],before[DV_CS_LEN+1],current[DV_CS_LEN+1];
    lv_obj_t *row[MAX_CALLS];
} panel;

static void rx_closed(void) { panel.id=0; }
static int available(void)
{
    return radio.rx && radio.mode==RADIO_DV && !radio_tx.on && !radio_ptt_held() &&
           tx_guard_cp_vfo() && !hotspot_tuned() && !cp_tune_keying() && !cp_tune_stay();
}
const char *cs_rx_selected(void)
{
    if (!panel.saved) return "";
    char now[DV_CS_LEN+1];
    cs_saved(DV_CS_UR,now);
    if (strcmp(now,panel.current)) { panel.saved=0; return ""; }
    return panel.current;
}
static void apply_ur(int i)
{
    if (!available() || (i>=0 && i>=panel.count)) return;
    if (i<0 && !*cs_rx_selected()) return;
    const char *to=i<0?panel.before:panel.target[i];
    if (i>=0 && dv_cs_ur_kind(to)!=DV_UR_CALL) return;
    if (!panel.saved) cs_saved(DV_CS_UR,panel.before);
    if (cp_tune_stay() || cp_tune_keying() || radio_tx.on) return;
    cs_save(DV_CS_UR,to);
    char got[DV_CS_LEN+1],t[56];
    cs_saved(DV_CS_UR,got);
    if (strcmp(got,to)) { menu_ui_note(P2("呼号未保存","Call sign not saved"));return; }
    panel.saved=i>=0;
    lv_strlcpy(panel.current,got,sizeof panel.current);
    if (panel.id && ui_popup_id()==panel.id) ui_popup_close();
    if (i<0) menu_ui_note(P2("已恢复原 UR","Previous UR restored"));
    else {
        lv_snprintf(t,sizeof t,P2("UR  %s  ·  短按 RX>CS 恢复","UR  %s  ·  RX>CS restores"),got);
        menu_ui_note(t);
    }
}
static void rx_pick(lv_event_t *e)
{
    apply_ur(P2_ID(e));
}
static void paint(void)
{
    for(int i=0;i<panel.count;i++) {
        p2_fill(panel.row[i],i==panel.sel?F_DEEP:F_BTN,7);
        lv_obj_set_style_border_width(panel.row[i],i==panel.sel?1:0,0);
        lv_obj_set_style_border_color(panel.row[i],ui_c(F_ACC),0);
    }
}
void cs_rx_key(int last)
{
    if (!available()) { menu_ui_note(P2("请先返回 DV 接收","Return to DV reception"));return; }
    if (*cs_rx_selected() && !last) { apply_ur(-1); return; }
    struct call_entry c;
    int n=0;
    for(int i=0;n<MAX_CALLS && call_log_get(i,&c);i++) {
        char src[CALL_TEXT_MAX+1],ur[DV_CS_LEN+1];
        if (c.mode!=CALL_DSTAR || (last && c.hz!=radio.hz)) continue;
        memcpy(src,c.text[CALL_T_SRC],CALL_TEXT_MAX);
        src[CALL_TEXT_MAX]=0;
        if (dv_cs_take(DV_CS_UR,src,ur) || dv_cs_ur_kind(ur)!=DV_UR_CALL) continue;
        int j=0;
        while (j<n && strcmp(panel.target[j],ur)) ++j;
        if (j==n) lv_strlcpy(panel.target[n++],ur,DV_CS_LEN+1);
    }
    panel.count=n;
    if (!n) { menu_ui_note("RX>CS    --------");return; }
    if (last) { apply_ur(0); return; }
    lv_obj_t *p=ui_popup_open(28,15,424,242,"",rx_closed);
    if (!p) return;
    lv_obj_set_style_bg_grad_dir(p,LV_GRAD_DIR_NONE,0);
    p2_fill(p,F_TOP,9);p2_edge(p,F_EDGE);
    panel.id=ui_popup_id(); panel.sel=0; panel.steps[0]=panel.steps[1]=0;
    p2_label(p,P2("RX>CS   /   接收记录","RX>CS   /   Received calls"),18,F_TXT,-62,-99);
    for(int i=0;i<n;i++)
        panel.row[i]=p2_button(p,13+i%2*200,46+i/2*54,195,49,F_BTN,
                               panel.target[i],18,F_TXT,rx_pick,i);
    p2_label(p,P2("转动选台 · 按 MULTI 保存 UR","Turn to select · Push MULTI to save UR"),16,F_SUB,-5,57);
    p2_label(p,P2("不改变中继路径","Repeater route unchanged"),14,F_SUB,-61,95);
    ui_popup_place_return(313,197,95,38);
    paint();
}
int cs_rx_input(const struct input_event *e)
{
    if(!panel.id || panel.id!=ui_popup_id() || e->type==INPUT_TOUCH) return 0;
    if(!available()) { ui_popup_close(); return 1; }
    if(e->type==INPUT_DIAL) {
        if (e->id==DIAL_AF) return 0;
        if (e->id==DIAL_MAIN || e->id==DIAL_MULTI) {
            int *x=&panel.steps[e->id==DIAL_MAIN];
            *x+=e->value;
            panel.sel=(panel.sel+*x/4)%panel.count;
            if(panel.sel<0)panel.sel+=panel.count;
            *x%=4;
            paint();
        }
    } else if (e->type==INPUT_KEY && e->value) {
        if (e->id==KEY_EXIT || e->id==KEY_AUTO_TUNE) ui_popup_close();
        else if(e->id==KEY_MULTI_PUSH)apply_ur(panel.sel);
    }
    return 1;
}
