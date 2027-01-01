/* Time Set and the main clock share one view. The UDP state machine runs
 * in wifi_task. Never resolve a host, poll a socket or save a file here. */
#include "p2.h"
#include "p2_clock_ui.h"
#include "p2_clock.h"
#include "p2_sync.h"
#include "FreeRTOS.h"
#include "task.h"
#include "lib.h"
#include "menu_ui.h"
#include "popup.h"
#include "keys.h"
#include "dials.h"
#include "timeset.h"
#include "tz_clock.h"

enum { TC_GPS,TC_AUTO,TC_SYNC,TC_HOST,TC_MANUAL,TC_ZONE,TC_WLAN,TC_EDIT=10,
       TC_LESS=16,TC_MORE,TC_SAVE,TC_DEL,TC_DEFAULT,TC_ERASE,TC_ACCEPT,TC_CHAR=32 };
static struct {
    int id, edit, server, field, turns[2], val[6];
    uint32_t when, override_at;
    lv_obj_t *local,*utc,*offset,*source,*gps,*auto_label,*net,*host,*status,*last;
    lv_obj_t *digit[6],*box[6],*error,*entry,*hint;
    char address[P2_HOST_LEN+1];
    const char *note;
} tm;
static const char alphabet[]="1234567890qwertyuiopasdfghjkl-zxcvbnm.";
static uint32_t ms(void) { return xTaskGetTickCount()*portTICK_PERIOD_MS; }
static void on_tap(lv_event_t *e);
static void sync_text(lv_obj_t *o,const char *s)
{
    if (strcmp(lv_label_get_text(o),s)) lv_label_set_text(o,s);
}
static lv_obj_t *button(lv_obj_t *card,int x,int y,int w,int h,int id,const char *s,int key)
{
    return p2_button(card,x,y,w,h,key?F_ACC:F_BTN,s,16,key?F_INK:F_TXT,on_tap,id);
}
static void card_style(lv_obj_t *card)
{
    lv_obj_set_style_bg_grad_dir(card,LV_GRAD_DIR_NONE,0);
    p2_fill(card,F_BG,8);
    p2_edge(card,F_EDGE);
}
static void closed(void) { tm.id=0; }
static void edit_closed(void) { tm.edit=0; tm.when=0; }
static void host_closed(void) { tm.server=0; tm.when=0; }
int p2_time_view(void) { return !tm.id?0:tm.server?3:tm.edit?2:1; }

static const char *source_name(enum utc_src src)
{
    switch(src) {
    case UTC_NETWORK: return "NTP";
    case UTC_NET_HELD: return P2("网络保持","NTP hold");
    case UTC_GPS: return "GPS";
    case UTC_HELD: return P2("GPS 保持","GPS hold");
    case UTC_MANUAL: return P2("手动","Manual");
    case UTC_CHIP: return "RTC";
    default: return P2("未校时","No time");
    }
}
static const char *net_text(int result)
{
    switch (result) {
    case CT_OFF: return P2("自动网络校时已关，仍可立即校时","Auto sync off. Sync now is available.");
    case CT_WAIT: return P2("等待 Wi-Fi 连接，请检查无线局域网设置","Waiting for Wi-Fi. Check WLAN settings.");
    case CT_ASK: case CT_QUEUED: return P2("正在向时间服务器查询","Requesting network time");
    case CT_OK: return P2("网络校时成功","Network time received");
    case CT_DNS: return P2("服务器地址解析失败","Cannot resolve the time server");
    case CT_SOCKET: return P2("网络不可用，请检查 Wi-Fi","Network unavailable. Check Wi-Fi.");
    case CT_TIMEOUT: return P2("校时超时，请检查网络和 UDP 123","Timeout. Check network and UDP port 123.");
    case CT_BAD: return P2("时间回复无效，已保留原时间","Invalid reply. Clock unchanged.");
    case CT_LIMIT: return P2("查询间隔过短，请稍后再试","Rate limited. Please try later.");
    case CT_DENY: return P2("服务器拒绝查询，请更换服务器","Access refused. Change the server.");
    default: return P2("未校时","Not synchronized");
    }
}

