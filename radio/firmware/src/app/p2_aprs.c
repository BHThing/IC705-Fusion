/* IC-705 Fusion P2.5. All LVGL operations are in the GUI task.
 * QUICK, the legacy panel and the map use the same receiver and history.
 * No dialing or page selection can send anything. */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "p2_tools.h"
#include "p2.h"
#include "p2_gate.h"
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

enum page_id { RX,STATIONS,MESSAGES,SETUP,IGATE,SERVICES,DETAIL,COMPOSE,BEACON,ASK };
enum act { BACK=1,SHOW_RX,SHOW_STA,SHOW_MSG,SHOW_MAP,SHOW_SETUP,SHOW_GATE,SHOW_SERV,
    SHOW_LEGACY,SHOW_WIFI,SHOW_GPS,SHOW_BCN,SHOW_POS,LIST_PREV,LIST_NEXT,FILTER,SORT,
    SOURCE,NEW,REPLY,DEST,TEXT,RAW,BIND,RX_EN,MANUAL,CALL,PASS,RFUSER,NET,RETRY,SERVER,
    NEAR,RADIUS,UPLOAD,POST,AUTO,FORGET,SEND,OK,OFF,MIN10,MIN30,MIN60,ROW=80 };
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
    char to[10],msg[25];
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
    return h.source==0?"RF":h.source==1?"APRS-IS":"RF + IS";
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
    /* Snapshot indices are always checked against sequence numbers again
     * before use. A rolling buffer can never replace a touched row silently. */
    for (int net=0;net<=1;net++) {
        if (h.source!=2 && h.source!=net) continue;
        for (int i=0;i<(net?P2_IS_ROWS:P2_RF_ROWS);i++) {
            struct ax_packet *p=&h.scratch;
            if (!p2_gate_history(net,i,p)) break;
            if (h.page==MESSAGES && p->kind!=AX_MESSAGE) continue;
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
    label(10,6,137,h.page==RX?P2("接收记录","APRS RX List"):
          h.page==STATIONS?P2("APRS 台站","Stations"):P2("短消息","Messages"),18,F_TXT);
    key(150,2,94,34,SOURCE,source_name(),1);
    if (h.page==STATIONS) {
        key(249,2,109,34,SORT,h.sort==1?P2("按呼号","Callsign"):
            h.sort==2?P2("按距离","Distance"):P2("最近收到","Last heard"),0);
        key(363,2,112,34,FILTER,h.filter==1?P2("有距离","In range"):
            h.filter==2?P2("气象","Weather"):h.filter==3?P2("物件","Objects"):P2("全部","All"),0);
    } else {
        key(249,2,109,34,h.page==RX?SHOW_STA:NEW,h.page==RX?P2("台站","Stations"):P2("新建","New"),0);
        key(363,2,112,34,SHOW_GATE,"iGate",0);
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
        line(b,54,0,146,p->call,18,F_TXT);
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
    key(199,225,63,42,LIST_NEXT,"▼",0);key(267,225,105,42,SHOW_SETUP,P2("设置","Setup"),0);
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
        p->located?SHOW_POS:SHOW_MAP,P2("地图","Map"),
        p->net?SHOW_GATE:REPLY,p->net?"iGate":P2("回复","Reply"));
}
static void header(const char *title)
{
    label(11,5,183,title,18,F_TXT);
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
         h.state.manual?P2("接收和手动发射","RX + manual TX"):P2("仅接收","RX only"),h.state.manual);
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
        tile(4,UPLOAD,P2("射频转网络 · 单向","RF to APRS-IS only"),
             g->relay?(g->watch?P2("转发中","On"):P2("频点暂停","Off channel")):P2("关闭","Off"),g->relay);
        lv_snprintf(t,sizeof t,"%s  %u km",toggle(g->near),(unsigned)d->km);
        tile(5,NEAR,P2("订阅附近台站","Nearby stations"),t,g->near);
        bar(SHOW_WIFI,"WLAN",RETRY,P2("重连","Retry"),SHOW_SERV,P2("网络服务","Services"));
    } else {
        lv_snprintf(t,sizeof t,"%s   RF %u   IS %u   %s %u",phase(),g->rf,g->net,P2("转发","Gated"),g->relayed);
        label(10,42,463,t,16,F_ACC);
        lv_snprintf(t,sizeof t,"%s %u   %s %u   %s %u    RF %s",P2("过滤","Filtered"),g->discard,
                    P2("丢弃","Lost"),g->dropped,P2("发布","Posts"),g->posted,monitor());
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

static int rf_call(char *out)
{
    struct p2_gate_info state;
    p2_gate_read(&state);
    if (ax_call(state.cfg.rfcall,1)) {
        strcpy(out,state.cfg.rfcall);return 1;
    }
    struct dig_cfg2 d;
    char c[sizeof ((struct settings *)0)->ft8_call];
    SETTINGS_FIELD(ft8_call,&c);c[sizeof c-1]=0;
    dig_cfg2_load(&d);
    return !aprs_tx_call_ssid(c,d.aprs.ssid,out) && ax_call(out,1);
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
        label(10,145,101,P2("正文","Text"),16,F_SUB);
        key(113,132,357,47,TEXT,h.msg[0]?h.msg:P2("输入最多 24 个字符","Up to 24 characters"),0);
    }
    label(10,189,460,!h.state.manual?P2("仅接收。可到设置开启手动发射","RX only. Enable manual TX in Setup"):
          P2("单次发送，不会自动重发","Single send. No automatic retries"),14,F_WARM);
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
        title=P2("开启单向 iGate","Enable one-way iGate");
        first=P2("将接收的合规 RF 报文转到公开网络","Eligible RF traffic will go to public APRS-IS");
        second=P2("网络报文不会转成射频发射","No Internet traffic will be retransmitted on RF");break;
    case MANUAL:
        title=P2("允许 QUICK 手动发射","Allow manual RF via QUICK");
        first=P2("仅本次开机有效。仍需确认每次发射","For this boot. Confirm each transmission");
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
        title=P2("确认单次射频发射","Confirm one RF transmission");
        char f[22],call[12];frequency(f,h.state.cfg.hz);
        lv_snprintf(t,sizeof t,"%s   %s FM   →   %s",rf_call(call)?call:"--",f,*h.to?h.to:"APRS");
        first=t;second=*h.to?h.msg:P2("公开发送当前位置","Transmit current position publicly");
        break;}
    }
    label(16,12,449,title,22,F_ACC);
    p2_box(h.root,13,51,454,2,F_EDGE,0);
    label(16,74,451,first,16,F_TXT);
    label(16,117,451,second,16,F_WARM);
    if (h.ask==AUTO) {
        const char *names[]={P2("关闭","Off"),"10 min","30 min","60 min"};
        for (int i=0;i<4;i++)
            key(12+i*116,149,109,40,OFF+i,names[i],h.interval==intervals[i]);
    }
    key(12,199,223,56,BACK,P2("取消","Cancel"),0);
    key(243,199,225,56,OK,P2("确认","Confirm"),1);
}
static void render(void)
{
    lv_obj_clean(h.root);h.draw=0;
    p2_gate_read(&h.state);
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
    case TEXT:if (strlen(s)<sizeof h.msg) strcpy(h.msg,s);break;
    }
}
static int ready(struct p2_gate_info *g)
{
    p2_gate_read(g);
    if (!g->manual) {menu_ui_note(P2("请先在 APRS 设置允许手动发射","Enable manual TX in APRS Settings"));return 0;}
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
    case UPLOAD:set(G_RF,1);break;
    case POST:set(G_POST,1);break;
    case AUTO:set(G_AUTO,h.interval);break;
    case MANUAL:set(G_MANUAL,1);break;
    case SEND:
        if (!ready(&h.state) || !rf_call(one.from)) return;
        one.hz=h.state.cfg.hz;one.when=lv_tick_get();one.ready=1;
        strcpy(one.to,h.to);strcpy(one.msg,h.msg);
        menu_ui_launch(P_APRS,"manual-rf");
        break;
    }
}

