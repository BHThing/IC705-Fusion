/* Choose the station position used by local tools. The sensor itself
 * never changes. A confirmation freezes both coordinates from one sample.
 * Saving runs on the SD owner, never in the touch callback. */
#include <string.h>
#include "p2_place_ui.h"
#include "p2_coord.h"
#include "p2.h"
#include "keys.h"
#include "dials.h"
#include "gps.h"

enum { CLOSED, OVERVIEW, EDIT, CHECK, REMOVE, WRITING };
enum { BACK=20, LIVE, FIXED, CAPTURE, MANUAL, CLEAR, ACCEPT, ERASE,
       LAT, LON, NORTH, SOUTH, EAST, WEST, ALL_CLEAR, REVIEW };
enum { IDLE, BUSY, DONE, FAILED };
enum { OK, BAD_LAT, BAD_LON, TOO_LONG, NO_FIX, NO_SITE, SAVED, WRITE_ERROR };
static struct saved_place pending;
static unsigned job;

static int put_place(struct settings *s,void *arg)
{
    s->place=*(const struct saved_place *)arg;
    return 1;
}

void p2_place_card(void)
{
    if (__atomic_load_n(&job,__ATOMIC_ACQUIRE)!=BUSY)
        return;
    unsigned result=FAILED;
    if (settings_ready() && !settings_held()) {
        struct saved_place old;
        SETTINGS_FIELD(place,&old);
        settings_update(put_place,&pending);
        if (!settings_save())
            result=DONE;
        else
            settings_update(put_place,&old);
    }
    __atomic_store_n(&job,result,__ATOMIC_RELEASE);
}

static struct {
    int page,want,previous,axis,replace,negative[2],msg;
    int refresh,live_seen;
    uint32_t last;
    char digits[2][COORD_CHARS];
    struct saved_place draft;
    lv_obj_t *root,*notice,*live,*live_grid,*capture;
    lv_obj_t *fields[2],*values[2],*sides[4],*side_text[4];
} u;

static const char *notice(void)
{
    switch (u.msg) {
    case BAD_LAT: return P2("纬度须在 0 到 90 之间","Latitude must be 0 to 90");
    case BAD_LON: return P2("经度须在 0 到 180 之间","Longitude must be 0 to 180");
    case TOO_LONG: return P2("最多六位小数","Up to 6 decimal places");
    case NO_FIX: return P2("没有有效定位，可手动输入","No fresh GPS fix. Enter coordinates manually.");
    case NO_SITE: return P2("请先保存坐标","Save a position first.");
    case SAVED: return P2("已保存到 SD 卡","Saved to SD card");
    case WRITE_ERROR: return P2("保存失败，请检查 SD 卡","Could not save. Check the SD card.");
    default: return u.page==EDIT ? P2("十进制度，最多六位小数","Decimal degrees, up to 6 places") :
            P2("GPS 无定位时，FT8 / FT4 和卫星使用已存坐标","FT8 / FT4 and satellite use saved coordinates without GPS");
    }
}

static void pair_text(char *dst,int n,const struct saved_place *p)
{
    char a[COORD_CHARS],b[COORD_CHARS];
    p2_coord_text(p->lat_e6,a);
    p2_coord_text(p->lon_e6,b);
    lv_snprintf(dst,n,"%s %s   %s %s",p->lat_e6<0?"S":"N",a,p->lon_e6<0?"W":"E",b);
}

static void post(const struct saved_place *value)
{
    if (__atomic_load_n(&job,__ATOMIC_ACQUIRE)==BUSY)
        return;
    pending=*value;
    __atomic_store_n(&job,BUSY,__ATOMIC_RELEASE);
    u.want=WRITING;
}

static void go_back(void)
{
    if (u.page==CHECK || u.page==REMOVE)
        u.want=u.previous;
    else if (u.page==EDIT)
        u.want=OVERVIEW;
    else
        u.want=CLOSED;
    u.msg=OK;
}

static void start_edit(void)
{
    struct saved_place p;
    memset(u.digits,0,sizeof u.digits);
    u.negative[0]=u.negative[1]=0;
    if (p2_place_saved(&p) || p2_place_live(&p)) {
        p2_coord_text(p.lat_e6,u.digits[0]);
        p2_coord_text(p.lon_e6,u.digits[1]);
        u.negative[0]=p.lat_e6<0;
        u.negative[1]=p.lon_e6<0;
    }
    u.axis=0;
    u.replace=1;
    u.want=EDIT;
}