void p2_time_summary(char *out,int size)
{
    struct p2_time_info t;
    p2_clock_info(&t,ms());
    const char *s=!t.online?P2("未联网","Offline"):t.state==CT_OK?P2("已同步","Synced"):
                  t.state==CT_ASK?P2("查询中","Syncing"):t.state==CT_QUEUED?P2("等待","Waiting"):
                  t.state==CT_OFF?P2("可单次","Manual"):P2("检查网络","Check Wi-Fi");
    lv_snprintf(out,size,"%s  %s",t.cfg.automatic?"ON":"OFF",s);
}

void p2_time_tick(void)
{
    if (!tm.id || ui_popup_id()!=tm.id) return;
    uint32_t now=ms();
    if (tm.when && now-tm.when<240u) return;
    tm.when=now;
    char a[45],b[32],t[110];
    struct p2_time_info net;
    struct utc_now u;
    utc_clock_get(&u);
    p2_clock_info(&net,now);
    utc_clock_local(a,sizeof a);
    lv_snprintf(t,sizeof t,"%s   %s",P2("本地","Local"),a);
    sync_text(tm.local,t);
    utc_clock_utc(a,sizeof a);
    utc_clock_date(b,sizeof b);
    lv_snprintf(t,sizeof t,"UTC   %s   %s",b,a);
    sync_text(tm.utc,t);
    int zone=tz_clock_offset_min(), absmin=zone<0?-zone:zone;
    lv_snprintf(t,sizeof t,"UTC%c%02d:%02d",zone<0?'-':'+',absmin/60,absmin%60);
    sync_text(tm.offset,t);
    sync_text(tm.source,source_name(u.src));
    sync_text(tm.gps,net.cfg.gps?"GPS   ON":"GPS   OFF");
    sync_text(tm.auto_label,net.cfg.automatic?P2("NTP 自动   ON","Auto NTP   ON"):
                                               P2("NTP 自动   OFF","Auto NTP   OFF"));
    sync_text(tm.net,net.online?"Wi-Fi  >":P2("联网  >","WLAN  >"));
    lv_obj_set_style_text_color(tm.net,ui_c(net.online?F_MINT:F_WARM),0);
    if (strlen(net.cfg.host)>24) {
        memcpy(a,net.cfg.host,21);
        memcpy(a+21,"...",4);
    }
    else lv_snprintf(a,sizeof a,"%s",net.cfg.host);
    lv_snprintf(t,sizeof t,"%s   %s",P2("服务器","Server"),a);
    sync_text(tm.host,t);
    if (tm.note && now-tm.override_at>=2600u) tm.note=0;
    struct p2_tick tick;
    p2_radio_read(0,&tick);
    const char *msg=tm.note?tm.note:net_text(net.state);
    int weak=tick.kind==SYNC_AGED || tick.kind==SYNC_SLOW;
    int clear=net.state==CT_OK || net.state==CT_WAIT || net.state==CT_OFF;
    if (!tm.note && clear && tick.kind==SYNC_NTP) {
        lv_snprintf(t,sizeof t,P2("%s  ·  FT8 / FT4 / 卫星时钟就绪  %u 分钟",
                                    "%s  ·  FT8 / FT4 / SAT clock  %u min"),
                    net.online?"NTP":P2("离线保持","Offline"),
                    (unsigned)((SYNC_LEASE-tick.age_ms+59999u)/60000u));
        msg=t;
    } else if (!tm.note && clear && weak) {
        msg=tick.kind==SYNC_AGED?
            P2("网络时间已过期，请重新校时后再通联","NTP expired. Sync before FT8 / FT4 or tracking."):
            P2("网络延迟高，仅用于显示，请重新校时","High delay. Display only. Sync again.");
    }
    sync_text(tm.status,msg);
    lv_obj_set_style_text_color(tm.status,ui_c(!tm.note && weak?F_WARM:
            !tm.note && clear && (tick.kind==SYNC_NTP || net.state==CT_OK)?F_MINT:
            net.state>=CT_DNS && net.state<=CT_DENY?F_WARM:F_TXT),0);
    if (net.online && net.cfg.automatic && net.next_s &&
        net.state>=CT_DNS && net.state<=CT_LIMIT)
        lv_snprintf(t,sizeof t,P2("%u 秒后自动重试","Retry in %u s"),(unsigned)net.next_s);
    else if (net.last_sync) {
        struct timeset_tm n;
        timeset_civil(net.last_sync,&n);
        lv_snprintf(t,sizeof t,P2("上次校时  %02d-%02d  %02d:%02d:%02d UTC    往返 %u ms",
                                  "Last NTP  %02d-%02d  %02d:%02d:%02d UTC    RTT %u ms"),
                    n.month,n.day,n.hh,n.mm,n.ss,(unsigned)net.rtt);
    }
    else if (!net.cfg.automatic && !net.cfg.gps)
        lv_snprintf(t,sizeof t,"%s",P2("GPS 和 NTP 自动校时均已关闭","GPS and automatic NTP sync are off"));
    else if (!net.cfg.gps)
        lv_snprintf(t,sizeof t,"%s",P2("联网自动校时，通联时加快更新","Sync online, more often during FT and SAT"));
    else if (!net.cfg.automatic)
        lv_snprintf(t,sizeof t,"%s",P2("使用 GPS 校时，联网后可单次查询","GPS sync on. Manual NTP available online."));
    else lv_snprintf(t,sizeof t,"%s",P2("GPS 有效时优先，联网后可自动校时","Live GPS takes priority over network time"));
    sync_text(tm.last,t);
}

