/* Native O7M page. The SD task never owns an LVGL object. It publishes
 * only complete readouts for the generation requested by the current page.
 * Only the SD task can release pixels, so closing cannot free memory
 * underneath a pending sector read or a canvas still being destroyed. */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "p2_tools.h"
#include "p2.h"
#include "dials.h"
#include "fat.h"
#include "gps.h"
#include "p2_coord.h"
#include "hc_stations.h"
#include "maiden.h"
#include "map_render.h"
#include "page_mem.h"
#include "sd_paths.h"
#include "settings.h"

enum { HEADER = 272 - MAP_H, CENTRE, NEXT, ZOOM_IN, ZOOM_OUT, LEAVE };
static struct {
    lv_obj_t *canvas,*title,*where,*blank,*why,*credit,*scale,*zoom,*position;
    unsigned ticket,shown;
    int x,y,drag,counts;
    void (*back)(void);
} m;

/* A non-zero generation is active. The remote task is the sole reader of
 * card files, even if the user taps EXIT and opens a different page. */
static unsigned request,complete,refused;
static uint16_t *pixels;
static struct wst_list stations;
static char csv[8192];

static void read_stations(uint32_t now)
{
    uint32_t dir,cluster,len;
    wst_clear(&stations);
    if (!sdp_file_dir(SDF_STATIONS,&dir) &&
        !fat_find_in(dir,sdp_file_name(SDF_STATIONS),0,&cluster,&len) &&
        len && len < sizeof csv &&
        !fat_load(cluster,len,(uint8_t *)csv,sizeof csv)) {
        csv[len] = 0;
        hc_stations_load(&stations,csv,now,0);
    }
    map_render_set_stations(&stations);
}

static void position(void)
{
    int32_t lat,lon;
    char grid[7] = {0};
    struct saved_place site;
    if (p2_place_effective(&site)) {
        map_render_set_me(1,site.lat_e6,site.lon_e6);
        return;
    }
    settings_read(offsetof(struct settings,ft8_grid),grid,sizeof grid - 1);
    if (grid[0] && !maiden_pos(grid,&lat,&lon))
        map_render_set_me(1,lat,lon);
    else
        map_render_set_me(0,0,0);
}

static unsigned wanted(void)
{
    return __atomic_load_n(&request,__ATOMIC_ACQUIRE);
}

void p2_map_card(void)
{
    unsigned t = wanted();
    if (!t) {
        if (pixels) {
            /* The GUI withdrew its ticket after deleting the canvas.
             * A new ticket cannot use pixels until a new publication. */
            __atomic_store_n(&complete,0u,__ATOMIC_RELEASE);
            map_render_attach(0);
            vPortFree(pixels);
            pixels = 0;
        }
        return;
    }
    if (t == __atomic_load_n(&refused,__ATOMIC_ACQUIRE))
        return;
    uint32_t now = (uint32_t)(xTaskGetTickCount() / pdMS_TO_TICKS(1000));
    if (t != __atomic_load_n(&complete,__ATOMIC_ACQUIRE)) {
        if (!pixels)
            pixels = page_mem_take(MAP_W * MAP_H * sizeof *pixels,"offline map");
        if (!pixels) {
            __atomic_store_n(&refused,t,__ATOMIC_RELEASE);
            return;
        }
        map_render_attach(pixels);
        if (wanted() != t)
            return;
        read_stations(now);
        if (wanted() != t)
            return;
        map_render_scan_files();
        if (wanted() != t)
            return;
    }
    position();
    map_render_visible(now);
    if (wanted() == t)
        __atomic_store_n(&complete,t,__ATOMIC_RELEASE);
}

static int current(void)
{
    return m.ticket && m.ticket == __atomic_load_n(&complete,__ATOMIC_ACQUIRE);
}

static void button(lv_event_t *e)
{
    int id = P2_ID(e);
    if (id == LEAVE) {
        if (m.back)
            m.back();
        return;
    }
    if (!current())
        return;
    switch (id) {
    case CENTRE: map_render_recentre(); break;
    case NEXT: map_render_focus(1); break;
    case ZOOM_IN: map_render_zoom(1); break;
    case ZOOM_OUT: map_render_zoom(-1); break;
    }
}