static void review(void)
{
    struct saved_place p={0};
    for (int i=0;i<2;i++) {
        int32_t *v=i?&p.lon_e6:&p.lat_e6;
        if (!p2_coord_parse(u.digits[i],i,u.negative[i],v)) {
            u.axis=i;
            u.replace=0;
            u.msg=i?BAD_LON:BAD_LAT;
            return;
        }
    }
    p.signature=PLACE_SIGNATURE;
    p.origin=PLACE_MANUAL;
    p.use_fixed=PLACE_FIXED;
    u.draft=p;
    u.previous=EDIT;
    u.want=CHECK;
}

static void digit(int id)
{
    char *t=u.digits[u.axis];
    if (u.replace && id!=ERASE)
        t[0]=0;
    u.replace=0;
    int n=(int)strlen(t);
    if (id==ERASE) {
        if (n) t[n-1]=0;
        return;
    }
    const char *dot=strchr(t,'.');
    if (id==10 && dot)
        return;
    if (dot && (t+n-dot)>6) {
        u.msg=TOO_LONG;
        return;
    }
    if (!dot && n>=3 && id!=10) {
        u.msg=u.axis?BAD_LON:BAD_LAT;
        return;
    }
    if (id==10 && !n)
        t[n++]='0';
    if (n<COORD_CHARS-1) {
        t[n++]=id==10?'.':(char)('0'+id);
        t[n]=0;
    }
}

static void choose(int id)
{
    struct saved_place old;
    if (u.page!=u.want || !u.page)
        return;
    u.refresh=1;
    u.msg=OK;
    if (id==BACK) {
        go_back();
        return;
    }
    if (u.page==EDIT) {
        if (id==LAT || id==LON) {
            u.axis=id==LON;
            u.replace=1;
        } else if (id>=NORTH && id<=WEST) {
            int axis=id>=EAST;
            if (axis!=u.axis)
                u.replace=1;
            u.axis=axis;
            u.negative[axis]=(id==SOUTH || id==WEST);
        } else if (id==ALL_CLEAR) {
            u.digits[u.axis][0]=0;
            u.replace=0;
        } else if (id==REVIEW) {
            review();
        } else if ((id>=0 && id<=10) || id==ERASE) {
            digit(id);
        }
        return;
    }
    if (u.page==OVERVIEW) {
        int saved=p2_place_saved(&old);
        if (id==CAPTURE) {
            if (!p2_place_live(&u.draft)) {
                u.msg=NO_FIX;
                return;
            }
            u.draft.use_fixed=PLACE_FIXED;
            u.previous=OVERVIEW;
            u.want=CHECK;
        } else if (id==MANUAL) {
            start_edit();
        } else if (id==CLEAR && saved) {
            u.draft=old;
            u.previous=OVERVIEW;
            u.want=REMOVE;
        } else if (id==LIVE || id==FIXED) {
            if (id==FIXED && !saved)
                u.msg=NO_SITE;
            else if (saved && !!old.use_fixed!=(id==FIXED)) {
                old.use_fixed=id==FIXED ? PLACE_FIXED : 0;
                post(&old);
            }
        }
        return;
    }
    if (id==ACCEPT && (u.page==CHECK || u.page==REMOVE)) {
        if (u.page==REMOVE)
            u.draft=(struct saved_place){0};
        post(&u.draft);
    }
}

static void on_choice(lv_event_t *e)
{
    choose(P2_ID(e));
}

static lv_obj_t *btn(lv_obj_t *p,int x,int y,int w,int h,int id,const char *label,int px,uint32_t bg)
{
    return p2_button(p,x,y,w,h,bg,label,px,bg==F_ACC?F_INK:bg==F_DEEP?F_ACC:F_TXT,on_choice,id);
}

static void head(const char *title)
{
    lv_obj_t *bar=p2_box(u.root,0,0,480,42,F_TOP,0);
    p2_box(bar,0,41,480,1,F_EDGE,0);
    p2_icon(btn(bar,0,0,46,41,BACK,0,0,F_TOP),&p2_ic_back,0,0,F_TXT);
    lv_obj_align(p2_label(bar,title,18,F_TXT,0,0),LV_ALIGN_LEFT_MID,52,0);
}

