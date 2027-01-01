/* FIL1..3 and Twin PBT. The layout and the command word sent by
 * filter_words() use the same receive filter, limits and quantisation. */
#include "p2_filter.h"
#include "p2.h"
#include "p2_band.h"
#include "popup.h"
#include "press.h"
#include "FreeRTOS.h"
#include "task.h"
#include "filpreset.h"
#include "passband.h"
#include "settings.h"
#include "cp_tune.h"
#include "tx_guard.h"
#include "dsp.h"
#include "ssb_rx.h"
#include "menu_ui.h"
#include "keys.h"
#include "dials.h"
#include "radio_ui.h"

#define IF_VERSION 0x2246u
static struct {
    lv_obj_t *card,*bw,*sft,*fil,*nominal,*plot,*range,*shape[2],*bars[2],*labels[2],*value[2];
    lv_obj_t *button[2],*bw_text,*bpf,*extra,*shape_word[2],*def_text;
    volatile int id;
    int mode,bw_on,counts,slot,soft;
    struct panel_edges e;
} panel;
static struct {
    int selected,counts,down,mode,slot;
    TickType_t at;
} pbt;
/* A transient, non-modal readout on the main screen. Keep it separate
 * from the general toast and from the FILTER editor: no focus change,
 * no queued popup, no lost detent, and no need to press EXIT. */
static struct {
    lv_obj_t *box,*plot,*head,*width,*shift,*value[2];
    struct panel_edges e;
    TickType_t at;
    int soft;
} peek;
static void pbt_hide(void);
static void pbt_hint(void);
static void panel_refresh(void);
static int physical(void)
{
    return radio_want_filter>=0?radio_want_filter:radio.filter;
}
static int bank_for_save(int mode)
{
    if (mode==RADIO_DV) return 7;
    int b=panel_if_mode(mode);
    return b>=0 && b<=RADIO_FM ? b : -1;
}
static int selected_slot(int m,int f) { return radio_filter_slot(m,f); }
static int stock_width(int m,int f)
{
    int lo,hi;
    int data=panel_data_nominal(m,selected_slot(m,f));
    if (data) return data;
    return passband_edges(panel_if_stock(m,f),&lo,&hi)?hi-lo:0;
}
static int is_ssb(int m) { return m==RADIO_LSB || m==RADIO_USB; }
static int shape_mask(int m)
{
    return is_ssb(m)?PASSBAND_SOFT_SSB:
           (m==RADIO_CW || m==RADIO_CWR)?PASSBAND_SOFT_CW:0;
}
int p2_filter_active(void) { return panel.id!=0; }
int p2_filter_bandwidth(void) { return panel.id && panel.bw_on; }
int p2_pbt_selected(void) { return pbt.selected; }

void p2_filter_load(const struct settings *s)
{
    int valid=s->if_version==IF_VERSION;
    for (int m=0;m<FILP_MODES;m++) {
        for (int i=0;i<3;i++) {
            int v=s->fil_preset[m][i];
            radio_fil_preset[m][i]=panel_if_decode(m,v)?v:0;
        }
        int a=s->pbt[m]*PASSBAND_SHIFT_STEP,b=valid?s->pbt2[m]*PASSBAND_SHIFT_STEP:a;
        if (!passband_shift_ok(a) || a%panel_if_step(m) || (m==RADIO_AM && !valid)) a=0;
        if (!passband_shift_ok(b) || b%panel_if_step(m) || (m==RADIO_AM && !valid)) b=a;
        radio_pbt[m]=a;
        panel_pbt2[m]=b;
    }
    if (!valid) return;
    for (int m=0;m<RADIO_MODES;m++) {
        int b=bank_for_save(m);
        if (b<0) continue;
        int f=s->if_select[b]-1;
        if (f>=0 && radio_filter_ok(m,f)) radio_mode_keep(m,f,-1);
    }
}
static int code_at(int m,int f)
{
    int sl=selected_slot(m,f),b=panel_if_mode(m);
    int ordinary=sl>=0 && sl<3 && b>=0 && b<FILP_MODES ? radio_fil_preset[b][sl] : 0;
    return panel_data_code(m,sl,ordinary);
}
int p2_filter_width(int m,int f)
{
    if (m==RADIO_WFM) return 200000;
    if (m==RADIO_FDV) return 2400;
    int hz=panel_if_decode(m,code_at(m,f));
    return hz?hz:stock_width(m,f);
}
static uint32_t base_word(int mode,int f)
{
    return panel_if_clip(mode,panel_if_base(mode,f,code_at(mode,f)),radio_ssb_hpf,radio_ssb_lpf);
}
int p2_filter_edges(int mode,int f,struct panel_edges *edges)
{
    int b=panel_if_mode(mode);
    if (mode<0 || mode>=RADIO_MODES || !panel_if_stock(mode,f)) return 0;
    return panel_if_twin(mode,base_word(mode,f),radio_pbt[b],panel_pbt2[b],edges)!=0;
}

