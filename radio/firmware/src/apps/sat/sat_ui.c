/* MENU > DIGITAL > SAT: see sat_ui.h. No doubles here (the LVGL task):
 * the sky plot's geometry is sat_sky.c's integers. */
#include <string.h>
#include "dig_ui.h"
#include "popup.h"
#include "sat_list.h"
#include "sat_sgp4.h"
#include "sat_sky.h"
#include "sat_trk.h"
#include "sat_ui.h"
#include "p2_coord.h"
#include "theme.h"
#include "sd_paths.h"
#include "lang.h"

#include "p2.h"
#define SKY_X 4
#define SKY_S 172
#define SKY_R 78
#define DISPLAY_ROWS 4
#define COLS 4
static struct {
    lv_obj_t *root, *sky, *row[DISPLAY_ROWS], *cell[DISPLAY_ROWS][COLS];
    lv_obj_t *track, *track_lbl, *utc, *source, *pager, *number, *note, *az, *down, *dop;
    lv_obj_t *panel, *info, *title, *body, *list, *err, *details;
    void (*exit)(void);
    int built, second, detail, dirty;
} u;
static struct sat_status s, shown;

/* az, el (degrees) to the plot: the zenith in the middle (sat_sky.h) */
static void sky_xy(const lv_area_t *a, int az, int el, int *x, int *y)
{
    sat_sky_xy((a->x1 + a->x2) / 2, (a->y1 + a->y2) / 2, SKY_R, az, el, x, y);
}

static void ring(lv_layer_t *layer, int cx, int cy, int r, uint32_t colour)
{
    lv_draw_rect_dsc_t d;
    lv_area_t a = { cx - r, cy - r, cx + r, cy + r };

    lv_draw_rect_dsc_init(&d);
    d.radius = LV_RADIUS_CIRCLE;
    d.bg_opa = LV_OPA_TRANSP;
    d.border_width = 1;
    d.border_color = ui_c(colour);
    lv_draw_rect(layer, &d, &a);
}

static void dot(lv_layer_t *layer, int x, int y, int r, uint32_t colour)
{
    lv_draw_rect_dsc_t d;
    lv_area_t a = { x - r, y - r, x + r, y + r };

    lv_draw_rect_dsc_init(&d);
    d.radius = LV_RADIUS_CIRCLE;
    d.bg_color = ui_c(colour);
    d.border_width = 1;
    d.border_color = lv_color_black();
    lv_draw_rect(layer, &d, &a);
}

static void seg(lv_layer_t *layer, int x1, int y1, int x2, int y2, uint32_t colour, int width)
{
    lv_draw_line_dsc_t d;

    lv_draw_line_dsc_init(&d);
    d.color = ui_c(colour);
    d.width = width;
    d.p1.x = x1;
    d.p1.y = y1;
    d.p2.x = x2;
    d.p2.y = y2;
    lv_draw_line(layer, &d);
}

static void on_sky_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    int cx, cy, x, y, px = 0, py = 0;

    lv_obj_get_coords(lv_event_get_target(e), &a);
    cx = (a.x1 + a.x2) / 2;
    cy = (a.y1 + a.y2) / 2;
    ring(layer, cx, cy, SKY_R, UI_EDGE);
    ring(layer, cx, cy, SKY_R * 2 / 3, UI_EDGE_DIM);
    ring(layer, cx, cy, SKY_R / 3, UI_EDGE_DIM);
    seg(layer, cx - SKY_R, cy, cx + SKY_R, cy, UI_EDGE_DIM, 1);
    seg(layer, cx, cy - SKY_R, cx, cy + SKY_R, UI_EDGE_DIM, 1);
    if (s.state != SAT_ST_OK)
        return;
    /* the chosen pass */
    for (int i = 0; i < s.path_n; i++) {
        sky_xy(&a, s.path_az[i], s.path_el[i], &x, &y);
        if (i)
            seg(layer, px, py, x, y, UI_CYAN, 2);
        px = x;
        py = y;
    }
    if (s.path_n) {
        sky_xy(&a, s.path_az[0], 0, &x, &y);
        dot(layer, x, y, 4, UI_GREEN);              /* AOS */
        sky_xy(&a, s.path_az[s.path_n - 1], 0, &x, &y);
        dot(layer, x, y, 4, UI_RED);                /* LOS */
    }
    /* where it is now, if up */
    if (s.have_now && s.el_cdeg >= 0) {
        sky_xy(&a, s.az_cdeg / 100, s.el_cdeg / 100, &x, &y);
        dot(layer, x, y, 6, UI_AMBER);
    }
}

