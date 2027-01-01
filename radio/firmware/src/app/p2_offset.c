/* DUP / OFFSET. The live VFO is untouched until ENT. Frequencies are
 * integers all the way to duplex_plan, including the 4th decimal. */
#include <string.h>
#include "p2.h"
#include "p2_offset.h"
#include "p2_band.h"
#include "popup.h"
#include "press.h"
#include "duplex.h"
#include "txfreq.h"
#include "tx_guard.h"
#include "cp_tune.h"
#include "menu_ui.h"
#include "radio.h"
#include "hotspot.h"
#include "keys.h"
#include "dials.h"

enum { DOT=10, CE, DIR, ENT, DEF, STEP };
static const uint32_t increments[]={100,1000,10000,100000,1000000};
static const char *const labels[]={"100 Hz","1 kHz","10 kHz","100 kHz","1 MHz"};
#define INCREMENTS ((int)(sizeof increments/sizeof increments[0]))
static struct {
    lv_obj_t *in,*tx,*hint,*sign,*dir,*step,*mark;
    void (*refresh)(void);
    uint32_t hz,off,preview;
    unsigned stamp;
    int mode,band,dirn,used,decimal,selected,counts[2],expired;
    char typed[9];                     /* 10.0000 MHz and a NUL */
    volatile int id;
} pad;

int p2_offset_active(void) { return pad.id!=0; }
int p2_offset_direction(void) { return pad.id?pad.dirn:0; }
uint32_t p2_offset_preview(void) { return pad.id?pad.preview:0; }
uint32_t p2_offset_draft(void) { return pad.id?pad.off:0; }
uint32_t p2_offset_step(void) { return pad.id?increments[pad.selected]:0; }
static void clear_counts(void)
{
    pad.counts[0]=pad.counts[1]=0;
}
static void offset_closed(void)
{
    void (*fn)(void)=pad.refresh;
    pad.id=0;
    pad.refresh=0;
    if (fn) fn();
}

static int stale(void)
{
    return !radio.rx || pad.hz!=radio.hz || pad.mode!=radio.mode || txfreq_split() ||
           (radio_want_hz && radio_want_hz!=pad.hz) ||
           (radio_want_mode>=0 && radio_want_mode!=pad.mode) ||
           !tx_guard_cp_vfo() || p2_is_mem() || hotspot_tuned() || cp_tune_keying() ||
           pad.stamp!=cp_tune_now() || cp_tune_stay();
}