struct save_if { int mode,f; };
static int keep_if(struct settings *s,void *arg)
{
    const struct save_if *v=arg;
    int b=bank_for_save(v->mode);
    if (b<0) return 0;
    if (s->if_version!=IF_VERSION) {
        for (int m=0;m<FILP_MODES;m++) s->pbt2[m]=(int8_t)(panel_pbt2[m]/50);
        for (int j=0;j<8;j++) s->if_select[j]=0;
        s->if_version=IF_VERSION;
    }
    if (tx_guard_cp_vfo() && !p2_is_mem()) {
        s->if_select[b]=(uint8_t)(v->f+1);
        /* Voice Modes also restores the original analogue slots. Make
         * a quick power-off before its next poll durable as well. */
        if (b<=RADIO_FM && b==v->mode) s->vs_filter[b]=(uint8_t)(v->f+1);
    }
    if (b<FILP_MODES) {
        int slot=selected_slot(v->mode,v->f);
        if (slot>=0 && slot<3) s->fil_preset[b][slot]=radio_fil_preset[b][slot];
        s->pbt[b]=(int8_t)(radio_pbt[b]/50);
        s->pbt2[b]=(int8_t)(panel_pbt2[b]/50);
    }
    return 1;
}
static void save_filter(int mode,int f)
{
    struct save_if s={mode,f};
    settings_update(keep_if,&s);
}
static int ready(void)
{
    return radio.rx && !cp_tune_keying() && (!radio_want_hz || radio_want_hz==radio.hz) &&
           (radio_want_mode<0 || radio_want_mode==radio.mode) && !cp_tune_stay() &&
           (!panel.id || radio.mode==panel.mode);
}
static void zero_pbt(int mode)
{
    int b=panel_if_mode(mode);
    radio_pbt[b]=panel_pbt2[b]=0;
    pbt.counts=0;
    pbt.down=0;
}
static void choose(int f)
{
    int mode=radio.mode;
    if (!ready() || !radio_filter_ok(mode,f) || !radio_func_ok(RADIO_FUNC_FILTER,mode)) return;
    taskENTER_CRITICAL();
    if (physical()!=f) zero_pbt(mode);
    radio_want_filter=f;
    radio_cp_hand=1;
    taskEXIT_CRITICAL();
    panel.counts=0;
    save_filter(mode,f);
    panel_refresh();
}
int p2_filter_data(void)
{
    int m=radio.mode,f=physical();
    if (!dsp_from_sd || !ready() || radio_tx.on || radio_ptt_held() ||
        panel_data_bank(m)<0 || !tx_guard_cp_vfo() || p2_is_mem() ||
        ssb_rx_active(m,dsp_from_sd)) return -1;
    if (selected_slot(m,f)<0) f=radio_filter_count(m)-3;
    if (!radio_filter_ok(m,f)) return -1;
    taskENTER_CRITICAL();
    int on=panel_data_toggle(m);
    zero_pbt(m);
    radio_want_filter=f;
    radio_cp_hand=1;
    taskEXIT_CRITICAL();
    pbt_hide();
    save_filter(m,f);
    return on;
}
void p2_filter_cycle(void)
{
    int m=radio.mode,n=radio_filter_count(m);
    if (n<3 || !ready()) return;
    int sl=selected_slot(m,physical());
    choose(n-3+(sl<0?0:(sl+1)%3));
}
static int variable(void)
{
    return dsp_from_sd && panel_if_count(radio.mode) && selected_slot(radio.mode,physical())>=0;
}
static void change_width(int detents,int reset)
{
    int f=physical(),m=radio.mode,b=panel_if_mode(m),slot=selected_slot(m,f);
    if (!ready() || !variable()) return;
    int hz=reset?stock_width(m,f):panel_if_turn(m,p2_filter_width(m,f),detents);
    int code=hz==stock_width(m,f)?0:panel_if_code(m,hz);
    if (code<0 || (!reset && hz==p2_filter_width(m,f))) return;
    taskENTER_CRITICAL();
    if (panel_data_on(m)) panel_data_change(m,slot,code);
    else radio_fil_preset[b][slot]=(uint8_t)code;
    zero_pbt(m);
    radio_want_filter=f;
    radio_cp_hand=1;
    taskEXIT_CRITICAL();
    save_filter(m,f);
    panel_refresh();
}
static int shape_store(struct settings *s,void *arg)
{
    int mask=shape_mask(radio.mode);
    if (!mask) return 0;
    if (*(int *)arg) s->rx_soft|=mask;
    else s->rx_soft&=(uint8_t)~mask;
    radio_rx_soft=s->rx_soft;
    return 1;
}
static void shape_set(int soft)
{
    if (!ready() || !dsp_from_sd || !shape_mask(radio.mode)) return;
    settings_update(shape_store,&soft);
    radio_want_passband=1;
    panel_refresh();
}

