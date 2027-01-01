/* IC-705 Fusion P2.6. All LVGL operations are in the GUI task.
 * QUICK, the legacy panel and the map use the same receiver and history.
 * No dialing or page selection can send anything. */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "p2_tools.h"
#include "p2.h"
#include "p2_gate.h"
#include "p2_mail.h"
#include "shackbox_map.h"
#include "utc_clock.h"
#include "p2_coord.h"
#include "menu_ui.h"
#include "aprs_tx.h"
#include "dig_cfg2.h"
#include "dials.h"
#include "keys.h"
#include "radio.h"
#include "tx_guard.h"
#include "txfreq.h"
#include "entry.h"
#include "popup.h"
#include "lib.h"

enum page_id { RX,STATIONS,MESSAGES,SETUP,IGATE,SERVICES,DETAIL,COMPOSE,BEACON,ASK,OUTBOX,RECEIPT,MAILTOOLS,PAD,ALERTS };
enum act { BACK=1,SHOW_RX,SHOW_STA,SHOW_MSG,SHOW_MAP,SHOW_SETUP,SHOW_GATE,SHOW_SERV,
    SHOW_LEGACY,SHOW_WIFI,SHOW_GPS,SHOW_BCN,SHOW_POS,LIST_PREV,LIST_NEXT,FILTER,SORT,
    SOURCE,NEW,REPLY,DEST,TEXT,RAW,BIND,RX_EN,MANUAL,CALL,PASS,RFUSER,NET,RETRY,SERVER,
    NEAR,RADIUS,UPLOAD,POST,AUTO,FORGET,SEND,OK,OFF,MIN10,MIN30,MIN60,SHOW_OUT,SHOW_TOOLS,ACK,AGAIN,REPEAT,WITHDRAW,
    CLEAR_SENT,CHANGE_CASE,DEL,TYPE_OK,SHOW_ALERT,UNREAD,POS_ALERT,DUR=70,ROW=80,CHAR_KEY=120 };
#define CAPS (P2_RF_ROWS+P2_IS_ROWS)
struct item { uint32_t seq;int32_t metres;char call[AX_CALL];uint8_t net,idx; };
struct level {uint8_t page,cursor;};
static struct {
    lv_obj_t *root;
    void (*back)(void);
    struct p2_gate_info state;
    struct item list[CAPS];
    struct ax_packet detail,scratch;
    struct level trail[8];
    int page,depth,draw,sel,n,source,filter,sort,raw,ask,editor,main,multi,active,interval;
    uint32_t listed[2],drawn;
    char to[10],msg[MAIL_LEN+1],edit[MAIL_LEN+1];
    struct mail_view mail;
    uint32_t key,shown[MAIL_ROWS];
    int gate,lower;
} h;
static struct { uint32_t when,hz;uint8_t ready;char to[10],msg[25],from[12]; } one;
static void handle(int action);
static void clicked(lv_event_t *e) {handle(P2_ID(e));}
static void key(int x,int y,int w,int ht,int id,const char *s,int on)
{
    p2_button(h.root,x,y,w,ht,on?F_DEEP:F_BTN,s,16,on?F_ACC:F_TXT,clicked,id);
}
static lv_obj_t *line(lv_obj_t *parent,int x,int y,int w,const char *s,int px,uint32_t c)
{
    lv_obj_t *o=p2_label(parent,s,px,c,0,0);
    lv_label_set_long_mode(o,LV_LABEL_LONG_DOT);
    lv_obj_set_size(o,w,p2_font(px)->line_height);
    lv_obj_set_style_text_align(o,LV_TEXT_ALIGN_LEFT,0);
    lv_obj_align(o,LV_ALIGN_TOP_LEFT,x,y);
    return o;
}
static void label(int x,int y,int w,const char *s,int px,uint32_t color)
{
    line(h.root,x,y,w,s,px,color);
}
static void tile(int i,int id,const char *title,const char *value,int active)
{
    int x=5+i%2*238,y=39+i/2*59;
    lv_obj_t *b=p2_button(h.root,x,y,232,55,active?F_DEEP:F_TILE,0,16,F_TXT,clicked,id);
    line(b,10,3,214,title,14,active?F_ACC:F_SUB);
    line(b,10,22,214,value,18,active?F_MINT:F_TXT);
}
static void bar(int a,const char *s,int b,const char *t,int c,const char *u)
{
    key(5,225,114,42,a,s,0); key(124,225,114,42,b,t,0);key(243,225,114,42,c,u,0);
    key(362,225,113,42,BACK,P2("返回","Back"),1);
}
static const char *phase(void)
{
    switch (h.state.phase) {
    case IG_WIFI:return P2("等待 WLAN","Waiting for Wi-Fi");
    case IG_DNS:return P2("解析服务器","DNS lookup");
    case IG_CONNECT:return P2("连接中","Connecting");
    case IG_LOGIN:return P2("正在登录","Signing in");
    case IG_RX:return P2("只读","Read only");
    case IG_OK:return P2("已验证","Verified");
    case IG_DENIED:return P2("验证失败","Login failed");
    case IG_RETRY:return P2("等待重连","Reconnecting");
    default:return P2("未连接","Offline");
    }
}
static const char *monitor(void)
{
    if (h.state.read_error) return P2("内存不足","Low memory");
    if (!h.state.cfg.hz) return P2("未绑定","Unbound");
    if (!h.state.cfg.rx) return P2("关闭","Off");
    return h.state.watch?P2("接收中","Receiving"):P2("已暂停","Paused");
}
static const char *toggle(int on) {return on?P2("开","On"):P2("关","Off");}
static void frequency(char *s,unsigned hz)
{
    if (!hz) {strcpy(s,"---");return;}
    lv_snprintf(s,22,"%u.%03u.%02u",hz/1000000,hz/1000%1000,hz/10%100);
}
static void fail(int rc)
{
    const char *t;
    switch (rc) {
    case G_GOOD:return;
    case G_FM_FIRST:t=P2("请先调到本地 APRS 的 FM 频率","Tune to local APRS in FM first");break;
    case G_NO_CALL:t=P2("请设置有效呼号和 SSID","Set a valid call and SSID");break;
    case G_BAD_PASS:t=P2("验证码应为 0 至 32767","Use a passcode from 0 to 32767");break;
    case G_NEED_VERIFY:t=P2("需要已验证的 APRS-IS 连接","Verified APRS-IS login required");break;
    case G_NEED_POSITION:t=P2("需要 GPS 定位或选用固定坐标","Select a fixed site or get a GPS fix");break;
    case G_NOT_BOUND:t=P2("请在绑定的 FM 频率启用接收","Enable RX on the bound FM channel");break;
    case G_COOLDOWN:t=P2("位置发布间隔至少 60 秒","Wait 60 s between position posts");break;
    case G_RF_ID:t=P2("射频与网络呼号及 SSID 要相同","RF and IS calls with SSID must match");break;
    case G_NO_MEM:t=P2("内存不足，请关闭其他应用","Low memory. Close other apps");break;
    case G_BUSY:t=P2("请求处理中","Request pending");break;
    default:t=P2("设置未就绪或数值无效","Not ready or invalid value");
    }
    menu_ui_note(t);
}
static void set(int op,int v)
{
    int rc=p2_gate_control(op,v);
    h.draw=1;
    if (rc) fail(rc);
    else if (op==G_POST) menu_ui_note(P2("位置已排队，查看发布计数","Position queued. Check Posts"));
}
static void open_page(int target)
{
    if (h.page==target) return;
    h.main=h.multi=0;
    /* Page tabs can point back to a parent. Do not accumulate a cycle
     * such as RX -> Setup -> RX -> Setup on the hardware EXIT key. */
    for (int i=h.depth-1;i>=0;i--) if (h.trail[i].page==target) {
        h.depth=i;h.page=target;h.sel=h.trail[i].cursor;h.raw=0;h.draw=1;
        return;
    }
    if (h.depth<8) h.trail[h.depth++]=(struct level){(uint8_t)h.page,(uint8_t)h.sel};
    else h.depth=0;
    h.page=target;h.sel=h.raw=0;h.draw=1;
}
static void leave(void)
{
    h.main=h.multi=0;
    if (h.depth) {
        struct level v=h.trail[--h.depth];
        h.page=v.page;h.sel=v.cursor;h.draw=1;
    } else h.back();
}
static const char *source_name(void)
{
    return h.source==0?"RF":h.source==1?"APRS-IS":h.source==3?P2("本台","Mine"):"RF + IS";
}
static void stamp(uint32_t sec,char *date,char *clock)
{
    static const int months[]={31,28,31,30,31,30,31,31,30,31,30,31};
    if (!sec) {strcpy(date,"----/--/--");strcpy(clock,"--:--:--");return;}
    int year=1970,mo=0,n=(int)(sec/86400);
    for (;;) {
        int leap=year%4==0 && (year%100 || year%400==0);
        if (n>=365+leap) {n-=365+leap;year++;continue;}
        while (n>=months[mo]+(mo==1 && leap)) {
            n-=months[mo]+(mo==1 && leap);mo++;
        }
        break;
    }
    lv_snprintf(date,14,"%04d-%02d-%02d",year,mo+1,n+1);
    lv_snprintf(clock,14,"%02u:%02u:%02u",sec/3600%24,sec/60%60,sec%60);
}
static void distance(const struct ax_packet *p,char *s)
{
    int m=p->metres;
    if (m<0) {strcpy(s,"--");return;}
    if (m<1000) lv_snprintf(s,30,"%d m  %03d°",m,(int)p->bearing);
    else lv_snprintf(s,30,"%d.%d km  %03d°",m/1000,m/100%10,(int)p->bearing);
}
/* RX Alert lives on the ordinary FM screen. It never acquires the modem
 * or arms TX. Copy the selected letter before showing it, so even a full
 * ring cannot change the call behind a Reply tap. */