static void expire(void)
{
    if (pad.expired) return;
    pad.expired=1;
    pad.preview=0;
    clear_counts();
    lv_label_set_text(pad.tx,"TX  ---");
    lv_obj_set_style_text_color(pad.tx,ui_c(F_SUB),0);
    lv_obj_add_flag(pad.mark,LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(pad.hint,P2("状态有变，请返回重试","Radio changed. Reopen."));
    lv_obj_set_style_text_color(pad.hint,ui_c(F_RED),0);
}
void p2_offset_poll(void)
{
    /* A CAT retune invalidates the displayed TX prediction immediately.
     * Returning to the same frequency must not resurrect the draft. */
    if (pad.id && !pad.expired && ui_popup_id()==pad.id && stale()) expire();
}
static int valid(void)
{
    return pad.off && pad.off<=duplex_offset_max(pad.band) && pad.off%DUP_OFFSET_STEP==0;
}
static void refresh(void)
{
    char s[96];
    const char *sign=pad.dirn==DUP_SIMPLEX?"OFF":duplex_name(pad.dirn);
    lv_label_set_text(pad.sign,sign);
    lv_label_set_text(pad.dir,sign);
    if (pad.used)
        lv_snprintf(s,sizeof s,"%s",pad.typed);
    else lv_snprintf(s,sizeof s,"%u.%04u",pad.off/1000000u,(pad.off/100u)%10000u);
    lv_label_set_text(pad.in,s);
    /* Underline the number position controlled by BOTH encoders. Keep
     * the typed string intact until a complete detent has arrived. */
    if (!pad.used) {
        int len=(int)strlen(s);
        int digit=len-1-pad.selected-(pad.selected==4);
        int left=lv_text_get_width(s,digit,&p2_f22,0);
        int width=lv_text_get_width(s,len,&p2_f22,0);
        int cell=lv_text_get_width(s+digit,1,&p2_f22,0);
        lv_obj_set_x(pad.mark,129-width/2+left);
        lv_obj_set_width(pad.mark,cell);
        lv_obj_remove_flag(pad.mark,LV_OBJ_FLAG_HIDDEN);
    } else lv_obj_add_flag(pad.mark,LV_OBJ_FLAG_HIDDEN);
    lv_snprintf(s,sizeof s,"MULTI  %s",labels[pad.selected]);
    lv_label_set_text(pad.step,s);
    uint32_t sent=0,base=pad.hz;
    int ok=valid();
    if (ok && pad.dirn==DUP_MINUS) base-=pad.off;
    if (ok && pad.dirn==DUP_PLUS) base+=pad.off;
    int rit=radio_want_rit==RADIO_RIT_NONE?radio.rit:radio_want_rit;
    if (ok && txfreq_plan(TXG_SRC_MIC,pad.mode,pad.hz,base,rit,&sent)!=TXF_OK) ok=0;
    pad.preview=ok?sent:0;
    if (ok) lv_snprintf(s,sizeof s,"TX  %u.%03u.%03u",sent/1000000u,(sent/1000u)%1000u,sent%1000u);
    else lv_snprintf(s,sizeof s,"TX  ---");
    int band=ok && tx_guard_freq(sent,pad.mode,0)==TXG_OK;
    lv_label_set_text(pad.tx,s);
    lv_obj_set_style_text_color(pad.tx,ui_c(band?F_MINT:ok?F_RED:F_SUB),0);
    uint32_t max=duplex_offset_max(pad.band);
    if (!ok) lv_snprintf(s,sizeof s,P2("范围 0.0001 - %u.%04u MHz","Range 0.0001 - %u.%04u MHz"),
                         max/1000000u,max/100u%10000u);
    else if (!band) lv_snprintf(s,sizeof s,"%s",P2("预计发射频率超出本机频段","TX outside radio band plan"));
    else lv_snprintf(s,sizeof s,"%s",pad.dirn==DUP_SIMPLEX?P2("同频 · 点 DUP 选方向","Tap DUP for shift"):
                     txfreq_dtx()?P2("已计入发射微调","TX includes dTX"):P2("转动调节 · ENT 保存","Dial · ENT to save"));
    lv_label_set_text(pad.hint,s);
    lv_obj_set_style_text_color(pad.hint,ui_c(!band?F_WARM:F_SUB),0);
}
static void set(uint32_t hz)
{
    pad.used=pad.decimal=0;
    pad.typed[0]=0;
    pad.off=hz;
}
static void enter(int key)
{
    if (!pad.id || ui_popup_id()!=pad.id) return;
    p2_offset_poll();
    if (pad.expired) return;
    if (key==ENT) {
        if (!valid()) { refresh(); return; }
        if (stale() || cp_tune_offset(pad.stamp,pad.hz,pad.mode,pad.dirn,pad.off)) {
            expire();
            return;
        }
        ui_popup_close();
        return;
    }
    clear_counts();
    if (key==STEP) pad.selected=(pad.selected+1)%INCREMENTS;
    else if (key==DIR) pad.dirn=(pad.dirn+1)%DUP_N;
    else if (key==DEF) set(duplex_offset_default(pad.band));
    else if (key==CE) set(0);
    else {
        if (key==DOT) {
            if (pad.decimal) return;
            if (!pad.used) pad.typed[pad.used++]='0';
            pad.typed[pad.used++]='.';
            pad.decimal=pad.used;
        } else {
            if (pad.decimal?pad.used-pad.decimal>=4:pad.used>=2) return;
            pad.typed[pad.used++]=(char)('0'+key);
        }
        pad.typed[pad.used]=0;
        uint32_t v=0;
        for (int i=0;i<pad.used;i++) if (pad.typed[i]!='.') v=10u*v+(pad.typed[i]-'0');
        int n=pad.decimal?pad.used-pad.decimal:0;
        for (;n<4;n++) v*=10;
        pad.off=v*100u;
    }
    refresh();
}
static void click(lv_event_t *e) { enter(P2_ID(e)); }
/* Tapping a decimal place selects it without scrolling through other
 * step sizes. Input that has just been typed is never saved by a tap. */
static void pick_digit(lv_event_t *e)
{
    if (!pad.id || ui_popup_id()!=pad.id || !lv_indev_active()) return;
    p2_offset_poll();
    if (pad.expired || (pad.used && !valid())) return;
    lv_point_t p;
    lv_area_t a;
    lv_indev_get_point(lv_indev_active(),&p);
    lv_obj_get_coords(lv_event_get_current_target(e),&a);
    /* Match actual glyph centres, including the 2-digit upper limit
     * 10.0000. Both integer digits select the same 1 MHz detent. */
    char s[16];
    lv_snprintf(s,sizeof s,"%u.%04u",pad.off/1000000u,(pad.off/100u)%10000u);
    int len=(int)strlen(s);
    int start=a.x1+46-lv_text_get_width(s,len,&p2_f22,0)/2;
    int index=0,dist=1000;
    for (int i=0;i<INCREMENTS;++i) {
        int pos=len-1-i-(i==4);
        int x=start+lv_text_get_width(s,pos,&p2_f22,0)+lv_text_get_width(s+pos,1,&p2_f22,0)/2;
        int d=x>p.x?x-p.x:p.x-x;
        if (d<dist) { index=i; dist=d; }
    }
    pad.selected=index;
    set(pad.off);
    clear_counts();
    refresh();
}

int p2_offset_input(const struct input_event *e)
{
    if (!pad.id || ui_popup_id()!=pad.id) return 0;
    if (e->type==INPUT_KEY && e->value) {
        if (e->id==KEY_EXIT || e->id==KEY_FUNCTION) ui_popup_close();
        /* ENT alone commits. A press on MULTI cycles the step even when
         * a quick-control assignment exists on the radio screen. */
        else if (e->id==KEY_MULTI_PUSH) enter(STEP);
    } else if (e->type==INPUT_DIAL && (e->id==DIAL_MAIN || e->id==DIAL_MULTI)) {
        p2_offset_poll();
        if (pad.expired) return 1;
        int *counts=&pad.counts[e->id==DIAL_MULTI];
        int delta=e->value;   /* signed 16-bit quadrature count */
        *counts+=delta;
        int n=*counts/4;
        *counts%=4;
        if (n) {
            int64_t v=pad.off+(int64_t)n*increments[pad.selected];
            set(v<DUP_OFFSET_STEP ? DUP_OFFSET_STEP : v>duplex_offset_max(pad.band) ?
                duplex_offset_max(pad.band) : (uint32_t)v);
            refresh();
        }
    }
    return e->type==INPUT_KEY || (e->type==INPUT_DIAL && e->id!=DIAL_AF);
}

void p2_offset_open(void (*refresh_parent)(void))
{
    if (pad.id) return;
    pad.mode=radio.mode;
    pad.hz=radio.hz;
    pad.band=duplex_band(pad.hz);
    pad.stamp=cp_tune_now();
    if (!duplex_mode_ok(pad.mode) || pad.band<0) {
        menu_ui_note(P2("请先选择中继频段的 FM 或数字语音","Select FM or DV on a repeater band"));
        return;
    }
    if (stale()) {
        menu_ui_note(txfreq_split()?P2("请先关闭 SPLIT","Turn SPLIT off first"):
                     P2("请在 VFO 接收状态下设置","Use a receiving VFO"));
        return;
    }
    pad.dirn=duplex_dir_at(pad.mode,pad.hz,0);
    pad.selected=pad.expired=0;
    clear_counts();
    set(duplex_offset(pad.band));
    pad.refresh=refresh_parent;
    lv_obj_t *card=ui_popup_push(3,3,474,266,"OFFSET",offset_closed);
    lv_obj_set_style_bg_grad_dir(card,LV_GRAD_DIR_NONE,0);
    p2_fill(card,F_BG,10);
    pad.id=ui_popup_id();
    p2_label(card,P2("频差","MHz"),16,F_TXT,-124,-116);
    lv_obj_t *step=p2_button(card,139,3,129,28,F_DEEP,0,0,0,click,STEP);
    pad.step=p2_label(step,"",14,F_ACC,0,0);
    pad.hint=p2_label(card,"",14,F_SUB,0,0);
    lv_obj_align(pad.hint,LV_ALIGN_TOP_RIGHT,-14,8);
    lv_obj_t *r=p2_box(card,8,33,458,41,F_TOP,6);
    pad.sign=p2_label(r,"",16,F_WARM,-190,0);
    lv_obj_t *digits=ui_box(r,83,0,92,41);
    lv_obj_add_flag(digits,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(digits,pick_digit,LV_EVENT_CLICKED,0);
    pad.in=p2_label(digits,"",22,F_ACC,0,0);
    pad.mark=p2_box(r,0,34,11,2,F_ACC,1);
    p2_label(r,"MHz",16,F_SUB,-28,0);
    pad.tx=p2_label(r,"",18,F_MINT,120,0);
    const int key[]={1,2,3,DIR, 4,5,6,DEF, 7,8,9,ENT, DOT,0,CE};
    const char *name[]={"0","1","2","3","4","5","6","7","8","9",".","CE","DUP","ENT","DEF"};
    for (int i=0;i<15;i++) {
        int k=key[i], col=i%4;
        lv_obj_t *b=p2_button(card,8+col*119,79+i/4*46,col==3?101:114,42,
                              k==ENT?F_ACC:k==DIR?F_DEEP:F_BTN,
                              k==DIR?0:name[k],k==ENT||k==CE||k==DEF?18:22,
                              k==ENT?F_INK:k==CE?F_WARM:F_TXT,click,k);
        if (k==DIR) {
            p2_label(b,"DUP",14,F_ACC,0,-10);
            pad.dir=p2_label(b,"",14,F_TXT,0,9);
        }
    }
    ui_popup_place_return(365,217,101,42);
    refresh();
}