static void draw_overview(void)
{
    struct saved_place p;
    int saved=p2_place_saved(&p),fixed=saved && p.use_fixed;
    head(P2("位置设置","Position"));
    if (saved)
        btn(u.root,368,3,106,35,CLEAR,P2("清除坐标","Clear saved"),14,F_BTN);
    btn(u.root,8,47,229,37,LIVE,P2("实时 GPS","Live GPS"),16,fixed?F_TILE:F_ACC);
    btn(u.root,243,47,229,37,FIXED,P2("固定位置","Fixed position"),16,fixed?F_ACC:F_TILE);
    for (int i=0;i<2;i++) {
        lv_obj_t *row=p2_box(u.root,8,89+47*i,464,43,F_TILE,6);
        p2_label(row,i?P2("固定","Saved"):"GPS",14,F_SUB,-194,0);
        char s[44]={0},grid[7]={0};
        if (i && saved) {
            pair_text(s,sizeof s,&p);
            p2_coord_grid(p.lat_e6,p.lon_e6,grid);
        }
        lv_obj_t *v=p2_label(row,i?(saved?s:P2("尚未设置","Not set")):"",16,
                             i==!!fixed?F_TXT:F_SUB,-4,0);
        lv_obj_t *g=p2_label(row,grid,14,i==!!fixed?F_MINT:F_SUB,189,0);
        if (!i) {
            u.live=v;
            u.live_grid=g;
        }
    }
    u.capture=btn(u.root,8,186,229,45,CAPTURE,0,0,F_DEEP);
    p2_icon(u.capture,&p2_ic_gps,-77,0,F_ACC);
    p2_label(u.capture,P2("保存当前位置","Save current GPS"),16,F_TXT,17,0);
    btn(u.root,243,186,229,45,MANUAL,P2("手动输入经纬度","Enter coordinates"),16,F_DEEP);
    u.notice=p2_label(u.root,"",14,F_SUB,0,115);
    u.live_seen=-1;
}

static void draw_edit(void)
{
    head(P2("手动输入经纬度","Enter coordinates"));
    btn(u.root,363,3,111,35,ALL_CLEAR,P2("清空本项","Clear field"),14,F_BTN);
    for (int i=0;i<2;i++) {
        int y=47+77*i;
        u.fields[i]=btn(u.root,7,y,227,71,i?LON:LAT,0,0,F_TILE);
        lv_obj_align(p2_label(u.fields[i],i?P2("经度","Longitude"):P2("纬度","Latitude"),
                             14,F_SUB,0,0),LV_ALIGN_TOP_LEFT,11,6);
        u.values[i]=p2_label(u.fields[i],"",22,F_TXT,0,0);
        lv_obj_align(u.values[i],LV_ALIGN_BOTTOM_LEFT,11,-7);
        for (int j=0;j<2;j++) {
            int k=2*i+j;
            const char *z=k==0?P2("北 N","N"):k==1?P2("南 S","S"):k==2?P2("东 E","E"):P2("西 W","W");
            u.sides[k]=btn(u.root,165,y+3+33*j,65,32,NORTH+k,0,0,F_BTN);
            u.side_text[k]=p2_label(u.sides[k],z,14,F_TXT,0,0);
        }
    }
    u.notice=p2_label(u.root,"",14,F_SUB,-119,73);
    btn(u.root,7,224,227,42,REVIEW,P2("核对坐标","Review"),16,F_ACC);
    for (int i=0;i<12;i++) {
        int id=i<9?i+1:i==9?10:i==10?0:ERASE;
        char key[2]={id==10?'.':(char)('0'+id),0};
        lv_obj_t *b=btn(u.root,241+(i%3)*78,47+(i/3)*56,73,50,id,
                        id==ERASE?0:key,22,id==ERASE?F_DEEP:F_TILE);
        if (id==ERASE)
            p2_icon(b,&p2_ic_back,0,0,F_ACC);
    }
}

static void draw_check(void)
{
    int clear=u.page==REMOVE;
    head(clear?P2("清除固定坐标","Clear fixed position"):P2("核对坐标","Review position"));
    char a[COORD_CHARS],b[COORD_CHARS],g[7];
    p2_coord_text(u.draft.lat_e6,a);
    p2_coord_text(u.draft.lon_e6,b);
    p2_coord_grid(u.draft.lat_e6,u.draft.lon_e6,g);
    lv_obj_t *card=p2_box(u.root,8,50,464,117,F_TILE,9);
    p2_label(card,u.draft.origin==PLACE_CAPTURE ? P2("GPS 定位","GPS fix") :
             P2("手动输入","Manual"),16,F_SUB,-139,-34);
    p2_label(card,g,18,F_MINT,139,-34);
    p2_box(card,14,42,436,1,F_EDGE,0);
    char t[48];
    lv_snprintf(t,sizeof t,"%s %s    %s %s",u.draft.lat_e6<0?"S":"N",a,u.draft.lon_e6<0?"W":"E",b);
    p2_label(card,t,22,F_TXT,0,19);
    const char *tip=clear?P2("清除后将使用实时 GPS","Clearing switches back to live GPS.") :
        P2("保存后使用固定位置，替换原坐标","This replaces the saved position and selects Fixed.");
    p2_label(u.root,tip,16,clear?F_RED:F_SUB,0,54);
    btn(u.root,8,218,191,47,BACK,P2("取消","Cancel"),16,F_BTN);
    lv_obj_t *save=btn(u.root,205,218,267,47,ACCEPT,0,0,clear?F_RED:F_ACC);
    p2_label(save,clear?P2("确认清除","Clear position"):P2("保存并使用","Save and use"),18,F_INK,0,0);
}