static int pbt_allowed(void)
{
    return ready() && !radio_tx.on && dsp_from_sd && radio_pbt_ok(radio.mode) &&
           physical()>=0 && (!ui_popup_is_open() || (panel.id && ui_popup_id()==panel.id));
}
/* Keep a partial quadrature click only while both the mode and filter
 * are unchanged. Never apply the second half of a click in another bank. */
static void pbt_context(void)
{
    if (pbt.mode!=radio.mode || pbt.slot!=physical()) {
        pbt.down=pbt.counts=0;
        pbt.mode=radio.mode;
        pbt.slot=physical();
        pbt_hide();
    }
}
static int pbt_long(void)
{
    if (!pbt.down || xTaskGetTickCount()-pbt.at<pdMS_TO_TICKS(1000)) return 0;
    pbt.down=0;
    if (pbt_allowed()) {
        zero_pbt(radio.mode);
        radio_want_passband=1;
        save_filter(radio.mode,physical());
        pbt_hint();
    }
    return 1;
}
void p2_pbt_push(int down)
{
    pbt_context();
    if (!pbt_allowed()) { pbt.down=pbt.counts=0; return; }
    if (down) {
        if (!pbt.down) {
            pbt.down=1;
            pbt.at=xTaskGetTickCount();
        }
    } else if (pbt.down && !pbt_long()) {
        /* Also check elapsed time on release. A blocked GUI cannot
         * turn a long press into an extra PBT1/2 switch. */
        pbt.selected^=1;
        pbt.counts=pbt.down=0;
        pbt_hint();
    }
}
void p2_pbt_turn(int counts)
{
    int m=radio.mode,f=physical(),bank=panel_if_mode(m);
    pbt_context();
    if (!pbt_allowed()) { pbt.counts=0; return; }
    pbt_long();
    pbt.counts+=counts>1024?1024:counts< -1024?-1024:counts;
    int n=pbt.counts/2;                /* TWIN PBT: two counts per click */
    pbt.counts%=2;
    if (!n) return;
    struct panel_edges e;
    uint32_t w=base_word(m,f);
    panel_if_twin(m,w,radio_pbt[bank],panel_pbt2[bank],&e);
    int a=e.a,b=e.b,step=panel_if_step(m);
    int gap=e.width+(a>b?a-b:b-a)-step;
    if (pbt.selected) {
        b+=n*step;
        b=b<a-gap?a-gap:b>a+gap?a+gap:b;
    } else {
        a+=n*step;
        a=a<b-gap?b-gap:a>b+gap?b+gap:a;
    }
    panel_if_twin(m,w,a,b,&e);
    taskENTER_CRITICAL();
    radio_pbt[bank]=e.a;
    panel_pbt2[bank]=e.b;
    radio_want_passband=1;
    taskEXIT_CRITICAL();
    save_filter(m,f);
    pbt_hint();
}