/* Clip filenames and focus strings within their own cells. No markup. */
static lv_obj_t *line(lv_obj_t *root,int x,int y,int w,int size,uint32_t fg,const char *s)
{
    lv_obj_t *l = p2_label(root,s,size,fg,0,0);
    lv_obj_set_width(l,w);
    lv_label_set_long_mode(l,LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(l,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_align(l,LV_ALIGN_TOP_LEFT,x,y);
    return l;
}

void p2_map_open(lv_obj_t *root, void (*back)(void))
{
    static unsigned serial;
    memset(&m,0,sizeof m);
    m.back = back;
    m.ticket = ++serial;
    if (!m.ticket)
        m.ticket = ++serial;
    m.canvas = lv_canvas_create(root);
    lv_obj_remove_style_all(m.canvas);
    lv_obj_set_pos(m.canvas,0,HEADER);
    lv_obj_remove_flag(m.canvas,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(m.canvas,LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *bar = p2_box(root,0,0,480,HEADER,F_TOP,0);
    p2_icon(p2_button(bar,0,0,45,HEADER,F_TOP,0,0,0,button,LEAVE),&p2_ic_back,0,0,F_TXT);
    line(bar,46,5,72,16,F_ACC,P2("地图","Map"));
    m.title = line(bar,122,6,257,14,F_TXT,P2("读取地图","Loading map"));
    m.position = line(bar,383,6,94,14,F_MINT,"GPS");
    m.blank = p2_box(root,14,HEADER+10,MAP_W-28,62,F_TILE,8);
    m.why = line(m.blank,2,7,MAP_W-32,16,F_TXT,P2("正在读取存储卡","Reading SD card"));
    line(m.blank,2,33,MAP_W-32,14,F_SUB,SDP_NEW_HOME "/" SDP_D_MAPS "/*.O7M");
    m.where = line(root,8,212,MAP_W-16,14,F_TXT,"");
    m.scale = line(root,0,244,105,14,F_TXT,"");
    m.credit = line(root,105,249,MAP_W-105,14,F_SUB,"");
    lv_obj_t *panel = p2_box(root,MAP_W,HEADER,480-MAP_W,MAP_H,F_TOP,0);
    m.zoom = line(panel,1,6,93,14,F_ACC,"-- m/px");
    p2_button(panel,4,30,88,45,F_BTN,"+",22,F_TXT,button,ZOOM_IN);
    p2_button(panel,4,81,88,45,F_BTN,"-",22,F_TXT,button,ZOOM_OUT);
    p2_button(panel,4,132,88,45,F_DEEP,P2("居中","Centre"),16,F_ACC,button,CENTRE);
    p2_button(panel,4,183,88,47,F_BTN,P2("下一台","Station"),16,F_TXT,button,NEXT);
    __atomic_store_n(&request,m.ticket,__ATOMIC_RELEASE);
}

void p2_map_tick(void)
{
    struct map_read r;
    char z[24];
    if (m.ticket && __atomic_load_n(&refused,__ATOMIC_ACQUIRE) == m.ticket) {
        lv_label_set_text(m.why,P2("可用内存不足，请退出再试","Low memory. Exit and retry."));
        lv_label_set_text(m.title,P2("离线地图","Offline maps"));
        return;
    }
    if (!current() || m.shown == map_render_gen())
        return;
    map_render_read(&r);
    m.shown = r.gen;
    lv_canvas_set_buffer(m.canvas,(void *)(uintptr_t)map_render_fb(),MAP_W,MAP_H,LV_COLOR_FORMAT_RGB565);
    lv_obj_remove_flag(m.canvas,LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(m.canvas);
    int bad = !strcmp(r.status,"map damaged");
    const char *status = bad ? P2("地图文件损坏","Damaged map") :
                         !strcmp(r.status,"No map on the card") ? P2("未找到离线地图","No offline maps found") :
                         !strcmp(r.status,"No map for this place") ? P2("此处无地图","Outside map coverage") : r.status;
    struct saved_place site;
    int source = p2_place_effective(&site);
    lv_label_set_text(m.position,source == SITE_FIXED ? P2("固定","Fixed") : source == SITE_GPS ? "GPS" :
                      r.have_me ? P2("网格","Grid") : P2("尚未定位","No fix"));
    lv_label_set_text(m.title,r.has_map && !bad ? r.status : P2("离线地图","Offline maps"));
    if (!r.has_map || bad) {
        lv_obj_remove_flag(m.blank,LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(m.why,status);
    } else {
        lv_obj_add_flag(m.blank,LV_OBJ_FLAG_HIDDEN);
    }
    if (p2_zh() && !strncmp(r.focus,"centre ",7))
        lv_label_set_text_fmt(m.where,"中心 %s",r.focus+7);
    else
        lv_label_set_text(m.where,r.focus);
    lv_label_set_text(m.scale,r.scale_px ? r.scale : "");
    lv_label_set_text(m.credit,r.credit);
    lv_snprintf(z,sizeof z,"%d m/px",r.zoom_pct);
    lv_label_set_text(m.zoom,z);
}

int p2_map_input(const struct input_event *e)
{
    if (!current())
        return 0;
    if (e->type == INPUT_DIAL && e->id == DIAL_MAIN) {
        m.counts += e->value;
        if (m.counts / 4)
            map_render_zoom(m.counts > 0 ? 1 : -1);
        m.counts %= 4;
        return 1;
    }
    if (e->type == INPUT_DIAL && e->id == DIAL_MULTI) {
        map_render_focus(e->value);
        return 1;
    }
    if (e->type != INPUT_TOUCH)
        return 0;
    if (e->id == TOUCH_DOWN) {
        m.drag = e->x < MAP_W && e->y >= HEADER;
        m.x = e->x;
        m.y = e->y;
    } else if (e->id == TOUCH_MOVE && m.drag) {
        map_render_pan((int)e->x-m.x,(int)e->y-m.y);
        m.x = e->x;
        m.y = e->y;
    } else if (e->id == TOUCH_UP) {
        m.drag = 0;
    }
    return m.drag;
}

void p2_map_closed(void)
{
    __atomic_store_n(&request,0u,__ATOMIC_RELEASE);
    map_render_cancel();
    memset(&m,0,sizeof m);
}
