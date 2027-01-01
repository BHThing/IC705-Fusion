/* Live meter panel on the VFO. This is a read-only view over the same
 * calibrated sample as the small meter, never an instrument simulator. */
#include <string.h>
#include "p2.h"
#include "meter.h"
#include "meters.h"
#include "tx_guard.h"
#include "charger.h"
#include "menu_ui.h"
enum { MS, MPO, MALC, MCOMP, MSWR, MID, MVD, MBAT, MTEMP, MN };
struct channel {
    lv_obj_t *bar,*value;
    struct meters_peak pk;
    int pos,peak,alarm;
};
static struct {
    lv_obj_t *root,*state;
    struct channel channel[MN];
    int show,tx;
} panel;
static const char *const names[MN]={"S","Po","ALC","COMP","SWR","Id","Vd","IBAT","TEMP"};
static void draw_segments(lv_event_t *e)
{
    lv_obj_t *o=lv_event_get_target(e);
    lv_layer_t *layer=lv_event_get_layer(e);
    int i=P2_ID(e);
    struct channel *r=&panel.channel[i];
    int n=i<MVD?39:19;
    lv_area_t a;
    lv_obj_get_coords(o,&a);
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    for(int j=0;j<n;j++) {
        int f=(j+1)*1000/n;
        int on=r->pos>0 && (j*1000/n)<r->pos;
        lv_area_t z={a.x1+5*j,a.y1,a.x1+5*j+3,a.y2};
        int danger=(i==MSWR&&f>333)||(i==MID&&f>750)||(i==MTEMP&&f>=TX_GUARD_TEMP_STOP);
        uint32_t c=on?(danger||r->alarm?F_RED:i==MS&&f>550?F_WARM:F_ACC):
                   danger?0x422934:0x23374a;
        if(!on && r->peak>r->pos && r->peak>0 && (r->peak-1)*n/1000==j)c=F_WARM;
        d.bg_color=ui_c(c);
        lv_draw_rect(layer,&d,&z);
    }
}
static void row(int i,int pos,const char *label,int alarm)
{
    struct channel *r=&panel.channel[i];
    if(pos>1000)pos=1000;
    int peak=meters_peak_feed(&r->pk,pos,lv_tick_get());
    if(pos!=r->pos||peak!=r->peak||r->alarm!=alarm) {
        r->pos=pos;r->peak=peak;r->alarm=alarm;
        lv_obj_invalidate(r->bar);
        lv_obj_set_style_text_color(r->value,ui_c(pos<0?F_SUB:alarm?F_RED:F_ACC),0);
    }
    if(strcmp(label,lv_label_get_text(r->value)))lv_label_set_text(r->value,label);
}
static void close_meter(lv_event_t *e)
{
    (void)e;
    p2_meters_set(0);
}
static void build(lv_obj_t *screen)
{
    lv_obj_t *o=panel.root=p2_box(screen,0,106,480,166,F_BG,0);
    lv_obj_add_flag(o,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(o,close_meter,LV_EVENT_SHORT_CLICKED,0);
    p2_box(o,0,0,480,1,F_EDGE,0);
    p2_box(o,335,7,1,145,F_EDGE,0);
    for(int i=0;i<MN;i++){
        struct channel *r=&panel.channel[i];
        r->pos=r->peak=-2;r->alarm=0;
        meters_peak_reset(&r->pk);
        int right=i>=MVD;
        int y=right ? 8+(i-MVD)*38 : 6+i*26;
        lv_obj_t *name=p2_label(o,names[i],14,F_TXT,0,0);
        if(right)lv_obj_align(name,LV_ALIGN_TOP_LEFT,345,y);
        else lv_obj_align(name,LV_ALIGN_TOP_RIGHT,-428,y);
        r->bar=ui_box(o,right?346:60,right?y+22:y+6,right?95:195,9);
        lv_obj_add_event_cb(r->bar,draw_segments,LV_EVENT_DRAW_MAIN,(void *)(intptr_t)i);
        r->value=p2_label(o,"--",14,F_SUB,0,0);
        lv_obj_align(r->value,LV_ALIGN_TOP_RIGHT,right?-10:-151,y);
    }
    lv_obj_t *back=p2_button(o,344,122,128,37,F_BTN,0,0,0,close_meter,0);
    p2_icon(back,&p2_ic_back,-38,0,F_TXT);
    p2_label(back,P2("频谱","Scope"),16,F_TXT,12,0);
    panel.tx=-1;
}
int p2_meters_active(void){return panel.show;}
void p2_meters_set(int on)
{
    panel.show=!!on;
    if(!on && panel.root){
        lv_obj_add_flag(panel.root,LV_OBJ_FLAG_HIDDEN);
        lv_obj_delete_async(panel.root);
        panel.root=0;
    }
}
void p2_meters_reset(void)
{
    panel.root=0; /* The layout owner has deleted the old screen. */
}
void p2_meters_update(lv_obj_t *screen,const struct ui_meter *m)
{
    if(!panel.show||!screen)return;
    if(!panel.root)build(screen);
    char t[20];
    if(panel.tx!=m->tx){
        panel.tx=m->tx;
        for(int i=0;i<MVD;i++)meters_peak_reset(&panel.channel[i].pk);
    }
    row(MS,meters_s_pos(m->s_db),m->tx?"--":meters_s_text(t,sizeof t,m->s_db),0);
    row(MPO,meters_po_pos(m->po_mw),meters_milli_text(t,sizeof t,m->po_mw,2,"W"),0);
    row(MALC,meters_pct_pos(m->alc),meters_pct_text(t,sizeof t,m->alc),0);
    if(m->comp_db>=0)lv_snprintf(t,sizeof t,"%d dB",m->comp_db);
    row(MCOMP,m->comp_db<0?-1:m->comp_db*50,m->comp_db<0?"--":t,0);
    row(MSWR,meters_swr_pos(m->swr_g),meters_swr_text(t,sizeof t,m->swr_x10),m->swr_x10>=20);
    row(MID,meters_amp_pos(m->id_ma),meters_milli_text(t,sizeof t,m->id_ma,2,"A"),m->id_ma>=3000);
    row(MVD,meters_vd_pos(m->vd_mv),meters_milli_text(t,sizeof t,m->vd_mv,1,"V"),0);
    int ma=charger.ok?charger.idchg_ma:-1;
    row(MBAT,meters_amp_pos(ma),meters_milli_text(t,sizeof t,ma,2,"A"),0);
    struct tx_guard_thermal h;
    tx_guard_thermal(&h);
    int valid=h.counts>=0 && h.late!=2;
    lv_snprintf(t,sizeof t,"%d raw",h.counts);
    row(MTEMP,valid?h.counts:-1,valid?t:"--",valid&&(h.stop||h.down));
}