void p2_filter_tick(void)
{
    pbt_context();
    if (!pbt_allowed()) pbt.down=pbt.counts=0;
    else pbt_long();
    if (peek.box && (!radio_ui_shown() || !pbt_allowed() || panel.id ||
                     xTaskGetTickCount()-peek.at>=pdMS_TO_TICKS(1600)))
        pbt_hide();
    if (panel.id && ui_popup_id()==panel.id) {
        if (!radio.rx || radio.mode!=panel.mode || radio_tx.on) ui_popup_close();
        else if (panel.slot!=physical() || panel.soft!=radio_shape_of(radio.mode)) panel_refresh();
    }
}

/* FILTER sits below the VFO. The two outlines show the selected width
 * moved independently. The shaded overlap is the actual passband. */
static void line(lv_layer_t *layer,int x,int y,int u,int v,int width,uint32_t color)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.p1.x=x; d.p1.y=y; d.p2.x=u; d.p2.y=v;
    d.width=width; d.color=ui_c(color);
    lv_draw_line(layer,&d);
}
static void outline(lv_layer_t *layer,int left,int right,int y,uint32_t color,int soft)
{
    int slope=soft==PASSBAND_SOFT?14:7;
    line(layer,left-slope,y+32,left,y,2,color);
    line(layer,left,y,right,y,2,color);
    line(layer,right,y,right+slope,y+32,2,color);
}
static void graph(lv_event_t *ev)
{
    lv_area_t r;
    lv_obj_get_coords(lv_event_get_target(ev),&r);
    lv_layer_t *layer=lv_event_get_layer(ev);
    int preview=lv_event_get_target(ev)==peek.plot;
    int soft=preview?peek.soft:panel.soft;
    struct panel_edges *e=preview?&peek.e:&panel.e;
    int nominal=e->width+(e->a>e->b?e->a-e->b:e->b-e->a);
    if (nominal<=0) return;
    int a=e->a<0?-e->a:e->a, b=e->b<0?-e->b:e->b;
    int span=nominal+2*(a>b?a:b);
    int centre=r.x1+116,y=r.y1+7;
    int half=nominal*93/span;
    if (half<2) half=2;
    int one=centre+e->a*186/span, two=centre+e->b*186/span;
    int left=(one>two?one:two)-half,right=(one<two?one:two)+half;
    line(layer,r.x1+6,y+33,r.x2-6,y+33,1,F_EDGE);
    for (int i=-4;i<=4;i++) line(layer,centre+i*23,y+33,centre+i*23,y+37,1,F_SUB);
    lv_draw_rect_dsc_t ink;
    lv_draw_rect_dsc_init(&ink);
    ink.bg_color=ui_c(!preview && panel.bw_on?F_MINT:F_WARM); ink.bg_opa=LV_OPA_50;
    lv_area_t bar={left,y+2,right,y+32};
    lv_draw_rect(layer,&ink,&bar);
    if (one==two) outline(layer,one-half,one+half,y,F_ACC,soft);
    else {
        outline(layer,one-half,one+half,y,F_ACC,soft);
        outline(layer,two-half,two+half,y+2,F_RED,soft);
    }
    for (int i=0;i<32;i+=6) line(layer,centre,y+i,centre,y+i+2,1,F_TXT);
}
static void format_bw(char *s,unsigned size,int width)
{
    if (width>=1000) lv_snprintf(s,size,"%d.%02dk",width/1000,(width/10)%100);
    else lv_snprintf(s,size,"%d Hz",width);
}
static void pbt_hide(void)
{
    if (!peek.box) return;
    lv_obj_delete(peek.box);
    peek.box=peek.plot=0;
}
int p2_pbt_visible(void) { return peek.box!=0; }
static void pbt_hint(void)
{
    if (panel.id) { pbt_hide(); panel_refresh(); return; }
    if (!radio_ui_shown() || !p2_filter_edges(radio.mode,physical(),&peek.e)) return;
    if (!peek.box) {
        peek.box=p2_box(lv_layer_top(),109,120,262,107,F_TOP,8);
        p2_edge(peek.box,F_EDGE);
        peek.head=p2_label(peek.box,"",16,F_ACC,-94,-37);
        peek.width=p2_label(peek.box,"",16,F_TXT,-14,-37);
        peek.shift=p2_label(peek.box,"",16,F_TXT,76,-37);
        peek.plot=p2_box(peek.box,14,29,233,47,F_BG,4);
        lv_obj_add_event_cb(peek.plot,graph,LV_EVENT_DRAW_MAIN,0);
        for (int i=0;i<2;++i)
            peek.value[i]=p2_label(peek.box,"",14,F_SUB,i?63:-63,36);
    }
    peek.at=xTaskGetTickCount();
    peek.soft=radio_shape_of(radio.mode);
    lv_label_set_text(peek.head,pbt.selected?"PBT2":"PBT1");
    lv_obj_set_style_text_color(peek.head,ui_c(pbt.selected?F_RED:F_ACC),0);
    char t[40],w[18];
    format_bw(w,sizeof w,peek.e.width);
    lv_snprintf(t,sizeof t,"BW %s",w);
    lv_label_set_text(peek.width,t);
    lv_snprintf(t,sizeof t,"SFT %s%d",peek.e.shift>0?"+":"",peek.e.shift);
    lv_label_set_text(peek.shift,t);
    for (int i=0;i<2;++i) {
        int n=i?peek.e.b:peek.e.a;
        lv_snprintf(t,sizeof t,"%d   %s%d Hz",i+1,n>0?"+":"",n);
        lv_label_set_text(peek.value[i],t);
        lv_obj_set_style_text_color(peek.value[i],ui_c(i==pbt.selected?(i?F_RED:F_ACC):F_SUB),0);
    }
    lv_obj_invalidate(peek.plot);
}
static void color_choice(lv_obj_t *obj,lv_obj_t *label,int selected,int enabled)
{
    p2_fill(obj,selected?F_ACC:enabled?F_BTN:F_TOP,6);
    lv_obj_set_style_text_color(label,ui_c(selected?F_INK:enabled?F_TXT:0x8798ab),0);
}
static void panel_refresh(void)
{
    if (!panel.id || panel.mode!=radio.mode) return;
    char t[52],w[24];
    int m=panel.mode,f=physical(),sl=selected_slot(m,f);
    int var=variable(),can=radio_pbt_ok(m) && dsp_from_sd;
    int nominal=p2_filter_width(m,f);
    if (!p2_filter_edges(m,f,&panel.e)) return;
    panel.slot=f;
    panel.soft=radio_shape_of(m);
    if (!var) panel.bw_on=0;
    struct panel_edges *e=&panel.e;
    format_bw(w,sizeof w,e->width);
    lv_snprintf(t,sizeof t,"BW %s",w);
    lv_label_set_text(panel.bw,t);
    lv_snprintf(t,sizeof t,"SFT %s%d",e->shift>0?"+":"",e->shift);
    lv_label_set_text(panel.sft,t);
    lv_label_set_text(panel.bpf,m!=RADIO_AM && nominal>0 && nominal<=500?"BPF":"");
    if (sl>=0) lv_snprintf(t,sizeof t,"FIL%d",sl+1);
    else lv_snprintf(t,sizeof t,"eSSB");
    lv_label_set_text(panel.fil,t);
    format_bw(t,sizeof t,nominal);
    lv_label_set_text(panel.nominal,t);
    lv_snprintf(t,sizeof t,"%d     %d     %d Hz",e->lo,(e->lo+e->hi)/2,e->hi);
    lv_label_set_text(panel.range,t);
    lv_obj_invalidate(panel.plot);
    for (int i=0;i<2;++i) {
        int n=i?e->b:e->a;
        int offset=n*42/1200;
        lv_obj_set_x(panel.bars[i],49+offset);
        lv_obj_set_style_bg_color(panel.bars[i],ui_c(!can?F_EDGE:i?F_RED:F_ACC),0);
        lv_obj_set_style_text_color(panel.labels[i],ui_c(can && pbt.selected==i?F_WARM:F_SUB),0);
        lv_snprintf(t,sizeof t,"%s%d",n>0?"+":"",n);
        lv_label_set_text(panel.value[i],can?t:"-");
        int shapes=shape_mask(m)!=0 && dsp_from_sd;
        color_choice(panel.shape[i],panel.shape_word[i],shapes && panel.soft==i,shapes);
    }
    lv_label_set_text(panel.bw_text,var?"BW":P2("固定","FIX"));
    color_choice(panel.button[0],panel.bw_text,panel.bw_on,var);
    color_choice(panel.button[1],panel.def_text,0,var);
    lv_label_set_text(panel.extra,panel.bw_on?P2("主旋钮","MAIN"):is_ssb(m) && dsp_from_sd?"eSSB":P2("接收","RX"));
}
enum { IF_BW,IF_DEF,IF_FIL,IF_SHARP,IF_SOFT,IF_ESSB,IF_PBT1,IF_PBT2,IF_HOME };
static void leave(void)
{
    if (panel.bw_on) {
        panel.bw_on=panel.counts=0;
        panel_refresh();
    } else ui_popup_close();
}
static void press(lv_event_t *e)
{
    int which=ui_press(e);
    if (!which || !panel.id || ui_popup_id()!=panel.id) return;
    int id=P2_ID(e);
    if (id==IF_DEF) {
        if (which==UI_PRESS_HOLD) change_width(0,1);
        else if (variable()) menu_ui_note(P2("长按 DEF 恢复默认带宽","Hold DEF to restore the width"));
        return;
    }
    if (id==IF_HOME) { leave(); return; }
    if (id==IF_FIL) { p2_filter_cycle(); return; }
    if (id==IF_BW && variable()) {
        panel.bw_on^=1;
        panel.counts=0;
    }
    if (id==IF_SHARP || id==IF_SOFT) shape_set(id==IF_SOFT);
    if (id==IF_ESSB && is_ssb(panel.mode) && dsp_from_sd && !panel.bw_on)
        choose(physical()==1?0:physical()==0?2:1);
    if ((id==IF_PBT1 || id==IF_PBT2) && pbt_allowed()) {
        pbt.selected=id-IF_PBT1;
        pbt.counts=0;
    }
    panel_refresh();
}
static lv_obj_t *control(lv_obj_t *parent,int x,int y,int w,int h,int id)
{
    lv_obj_t *o=p2_box(parent,x,y,w,h,F_BTN,6);
    lv_obj_set_style_bg_color(o,ui_c(0x37536e),LV_STATE_PRESSED);
    ui_press_bind(o,press,id);
    return o;
}
static void panel_closed(void)
{
    panel.id=0;
    panel.card=0;
    panel.counts=panel.bw_on=0;
    pbt.down=pbt.counts=0;
}
void p2_filter_open(void)
{
    pbt_hide();
    int m=radio.mode;
    if (m==RADIO_WFM && radio.rx) {
        menu_ui_note(P2("WFM 固定带宽 200 kHz","WFM fixed at 200 kHz"));
        return;
    }
    if (panel.id || !ready() || !radio_func_ok(RADIO_FUNC_FILTER,m) || !panel_if_stock(m,physical())) return;
    lv_obj_t *card=ui_popup_open(3,108,474,161,"FILTER",panel_closed);
    panel.card=card;
    panel.mode=m; panel.bw_on=0; panel.counts=0;
    lv_obj_set_style_bg_grad_dir(card,LV_GRAD_DIR_NONE,0);
    p2_fill(card,F_BG,10);
    lv_obj_t *dim=lv_obj_get_parent(card);
    lv_obj_set_style_bg_opa(dim,LV_OPA_TRANSP,0);
    /* The main FIL icon remains a live selector above the lower panel. */
    lv_obj_t *hot=ui_box(dim,89,24,80,30);
    ui_press_bind(hot,press,IF_FIL);
    lv_obj_align(p2_label(card,p2_mode_name(m),14,F_SUB,0,0),LV_ALIGN_TOP_LEFT,87,9);
    panel.bw=p2_label(card,"",16,F_TXT,-43,-63);
    panel.sft=p2_label(card,"",16,F_TXT,67,-63);
    panel.bpf=p2_label(card,"",14,F_WARM,137,-63);
    lv_obj_t *ex=control(card,394,5,72,25,IF_ESSB);
    panel.extra=p2_label(ex,"",14,F_ACC,0,0);
    panel.plot=p2_box(card,8,35,233,68,F_TOP,6);
    lv_obj_add_event_cb(panel.plot,graph,LV_EVENT_DRAW_MAIN,0);
    panel.range=p2_label(panel.plot,"",14,F_SUB,0,21);
    for (int i=0;i<2;i++) {
        lv_obj_t *bar=control(card,8,106+24*i,233,23,IF_PBT1+i);
        p2_fill(bar,F_TOP,4);
        panel.labels[i]=p2_label(bar,i?"PBT2":"PBT1",14,F_SUB,-88,0);
        lv_obj_t *track=p2_box(bar,54,7,125,9,F_EDGE,2);
        panel.bars[i]=p2_box(track,49,0,27,9,i?F_RED:F_ACC,2);
        p2_box(track,62,0,1,9,F_TXT,0);
        panel.value[i]=p2_label(bar,"",14,F_TXT,89,0);
    }
    panel.button[0]=control(card,247,35,63,56,IF_BW);
    panel.bw_text=p2_label(panel.button[0],"BW",18,F_TXT,0,0);
    panel.button[1]=control(card,247,96,63,57,IF_DEF);
    panel.def_text=p2_label(panel.button[1],"DEF",16,F_TXT,0,0);
    lv_obj_t *sel=control(card,315,35,74,118,IF_FIL);
    p2_fill(sel,F_DEEP,6);
    panel.fil=p2_label(sel,"",18,F_ACC,0,-28);
    panel.nominal=p2_label(sel,"",16,F_TXT,0,2);
    p2_icon(sel,&p2_ic_next,0,31,F_ACC);
    for (int i=0;i<2;i++) {
        panel.shape[i]=control(card,394,35+40*i,72,36,IF_SHARP+i);
        panel.shape_word[i]=p2_label(panel.shape[i],i?"SOFT":"SHARP",14,F_TXT,0,0);
    }
    /* Use the same two-level back operation as the hardware EXIT. */
    ui_popup_place_return(394,115,72,38);
    ui_return_icon(control(card,394,115,72,38,IF_HOME));
    panel.id=ui_popup_id();
    panel_refresh();
}

int p2_filter_input(const struct input_event *e)
{
    if (!panel.id || ui_popup_id()!=panel.id) return 0;
    if (e->type==INPUT_KEY) {
        if (e->id==KEY_PBT_PUSH) p2_pbt_push(e->value);
        else if (e->value && e->id==KEY_EXIT) leave();
        else if (e->value && (e->id==KEY_MENU || e->id==KEY_FUNCTION)) ui_popup_close();
        return 1;
    }
    if (e->type==INPUT_DIAL) {
        if (e->id==DIAL_PBT) { p2_pbt_turn(e->value); return 1; }
        if (e->id==DIAL_MAIN && panel.bw_on) {
            panel.counts+=e->value>4096?4096:e->value< -4096?-4096:e->value;
            if (panel.counts/4) change_width(panel.counts/4,0);
            panel.counts%=4;
            return 1;
        }
        /* With BW off, the main dial is still the VFO. */
        return e->id!=DIAL_MAIN && e->id!=DIAL_AF;
    }
    return 0;
}
