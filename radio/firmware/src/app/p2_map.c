/* Fusion P2.6. The card task alone owns O7M files, map geometry and
 * the framebuffer. GUI input only posts intents. GUI withdraws its ticket
 * AFTER the menu has destroyed the canvas. */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "p2_tools.h"
#include "p2.h"
#include "p2_gate.h"
#include "menu_ui.h"
#include "dials.h"
#include "keys.h"
#include "fat.h"
#include "gps.h"
#include "radio.h"
#include "p2_coord.h"
#include "hc_stations.h"
#include "maiden.h"
#include "map_render.h"
#include "page_mem.h"
#include "sd_paths.h"
#include "settings.h"

enum { ZPLUS=1,ZMINUS,CENTRE,UP,DOWN,LEFT,RIGHT,CLOSE,CONFIG,STATION,GATE,SPOT,MAPINFO };
#define HOLD_MS 500u
struct jump {int32_t lat,lon;char call[WST_CALL];};
static struct jump target,next;
static struct {
    lv_obj_t *canvas,*credit,*scale,*zoom,*position,*status,*freq,*detail,*where,*pad;
    lv_obj_t *basic,*toggle,*title,*info,*hint,*mark[MAP_SPOTS];
    struct map_read r;
    unsigned ticket,shown,press,readout,hz;
    int mode,green;
    int x,y,ox,oy,start,drag,counts,multi,expanded,held,hasinfo,down;
    struct {int x,y,w;} label[MAP_SPOTS];
    void (*back)(void);
} m;
static unsigned request,complete,refused;
static uint16_t *pixels;
static int width,height;
static struct wst_list stations;
static char csv[8192];
static uint32_t last_seq;