enum { A_VIEW=1,A_REPLY,A_MAP,A_POS,A_MSG,A_LIST,A_READ };
static const uint8_t durations[6]={10,15,30,0,5,0};
static struct {
    lv_obj_t *button,*legend,*frame,*timer;
    uint32_t at,closed,activity;
    struct ax_packet card;
    int id,style,tick,last,armed,lease;
} alert;
static void tip(int which);
static void coords(char *s,int32_t lat,int32_t lon);
static void alert_close(void)
{
    alert.id=0;alert.frame=alert.timer=0;alert.closed=lv_tick_get();
}
static void notice_action(lv_event_t *e)
{
    if (!alert.id || ui_popup_id()!=alert.id) return;
    int a=P2_ID(e);
    ui_popup_close();
    if (a==A_POS || a==A_MSG) {tip(a==A_MSG?NOTICE_MSG:NOTICE_POS);return;}
    if (a==A_MAP) {
        p2_map_target(alert.card.lat,alert.card.lon,alert.card.call);
        menu_ui_launch(P_MAP,0);return;
    }
    if (a==A_LIST) {menu_ui_launch(P_APRS_PLUS,"mine");return;}
    if (!alert.card.located) p2_gate_unread(alert.card.seq,0);
    if (a!=A_READ) menu_ui_launch(P_APRS_PLUS,a==A_REPLY?"reply-alert":"read-alert");
}
static void envelope(lv_event_t *e)
{
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e),&a);
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);d.color=ui_c(F_ACC);d.width=2;
    d.p1.x=a.x1+19;d.p1.y=a.y1+15;
    for (int k=0;k<2;k++) {
        d.p2.x=k?a.x2-2:a.x1+2;d.p2.y=a.y1+3;
        lv_draw_line(lv_event_get_layer(e),&d);
    }
}
static void compass(lv_event_t *e)
{
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e),&a);
    lv_layer_t *layer=lv_event_get_layer(e);
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    int x=a.x1+42,y=a.y1+42;
    for (int i=0;i<360;i+=30) {
        int dx=lv_trigo_sin(i),dy=-lv_trigo_cos(i);
        d.color=ui_c(i?F_SUB:F_ACC);d.width=i%90?1:2;
        d.p1.x=x+dx*39/LV_TRIGO_SIN_MAX;d.p1.y=y+dy*39/LV_TRIGO_SIN_MAX;
        d.p2.x=x+dx*34/LV_TRIGO_SIN_MAX;d.p2.y=y+dy*34/LV_TRIGO_SIN_MAX;
        lv_draw_line(layer,&d);
    }
    if (alert.card.metres<=0) return;
    int dx=lv_trigo_sin(alert.card.bearing),dy=-lv_trigo_cos(alert.card.bearing);
    d.width=3;d.color=ui_c(0xff5353);
    d.p1.x=x+dx*30/LV_TRIGO_SIN_MAX;d.p1.y=y+dy*30/LV_TRIGO_SIN_MAX;
    for (int k=-1;k<=1;k++) {
        int l=k?18:-12;
        d.p2.x=x+(dx*l+dy*k*7)/LV_TRIGO_SIN_MAX;
        d.p2.y=y+(dy*l-dx*k*7)/LV_TRIGO_SIN_MAX;
        lv_draw_line(layer,&d);
    }
}
static void notice_key(int x,int a,const char *s,int on)
{
    p2_button(alert.frame,x,182,97,41,on?F_DEEP:F_BTN,s,16,on?F_ACC:F_TXT,notice_action,a);
}
static void tip(int which)
{
    struct ax_packet *p=&alert.card;
    struct p2_gate_info state;
    p2_gate_read(&state);
    if (ui_popup_is_open() || menu_ui_is_open() || radio_tx.on ||
        !p2_gate_notice(which,p)) return;
    int location=p->located,auto_window=which==NOTICE_AUTO;
    unsigned sel=state.cfg.alert&G_SECS;
    alert.lease=auto_window && sel<6?durations[sel]:0;
    alert.at=lv_tick_get();alert.tick=alert.last=-1;
    lv_obj_t *box=alert.frame=ui_popup_open(28,20,424,232,"",alert_close);
    alert.id=ui_popup_id();
    p2_fill(box,0x04090f,10);p2_edge(box,0x8292a2);
    lv_obj_set_style_bg_grad_dir(box,LV_GRAD_DIR_NONE,0);
    ui_popup_place_return(322,182,92,41);
    p2_box(box,6,6,412,30,F_TOP,5);
    char s[120],date[14],clock[14];
    stamp(p->utc,date,clock);
    line(box,14,9,140,location?P2("APRS 位置","APRS Position"):P2("APRS 来信","APRS Message"),16,F_ACC);
    line(box,155,9,78,p->net?"APRS-IS":"RF",16,p->net?F_BLUE:F_MINT);
    lv_snprintf(s,sizeof s,"%s UTC",clock);
    line(box,234,10,125,s,14,F_SUB);
    alert.timer=line(box,367,9,45,"",16,F_WARM);
    if (location) {
        struct saved_place site;
        int source=p2_place_operating(&site);
        p->metres=-1;
        if (source) {
            p->metres=(int32_t)sbx_map_distance_m(site.lat_e6,site.lon_e6,p->lat,p->lon);
            p->bearing=(int16_t)sbx_map_bearing_deg(site.lat_e6,site.lon_e6,p->lat,p->lon);
        }
        lv_obj_t *dial=p2_box(box,32,42,84,84,F_TILE,42);
        p2_edge(dial,F_EDGE);lv_obj_add_event_cb(dial,compass,LV_EVENT_DRAW_MAIN,0);
        if (p->metres<=0) p2_label(dial,"--",16,F_SUB,0,0);
        distance(p,s);
        line(box,12,128,140,s,14,F_TXT);
        line(box,36,149,110,source==SITE_GPS?"GPS":source==SITE_FIXED?P2("固定","Fixed"):
             source?P2("保存点","Saved"):P2("无定位","No fix"),14,source?F_MINT:F_WARM);
        lv_snprintf(s,sizeof s,"%s    %s",p->call,p->symbol);
        line(box,151,40,260,s,22,F_TXT);
        coords(s,p->lat,p->lon);
        line(box,151,72,263,s,14,F_ACC);
        lv_obj_t *text=line(box,151,98,256,p->comment[0]?p->comment:"--",16,F_SUB);
        lv_label_set_long_mode(text,LV_LABEL_LONG_WRAP);lv_obj_set_height(text,73);
    } else {
        lv_obj_t *env=p2_box(box,13,44,38,28,F_DEEP,5);
        p2_edge(env,F_ACC);
        lv_obj_add_event_cb(env,envelope,LV_EVENT_DRAW_MAIN,0);
        line(box,59,40,160,p->call,22,F_TXT);
        lv_snprintf(s,sizeof s,"→ %s   %s%s",p->to,p->number[0]?"#":"",p->number);
        line(box,222,47,190,s,14,F_ACC);
        lv_obj_t *text=line(box,14,79,394,p->comment,18,F_TXT);
        lv_label_set_long_mode(text,LV_LABEL_LONG_WRAP);lv_obj_set_height(text,92);
    }
    notice_key(10,A_VIEW,P2("详情","Details"),1);
    if (location) notice_key(114,A_MAP,P2("地图","Map"),0);
    else if (!p->net) notice_key(114,A_REPLY,P2("回复","Reply"),0);
    else notice_key(114,A_LIST,P2("收件箱","Inbox"),0);
    if (location && state.local) notice_key(218,A_MSG,P2("来信","Message"),0);
    else if (!location && state.location) notice_key(218,A_POS,P2("位置","Position"),0);
    else notice_key(218,location?A_LIST:A_READ,location?P2("收件箱","Inbox"):P2("已读","Read"),0);
}
static void badge_tap(lv_event_t *e)
{
    (void)e;
    if (alert.armed) tip(NOTICE_TAP);
}
void p2_alert_create(lv_obj_t *screen)
{
    /* The original 401,101 touch hits Fusion's VFO / step control.
     * Reserve a separate area immediately above it, including EXPD. */
    alert.button=p2_button(screen,390,24,84,26,F_DEEP,0,0,0,badge_tap,0);
    alert.legend=p2_label(alert.button,"",16,F_ACC,0,0);
    lv_obj_add_flag(alert.button,LV_OBJ_FLAG_HIDDEN);
    alert.style=-1;alert.armed=0;
}
int p2_alert_input(const struct input_event *e)
{
    if (e->type==INPUT_DIAL || e->type==INPUT_TOUCH || (e->type==INPUT_KEY && e->value))
        alert.activity=lv_tick_get();
    if (!alert.id || ui_popup_id()!=alert.id || e->type==INPUT_TOUCH) return 0;
    if (e->type==INPUT_KEY && e->id==KEY_EXIT) {
        if (e->value) ui_popup_close();
        return 1;
    }
    if ((e->type==INPUT_DIAL && (e->id==DIAL_MAIN || e->id==DIAL_MULTI)) ||
         (e->type==INPUT_KEY && e->value)) ui_popup_close();
    return 0; /* keep the original action of all other hardware controls */
}
void p2_alert_update(int idle)
{
    struct p2_gate_info state;
    p2_gate_read(&state);
    uint32_t now=lv_tick_get();
    int live=idle && !radio_tx.on && !radio_ptt_held() && radio.mode==RADIO_FM &&
        (!radio_want_hz || radio_want_hz==radio.hz) &&
        (radio_want_mode<0 || radio_want_mode==RADIO_FM) &&
        (state.watch || (state.local && (!state.cfg.rx || state.connect)));
    int style=!live || (!state.local && !state.location)?0:
              state.unread?10+state.unread:state.location?1:2;
    if (alert.button && style!=alert.style) {
        alert.style=style;
        if (style) {
            char s[30];
            if (state.unread) lv_snprintf(s,sizeof s,"▶ %s %u",P2("未读","MSG"),state.unread);
            else lv_snprintf(s,sizeof s,"▶ %s",state.location?"APRS":"MSG");
            lv_label_set_text(alert.legend,s);
            lv_obj_set_style_text_color(alert.legend,ui_c(state.unread?F_WARM:F_ACC),0);
            p2_fill(alert.button,state.unread?0x493514:F_DEEP,6);
            lv_obj_remove_flag(alert.button,LV_OBJ_FLAG_HIDDEN);
        } else lv_obj_add_flag(alert.button,LV_OBJ_FLAG_HIDDEN);
    }
    alert.armed=live;
    if (alert.id) {
        int n=(int)(now-alert.at);
        if (!live || (alert.lease && (uint32_t)(now-alert.at)>=(unsigned)alert.lease*1000u)) {
            ui_popup_close_id(alert.id);return;
        }
        if (ui_popup_id()!=alert.id) return;
        int pulse=(n/100)%16;
        if (pulse!=alert.last) {
            alert.last=pulse;
            unsigned v=(unsigned)(pulse>8?16-pulse:pulse);
            lv_obj_set_style_border_color(alert.frame,ui_c(0x456479+v*0x041011),0);
        }
        if (alert.lease && n/1000!=alert.tick) {
            alert.tick=n/1000;
            lv_label_set_text_fmt(alert.timer,"%d s",alert.lease-alert.tick);
        }
        return;
    }
    if (live && (state.pend&1 || (state.pend&2 && state.cfg.alert&G_POSITION)) &&
        !ui_popup_is_open() && now-alert.closed>1250u && now-alert.activity>700u &&
        !lv_indev_active()) {
        for (lv_indev_t *d=lv_indev_get_next(0);d;d=lv_indev_get_next(d))
            if (lv_indev_get_state(d)==LV_INDEV_STATE_PRESSED) return;
        tip(NOTICE_AUTO);
    }
}
#if SIM
int p26_popup(void){return !alert.id?0:alert.card.located?2:1;}
int p26_badge(void){return alert.style;}
#endif
static const char *kind(const struct ax_packet *p)
{
    switch (p->kind) {
    case AX_POSITION:return P2("位置","Pos");
    case AX_OBJECT:return P2("物件","Obj");
    case AX_MESSAGE:return P2("消息","Msg");
    case AX_WEATHER:return P2("气象","WX");
    case AX_IGATE:return "iGate";
    default:return P2("报文","Text");
    }
}
static void read_list(void)
{
    h.n=0;
    h.listed[0]=h.state.rf;h.listed[1]=h.state.net;
    if (h.page==MESSAGES && h.source==3) {
        for (int i=0;i<P2_LOCAL;i++) {
            if (!p2_gate_letter((unsigned)i,&h.scratch)) break;
            h.list[h.n++]=(struct item){h.scratch.seq,-1,"",2,(uint8_t)i};
        }
        return;
    }
    /* Snapshot indices are always checked against sequence numbers again
     * before use. A rolling buffer can never replace a touched row silently. */
    for (int net=0;net<=1;net++) {
        if (h.source!=2 && h.source!=net) continue;
        for (int i=0;i<(net?P2_IS_ROWS:P2_RF_ROWS);i++) {
            struct ax_packet *p=&h.scratch;
            if (!p2_gate_history(net,i,p)) break;
            if (h.page==MESSAGES && (p->kind!=AX_MESSAGE || (p->mail&(M_DUP|M_REPLY)))) continue;
            struct item item={p->seq,p->metres,"",(uint8_t)net,(uint8_t)i};
            strcpy(item.call,p->call);
            int k=h.n++;
            while (k && (int32_t)(item.seq-h.list[k-1].seq)>0) {h.list[k]=h.list[k-1];k--;}
            h.list[k]=item;
        }
    }
    if (h.page!=STATIONS) return;
    int count=0;
    for (int i=0;i<h.n;i++) {
        struct item v=h.list[i];
        int repeated=0;
        for (int j=0;j<i;j++) if (!strcmp(v.call,h.list[j].call)) {repeated=1;break;}
        if (repeated) continue;
        /* Mark unique before filtering so an older packet cannot supersede a newer one. */
        if (!p2_gate_history(v.net,v.idx,&h.scratch) || h.scratch.seq!=v.seq ||
            (h.filter==1 && v.metres<0) || (h.filter==2 && h.scratch.kind!=AX_WEATHER) ||
            (h.filter==3 && h.scratch.kind!=AX_OBJECT)) {h.list[i].net|=0x40;continue;}
        h.list[i].net|=0x80;count++;
    }
    int out=0;
    for (int i=0;i<h.n;i++) if (h.list[i].net&0x80) {
        struct item tmp=h.list[i];tmp.net&=1;
        int k=out++;
        while (k && h.sort) {
            struct item *a=&h.list[k-1];
            if (h.sort==1?strcmp(a->call,tmp.call)<=0:
                tmp.metres<0 || (a->metres>=0 && a->metres<=tmp.metres)) break;
            h.list[k]=*a;k--;
        }
        h.list[k]=tmp;
    }
    h.n=count;
}
static int retrieve(int i,struct ax_packet *p)
{
    if (i<0 || i>=h.n) return 0;
    struct item v=h.list[i];
    if (v.net==2) {
        for (unsigned j=0;j<P2_LOCAL && p2_gate_letter(j,p);j++) if (p->seq==v.seq) return 1;
        return 0;
    }
    struct p2_gate_info g;
    p2_gate_read(&g);
    unsigned idx=v.idx+(v.net?g.net:g.rf)-h.listed[v.net];
    return p2_gate_history(v.net,idx,p) && p->seq==v.seq;
}