void p2_time_open(void)
{
    lv_obj_t *card=ui_popup_open(3,3,474,266,"",closed);
    memset(&tm,0,sizeof tm);
    card_style(card);
    tm.id=ui_popup_id();
    p2_label(card,P2("时间设置","Time set"),18,F_TXT,-171,-114);
    tm.offset=p2_label(card,"",14,F_SUB,-33,-114);
    tm.source=p2_label(card,"",16,F_MINT,83,-114);
    tm.net=p2_label(button(card,366,3,99,29,TC_WLAN,0,0),"",14,F_SUB,0,0);
    lv_obj_t *row=p2_box(card,9,35,456,38,F_TOP,6);
    tm.local=p2_label(row,"",18,F_TXT,-128,0);
    tm.utc=p2_label(row,"",14,F_SUB,94,0);
    tm.gps=p2_label(button(card,9,79,128,40,TC_GPS,0,0),"",16,F_ACC,0,0);
    tm.auto_label=p2_label(button(card,143,79,164,40,TC_AUTO,0,0),"",16,F_ACC,0,0);
    button(card,313,79,152,40,TC_SYNC,P2("立即校时","Sync now"),1);
    tm.host=p2_label(button(card,9,125,456,37,TC_HOST,0,0),"",16,F_TXT,0,0);
    tm.status=p2_label(card,"",16,F_TXT,0,44);
    tm.last=p2_label(card,"",14,F_SUB,0,68);
    button(card,9,217,180,40,TC_MANUAL,P2("手动日期和时间","Set date / time"),0);
    button(card,195,217,162,40,TC_ZONE,P2("时区设置","UTC offset"),0);
    ui_popup_place_return(363,217,102,40);
    p2_time_tick();
}