void p2_map_target(int32_t lat,int32_t lon,const char *call)
{
    if (!p2_coord_valid(lat,lon)) return;
    next.lat=lat;next.lon=lon;
    lv_snprintf(next.call,sizeof next.call,"%s",call);
}
static unsigned wanted(void) {return __atomic_load_n(&request,__ATOMIC_ACQUIRE);}
static int current(void)
{
    return m.ticket && m.ticket==__atomic_load_n(&complete,__ATOMIC_ACQUIRE);
}
static void read_stations(uint32_t now)
{
    uint32_t dir,cluster,len;
    wst_clear(&stations);
    if (!sdp_file_dir(SDF_STATIONS,&dir) &&
        !fat_find_in(dir,sdp_file_name(SDF_STATIONS),0,&cluster,&len) &&
        len && len<sizeof csv &&
        !fat_load(cluster,len,(uint8_t *)csv,sizeof csv)) {
        csv[len]=0;
        hc_stations_load(&stations,csv,now,0);
    }
    last_seq=0;
    map_render_set_stations(&stations);
}
static void live_stations(uint32_t now)
{
    static struct ax_packet pair[2];
    uint32_t limit=p2_gate_generation();
    if (limit==last_seq) return;
    /* Merge by packet sequence, oldest to newest; a new IS record can
     * never be displayed as an RF reception. A missing fix is never 0,0. */
    struct p2_gate_info state;
    p2_gate_read(&state);
    int end[2]={(state.rf>P2_RF_ROWS?P2_RF_ROWS:(int)state.rf)-1,
                (state.net>P2_IS_ROWS?P2_IS_ROWS:(int)state.net)-1};
    int pending[2]={0};
    for (int n=0;n<P2_IS_ROWS+P2_RF_ROWS;n++) {
        for (int k=0;k<2;k++) if (!pending[k] && end[k]>=0)
            pending[k]=p2_gate_history(k,(unsigned)end[k]--,&pair[k]);
        if (!pending[0] && !pending[1]) break;
        int k=!pending[0] || (pending[1] && (int32_t)(pair[0].seq-pair[1].seq)>0);
        const struct ax_packet *p=&pair[k];
        pending[k]=0;
        if ((int32_t)(p->seq-last_seq)<=0 || (int32_t)(p->seq-limit)>0 ||
            !p->located || (int32_t)(now-p->at)>WST_AGE_S) continue;
        const char *name=p->kind==AX_OBJECT && p->to[0]?p->to:p->call;
        if (!wst_put(&stations,name,p->lat,p->lon,WST_APRS,0,0,p->at))
            wst_note(&stations,name,p->kind==AX_IGATE?(k?"IG":"RG"):k?"IS":"RF");
    }
    last_seq=limit;
}
static void position(void)
{
    int32_t lat,lon;
    char grid[7]={0};
    struct saved_place site;
    if (p2_place_operating(&site)) {
        map_render_set_me(1,site.lat_e6,site.lon_e6);return;
    }
    settings_read(offsetof(struct settings,ft8_grid),grid,sizeof grid-1);
    if (grid[0] && !maiden_pos(grid,&lat,&lon)) map_render_set_me(1,lat,lon);
    else map_render_set_me(0,0,0);
}
void p2_map_card(void)
{
    unsigned t=wanted();
    if (!t) {
        if (pixels) {
            __atomic_store_n(&complete,0u,__ATOMIC_RELEASE);
            map_render_attach(0);
            vPortFree(pixels);
            pixels=0;
        }
        return;
    }
    if (t==__atomic_load_n(&refused,__ATOMIC_ACQUIRE)) return;
    uint32_t now=(uint32_t)(xTaskGetTickCount()/pdMS_TO_TICKS(1000));
    if (t!=__atomic_load_n(&complete,__ATOMIC_ACQUIRE)) {
        if (!pixels) {
            width=480;height=272;
            pixels=page_mem_take(width*height*sizeof *pixels,"full map");
            if (!pixels) {
                width=MAP_W;height=MAP_H;
                pixels=page_mem_take(width*height*sizeof *pixels,"compact map");
            }
        }
        if (!pixels) {__atomic_store_n(&refused,t,__ATOMIC_RELEASE);return;}
        map_render_full(pixels,width,height);
        if (wanted()!=t) return;
        read_stations(now);
        if (wanted()!=t) return;
        map_render_scan_files();
        if (wanted()!=t) return;
        struct p2_gate_info g;
        struct jump j;
        taskENTER_CRITICAL();j=target;taskEXIT_CRITICAL();
        p2_gate_read(&g);
        struct saved_aprs *d=&g.cfg;
        if (j.call[0]) map_render_restore(j.lat,j.lon,d->scale?d->scale:30,0,j.call);
        else if (d->scale) map_render_restore(d->lat,d->lon,d->scale,d->follow,0);
    }
    live_stations(now);
    position();
    map_render_visible(now);
    if (wanted()==t) __atomic_store_n(&complete,t,__ATOMIC_RELEASE);
}
static void show(lv_obj_t *o,int visible)
{
    if (visible) lv_obj_remove_flag(o,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(o,LV_OBJ_FLAG_HIDDEN);
}
static lv_obj_t *line(lv_obj_t *root,int x,int y,int w,int px,uint32_t fg,const char *s)
{
    lv_obj_t *l=p2_label(root,s,px,fg,0,0);
    lv_obj_set_width(l,w);
    lv_label_set_long_mode(l,LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(l,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_align(l,LV_ALIGN_TOP_LEFT,x,y);
    return l;
}
static lv_obj_t *glass(lv_obj_t *root,int x,int y,int w,int ht,uint32_t color)
{
    lv_obj_t *o=p2_box(root,x,y,w,ht,color,7);
    lv_obj_set_style_bg_opa(o,LV_OPA_90,0);
    return o;
}
static void centre_icon(lv_obj_t *b)
{
    lv_obj_t *ring=p2_box(b,11,10,20,20,F_DEEP,10);
    p2_edge(ring,F_ACC);
    lv_obj_set_style_border_width(ring,2,0);
    p2_box(b,18,17,6,6,F_ACC,3);
    for (int i=0;i<2;i++) {
        p2_box(b,20,6+i*22,2,6,F_ACC,0);
        p2_box(b,7+i*22,19,6,2,F_ACC,0);
    }
}
static void mapkey(lv_obj_t *parent,int x,int y,const char *s)
{
    lv_obj_t *b=glass(parent,x,y,42,40,s?F_TOP:F_DEEP);
    p2_edge(b,s?F_EDGE:F_ACC);
    if (s) p2_label(b,s,22,F_TXT,0,-1);
    else centre_icon(b);
}
static void markers(void);
static void expand(int on)
{
    m.expanded=on;
    show(m.pad,on);show(m.basic,!on);
    if (m.shown) markers();
}
void p2_map_open(lv_obj_t *root,void (*back)(void))
{
    static unsigned serial;
    memset(&m,0,sizeof m);
    m.back=back;m.ticket=++serial;
    if (!m.ticket) m.ticket=++serial;
    taskENTER_CRITICAL();target=next;taskEXIT_CRITICAL();
    memset(&next,0,sizeof next);
    p2_fill(root,F_BG,0);
    m.canvas=lv_canvas_create(root);
    lv_obj_remove_style_all(m.canvas);
    lv_obj_remove_flag(m.canvas,LV_OBJ_FLAG_SCROLLABLE);
    show(m.canvas,0);
    for (int i=0;i<MAP_SPOTS;i++) {
        m.mark[i]=line(root,0,0,95,14,F_TXT,"");
        p2_fill(m.mark[i],F_TOP,4);show(m.mark[i],0);
    }
    lv_obj_t *north=glass(root,6,6,34,49,F_TOP);
    p2_label(north,"N",14,F_TXT,0,-11);
    p2_label(north,"▲",18,F_RED,0,8);
    m.position=line(glass(root,46,6,102,32,F_TOP),0,5,102,14,F_MINT,"GPS");
    m.title=line(glass(root,153,6,152,32,F_TOP),1,5,150,14,F_SUB,P2("读取地图","Loading map"));
    p2_label(glass(root,310,6,78,32,F_TOP),P2("台站","Stations"),14,F_TXT,0,0);
    m.toggle=glass(root,393,6,81,32,F_DEEP);
    p2_label(m.toggle,"iGate",16,F_ACC,0,0);
    m.status=glass(root,85,84,310,72,F_TILE);
    m.hint=line(m.status,4,9,302,16,F_WARM,P2("正在读取存储卡","Reading SD card"));
    line(m.status,4,38,302,14,F_SUB,SDP_NEW_HOME "/" SDP_D_MAPS "/*.O7M");
    m.basic=ui_box(root,430,70,42,132);
    mapkey(m.basic,0,0,"+");mapkey(m.basic,0,46,"-");mapkey(m.basic,0,92,0);
    m.pad=ui_box(root,338,70,134,132);
    mapkey(m.pad,0,0,"-");mapkey(m.pad,46,0,"▲");mapkey(m.pad,92,0,"+");
    mapkey(m.pad,0,46,"◀");mapkey(m.pad,46,46,0);mapkey(m.pad,92,46,"▶");mapkey(m.pad,46,92,"▼");
    expand(0);
    m.scale=line(root,5,191,91,14,F_TXT,"");
    p2_fill(m.scale,F_TOP,4);
    m.freq=line(glass(root,5,228,147,38,F_TOP),1,7,145,16,F_TXT,"");
    p2_icon(glass(root,157,228,43,38,F_TOP),&p2_ic_settings,0,0,F_ACC);
    m.detail=glass(root,205,228,210,38,F_TOP);
    m.where=line(m.detail,1,7,208,14,F_ACC,"");
    m.credit=line(root,108,205,306,14,F_SUB,"");
    p2_fill(m.credit,F_TOP,4);
    p2_icon(glass(root,420,224,54,43,F_TOP),&p2_ic_back,0,0,F_TXT);
    m.info=glass(root,41,59,372,136,F_TOP);
    m.zoom=line(m.info,5,15,362,16,F_TXT,"");
    line(m.info,5,39,362,14,F_MINT,SDP_NEW_HOME "/" SDP_D_MAPS "/*.O7M");
    line(m.info,5,67,362,14,F_SUB,P2("拖动平移 · 主旋钮缩放 · MULTI 选台","Drag to pan · MAIN zoom · MULTI select"));
    line(m.info,5,97,362,14,F_ACC,P2("长按定位键展开方向键","Hold the centre key for arrows"));
    show(m.info,0);show(m.scale,0);show(m.credit,0);
    __atomic_store_n(&request,m.ticket,__ATOMIC_RELEASE);
}

static int abs_i(int i){return i<0?-i:i;}
static void markers(void)
{
    struct map_read *r=&m.r;
    for (int i=0;i<MAP_SPOTS;i++) {
        show(m.mark[i],0);m.label[i].w=0;
        if (m.hasinfo || i>=r->count) continue;
        struct map_spot *p=&r->spots[i];
        int w=13+(int)strlen(p->call)*10;
        int x=p->x+m.ox+7,y=p->y+m.oy-10;
        if (x+w>=424) x-=w+14;
        if (x<1 || y<40 || y>185 || (y>=171 && x<100)) continue;
        if (m.expanded && x+w>=336 && y>50 && y<202) {
            x=p->x+m.ox-w-8;
            if (x<0 || x+w>=336) continue;
        }
        int hide=0;
        for (int k=0;k<i;k++) if (m.label[k].w && abs_i(m.label[k].y-y)<21 &&
            x<m.label[k].x+m.label[k].w && x+w>m.label[k].x) {
            if (p->focused) {m.label[k].w=0;show(m.mark[k],0);}
            else hide=1;
        }
        if (hide) continue;
        m.label[i].x=x;m.label[i].y=y;m.label[i].w=w;
        lv_obj_t *o=m.mark[i];
        lv_label_set_text(o,p->call);lv_obj_set_width(o,w);lv_obj_set_pos(o,x,y);
        lv_obj_set_style_text_color(o,ui_c(p->focused?F_TXT:p->tag[1]=='G'?F_WARM:
                p->tag[0]=='I'?F_BLUE:p->tag[0]=='R'?F_MINT:F_SUB),0);
        show(o,1);
    }
}
void p2_map_tick(void)
{
    if (m.down==CENTRE && !m.held && lv_tick_get()-m.press>=HOLD_MS) {
        expand(!m.expanded);m.held=1;
    }
    if (m.ticket && __atomic_load_n(&refused,__ATOMIC_ACQUIRE)==m.ticket) {
        lv_label_set_text(m.hint,P2("可用内存不足，请退出再试","Low memory. Exit and retry."));
        return;
    }
    if (!m.readout || lv_tick_get()-m.readout>=450) {
        m.readout=lv_tick_get();
        unsigned hz=radio.hz;
        if (m.hz!=hz || m.mode!=radio.mode) {
            m.mode=radio.mode;m.hz=hz;
            lv_label_set_text_fmt(m.freq,"%u.%03u.%02u  %s",hz/1000000,hz/1000%1000,hz/10%100,p2_mode_name(radio.mode));
        }
        struct p2_gate_info gate;
        p2_gate_read(&gate);
        int green=gate.relay && gate.watch && gate.phase==IG_OK;
        if (green!=m.green) {p2_fill(m.toggle,green?0x165738:F_DEEP,7);m.green=green;}
    }
    if (!current() || m.shown==map_render_gen()) return;
    struct map_read *r=&m.r;
    map_render_read(r);
    m.shown=r->gen;m.ox=(480-width)/2;m.oy=(272-height)/2;
    lv_obj_set_pos(m.canvas,m.ox,m.oy);
    lv_canvas_set_buffer(m.canvas,(void *)(uintptr_t)map_render_fb(),width,height,LV_COLOR_FORMAT_RGB565);
    show(m.canvas,1);lv_obj_invalidate(m.canvas);
    int bad=!strcmp(r->status,"map damaged");
    const char *status=bad?P2("地图文件损坏","Damaged map"):
              !strcmp(r->status,"No map on the card")?P2("无底图 · 网格","Grid · No map"):
              !strcmp(r->status,"No map for this place")?P2("超出地图范围","Out of area"):r->status;
    struct saved_place site;
    int src=p2_place_operating(&site);
    const char *pos=src==SITE_FIXED?P2("固定","Fixed"):src==SITE_GPS?"GPS":
        src==SITE_SAVED?P2("保存点","Saved"):r->have_me?P2("网格","Grid"):P2("未定位","No fix");
    lv_label_set_text(m.position,r->follow?pos:P2("自由移动","Panning"));
    lv_label_set_text(m.title,status);
    show(m.status,0);
    lv_label_set_text(m.scale,r->scale_px?r->scale:"");
    lv_obj_set_pos(m.scale,m.ox+5,191-m.oy);
    lv_label_set_text(m.credit,r->credit);
    if (!strncmp(r->focus,"centre ",7)) {
        if (r->follow) lv_label_set_text_fmt(m.where,P2("跟随  ·  %d m/px","Follow  ·  %d m/px"),r->zoom_pct);
        else lv_label_set_text_fmt(m.where,P2("中心 %s","Centre %s"),r->focus+7);
    } else lv_label_set_text(m.where,r->focus[0]?r->focus:P2("点按查看操作","Tap for controls"));
    lv_label_set_text_fmt(m.zoom,"%s    %d m/px   ·   %s",status,r->zoom_pct,pos);
    show(m.credit,r->credit[0]!=0);
    show(m.scale,!m.hasinfo && r->scale_px!=0);
    markers();
}
static int hit(int x,int y)
{
    if (m.hasinfo) return MAPINFO;
    if (x>=416 && y>=220) return CLOSE;
    if (y<43 && x>=390) return GATE;
    if (y<43 && x>=307) return STATION;
    if (y<43 && x>=149) return MAPINFO;
    if (y>=224 && x<=201) return CONFIG;
    if (y>=224 && x<416) return MAPINFO;
    if (y>=68 && y<205) {
        int col=(x-336)/46,row=(y-68)/46;
        if (!m.expanded && x>=428) return row==0?ZPLUS:row==1?ZMINUS:CENTRE;
        if (m.expanded && x>=336 && col>=0 && col<3 && row<3) {
            static const int controls[9]={ZMINUS,UP,ZPLUS,LEFT,CENTRE,RIGHT,0,DOWN,0};
            return controls[row*3+col];
        }
    }
    for (int i=0;i<m.r.count;i++) {
        struct map_spot *p=&m.r.spots[i];
        if ((abs_i(p->x+m.ox-x)<11 && abs_i(p->y+m.oy-y)<11) ||
            (m.label[i].w && x>=m.label[i].x && x<m.label[i].x+m.label[i].w &&
             y>=m.label[i].y && y<m.label[i].y+22)) return SPOT+1+i;
    }
    return 0;
}
static void action(int id)
{
    if (id==CLOSE) {m.back();return;}
    if (id==GATE || id==STATION || id==CONFIG) {
        menu_ui_launch(P_APRS_PLUS,id==GATE?"igate":id==STATION?"stations":"setup");return;
    }
    if (id==MAPINFO) {
        m.hasinfo=!m.hasinfo;
        if (m.hasinfo) expand(0);
        show(m.info,m.hasinfo);show(m.scale,!m.hasinfo && m.r.scale_px);
        markers();return;
    }
    if (!current()) return;
    if (id>SPOT && id<=SPOT+m.r.count) {map_render_pick(m.r.spots[id-SPOT-1].call);return;}
    switch (id) {
    case CENTRE:
        map_render_recentre();
        if (!m.r.have_me) menu_ui_note(P2("请先设置本机位置","Set a position first"));
        break;
    case ZPLUS:map_render_zoom(1);break;
    case ZMINUS:map_render_zoom(-1);break;
    case LEFT:map_render_pan(80,0);break;
    case RIGHT:map_render_pan(-80,0);break;
    case UP:map_render_pan(0,55);break;
    case DOWN:map_render_pan(0,-55);break;
    default:expand(0);break;
    }
}
int p2_map_input(const struct input_event *e)
{
    /* Consume both dials even during SD loading, cancellation or OOM. */
    if (e->type==INPUT_DIAL && (e->id==DIAL_MAIN || e->id==DIAL_MULTI)) {
        if (current() && !m.hasinfo) {
            if (e->id==DIAL_MAIN) {
                m.counts+=e->value;
                if (m.counts/4) map_render_zoom(m.counts/4);
                m.counts%=4;
            } else {
                m.multi+=e->value;
                if (m.multi/4) map_render_focus(m.multi/4);
                m.multi%=4;
            }
        }
        return 1;
    }
    if (e->type==INPUT_KEY && e->id==KEY_MULTI_PUSH) {
        if (e->value) action(MAPINFO);
        return 1;
    }
    if (e->type==INPUT_KEY && e->id==KEY_EXIT && e->value) {
        if (m.hasinfo) {action(MAPINFO);return 1;}
        if (m.expanded) {expand(0);return 1;}
        return 0;
    }
    if (e->type!=INPUT_TOUCH) return 0;
    if (e->id==TOUCH_DOWN) {
        m.start=1;m.held=m.drag=0;m.press=lv_tick_get();m.x=e->x;m.y=e->y;m.down=hit(e->x,e->y);
    } else if (e->id==TOUCH_MOVE && m.start) {
        int dx=(int)e->x-m.x,dy=(int)e->y-m.y;
        if (m.drag || abs_i(dx)+abs_i(dy)>4) {
            m.drag=1;m.held=1;
            if (current() && (!m.down || m.down>SPOT) && m.down!=MAPINFO) map_render_pan(dx,dy);
            m.x=e->x;m.y=e->y;
        }
    } else if (e->id==TOUCH_UP && m.start) {
        if (!m.held && m.down==CENTRE && lv_tick_get()-m.press>=HOLD_MS) expand(!m.expanded);
        else if (!m.held && hit(e->x,e->y)==m.down) action(m.down);
        m.start=m.down=m.drag=0;
    }
    return 1;
}
void p2_map_closed(void)
{
    if (current() && m.shown)
        p2_gate_view(m.r.lat,m.r.lon,(unsigned)m.r.zoom_pct,m.r.follow);
    __atomic_store_n(&request,0u,__ATOMIC_RELEASE);
    map_render_cancel();
    memset(&m,0,sizeof m);
}
#if SIM
#include <stdio.h>
void p25_map_state(void)
{
    printf("P25MAP view=%d,%d mpp=%d follow=%d pad=%d marks=%d map=%d me=%d focus=%s\n",
        m.r.lat,m.r.lon,m.r.zoom_pct,m.r.follow,m.expanded,m.r.count,m.r.has_map,m.r.have_me,m.r.focus);
}
#endif