int sat_ui_back(void)
{
    if(!u.built || !u.detail)return 0;
    u.detail=0;
    u.dirty=1;
    return 1;
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if(!sat_ui_back() && u.exit)u.exit();
}

static void on_row(lv_event_t *e)
{
    int i=P2_ID(e)+u.second*DISPLAY_ROWS;
    if(s.state==SAT_ST_OK && i>=0 && i<s.n_rows)sat_trk_select(s.rows[i].sat);
}

static void on_track(lv_event_t *e)
{
    (void)e;
    if(s.track || (!s.preview && s.state==SAT_ST_OK && s.sel>=0))
        sat_trk_track(!s.track,s.sel);
}

static void on_details(lv_event_t *e)
{
    (void)e;
    if(s.state!=SAT_ST_OK)return;
    u.detail=!u.detail;
    u.dirty=1;
}

void sat_ui_turn(int steps)
{
    if(!u.built || !steps || s.n_rows<=DISPLAY_ROWS)return;
    u.second=steps>0;
    u.detail=0;
    u.dirty=1;
}

static void on_flip(lv_event_t *e)
{
    (void)e;
    sat_ui_turn(u.second?-1:1);
}

static void reveal(lv_obj_t *obj,int show)
{
    if(show)lv_obj_remove_flag(obj,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(obj,LV_OBJ_FLAG_HIDDEN);
}

static lv_obj_t *label(lv_obj_t *parent,const char *msg,int x,int y,int px,uint32_t col)
{
    lv_obj_t *l=p2_label(parent,msg,px,col,0,0);
    lv_obj_align(l,LV_ALIGN_TOP_LEFT,x,y);
    return l;
}

void sat_ui_build(lv_obj_t *root,int top,void (*exit)(void))
{
    static const char *const nesw[]={"N","E","S","W"};
    static const int dx[]={89,174,89,6}, dy[]={52,132,212,132};
    static const int col[COLS]={58,144,195,247};
    static const uint16_t names[COLS]={STR_SAT_SAT,STR_SAT_AOS,STR_SAT_MAX,STR_SAT_IN};
    (void)top;
    memset(&u,0,sizeof u);
    memset(&shown,0xff,sizeof shown);
    u.root=root;
    u.exit=exit;
    lv_obj_set_pos(root,0,0);
    lv_obj_set_size(root,480,272);
    p2_fill(root,F_BG,0);
    lv_obj_t *bar=p2_box(root,0,0,480,44,F_TOP,0);
    p2_box(bar,0,43,480,1,F_EDGE,0);
    p2_icon(p2_button(bar,0,0,43,43,F_TOP,0,0,0,on_return,0),&p2_ic_back,0,0,F_TXT);
    p2_label(bar,P2("卫星跟踪","Satellite"),18,F_TXT,-155,0);
    u.panel=p2_button(bar,136,3,68,37,F_BTN,0,0,0,on_details,0);
    u.details=p2_label(u.panel,"",14,F_ACC,0,0);
    u.pager=p2_button(bar,209,3,52,37,F_BTN,0,0,0,on_flip,0);
    u.number=p2_label(u.pager,"",16,F_TXT,0,0);
    u.utc=p2_label(bar,"",14,F_SUB,79,-10);
    u.source=p2_label(bar,"",14,F_MINT,79,9);
    u.track=p2_button(bar,375,3,98,37,F_BTN,0,0,0,on_track,0);
    p2_icon(u.track,&p2_ic_gps,-31,0,F_ACC);
    u.track_lbl=p2_label(u.track,"",14,F_TXT,12,0);
    u.sky=ui_box(root,SKY_X,47,SKY_S,SKY_S);
    lv_obj_add_flag(u.sky,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(u.sky,on_sky_draw,LV_EVENT_DRAW_MAIN,0);
    lv_obj_add_event_cb(u.sky,on_details,LV_EVENT_CLICKED,0);
    for(int i=0;i<4;i++)
        p2_label(root,nesw[i],14,F_SUB,dx[i]-240,dy[i]-136);
    u.list=p2_box(root,184,45,290,177,F_BG,0);
    for(int i=0;i<COLS;i++)
        p2_label(u.list,tr_id(names[i]),14,F_SUB,col[i]-145,-77);
    for(int i=0;i<DISPLAY_ROWS;i++){
        lv_obj_t *row=u.row[i]=p2_button(u.list,0,24+38*i,290,34,F_TILE,0,0,0,on_row,i);
        for(int j=0;j<COLS;j++)u.cell[i][j]=p2_label(row,"",16,F_TXT,col[j]-145,0);
        lv_obj_set_width(u.cell[i][0],103);
        lv_label_set_long_mode(u.cell[i][0],LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(u.cell[i][0],LV_TEXT_ALIGN_CENTER,0);
    }
    u.info=p2_box(root,185,51,288,165,F_TILE,9);
    u.title=label(u.info,"",12,8,18,F_ACC);
    u.body=label(u.info,"",12,36,14,F_TXT);
    lv_obj_set_width(u.body,266);
    lv_obj_set_style_text_line_space(u.body,3,0);
    u.err=label(u.info,"",12,80,14,F_SUB);
    lv_obj_set_width(u.err,266);
    lv_obj_t *foot=p2_box(root,0,223,480,49,F_TOP,0);
    p2_box(foot,0,0,480,1,F_EDGE,0);
    u.az=label(foot,"",7,4,14,F_TXT);
    u.down=p2_label(foot,"",18,F_WARM,27,-11);
    u.dop=p2_label(foot,"",14,F_TXT,182,-11);
    u.note=label(foot,"",7,25,14,F_SUB);
    u.built=1;
    sat_trk_open();
    sat_ui_update();
}

void sat_ui_closed(void)
{
    u.built=0;
    u.root=0;
    sat_trk_close();
}

static void hhmm(char *t, int size, int64_t ms)
{
    int32_t day_s = (int32_t)((ms / 1000) % 86400);

    lv_snprintf(t, size, "%02d:%02d", (int)(day_s / 3600), (int)(day_s / 60 % 60));
}

/* "up", "4m", "1h05" until @ms */
static void until(char *t, int size, int64_t ms, int64_t now)
{
    int32_t m = (int32_t)((ms - now + 59999) / 60000);

    if (m <= 0)
        lv_snprintf(t, size, tr(STR_SAT_NOW));
    else if (m < 60)
        lv_snprintf(t, size, "%dm", (int)m);
    else
        lv_snprintf(t, size, "%dh%02d", (int)(m / 60), (int)(m % 60));
}

/* 145.803.4 (MHz.kHz.100 Hz) */
static void freq(char *t, int size, uint32_t hz)
{
    lv_snprintf(t, size, "%u.%03u.%u", (unsigned)(hz / 1000000), (unsigned)(hz / 1000 % 1000),
                (unsigned)(hz / 100 % 10));
}

#define TLE_PATH SDP_IN_OLD(SDP_SAT_DIR "\\" SDP_SAT_TLE)

/* why there are no passes (SAT_ST_*), in @t if it needs a file's name */
static const char *state_text(int st, char *t, int size)
{
    switch (st) {
    case SAT_ST_READING: lv_snprintf(t, size, tr(STR_SAT_READING), TLE_PATH); return t;
    case SAT_ST_NOCARD:  return tr(STR_SAT_NO_SD_CARD);
    case SAT_ST_NOFILE:  lv_snprintf(t, size, tr(STR_SAT_NO_FILE), TLE_PATH); return t;
    case SAT_ST_TOOBIG:  lv_snprintf(t, size, tr(STR_SAT_TOO_LONG), SDP_SAT_TLE, SDP_SAT_SATS); return t;
    case SAT_ST_NOSATS:  lv_snprintf(t, size, tr(STR_SAT_NO_USABLE_SETS), SDP_SAT_TLE, SDP_SAT_SATS); return t;
    case SAT_ST_NOMEM:   return tr(STR_SAT_NOT_ENOUGH_MEMORY_CLOSE);
    case SAT_ST_NOTIME:  return tr(STR_SAT_NO_UTC_YET_PASSES);
    case SAT_ST_NOPLACE: return tr(STR_SAT_NO_GPS_FIX_AND);
    default:             return "";
    }
}

/* the task's note (SAT_NOTE_*), in @t if it needs a file's name */
static const char *note_text(int note, char *t, int size)
{
    switch (note) {
    case SAT_NOTE_AGE_OLD:      lv_snprintf(t, size, tr(STR_SAT_ELEMENTS_A_WEEK_OLD), SDP_SAT_TLE); return t;
    case SAT_NOTE_AGE_STALE:    return tr(STR_SAT_ELEMENTS_30_DAYS_OLD);
    case SAT_NOTE_AGE_FUTURE:   return tr(STR_SAT_ELEMENTS_AHEAD);
    case SAT_NOTE_NO_POSITION:  return tr(STR_SAT_NO_POSITION);
    case SAT_NOTE_NO_DOWNLINK:  lv_snprintf(t, size, tr(STR_SAT_TRACK_NO_DOWNLINK), SDP_SAT_SATS); return t;
    case SAT_NOTE_WAITING:      return tr(STR_SAT_TRACK_WAITING);
    case SAT_NOTE_OUT_OF_BAND:  return tr(STR_SAT_TRACK_OUT_OF_BAND);
    default:                    return "";
    }
}

static const char *place_name(int source)
{
    switch (source) {
    case SAT_POS_FIXED: return P2("固定位置","Fixed");
    case SAT_POS_MANUAL: return P2("手动坐标","Manual");
    case SAT_POS_SAVED: return P2("已存定位","Saved GPS");
    case SAT_POS_INPUT: return P2("已存坐标","Saved site");
    case SAT_POS_GRID: return P2("网格估算","Grid");
    default: return "GPS";
    }
}

static void show_details(const char *warning)
{
    char t[288],a[12],b[12],f[16];
    if(s.state!=SAT_ST_OK){
        lv_label_set_text(u.title,P2("卫星资料","Satellite data"));
        lv_label_set_text(u.body,warning);
        lv_label_set_text(u.err,s.state==SAT_ST_NOFILE?
                          P2("请先在电脑更新轨道文件和下行频率表，再关机插卡。",
                             "Update TLE.TXT and SATS.TXT on the card, then start again."):"");
        return;
    }
    const struct sat_row *r=s.sel_row>=0 && s.sel_row<s.n_rows?&s.rows[s.sel_row]:0;
    lv_label_set_text(u.err,"");
    lv_label_set_text(u.title,r?r->name:*s.sel_name?s.sel_name:P2("卫星过境","Passes"));
    if(!s.have_now){
        lv_label_set_text(u.body,*warning?warning:tr(STR_SAT_NO_PASS_IN_THE));
        return;
    }
    char pass[64],range[56];
    if(r){
        hhmm(a,sizeof a,r->aos_ms);
        hhmm(b,sizeof b,r->los_ms);
        lv_snprintf(pass,sizeof pass,tr(STR_SAT_AOS_LOS),a,(int)r->aos_az,b,(int)r->los_az);
    }else lv_snprintf(pass,sizeof pass,"%s",tr(STR_SAT_NO_PASS_IN_THE));
    int speed=s.rate_m_s<0?-s.rate_m_s:s.rate_m_s;
    lv_snprintf(range,sizeof range,tr(STR_SAT_KM_KM_S),(int)s.range_km,s.rate_m_s<0?"-":"+",speed/1000,speed%1000/10);
    if(s.sel_down_hz)freq(f,sizeof f,s.sel_down_hz);
    else lv_snprintf(f,sizeof f,"--");
    lv_snprintf(t,sizeof t,"%s\n%s\n%s %s %s\n%s %s\n%s  %s",
                pass,range,P2("下行","Down"),f,s.sel_down_hz?sat_list_mode_name(s.sel_mode):"",
                P2("位置","Position"),place_name(s.from_grid),
                "TLE",P2("仅跟踪接收频率","Receive only"));
    lv_label_set_text(u.body,t);
}

void sat_ui_update(void)
{
    char t[104],f[16],w[124];
    if(!u.built)return;
    sat_trk_get(&s);
    if(!u.dirty && !memcmp(&s,&shown,sizeof s))return;
    u.dirty=0;
    int ok=s.state==SAT_ST_OK;
    /* Remains visible even when the status line shows a stale TLE
     * or when the receiver has a saved site but no valid UTC yet. */
    struct saved_place site;
    int pos=ok?s.from_grid:p2_place_operating(&site);
    if (!ok) pos=pos==SITE_NONE?-1:pos==SITE_GPS?SAT_POS_LIVE:
        pos==SITE_SAVED?(site.origin==PLACE_MANUAL?SAT_POS_INPUT:SAT_POS_SAVED):
        site.origin==PLACE_MANUAL?SAT_POS_MANUAL:SAT_POS_FIXED;
    lv_label_set_text(u.source,pos<0?"--":place_name(pos));
    lv_obj_set_style_text_color(u.source,ui_c(pos==SAT_POS_LIVE?F_MINT:F_WARM),0);
    if(!ok||s.n_rows<=DISPLAY_ROWS)u.second=0;
    if(!ok)u.detail=0;
    const char *why=ok?note_text(s.note,w,sizeof w):state_text(s.state,w,sizeof w);
    int details=u.detail||!ok||!s.n_rows;
    reveal(u.list,!details);
    reveal(u.info,details);
    reveal(u.pager,ok&&s.n_rows>DISPLAY_ROWS&&!details);
    reveal(u.panel,ok&&s.n_rows);
    lv_label_set_text(u.number,u.second?"2/2":"1/2");
    lv_label_set_text(u.details,details?P2("列表","Passes"):P2("详情","Details"));
    if(s.now_ms>0){
        hhmm(f,sizeof f,s.now_ms);
        lv_snprintf(t,sizeof t,"%s %s",f,s.time_kind==SYNC_GPS?"GPS":s.time_kind==SYNC_MANUAL?"MAN":"NTP");
        lv_label_set_text(u.utc,t);
    }else lv_label_set_text(u.utc,"--:-- UTC");
    p2_fill(u.track,s.track?(s.tuning?0x103f38:F_DEEP):F_BTN,8);
    lv_label_set_text(u.track_lbl,s.preview?P2("预览","View"):s.track?(s.tuning?P2("跟踪中","Active"):P2("等待中","Armed")):tr(STR_SAT_TRACK));
    lv_obj_set_style_text_color(u.track_lbl,ui_c(s.track?F_MINT:ok?F_TXT:F_SUB),0);
    if(details)show_details(why);
    for(int i=0;i<DISPLAY_ROWS;i++){
        int n=i+u.second*DISPLAY_ROWS;
        int valid=ok && n<s.n_rows && n<SAT_ROWS;
        reveal(u.row[i],valid);
        if(!valid)continue;
        const struct sat_row *r=&s.rows[n];
        int active=n==s.sel_row;
        p2_fill(u.row[i],active?F_DEEP:F_TILE,7);
        p2_edge(u.row[i],active?F_ACC:F_TILE);
        lv_label_set_text(u.cell[i][0],r->name);
        if(r->up)lv_label_set_text(u.cell[i][1],tr(STR_SAT_UP));
        else{
            hhmm(t,sizeof t,r->aos_ms);
            lv_label_set_text(u.cell[i][1],t);
        }
        lv_snprintf(t,sizeof t,"%d°",(int)r->max_el);
        lv_label_set_text(u.cell[i][2],t);
        until(t,sizeof t,r->up?r->los_ms:r->aos_ms,s.now_ms);
        lv_label_set_text(u.cell[i][3],t);
        for(int j=0;j<COLS;j++){
            uint32_t color=active?F_ACC:F_TXT;
            if((j==1||j==3)&&r->up)color=F_MINT;
            if(j==0 && r->age>=SAT_AGE_STALE)color=F_WARM;
            lv_obj_set_style_text_color(u.cell[i][j],ui_c(color),0);
        }
    }
    if(ok&&s.have_now){
        int el=s.el_cdeg,az=s.az_cdeg,absel=el<0?-el:el;
        lv_snprintf(t,sizeof t,tr(STR_SAT_AZ_EL),az/100,az%100/10,el<0?"-":"",absel/100,absel%100/10);
        lv_label_set_text(u.az,t);
    }else lv_label_set_text(u.az,"AZ --     EL --");
    if(ok&&s.have_now&&s.heard_hz&&s.sel_down_hz){
        freq(f,sizeof f,s.heard_hz);
        lv_snprintf(t,sizeof t,"RX %s",f);
        lv_label_set_text(u.down,t);
        lv_snprintf(t,sizeof t,"%+d Hz",(int)((int32_t)s.heard_hz-(int32_t)s.sel_down_hz));
        lv_label_set_text(u.dop,t);
    }else{
        lv_label_set_text(u.down,"RX --");
        lv_label_set_text(u.dop,"-- Hz");
    }
    if(!ok){
        lv_label_set_text(u.note,P2("仅接收  ·  轨道目录 " SDP_OLD_HOME "/" SDP_SAT_DIR,"Receive only  ·  Orbit files in " SDP_OLD_HOME "/" SDP_SAT_DIR));
    }else if(s.preview){
        lv_label_set_text(u.note,s.preview==SAT_TIME_GRID?
            P2("预览  ·  请在 GPS 位置页保存坐标后再跟踪","Preview  ·  Save a site in GPS before tracking"):
            s.preview==SAT_TIME_MANUAL?
            P2("手动时间仅供预览  ·  跟踪需 GPS 或网络校时","Preview  ·  Sync via GPS or NTP to track"):
            s.preview==SAT_TIME_AGED?
            P2("网络时间已过期  ·  请重新校时","Preview  ·  NTP expired. Sync again"):
            P2("网络延迟高  ·  重新校时后可跟踪","Preview  ·  High delay. Sync again"));
    }else if(*why){
        lv_label_set_text(u.note,why);
    }else if(s.searched<s.loaded){
        lv_snprintf(t,sizeof t,tr(STR_SAT_SEARCHING_OF),s.searched,s.loaded);
        lv_label_set_text(u.note,t);
    }else if(!s.sel_down_hz && s.have_now){
        lv_snprintf(t,sizeof t,tr(STR_SAT_NO_DOWNLINK_LISTED),SDP_SAT_SATS);
        lv_label_set_text(u.note,t);
    }else{
        lv_snprintf(t,sizeof t,"%s  %s    ·    %s    ·    %s",s.sel_name,s.sel_down_hz?sat_list_mode_name(s.sel_mode):"",
                    place_name(s.from_grid),
                    s.track&&s.tuning?P2("下行多普勒跟踪","Doppler tracking"):P2("仅接收","Receive only"));
        lv_label_set_text(u.note,t);
    }
    lv_obj_set_style_text_color(u.note,ui_c(ok&&(*why||s.preview)?F_WARM:F_SUB),0);
    lv_obj_invalidate(u.sky);
    shown=s;
}