static void redraw(void)
{
    if (u.root)
        lv_obj_delete(u.root);
    u.root=u.notice=0;
    u.page=u.want;
    if (!u.page)
        return;
    u.root=p2_box(lv_layer_top(),0,0,480,272,F_BG,0);
    lv_obj_add_flag(u.root,LV_OBJ_FLAG_CLICKABLE);
    if (u.page==OVERVIEW)
        draw_overview();
    else if (u.page==EDIT)
        draw_edit();
    else if (u.page==CHECK || u.page==REMOVE)
        draw_check();
    else
        p2_label(u.root,P2("正在保存到 SD 卡","Saving to SD card"),18,F_ACC,0,0);
    u.refresh=1;
}

void p2_place_open(void)
{
    if (u.page || u.want)
        return;
    u.want=__atomic_load_n(&job,__ATOMIC_ACQUIRE)==BUSY ? WRITING : OVERVIEW;
    u.msg=OK;
}

void p2_place_close(void)
{
    if (u.root)
        lv_obj_delete(u.root);
    memset(&u,0,sizeof u);
}

void p2_place_tick(void)
{
    if (!u.want && !u.page)
        return;
    unsigned result=__atomic_load_n(&job,__ATOMIC_ACQUIRE);
    if (u.want==WRITING && result!=BUSY) {
        u.page=WRITING;                 /* also rebuild after a sub-frame SD write */
        u.msg=result==DONE?SAVED:WRITE_ERROR;
        u.want=OVERVIEW;
        u.refresh=1;
        __atomic_store_n(&job,IDLE,__ATOMIC_RELEASE);
    }
    if (u.want!=u.page)
        redraw();
    if (u.page==OVERVIEW && (u.refresh || lv_tick_get()-u.last>=500u)) {
        struct saved_place live;
        char s[44],grid[7]={0};
        int valid=p2_place_live(&live);
        u.last=lv_tick_get();
        if (valid) {
            pair_text(s,sizeof s,&live);
            p2_coord_grid(live.lat_e6,live.lon_e6,grid);
        }
        lv_label_set_text(u.live,valid?s:gps_wanted()?P2("等待有效定位","Waiting for a fix"):P2("GPS 已关闭","GPS off"));
        lv_label_set_text(u.live_grid,grid);
        if (valid!=u.live_seen) {
            u.live_seen=valid;
            lv_obj_set_style_opa(u.capture,valid?LV_OPA_COVER:LV_OPA_50,0);
        }
    }
    if (!u.refresh)
        return;
    u.refresh=0;
    if (u.notice) {
        lv_label_set_text(u.notice,notice());
        lv_obj_set_style_text_color(u.notice,ui_c(u.msg==SAVED?F_MINT:u.msg?F_WARM:F_SUB),0);
    }
    if (u.page==EDIT) {
        for (int i=0;i<2;i++) {
            lv_obj_set_style_border_width(u.fields[i],u.axis==i?2:0,0);
            lv_obj_set_style_border_color(u.fields[i],ui_c(u.msg==BAD_LAT+i?F_WARM:F_ACC),0);
            lv_label_set_text(u.values[i],*u.digits[i]?u.digits[i]:"--");
            lv_obj_set_style_text_color(u.values[i],ui_c(u.axis==i?F_ACC:F_TXT),0);
            for (int j=0;j<2;j++) {
                int k=2*i+j,selected=u.negative[i]==j;
                p2_fill(u.sides[k],selected?F_ACC:F_BTN,6);
                lv_obj_set_style_text_color(u.side_text[k],ui_c(selected?F_INK:F_TXT),0);
            }
        }
    }
}

int p2_place_input(const struct input_event *e)
{
    if (!u.page && !u.want)
        return 0;
    if (e->type==INPUT_KEY && e->id==KEY_EXIT) {
        if (e->value) choose(BACK);
        return 1;
    }
    if (e->type==INPUT_DIAL && (e->id==DIAL_MAIN || e->id==DIAL_MULTI)) {
        if (u.page==EDIT && e->value)
            choose(e->value>0?LON:LAT);
        return 1;
    }
    if (e->type==INPUT_KEY && e->id==KEY_MULTI_PUSH) {
        if (e->value && u.page==EDIT) choose(REVIEW);
        return 1;                       /* saving needs explicit confirmation */
    }
    return 0;
}