static void refresh_date(void)
{
    for (int i=0;i<6;i++) {
        char s[10];
        lv_snprintf(s,sizeof s,"%02d",tm.val[i]);
        sync_text(tm.digit[i],s);
        p2_fill(tm.box[i],tm.field==i?F_ACC:F_BTN,6);
        lv_obj_set_style_text_color(tm.digit[i],ui_c(tm.field==i?F_INK:F_TXT),0);
    }
    sync_text(tm.error,P2("保存将关闭 GPS 和 NTP 自动校时","Saving turns off GPS and automatic NTP sync"));
}
static void adjust(int change)
{
    static const int lo[]={2020,1,1,0,0,0}, span[]={80,12,31,24,60,60};
    int i=tm.field;
    /* Clamp to the shorter month when rolling from the 31st or
     * moving out of a leap year. Saving still validates UTC limits. */
    int count=span[i];
    if (i<=2) {
        if (i<2) tm.val[i]=lo[i]+((tm.val[i]-lo[i]+change)%count+count)%count;
        count=31;
        while (count>28 && !timeset_unix_of(tm.val[0],tm.val[1],count,0,0,0)) --count;
        if (tm.val[2]>count) tm.val[2]=count;
    }
    if (i>=2) tm.val[i]=lo[i]+((tm.val[i]-lo[i]+change)%count+count)%count;
    refresh_date();
}
static void manual_open(void)
{
    lv_obj_t *card=ui_popup_push(3,3,474,266,"",edit_closed);
    card_style(card);
    tm.edit=ui_popup_id();
    tm.field=0;
    tm.turns[0]=tm.turns[1]=0;
    struct timeset_tm n;
    uint32_t now=utc_clock_unix();
    if (now) now+=(uint32_t)(tz_clock_offset_min()*60);
    if (now<P2_MIN_DATE || now>=P2_AFTER_DATE) now=1767225600u;
    timeset_civil(now,&n);
    int val[6]={n.year,n.month,n.day,n.hh,n.mm,n.ss};
    memcpy(tm.val,val,sizeof val);
    const char *labels[]={P2("年","Year"),P2("月","Month"),P2("日","Day"),
                          P2("时","Hour"),P2("分","Min"),P2("秒","Sec")};
    p2_label(card,P2("手动校时   /   本地时间","Manual setting   /   Local time"),18,F_TXT,0,-109);
    for (int i=0;i<6;i++) {
        int x=9+i*77;
        p2_label(card,labels[i],14,F_SUB,x+35-237,-75);
        tm.box[i]=button(card,x,73,71,48,TC_EDIT+i,0,0);
        tm.digit[i]=p2_label(tm.box[i],"",18,F_TXT,0,0);
    }
    button(card,9,132,90,42,TC_LESS,"-",0);
    button(card,375,132,90,42,TC_MORE,"+",0);
    p2_label(card,P2("转动 MAIN 或 MULTI，按 MULTI 换项","Turn dial · Push MULTI for next"),14,F_SUB,0,20);
    tm.error=p2_label(card,"",16,F_WARM,0,63);
    button(card,9,217,344,40,TC_SAVE,P2("保存本地时间","Save local time"),1);
    ui_popup_place_return(360,217,105,40);
    refresh_date();
}

static void host_text(void)
{
    int n=(int)strlen(tm.address);
    char text[74];
    if (n>29) lv_snprintf(text,sizeof text,"...%s",tm.address+n-26);
    else lv_snprintf(text,sizeof text,"%s",tm.address);
    sync_text(tm.entry,text);
    sync_text(tm.hint,p2_clock_host(tm.address,0)?P2("域名或 IPv4","Host or IPv4"):
                                                   P2("地址无效","Invalid host"));
}
static void server_open(const char *current)
{
    lv_obj_t *card=ui_popup_push(3,3,474,266,"",host_closed);
    card_style(card);
    tm.server=ui_popup_id();
    memcpy(tm.address,current,sizeof tm.address);
    p2_label(card,P2("NTP 服务器","NTP server"),16,F_TXT,-164,-115);
    tm.hint=p2_label(card,"",14,F_SUB,0,-115);
    button(card,348,4,117,30,TC_DEFAULT,P2("默认","Default"),0);
    tm.entry=p2_label(card,"",16,F_ACC,0,-83);
    for (int i=0;alphabet[i];i++) {
        char name[2]={alphabet[i],0};
        button(card,9+i%10*46,68+i/10*36,42,33,TC_CHAR+i,name,0);
    }
    button(card,377,176,88,33,TC_DEL,"DEL",0);
    button(card,9,217,137,40,TC_ERASE,P2("清空","Clear"),0);
    button(card,152,217,198,40,TC_ACCEPT,P2("保存","Save"),1);
    ui_popup_place_return(356,217,109,40);
    host_text();
}