static void step(int n)
{
    if (h.page==ASK && h.ask==AUTO) {
        int i=0;
        while (i<3 && intervals[i]!=h.interval) i++;
        i+=n;
        h.interval=intervals[i<0?0:i>3?3:i];
        h.draw=1;
        return;
    }
    if (h.page>MESSAGES || !h.n) return;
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
    if (action>=ROW) {
        h.sel=h.sel/4*4+(action-ROW);
        if (!retrieve(h.sel,&h.detail)) {h.draw=1;return;}
        open_page(DETAIL);
        return;
    }
    switch (action) {
    case BACK:leave();break;
    case OK:if (h.page==ASK) accept();break;
    case OFF:case MIN10:case MIN30:case MIN60:
        if (h.page==ASK && h.ask==AUTO) {h.interval=intervals[action-OFF];h.draw=1;}
        break;
    case SHOW_RX:open_page(RX);break;
    case SHOW_STA:open_page(STATIONS);break;
    case SHOW_MSG:open_page(MESSAGES);break;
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
    case SOURCE:h.source=(h.source+1)%3;h.sel=0;h.draw=1;break;
    case LIST_PREV:if (h.sel>=4) step(-4-h.sel%4);break;
    case LIST_NEXT:if ((h.sel/4+1)*4<h.n) step(4-h.sel%4);break;
    case RAW:h.raw=!h.raw;h.draw=1;break;
    case NEW:case REPLY:
        h.to[0]=h.msg[0]=0;
        if (action==REPLY && !h.detail.net && ax_call(h.detail.call,1)) strcpy(h.to,h.detail.call);
        open_page(COMPOSE);break;
    case RFUSER:case CALL:case DEST:case RADIUS:case TEXT:case PASS:
        h.editor=action;
        if (action==RFUSER) ui_entry_open("APRS RF CALL",UI_ENTRY_CALL,d->rfcall,9,typed);
        else if (action==PASS) ui_entry_open_secret_digits("APRS-IS PASS",5,typed);
        else if (action==RADIUS) ui_entry_open("1 - 500 km",UI_ENTRY_DIGITS,"",3,typed);
        else if (action==TEXT) ui_entry_open("APRS TEXT",UI_ENTRY_CALL,h.msg,24,typed);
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
    case UPLOAD:case POST:case AUTO:
        if (action==UPLOAD && g->relay) set(G_RF,0);
        else if (action==AUTO && (g->phase==IG_OK || g->minutes)) {
            h.interval=g->minutes?g->minutes:10;
            ask(action);
        }
        else if (g->phase!=IG_OK) fail(G_NEED_VERIFY);
        else if (action==UPLOAD && !g->watch) fail(G_NOT_BOUND);
        else ask(action);
        break;
    case SEND:{
        char from[12];
        if (!ready(g)) break;
        if (!rf_call(from)) {menu_ui_note(P2("请先设置本机射频呼号","Set the RF call first"));break;}
        if (h.page==COMPOSE && (!ax_call(h.to,1) || !strcmp(h.to,from) || !h.msg[0])) {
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
    render();
}
void p2_aprs_closed(void) {memset(&h,0,sizeof h);}
void p2_aprs_tick(void)
{
    if (!h.active || ui_popup_is_open()) return;
    if (!h.draw && (uint32_t)(lv_tick_get()-h.drawn)>=700) {
        struct p2_gate_info g;
        p2_gate_read(&g);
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
        if (e->value && e->id==KEY_MULTI_PUSH && h.page<=MESSAGES && h.n) handle(ROW+h.sel%4);
        return 1;
    }
    return 0;
}


#if SIM
const char *p25_aprs_view(int *text)
{
    static const char *const id[]={"rx","stations","messages","setup","igate","services","detail","compose","beacon","ask"};
    *text=(int)strlen(h.msg);
    return h.active?id[h.page]:"closed";
}
#endif