static void list_ui(void)
{
    char s[80];
    read_list();
    if (h.sel>=h.n) h.sel=h.n?h.n-1:0;
    label(10,6,h.page==MESSAGES?99:137,h.page==RX?P2("接收记录","APRS RX List"):
          h.page==STATIONS?P2("APRS 台站","Stations"):P2("收件箱","Inbox"),18,F_TXT);
    if (h.page==MESSAGES && h.state.unread) {
        lv_snprintf(s,sizeof s,"%u",h.state.unread);
        p2_label(p2_box(h.root,111,5,28,26,0x684012,10),s,16,F_WARM,0,0);
    }
    key(150,2,94,34,SOURCE,source_name(),1);
    if (h.page==STATIONS) {
        key(249,2,109,34,SORT,h.sort==1?P2("按呼号","Callsign"):
            h.sort==2?P2("按距离","Distance"):P2("最近收到","Last heard"),0);
        key(363,2,112,34,FILTER,h.filter==1?P2("有距离","In range"):
            h.filter==2?P2("气象","Weather"):h.filter==3?P2("物件","Objects"):P2("全部","All"),0);
    } else {
        key(249,2,109,34,h.page==RX?SHOW_STA:NEW,h.page==RX?P2("台站","Stations"):P2("新建","New"),0);
        key(363,2,112,34,h.page==MESSAGES?SHOW_OUT:SHOW_GATE,h.page==MESSAGES?P2("发件箱","Outbox"):"iGate",h.page==MESSAGES);
    }
    int start=h.sel/4*4;
    for (int i=0;i<4;i++) {
        struct ax_packet *p=&h.scratch;
        if (!retrieve(start+i,p)) continue;
        char date[14],clock[14],dist[30];
        stamp(p->utc,date,clock);distance(p,dist);
        int focus=start+i==h.sel;
        lv_obj_t *b=p2_button(h.root,5,39+46*i,470,44,focus?F_DEEP:F_TILE,
                            0,16,F_TXT,clicked,ROW+i);
        if (focus) p2_edge(b,F_ACC);
        lv_obj_t *tag=p2_box(b,6,5,40,34,p->net?0x19364b:0x173b38,6);
        p2_label(tag,p->symbol[1]?p->symbol:p->kind==AX_MESSAGE?"MSG":">",16,p->net?F_BLUE:F_MINT,0,0);
        line(b,54,0,146,p->call,18,(p->mail&M_UNREAD)?F_WARM:F_TXT);
        if (p->mail&M_UNREAD) p2_box(b,37,2,10,10,F_WARM,5);
        line(b,54,22,146,p->kind==AX_MESSAGE?p->to:dist,14,F_SUB);
        lv_snprintf(s,sizeof s,"%s   %s",p->net?"IS":"RF",kind(p));
        line(b,202,2,153,s,14,p->net?F_BLUE:F_MINT);
        line(b,202,22,153,p->comment,14,F_SUB);
        line(b,365,1,100,clock,16,F_TXT);line(b,365,22,100,date,14,F_SUB);
    }
    if (!h.n) {
        label(18,77,440,P2("暂无符合条件的 APRS 报文","No matching APRS packets yet"),18,F_TXT);
        lv_snprintf(s,sizeof s,"RF   %s      APRS-IS   %s",monitor(),phase());
        label(18,114,441,s,16,F_ACC);
        key(16,157,200,43,SHOW_SETUP,P2("APRS 设置","APRS Settings"),1);
        key(222,157,186,43,SHOW_GATE,"iGate / APRS-IS",0);
    }
    key(5,225,65,42,LIST_PREV,"▲",0);
    lv_snprintf(s,sizeof s,"%d / %d   UTC",start/4+1,h.n?(h.n+3)/4:1);
    label(80,234,119,s,16,F_TXT);
    key(199,225,63,42,LIST_NEXT,"▼",0);key(267,225,105,42,h.page==MESSAGES?SHOW_TOOLS:SHOW_SETUP,h.page==MESSAGES?P2("消息工具","Tools"):P2("设置","Setup"),0);
    key(377,225,98,42,BACK,P2("返回","Back"),1);
}
static void coords(char *s,int32_t lat,int32_t lon)
{
    char a[COORD_CHARS],b[COORD_CHARS];
    p2_coord_text(lat,a);p2_coord_text(lon,b);
    lv_snprintf(s,38,"%s°%c  %s°%c",a,lat<0?'S':'N',b,lon<0?'W':'E');
}
static void detail_ui(void)
{
    struct ax_packet *p=&h.detail;
    char s[96],date[14],clock[14],dist[30],f[22];
    stamp(p->utc,date,clock);distance(p,dist);frequency(f,p->hz);
    label(12,4,179,p->call,22,F_TXT);
    lv_snprintf(s,sizeof s,"%s  %s UTC",date,clock);
    label(205,7,265,s,16,F_SUB);
    lv_snprintf(s,sizeof s,"%s  %s    %s  %s",p->net?"APRS-IS":"RF",p->net?"":f,kind(p),p->symbol);
    label(12,42,456,s,16,p->net?F_BLUE:F_MINT);
    if (h.raw) {
        lv_obj_t *o=line(h.root,12,74,455,p->raw,14,F_TXT);
        lv_label_set_long_mode(o,LV_LABEL_LONG_WRAP);lv_obj_set_height(o,143);
    } else {
        if (p->located) coords(s,p->lat,p->lon);
        else if (p->to[0]) lv_snprintf(s,sizeof s,"→  %s",p->to);
        else strcpy(s,"---");
        label(12,72,457,s,18,F_TXT);
        if (p->located) {
            lv_snprintf(s,sizeof s,"%s  %s   %s",P2("距离 / 方位","Range / Bearing"),dist,p->to);
            label(12,103,457,s,16,F_ACC);
        }
        lv_obj_t *o=line(h.root,12,p->located?137:110,455,p->comment,16,F_SUB);
        lv_label_set_long_mode(o,LV_LABEL_LONG_WRAP);lv_obj_set_height(o,77);
    }
    bar(RAW,h.raw?P2("详情","Details"):P2("原始报文","Raw"),
        p->located?SHOW_POS:(p->mail&M_MINE) && !(p->mail&M_REPLY)?UNREAD:SHOW_MAP,
        (p->mail&M_MINE) && !(p->mail&M_REPLY)?P2("标为未读","Unread"):P2("地图","Map"),
        p->net?SHOW_GATE:(p->mail&M_REPLY)?SHOW_OUT:REPLY,p->net?"iGate":(p->mail&M_REPLY)?P2("发件箱","Outbox"):P2("回复","Reply"));
}
static void header(const char *title)
{
    if (h.page==SETUP) {
        label(10,6,84,P2("设置","Setup"),18,F_TXT);
        key(92,2,96,34,SHOW_ALERT,P2("弹窗","RX Alert"),0);
    } else label(11,5,183,title,18,F_TXT);
    key(193,2,90,34,SHOW_RX,P2("记录","RX List"),0);
    key(288,2,91,34,h.page==SETUP?SHOW_GATE:SHOW_SETUP,h.page==SETUP?"iGate":P2("设置","Setup"),0);
    key(384,2,91,34,SHOW_MAP,P2("地图","Map"),1);
}
static void setup_ui(void)
{
    char f[22],t[50];
    struct saved_aprs *d=&h.state.cfg;
    header(P2("APRS 设置","APRS Settings"));
    frequency(f,radio.hz);lv_snprintf(t,sizeof t,"%s %s",f,radio.mode==RADIO_FM?"FM":"");
    tile(0,BIND,P2("绑定当前 FM 并接收","Bind current FM + RX"),t,0);
    frequency(f,d->hz);lv_snprintf(t,sizeof t,"%s  %s",monitor(),f);
    tile(1,RX_EN,P2("后台接收","Background RX"),t,h.state.watch);
    tile(2,MANUAL,P2("QUICK 射频权限","QUICK radio access"),
         h.state.manual?P2("接收和发射","RX + TX"):P2("仅接收","RX only"),h.state.manual);
    struct saved_place site;
    int pos=p2_place_operating(&site);
    tile(3,SHOW_GPS,P2("本机位置","My position"),pos==SITE_GPS?"GPS":
         pos==SITE_FIXED?P2("固定坐标","Fixed"):pos==SITE_SAVED?P2("保存点 · 仅查看","Saved · view only"):
         P2("未定位","No fix"),!!pos);
    tile(4,SHOW_LEGACY,P2("原 APRS 面板","APRS panel"),P2("雷达 / 定时信标","Radar / Timer"),0);
    tile(5,SHOW_GATE,"iGate / APRS-IS",phase(),h.state.phase==IG_OK || h.state.phase==IG_RX);
    bar(SHOW_STA,P2("台站","Stations"),SHOW_MSG,P2("短消息","Messages"),SHOW_BCN,P2("信标","Beacon"));
}
static void gateway_ui(void)
{
    struct p2_gate_info *g=&h.state;
    struct saved_aprs *d=&g->cfg;
    char t[104];
    label(10,5,161,h.page==IGATE?"iGate / APRS-IS":P2("网络服务","APRS-IS"),18,F_TXT);
    key(172,2,103,34,SHOW_SETUP,P2("APRS 设置","Setup"),0);
    key(280,2,95,34,SHOW_MAP,P2("地图","Map"),0);
    key(380,2,95,34,h.page==IGATE?SHOW_SERV:SHOW_GATE,h.page==IGATE?P2("服务","Services"):P2("连接","Link"),1);
    if (h.page==IGATE) {
        tile(0,CALL,P2("网络呼号 / SSID","APRS-IS call / SSID"),*d->user?d->user:P2("点按输入","Enter call"),0);
        tile(1,PASS,P2("验证码 · 仅本次","Passcode · RAM only"),g->pass?P2("已设置","Set"):P2("空白为只读","Blank = read only"),0);
        tile(2,SERVER,P2("服务器 · TCP 14580","Server · TCP 14580"),p2_gate_server(d->server),0);
        tile(3,NET,g->connect?P2("点按断开","Tap to disconnect"):P2("点按连接","Tap to connect"),phase(),g->connect);
        tile(4,UPLOAD,P2("iGate 转发模式","iGate mode"),
             !g->relay?P2("关闭","Off"):!g->watch?P2("频点暂停","Off channel"):
             g->relay==2?P2("双向  RF ↔ IS","Two-way  RF ↔ IS"):P2("单向  RF → IS","One-way  RF → IS"),g->relay);
        lv_snprintf(t,sizeof t,"%s  %u km",toggle(g->near),(unsigned)d->km);
        tile(5,NEAR,P2("订阅附近台站","Nearby stations"),t,g->near);
        bar(SHOW_WIFI,"WLAN",RETRY,P2("重连","Retry"),SHOW_SERV,P2("网络服务","Services"));
    } else {
        lv_snprintf(t,sizeof t,"%s   RF %u  IS %u    %s %u   %s %u",phase(),g->rf,g->net,
                    P2("上行","Up"),g->relayed,P2("下行","Down"),h.mail.down);
        label(10,42,463,t,16,F_ACC);
        lv_snprintf(t,sizeof t,"%s %u / %u   %s %u   %s %u   ACK %u",P2("过滤","Filtered"),g->discard,
                    h.mail.filter,P2("丢弃","Lost"),g->dropped+h.mail.lost,P2("发布","Posts"),g->posted,h.mail.acks);
        label(10,69,463,t,14,F_SUB);
        lv_snprintf(t,sizeof t,"%u km",(unsigned)d->km);
        tile(2,RADIUS,P2("订阅半径 · 1 至 500 km","Radius · 1 to 500 km"),t,g->near);
        tile(3,POST,P2("网络位置 · 公开","Public IS position"),P2("发布一次","Post once"),0);
        if (g->minutes) lv_snprintf(t,sizeof t,"%u min",(unsigned)g->minutes);
        else strcpy(t,toggle(0));
        tile(4,AUTO,P2("定时发布本机位置","Periodic IS position"),t,g->minutes!=0);
        tile(5,FORGET,P2("断开网络","Disconnect"),P2("清除验证码","Clear passcode"),0);
        bar(SHOW_RX,P2("记录","RX List"),SHOW_STA,P2("台站","Stations"),SHOW_GATE,P2("连接","Link"));
    }
}