static void on_tap(lv_event_t *e)
{
    int i=P2_ID(e);
    struct p2_time_info n;
    uint32_t now=ms();
    p2_clock_info(&n,now);
    if (tm.server) {
        int count=(int)strlen(tm.address);
        if (i==TC_ACCEPT) {
            if (p2_clock_set_host(tm.address)) ui_popup_close();
            else host_text();
            return;
        }
        if (i==TC_DEL && count) tm.address[count-1]=0;
        if (i==TC_DEFAULT) memcpy(tm.address,P2_HOST_DEFAULT,sizeof P2_HOST_DEFAULT);
        if (i==TC_ERASE) tm.address[0]=0;
        if (i>=TC_CHAR && i<TC_CHAR+(int)sizeof alphabet-1 && count<P2_HOST_LEN) {
            tm.address[count]=alphabet[i-TC_CHAR];
            tm.address[count+1]=0;
        }
        host_text();
        return;
    }
    if (tm.edit) {
        if (i==TC_SAVE) {
            int *v=tm.val;
            uint32_t local=timeset_unix_of(v[0],v[1],v[2],v[3],v[4],v[5]);
            if (local && p2_clock_manual(now,local-(uint32_t)(tz_clock_offset_min()*60)))
                ui_popup_close();
            else sync_text(tm.error,P2("日期或时间超出范围","Invalid date or time"));
        } else if (i>=TC_EDIT && i<=TC_EDIT+5) {
            tm.field=i-TC_EDIT;
            tm.turns[0]=tm.turns[1]=0;
            refresh_date();
        } else if (i==TC_LESS || i==TC_MORE) adjust(i==TC_MORE?1:-1);
        return;
    }
    tm.note=0;
    if (i==TC_GPS) p2_clock_set_gps(!n.cfg.gps);
    if (i==TC_AUTO) p2_clock_auto(!n.cfg.automatic);
    if (i==TC_HOST) server_open(n.cfg.host);
    if (i==TC_SYNC) {
        int result=p2_clock_request(now);
        if (result!=CT_QUEUED && result!=CT_ASK) {
            tm.note=net_text(result);
            tm.override_at=now;
        }
    }
    if (i==TC_MANUAL) manual_open();
    if (i==TC_ZONE || i==TC_WLAN) {
        ui_popup_close(); menu_ui_show(i==TC_WLAN?P_WLAN:P_TIME); return;
    }
    tm.when=0;
    p2_time_tick();
}

int p2_time_input(const struct input_event *e)
{
    if (!tm.id || e->type==INPUT_TOUCH) return 0;
    if (e->type==INPUT_KEY && e->value) {
        if (e->id==KEY_EXIT) ui_popup_close();
        else if (e->id==KEY_MULTI_PUSH && tm.edit) {
            tm.field=(tm.field+1)%6; tm.turns[0]=tm.turns[1]=0;
            refresh_date();
        }
    } else if (e->type==INPUT_DIAL && tm.edit && (e->id==DIAL_MAIN||e->id==DIAL_MULTI)) {
        int *turn=&tm.turns[e->id==DIAL_MULTI];
        *turn+=e->value;
        if (*turn/4) adjust(*turn/4);
        *turn%=4;
    } else if (e->type==INPUT_DIAL && e->id==DIAL_AF) return 0;
    return 1;
}