static int rf_call(char *out) {return p2_mail_call(out);}
static void clipped(char *to,const char *s,unsigned max)
{
    if (strlen(s)<=max) {strcpy(to,s);return;}
    memcpy(to,s,max-3);strcpy(to+max-3,"...");
}
static void compose_ui(void)
{
    char s[80],f[22],call[12];
    int beacon=h.page==BEACON;
    header(beacon?P2("射频信标","RF beacon"):P2("射频短消息","RF message"));
    frequency(f,h.state.cfg.hz);
    lv_snprintf(s,sizeof s,"%s  %s",P2("射频呼号","RF call"),rf_call(call)?call:P2("设置","Set"));
    key(9,39,223,34,RFUSER,s,1);
    lv_snprintf(s,sizeof s,"%s FM  %s",f,monitor());
    label(244,45,227,s,16,F_ACC);
    if (beacon) {
        struct saved_place site;
        int valid=p2_place_effective(&site);
        if (valid) coords(s,site.lat_e6,site.lon_e6);
        label(10,86,457,valid?s:P2("需要 GPS 或固定坐标","GPS or selected fixed site needed"),18,F_TXT);
        key(9,129,225,47,SHOW_GPS,P2("本机位置","My position"),0);
        key(240,129,231,47,SHOW_LEGACY,P2("雷达 / 定时信标","Radar / Timer"),0);
    } else {
        label(10,89,101,P2("收件人","To"),16,F_SUB);
        key(113,76,357,47,DEST,h.to[0]?h.to:P2("呼号及 SSID","Call and SSID"),0);
        lv_snprintf(s,sizeof s,"%u / 67",(unsigned)strlen(h.msg));
        label(10,145,101,s,16,F_SUB);
        clipped(s,h.msg,24);
        key(113,132,357,47,TEXT,h.msg[0]?s:P2("输入正文","Message text"),0);
    }
    label(10,189,460,!h.state.manual?P2("仅接收。可到设置开启收发","RX only. Enable RX + TX in Setup"):
          beacon?P2("仅发送一次信标","One beacon only"):h.mail.retry?
          P2("等待 ACK，每 30 秒重发，共最多 5 次","ACK wait 30 s, up to 5 attempts"):
          P2("仅发送一次，等待 ACK","One attempt, then wait for ACK"),14,F_WARM);
    bar(SHOW_SETUP,P2("设置","Setup"),SHOW_MSG,P2("消息","Messages"),SEND,P2("发送","Send"));
}
static const uint8_t intervals[]={0,10,30,60};
static void ask_ui(void)
{
    const char *title="",*first="",*second="";
    char s[90],t[90];
    switch (h.ask) {
    case NET:case RETRY:
        title=P2("连接 APRS-IS","Connect to APRS-IS");
        lv_snprintf(s,sizeof s,"%s  ·  %s",h.state.cfg.user,p2_gate_server(h.state.cfg.server));first=s;
        second=P2("明文 TCP。只在可信网络使用","Plain TCP. Use a trusted network");break;
    case NEAR:
        title=P2("订阅附近台站","Nearby stations");
        first=P2("服务器将收到本机位置和半径","The server receives your location and radius");
        second=P2("仅用于订阅。无定位时暂停","Subscription only. Pauses without a fix");break;
    case UPLOAD:
        title=P2("iGate 转发模式","iGate mode");
        first=h.gate==0?P2("停止射频与网络间的转发","Stop relaying in both directions"):
          h.gate==1?P2("只把收到的合规 RF 报文转到公开网络","Forward eligible RF packets to APRS-IS"):
          P2("网络定向消息将经电台自动发射","Internet messages will transmit on RF");
        second=h.gate==2?P2("仅限 30 分钟内直接听到的台站","Only stations heard directly in 30 min"):
          P2("不从网络自动发射","No Internet traffic on RF");
        break;
    case ACK:
        title=P2("自动回复 ACK","Automatic ACK");
        first=P2("对本台收到的带号短消息自动发回执","Auto TX a receipt for numbered RF messages");
        second=P2("只在绑定频率有效。请确认允许发射","Bound FM only. Check TX permission");break;
    case WITHDRAW:
        title=P2("取消待发消息","Cancel message");
        first=P2("取消后不再重发，保留发件记录","Stop retries and keep the outbox entry");
        second=P2("已发出的报文无法撤回","Sent packets cannot be recalled");break;
    case CLEAR_SENT:
        title=P2("清除已结束的消息","Clear finished messages");
        first=P2("保留正在等待发送或回执的消息","Active entries will be kept");
        second=P2("清除后无法恢复","Cleared records cannot be restored");break;
    case MANUAL:
        title=P2("允许 QUICK 收发","Allow QUICK RX and TX");
        first=P2("仅本次开机。回执和双向网关另行开启","Session only. ACK and two-way need consent");
        second=P2("全局发射开关和保护继续生效","Master TX and all interlocks still apply");break;
    case POST:case AUTO:
        title=P2("公开发布本机位置","Publish my location");
        if (h.ask==AUTO) {
            if (h.interval) {
                lv_snprintf(s,sizeof s,P2("每 %d 分钟发布一次，持续到断开","Every %d min until disconnected"),h.interval);
                first=s;
            } else first=P2("关闭定时发布","Stop periodic position posts");
        } else first=P2("通过 APRS-IS 发布一次","Send once to public APRS-IS");
        second=P2("仅通过网络。位置可被他人长期保存","Internet only. Others may retain this position");break;
    case SEND:{
        title=!h.to[0]?P2("确认单次射频发射","Confirm one RF transmission"):
            h.mail.retry?P2("发送并重发 · 共最多 5 次","Send · up to 5 attempts"):
            P2("发送一次 · 等待 ACK","Send once · wait for ACK");
        char f[22],call[12];frequency(f,h.state.cfg.hz);
        lv_snprintf(t,sizeof t,"%s   %s FM   →   %s",rf_call(call)?call:"--",f,*h.to?h.to:"APRS");
        first=t;second=*h.to?h.msg:P2("公开发送当前位置","Transmit current position publicly");
        break;}
    }
    label(16,12,449,title,22,F_ACC);
    p2_box(h.root,13,51,454,2,F_EDGE,0);
    label(16,74,451,first,16,F_TXT);
    if (h.ask==SEND && h.to[0]) {
        lv_obj_t *o=line(h.root,16,104,448,second,16,F_WARM);
        lv_label_set_long_mode(o,LV_LABEL_LONG_WRAP);lv_obj_set_height(o,88);
    } else label(16,113,451,second,16,F_WARM);
    if (h.ask==UPLOAD) {
        const char *names[]={P2("关闭","Off"),P2("单向","One-way"),P2("双向","Two-way")};
        for (int i=0;i<3;i++) key(12+i*155,146,148,42,OFF+i,names[i],h.gate==i);
    }
    if (h.ask==AUTO) {
        const char *names[]={P2("关闭","Off"),"10 min","30 min","60 min"};
        for (int i=0;i<4;i++)
            key(12+i*116,149,109,40,OFF+i,names[i],h.interval==intervals[i]);
    }
    key(12,199,223,56,BACK,P2("取消","Cancel"),0);
    key(243,199,225,56,OK,P2("确认","Confirm"),1);
}
static const char *reason(int what)
{
    switch (what) {
    case M_OFF:return P2("请先检查总发射开关","Check master Transmit switch");
    case M_CALL:return P2("请检查射频和网络呼号及 SSID","Check RF and IS calls with SSID");
    case M_FULL:return P2("发件箱有 4 条待处理消息","All four outbox slots are active");
    case M_BAND:return P2("请检查收发权限和绑定单工频率","Check TX access and bound simplex FM");
    case M_INVALID:return P2("请检查收件人和正文","Check recipient and text");
    case M_BUSY:return P2("信道或电台忙","Channel or radio busy");
    case M_STOP:return P2("已停止","Stopped");
    case M_IDLE:return P2("自动发射保护已停止任务","Automatic TX watchdog stopped the task");
    case M_OTHER:return P2("其他模式正在使用发射功能","TX reserved by another mode");
    default:return P2("发射保护或台架锁未通过","TX protection or bench lock");
    }
}
static const char *delivery(int state)
{
    switch (state) {
    case M_QUEUED:return P2("等待发送","Queued");
    case M_WAIT:return P2("等待 ACK","Awaiting ACK");
    case M_ACKED:return P2("已送达","Delivered");
    case M_REJ:return P2("对方拒绝","Rejected");
    case M_CANCEL:return P2("已取消","Cancelled");
    case M_TIMEOUT:return P2("超时","Timed out");
    default:return P2("发送失败","Failed");
    }
}
static uint32_t tone(int state)
{
    return state==M_ACKED?F_MINT:state==M_CANCEL?F_SUB:
           state<=M_WAIT?F_WARM:F_RED;
}
static void outbox_ui(void)
{
    char s[96],date[14],clock[14];
    struct mail_row p;
    h.n=0;
    for (int i=0;i<MAIL_ROWS;i++) {
        if (!p2_mail_row(i,0,&p)) break;
        h.shown[h.n++]=p.key;
    }
    if (h.sel>=h.n) h.sel=h.n?h.n-1:0;
    lv_snprintf(s,sizeof s,"%s  %d/4",P2("发件箱","Outbox"),h.n);
    label(10,6,167,s,18,F_TXT);
    key(181,2,91,34,SHOW_MSG,P2("收件箱","Inbox"),0);
    key(277,2,90,34,NEW,P2("新建","New"),0);
    key(372,2,103,34,SHOW_TOOLS,P2("消息工具","Tools"),1);
    for (int i=0;i<h.n;i++) {
        if (!p2_mail_row(i,h.shown[i],&p)) continue;
        int focus=i==h.sel;
        lv_obj_t *b=p2_button(h.root,5,39+46*i,470,44,focus?F_DEEP:F_TILE,
                              0,16,F_TXT,clicked,ROW+i);
        if (focus) p2_edge(b,F_ACC);
        stamp(p.at,date,clock);
        line(b,11,1,128,p.to,18,F_TXT);
        lv_snprintf(s,sizeof s,"#%s  %u/%u",p.id,p.tries,p.limit);
        line(b,145,3,121,s,16,F_SUB);
        line(b,271,2,189,delivery(p.state),16,tone(p.state));
        line(b,11,23,342,p.text,14,F_SUB);line(b,366,23,98,clock,14,F_SUB);
    }
    if (!h.n) {
        label(18,73,435,P2("还没有已发送的消息","Outbox is empty"),18,F_TXT);
        label(18,106,442,P2("保存本次开机最近 4 条记录","Four latest entries for this session"),16,F_SUB);
        key(18,151,216,49,NEW,P2("新建短消息","New message"),1);
    }
    bar(LIST_PREV,"▲",LIST_NEXT,"▼",CLEAR_SENT,P2("清除","Clear"));
}
static void receipt_ui(void)
{
    char s[88],date[14],clock[14],f[22];
    struct mail_row p;
    if (!p2_mail_row(0,h.key,&p)) {leave();return;}
    stamp(p.at,date,clock);frequency(f,p.hz);
    lv_snprintf(s,sizeof s,"%s  #%s",P2("发件详情","Outbox"),p.id);
    label(10,5,218,s,18,F_TXT);
    label(252,6,216,delivery(p.state),18,tone(p.state));
    lv_snprintf(s,sizeof s,"%s  →  %s      %s FM",p.own,p.to,f);
    label(10,44,461,s,16,F_ACC);
    lv_obj_t *o=line(h.root,10,75,459,p.text,16,F_TXT);
    lv_label_set_long_mode(o,LV_LABEL_LONG_WRAP);lv_obj_set_height(o,78);
    lv_snprintf(s,sizeof s,"%s  %s UTC    %s %u / %u",date,clock,P2("次数","Attempts"),p.tries,p.limit);
    label(10,160,458,s,16,F_SUB);
    uint32_t ms=xTaskGetTickCount()*portTICK_PERIOD_MS;
    int32_t left=(int32_t)(p.deadline-ms);
    const char *status=delivery(p.state);
    if (p.state==M_WAIT && left>0) {
        lv_snprintf(s,sizeof s,"%s  %d s",p.tries<p.limit?P2("下次重发","Retry in"):
                    P2("等待回执","Waiting for ACK"),(int)((left+999)/1000));
        status=s;
    } else if (p.state<=M_WAIT) status=P2("等待信道空闲和发射许可","Waiting for a clear channel and TX");
    else if (p.reason) status=reason(p.reason);
    else if (p.state==M_ACKED) status=P2("已收到匹配的 ACK 回执","Matching ACK received");
    else if (p.state==M_REJ) status=P2("已收到匹配的 REJ 回执","Matching REJ received");
    label(10,191,459,status,16,tone(p.state));
    bar(SHOW_OUT,P2("发件箱","Outbox"),SHOW_TOOLS,P2("消息工具","Tools"),
        p.state<=M_WAIT?WITHDRAW:REPEAT,p.state<=M_WAIT?P2("取消发送","Cancel TX"):P2("再发一条","Resend"));
}
static void tools_ui(void)
{
    char s[72],from[12];
    label(10,5,133,P2("消息工具","Msg tools"),18,F_TXT);
    key(146,2,99,34,SHOW_ALERT,P2("弹窗","RX Alert"),1);
    key(250,2,104,34,SHOW_MSG,P2("收件箱","Inbox"),0);
    key(359,2,116,34,SHOW_OUT,P2("发件箱","Outbox"),1);
    tile(0,RFUSER,P2("本机射频呼号","RF call / SSID"),rf_call(from)?from:P2("点按输入","Enter call"),0);
    tile(1,MANUAL,P2("QUICK 射频权限","QUICK access"),
         h.state.manual?P2("接收和发射","RX + TX"):P2("仅接收","RX only"),h.state.manual);
    tile(2,ACK,P2("自动回复 ACK","Automatic ACK"),toggle(h.mail.ack),h.mail.ack);
    tile(3,AGAIN,P2("自动重发","Auto retry"),h.mail.retry?P2("30 秒 · 共 5 次","30 s · 5 total"):toggle(0),h.mail.retry);
    lv_snprintf(s,sizeof s,"%s %u      ACK %u      %s %u",
        P2("等待","Pending"),h.mail.waiting,h.mail.acks,P2("重复","Duplicates"),h.mail.duplicate);
    label(11,168,454,s,16,F_ACC);
    label(11,194,456,h.mail.reason?reason(h.mail.reason):
          P2("开启回执后，带号来信会触发自动发射","ACK can trigger RF on numbered messages"),14,F_WARM);
    bar(SHOW_SETUP,P2("设置","Setup"),SHOW_GATE,"iGate",NEW,P2("新建","New"));
}
/* The ordinary firmware keyboard has a 24-byte API shared by many apps.
 * Keep that contract; this page owns the APRS-only 67-character draft. */
static const char *pad_chars(int lower)
{
    return lower?"1234567890qwertyuiopasdfghjkl/zxcvbnm-":
                 "1234567890QWERTYUIOPASDFGHJKL/ZXCVBNM-";
}
static void pad_ui(void)
{
    char t[32];
    int n=(int)strlen(h.edit);
    lv_snprintf(t,sizeof t,"%s   %d/67",P2("正文","Text"),n);
    label(12,5,190,t,18,F_ACC);
    key(232,1,110,35,CHANGE_CASE,h.lower?"ABC":"abc",0);
    key(348,1,126,35,BACK,P2("取消","Cancel"),0);
    lv_obj_t *o=line(h.root,12,39,455,h.edit+(n>37?n-37:0),14,F_WARM);
    lv_obj_set_style_text_align(o,LV_TEXT_ALIGN_RIGHT,0);
    const char *letters=pad_chars(h.lower);
    for (int i=0;i<38;i++) {
        char s[2]={letters[i],0};
        key(16+(i%10)*45,60+(i/10)*41,42,38,CHAR_KEY+i,s,0);
    }
    key(376,183,87,38,DEL,"DEL",0);
    key(16,225,222,42,CHAR_KEY+38,P2("空格","Space"),0);
    key(241,225,88,42,TYPE_OK,"ENT",1);
    key(331,225,42,42,CHAR_KEY+39,".",0);
    key(376,225,42,42,CHAR_KEY+40,",",0);
    key(421,225,42,42,CHAR_KEY+41,"?",0);
}
static void alert_ui(void)
{
    char s[32];
    int v=h.state.cfg.alert;
    label(10,5,225,P2("APRS 接收弹窗","APRS RX Alert"),18,F_TXT);
    key(250,2,104,34,SHOW_MSG,P2("收件箱","Inbox"),0);
    key(359,2,116,34,SHOW_TOOLS,P2("消息工具","Tools"),1);
    label(12,46,457,P2("来信显示时间","Message popup duration"),16,F_SUB);
    static const int order[]={4,0,1,2,G_KEEP,G_MUTE};
    for (int i=0;i<6;i++) {
        int d=order[i];
        lv_snprintf(s,sizeof s,"%u s",(unsigned)durations[d]);
        key(5+i%3*158,73+i/3*48,154,44,DUR+d,d==G_KEEP?P2("保持","Hold"):
            d==G_MUTE?P2("不弹窗","Off"):s,(v&G_SECS)==d);
    }
    lv_snprintf(s,sizeof s,"%s    %s",P2("位置也弹窗","Position alerts"),toggle((v&G_POSITION) && (v&G_SECS)!=G_MUTE));
    key(5,172,226,43,POS_ALERT,s,(v&G_POSITION) && (v&G_SECS)!=G_MUTE);
    label(245,173,230,P2("点主页 ▶ 重开","Home ▶ opens again"),16,F_ACC);
    label(245,197,230,P2("关闭后仍保留未读","Unread stays in Inbox"),14,F_SUB);
    bar(SHOW_SETUP,P2("设置","Setup"),SHOW_GATE,"iGate",SHOW_OUT,P2("发件箱","Outbox"));
}
static void render(void)
{
    lv_obj_clean(h.root);h.draw=0;
    p2_gate_read(&h.state);
    p2_mail_view(&h.mail);
    p2_fill(h.root,F_BG,0);
    p2_box(h.root,0,0,480,37,F_TOP,0);
    h.drawn=lv_tick_get();
    switch (h.page) {
    case RX:case STATIONS:case MESSAGES:list_ui();break;
    case DETAIL:detail_ui();break;
    case IGATE:case SERVICES:gateway_ui();break;
    case SETUP:setup_ui();break;
    case COMPOSE:case BEACON:compose_ui();break;
    case ASK:ask_ui();break;
    case OUTBOX:outbox_ui();break;
    case RECEIPT:receipt_ui();break;
    case MAILTOOLS:tools_ui();break;
    case PAD:pad_ui();break;
    case ALERTS:alert_ui();break;
    }
}
static void typed(const char *s)
{
    if (!h.active) return;
    h.draw=1;
    switch (h.editor) {
    case RFUSER:fail(p2_gate_identity(2,s));break;
    case CALL:case PASS:fail(p2_gate_identity(h.editor==PASS,s));break;
    case RADIUS:{
        int v=0;
        for (;*s;s++) v=v*10+*s-'0';
        if (v>0 && v<=500) set(G_RADIUS,v);
        else menu_ui_note(P2("请输入 1 至 500 km","Enter 1 to 500 km"));
        break;}
    case DEST:
        if (ax_call(s,1) && strlen(s)<sizeof h.to) strcpy(h.to,s);
        else fail(G_NO_CALL);
        break;
    case TEXT:break;
    }
}
static int ready(struct p2_gate_info *g)
{
    p2_gate_read(g);
    if (!g->manual) {menu_ui_note(P2("请先在 APRS 设置允许收发","Enable RX + TX in APRS Settings"));return 0;}
    if (!g->watch || g->cfg.hz!=radio.hz || radio.mode!=RADIO_FM || radio_tx.on ||
        (radio_want_hz && radio_want_hz!=radio.hz) ||
        (radio_want_mode>=0 && radio_want_mode!=RADIO_FM)) {fail(G_NOT_BOUND);return 0;}
    if (radio.squelch_open) {menu_ui_note(P2("信道忙","Channel busy"));return 0;}
#if !SIM
    uint32_t tx=0;
    if (radio_tx_freq(TXG_SRC_BEACON,&tx,0)!=TXF_OK || tx!=radio.hz || radio_rx_hz(radio.hz)!=radio.hz) {
        menu_ui_note(P2("请使用单工并关闭频率微调","Use simplex with RIT and delta TX off"));return 0;
    }
#endif
    return 1;
}
void p2_aprs_handoff(void)
{
    struct p2_gate_info g;
    char from[12];
    int live=one.ready && (uint32_t)(lv_tick_get()-one.when)<1500 && one.hz==radio.hz;
    one.ready=0;  /* one touch, one attempt. Re-entering the panel never sends. */
    if (!live || !ready(&g) || !rf_call(from) || strcmp(one.from,from)) return;
    aprs_tx_quick(one.to[0]?one.to:0,one.msg,one.from);
    memset(&one,0,sizeof one);
}
static void ask(int action) {h.ask=action;open_page(ASK);}
static void accept(void)
{
    int id=h.ask;
    leave();
    switch (id) {
    case NET:case RETRY:set(G_NET,1);break;
    case NEAR:set(G_NEAR,1);break;
    case UPLOAD:
        if (h.gate && h.state.phase!=IG_OK) {fail(G_NEED_VERIFY);break;}
        if (h.gate==2 && h.state.relay!=2) {
            if (!ready(&h.state)) break;
            int why=p2_mail_arm(1);
            if (why) {menu_ui_note(reason(why));break;}
        }
        set(G_RF,h.gate);break;
    case ACK:{
        if (!ready(&h.state)) break;
        int why=p2_mail_arm(0);
        if (why) {menu_ui_note(reason(why));break;}
        taskENTER_CRITICAL();mail_ack(1);taskEXIT_CRITICAL();break;
    }
    case WITHDRAW:
        taskENTER_CRITICAL();mail_cancel(h.key);taskEXIT_CRITICAL();break;
    case CLEAR_SENT:
        taskENTER_CRITICAL();mail_clear();taskEXIT_CRITICAL();h.sel=0;break;
    case POST:set(G_POST,1);break;
    case AUTO:set(G_AUTO,h.interval);break;
    case MANUAL:set(G_MANUAL,1);break;
    case SEND:
        if (!ready(&h.state) || !rf_call(one.from)) return;
        if (h.page==COMPOSE) {
            int why=p2_mail_arm(0);
            if (!why) {
                uint32_t utc=utc_clock_unix(),now=xTaskGetTickCount()*portTICK_PERIOD_MS;
                taskENTER_CRITICAL();
                why=mail_send(h.to,h.msg,now,utc,&h.key);
                taskEXIT_CRITICAL();
            }
            if (why) menu_ui_note(reason(why));
            else {
                leave();
                open_page(OUTBOX);h.sel=0;
                open_page(RECEIPT);
            }
            break;
        }
        one.hz=h.state.cfg.hz;one.when=lv_tick_get();one.ready=1;
        strcpy(one.to,h.to);strcpy(one.msg,h.msg);
        menu_ui_launch(P_APRS,"manual-rf");
        break;
    }
}

static void step(int n)
{
    if (h.page==ASK && h.ask==UPLOAD) {
        h.gate+=n;
        if (h.gate<0) h.gate=0;
        if (h.gate>2) h.gate=2;
        h.draw=1;return;
    }
    if (h.page==ASK && h.ask==AUTO) {
        int i=0;
        while (i<3 && intervals[i]!=h.interval) i++;
        i+=n;
        h.interval=intervals[i<0?0:i>3?3:i];
        h.draw=1;
        return;
    }
    if ((h.page>MESSAGES && h.page!=OUTBOX) || !h.n) return;
    if (h.sel+n<0) h.sel=0;
    else if (h.sel+n>=h.n) h.sel=h.n-1;
    else h.sel+=n;
    h.draw=1;
}
static void handle(int action)
{
    if (!h.active || h.draw || ui_popup_is_open()) return;
    struct p2_gate_info *g=&h.state;
    struct saved_aprs *d=&g->cfg;
    if (action>=CHAR_KEY && h.page==PAD) {
        int n=(int)strlen(h.edit),idx=action-CHAR_KEY;
        if (n<MAIL_LEN && idx>=0 && idx<=41) {
            h.edit[n]=idx<38?pad_chars(h.lower)[idx]:" .,?"[idx-38];h.edit[n+1]=0;h.draw=1;
        }
        return;
    }
    if (h.page==ALERTS && action>=DUR && action<DUR+6) {
        int value=action-DUR;
        set(G_ALERT,value|(value==G_MUTE?0:(d->alert&G_POSITION)));h.draw=1;return;
    }
    if (action>=ROW) {
        if (h.page==OUTBOX) {
            int i=action-ROW;
            if (i>=0 && i<h.n) {h.sel=i;h.key=h.shown[i];open_page(RECEIPT);}
            return;
        }
        h.sel=h.sel/4*4+(action-ROW);
        if (!retrieve(h.sel,&h.detail)) {h.draw=1;return;}
        if (h.detail.mail&M_UNREAD) p2_gate_unread(h.detail.seq,0);
        open_page(DETAIL);
        return;
    }
    switch (action) {
    case BACK:leave();break;
    case OK:if (h.page==ASK) accept();break;
    case OFF:case MIN10:case MIN30:case MIN60:
        if (h.page==ASK && h.ask==AUTO) {h.interval=intervals[action-OFF];h.draw=1;}
        if (h.page==ASK && h.ask==UPLOAD && action<MIN60) {h.gate=action-OFF;h.draw=1;}
        break;
    case SHOW_ALERT:open_page(ALERTS);break;
    case POS_ALERT:
        if ((d->alert&G_SECS)==G_MUTE) set(G_ALERT,G_POSITION);
        else set(G_ALERT,d->alert^G_POSITION);
        h.draw=1;break;
    case UNREAD:
        if (p2_gate_unread(h.detail.seq,1)) leave();
        else menu_ui_note(P2("已移出本台收件箱","No longer in personal inbox"));
        break;
    case SHOW_OUT:open_page(OUTBOX);break;
    case SHOW_TOOLS:open_page(MAILTOOLS);break;
    case ACK:
        if (h.mail.ack) {taskENTER_CRITICAL();mail_ack(0);taskEXIT_CRITICAL();h.draw=1;}
        else if (ready(g)) ask(ACK);
        break;
    case AGAIN:
        taskENTER_CRITICAL();mail_retry(!h.mail.retry);taskEXIT_CRITICAL();
        h.draw=1;break;
    case CLEAR_SENT:if (h.n) ask(CLEAR_SENT);break;
    case WITHDRAW:ask(WITHDRAW);break;
    case REPEAT:{
        struct mail_row p;
        if (p2_mail_row(0,h.key,&p) && p.state>M_WAIT) {
            strcpy(h.to,p.to);strcpy(h.msg,p.text);open_page(COMPOSE);
        }
        break;
    }
    case CHANGE_CASE:h.lower^=1;h.draw=1;break;
    case DEL:if (*h.edit) {h.edit[strlen(h.edit)-1]=0;h.draw=1;}break;
    case TYPE_OK:strcpy(h.msg,h.edit);leave();break;
    case SHOW_RX:if (h.source==3) h.source=0;open_page(RX);break;
    case SHOW_STA:if (h.source==3) h.source=0;open_page(STATIONS);break;
    case SHOW_MSG:
        if (h.state.local) h.source=3;
        open_page(MESSAGES);h.draw=1;break;
    case SHOW_POS:
        p2_map_target(h.detail.lat,h.detail.lon,h.detail.call);
        menu_ui_launch(P_MAP,0);break;
    case SHOW_MAP:menu_ui_launch(P_MAP,0);break;
    case SHOW_SETUP:open_page(SETUP);break;
    case SHOW_GATE:open_page(IGATE);break;
    case SHOW_SERV:open_page(SERVICES);break;
    case SHOW_LEGACY:menu_ui_launch(P_APRS,0);break;
    case SHOW_WIFI:menu_ui_launch(P_WLAN,0);break;
    case SHOW_GPS:menu_ui_launch(P_GPS,0);break;
    case SHOW_BCN:h.to[0]=h.msg[0]=0;open_page(BEACON);break;
    case SORT:h.sort=(h.sort+1)%3;h.sel=0;h.draw=1;break;
    case FILTER:h.filter=(h.filter+1)%4;h.sel=0;h.draw=1;break;
    case SOURCE:h.source=(h.source+1)%(h.page==MESSAGES?4:3);h.sel=0;h.draw=1;break;
    case LIST_PREV:if (h.page==OUTBOX) step(-1);else if (h.sel>=4) step(-4-h.sel%4);break;
    case LIST_NEXT:if (h.page==OUTBOX) step(1);else if ((h.sel/4+1)*4<h.n) step(4-h.sel%4);break;
    case RAW:h.raw=!h.raw;h.draw=1;break;
    case NEW:case REPLY:
        h.to[0]=h.msg[0]=0;
        if (action==REPLY && !h.detail.net && ax_call(h.detail.call,1)) strcpy(h.to,h.detail.call);
        open_page(COMPOSE);break;
    case TEXT:strcpy(h.edit,h.msg);h.lower=0;open_page(PAD);break;
    case RFUSER:case CALL:case DEST:case RADIUS:case PASS:
        h.editor=action;
        if (action==RFUSER) ui_entry_open("APRS RF CALL",UI_ENTRY_CALL,d->rfcall,9,typed);
        else if (action==PASS) ui_entry_open_secret_digits("APRS-IS PASS",5,typed);
        else if (action==RADIUS) ui_entry_open("1 - 500 km",UI_ENTRY_DIGITS,"",3,typed);
        else ui_entry_open(action==CALL?"APRS-IS CALL":"APRS TO",UI_ENTRY_CALL,action==CALL?d->user:h.to,9,typed);
        break;
    case BIND:set(G_BIND,1);break;
    case RX_EN:set(G_RX,!d->rx);break;
    case MANUAL:if (g->manual) set(G_MANUAL,0);else ask(action);break;
    case FORGET:set(G_FORGET,0);break;
    case NET:case RETRY:
        if (g->connect && action==NET) set(G_NET,0);
        else if (!ax_call(d->user,1)) fail(G_NO_CALL);
        else ask(action);
        break;
    case SERVER:set(G_SERVER,(d->server+1)%4);break;
    case NEAR:if (g->near) set(G_NEAR,0);else ask(action);break;
    case UPLOAD:
        if (g->phase!=IG_OK && !g->relay) {fail(G_NEED_VERIFY);break;}
        h.gate=g->relay?g->relay:1;
        ask(UPLOAD);
        break;
    case POST:case AUTO:
        if (action==AUTO && (g->phase==IG_OK || g->minutes)) {
            h.interval=g->minutes?g->minutes:10;
            ask(action);
        }
        else if (g->phase!=IG_OK) fail(G_NEED_VERIFY);
        else ask(action);
        break;
    case SEND:{
        char from[12];
        if (!ready(g)) break;
        if (!rf_call(from)) {menu_ui_note(P2("请先设置本机射频呼号","Set the RF call first"));break;}
        if (h.page==COMPOSE && (!mail_identity(h.to) || !strcmp(h.to,from) || !mail_text(h.msg))) {
            menu_ui_note(P2("请检查对方呼号和正文","Check recipient and text"));break;
        }
        if (h.page==BEACON) {
            h.to[0]=h.msg[0]=0;
            if (!p2_place_effective(&(struct saved_place){0})) {fail(G_NEED_POSITION);break;}
        }
        ask(action);
        break;}
    }
}
void p2_aprs_open(lv_obj_t *root,const char *arg,void (*back)(void))
{
    memset(&h,0,sizeof h);
    h.root=root;h.back=back;h.active=1;
    h.page=!arg?SETUP:!strcmp(arg,"rx")?RX:!strcmp(arg,"stations")?STATIONS:
        !strcmp(arg,"igate")?IGATE:!strcmp(arg,"messages")?MESSAGES:
        !strcmp(arg,"beacon")?BEACON:SETUP;
    struct p2_gate_info g;
    p2_gate_read(&g);
    if (h.page==MESSAGES && g.local) h.source=3;
    if (arg && !strcmp(arg,"mine")) {h.page=MESSAGES;h.source=3;}
    if (arg && (!strcmp(arg,"read-alert") || !strcmp(arg,"reply-alert"))) {
        h.detail=alert.card;
        h.page=h.detail.located?RX:MESSAGES;
        h.source=h.detail.located?0:3;
        open_page(DETAIL);
        if (!strcmp(arg,"reply-alert") && !h.detail.net && mail_identity(h.detail.call)) {
            strcpy(h.to,h.detail.call);open_page(COMPOSE);
        }
    }
    render();
}
void p2_aprs_closed(void) {memset(&h,0,sizeof h);}
void p2_aprs_tick(void)
{
    if (!h.active || ui_popup_is_open()) return;
    if (!h.draw && (uint32_t)(lv_tick_get()-h.drawn)>=700) {
        struct p2_gate_info g;
        p2_gate_read(&g);
        struct mail_view v;p2_mail_view(&v);
        if (h.page==RECEIPT || ((h.page==OUTBOX || h.page==MAILTOOLS || h.page==SERVICES) &&
            v.serial!=h.mail.serial)) h.draw=1;
        if (h.page==IGATE && h.state.relay!=g.relay) h.draw=1;
        if (h.page<=MESSAGES && h.sel==0 && g.seq!=h.state.seq) h.draw=1;
        if ((h.page==IGATE || h.page==SETUP || h.page==SERVICES) &&
            (g.phase!=h.state.phase || g.watch!=h.state.watch || g.pass!=h.state.pass ||
             g.read_error!=h.state.read_error || (h.page==SERVICES &&
             (g.seq!=h.state.seq || g.relayed!=h.state.relayed || g.posted!=h.state.posted ||
              g.discard!=h.state.discard || g.dropped!=h.state.dropped)))) h.draw=1;
    }
    if (h.draw) render();
}
int p2_aprs_input(const struct input_event *e)
{
    if (!h.active) return 0;
    if (e->type==INPUT_DIAL && (e->id==DIAL_MAIN || e->id==DIAL_MULTI)) {
        int *v=e->id==DIAL_MAIN?&h.main:&h.multi;
        *v+=e->value;
        if (*v/4) step(*v/4);
        *v%=4;
        return 1;
    }
    if (e->type==INPUT_KEY && (e->id==KEY_MULTI_PUSH || e->id==KEY_EXIT)) {
        if (e->value && e->id==KEY_EXIT) leave();
        if (e->value && e->id==KEY_MULTI_PUSH && (h.page<=MESSAGES || h.page==OUTBOX) && h.n) handle(ROW+h.sel%4);
        return 1;
    }
    return 0;
}


#if SIM
const char *p25_aprs_view(int *text)
{
    static const char *const id[]={"rx","stations","messages","setup","igate","services","detail","compose","beacon","ask","outbox","receipt","msgtools","keyboard","alerts"};
    *text=(int)strlen(h.msg);
    return h.active?id[h.page]:"closed";
}
#endif
