/* This page grants permission to the next physical POWER hold only.
 * Leaving the page, invalid readings or a 30 s timeout revoke it.
 * The power task never reads LVGL objects or a mutable UI setting. */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "p2_charge.h"
#include "p2.h"
#include "dc_watch.h"
#include "charger.h"
#include "radio.h"
#include "usb.h"
#include "menu_ui.h"
#include "p2_coord.h"
#include "p2_return.h"
#include "remote.h"
#include "settings.h"

static struct {
    lv_obj_t *input, *pack, *note, *action, *word;
    void (*back)(void);
    unsigned last, since;
    int asked, reason;
} d;

static unsigned grant;
enum { ALLOW, CHECK, DISABLED, USB, RANGE, LOW, HIGH, UNSAFE };
static uint32_t ms(void) { return xTaskGetTickCount()*portTICK_PERIOD_MS; }

/* The PC never drives the battery controller or reads the bus. Copy
 * only the last complete on-screen sample, once a second. Neither the
 * coordinates nor the grid are exposed in this diagnostic record. */
static struct p2_live_status {
    uint32_t when;
    int valid, source, input, pack, current, on, charging, chinese, site;
    const char *page;
} live_status;

void p2_live_capture(void)
{
    struct saved_place site;
    const char *page=menu_ui_page();
    struct p2_live_status v={0};
    v.when=ms();
    v.valid=charger.ok && charger.polls>=2 && charger.sample_valid;
    v.source=charger_power();
    v.input=charger.source ? charger.vbus_mv : 0;
    v.pack=charger.vbat_mv;
    v.current=charger.ichg_ma;
    v.on=!!charger.enabled;
    v.charging=!!charger.charging;
    v.chinese=!!p2_return_chinese();
    v.site=p2_place_effective(&site);
    v.page=page && !strcmp(page,"WEATHER") ? "WEATHER" :
           page && !strcmp(page,"SAT") ? "SAT" :
           page && !strcmp(page,"MAP") ? "MAP" :
           page && !strcmp(page,"DC CHARGE") ? "CHARGE" : "OTHER";
    taskENTER_CRITICAL();
    live_status=v;
    taskEXIT_CRITICAL();
}

void p2_live_info(void)
{
    taskENTER_CRITICAL();
    struct p2_live_status v=live_status;
    taskEXIT_CRITICAL();
    int current=v.page && ms()-v.when<=2500u;
    int valid=current && v.valid;
    const char *source=!valid ? "NA" : v.source==CHARGER_ON_DC ? "DC" :
                       v.source==CHARGER_ON_USB ? "USB" : "BAT";
    say("Fusion live: ready=%d src=%s input=%d pack=%d ichg=%d on=%d charging=%d "
        "lang=%s page=%s site=%s\n",
        valid,source,valid?v.input:0,valid?v.pack:0,valid?v.current:0,
        current && v.on,valid && v.charging,!current?"NA":v.chinese?"ZH":"EN",
        current?v.page:"OTHER",!current?"NA":v.site==SITE_FIXED?"FIXED":
        v.site==SITE_GPS?"GPS":"NONE");
}

/* An all-zero token never authorizes. Clear it on leaving the page,
 * including a return by a hardware key. */
int p2_charge_armed(void)
{
    unsigned token=__atomic_load_n(&grant,__ATOMIC_ACQUIRE);
    return token && (uint32_t)(ms()-(token-1u))<30000u;
}

static int check(void)
{
    uint8_t disabled=1;
    SETTINGS_FIELD(charge_off,&disabled);
    if (!settings_ready() || settings_held() || !charger.ok || !charger.sample_valid || charger.polls<2)
        return CHECK;
    if (disabled || !charger.enabled)
        return DISABLED;
    if (radio_tx.on || (charger.status & 0x3BFF))
        return UNSAFE;
    if (usb_state()!=USB_NO_CABLE)
        return USB;
    if (charger.source) {
        if (charger_power()!=CHARGER_ON_DC)
            return USB;
        if (charger.vbus_mv<DC_MIN_MV || charger.vbus_mv>DC_MAX_MV)
            return RANGE;
    }
    if (charger.vbat_mv<DC_PACK_MIN)
        return LOW;
    if (charger.vbat_mv>=DC_PACK_STOP)
        return HIGH;
    return ALLOW;
}

static const char *why(int reason)
{
    switch (reason) {
    case CHECK: return P2("等待电池和充电芯片读数","Waiting for valid battery and charger readings");
    case USB: return P2("请先拔下 USB 线，再仅用电池测试","Unplug USB and start on the battery");
    case RANGE: return P2("请检查外接电源，使用稳压 13.8 V","Check the supply. Use regulated 13.8 V DC");
    case LOW: return P2("无电池或电压偏低，请使用原厂充电","Pack missing or too low. Use Icom charging");
    case HIGH: return P2("电量较高，已关闭补电测试","Pack voltage high. Top-up test unavailable");
    case DISABLED: return P2("请在设置 → 电池开启「开机充电」","Enable charging in Set > Battery first");
    case UNSAFE: return P2("状态异常，请勿测试","Unsafe state. Test disabled");
    default: return P2("只对本次关机有效，退出此页即取消","One shutdown only. Leaving cancels it.");
    }
}

static void revoke(void)
{
    __atomic_store_n(&grant,0u,__ATOMIC_RELEASE);
    d.asked=0;
}

static void choose(lv_event_t *e)
{
    if (!P2_ID(e)) {
        revoke();
        if (d.back) d.back();
        return;
    }
    if (d.asked)
        revoke();
    else if (!check()) {
        d.since=ms();
        d.asked=1;
        __atomic_store_n(&grant,d.since+1u,__ATOMIC_RELEASE);
    }
    d.last=0;
    p2_charge_update();
}

void p2_charge_update(void)
{
    if (!d.note)
        return;
    int reason=check();
    unsigned now=ms();
    if (reason || (d.asked && !p2_charge_armed()))
        revoke();
    if (d.last && now-d.last<250 && reason==d.reason)
        return;
    d.last=now;
    d.reason=reason;
    char s[96];
    if (!charger.ok || !charger.sample_valid || charger.polls<2)
        lv_snprintf(s,sizeof s,"--");
    else if (!charger.source)
        lv_snprintf(s,sizeof s,"%s",P2("仅电池","Battery"));
    else
        lv_snprintf(s,sizeof s,"%s  %d.%02d V",charger_power()==CHARGER_ON_DC ? "DC" : "USB",
                    charger.vbus_mv/1000,(charger.vbus_mv/10)%100);
    lv_label_set_text(d.input,s);
    if (!charger.ok || !charger.sample_valid || charger.polls<2 || charger_no_battery())
        lv_snprintf(s,sizeof s,"--");
    else
        lv_snprintf(s,sizeof s,"%d.%02d V",charger.vbat_mv/1000,(charger.vbat_mv/10)%100);
    lv_label_set_text(d.pack,s);
    if (d.asked) {
        unsigned left=30u-(now-d.since)/1000u;
        lv_snprintf(s,sizeof s,P2("%u 秒内在此页长按 POWER 关机","Hold POWER here within %u s"),left);
        lv_label_set_text(d.note,s);
    } else
        lv_label_set_text(d.note,why(reason));
    lv_obj_set_style_text_color(d.note,ui_c(reason?F_RED:d.asked?F_MINT:F_ACC),0);
    lv_label_set_text(d.word,d.asked?P2("取消本次","Disarm"):P2("本次启用","Arm once"));
    p2_fill(d.action,d.asked?F_WARM:reason?F_TILE:F_ACC,7);
    lv_obj_set_style_text_color(d.word,ui_c(reason?F_SUB:F_INK),0);
}

void p2_charge_open(lv_obj_t *root,void (*back)(void))
{
    p2_charge_close();
    d.back=back;
    lv_obj_t *bar=p2_box(root,0,0,480,41,F_TOP,0);
    p2_icon(p2_button(bar,0,0,46,41,F_TOP,0,0,0,choose,0),&p2_ic_back,0,0,F_TXT);
    lv_obj_align(p2_label(bar,P2("关机充电","DC top-up"),18,F_TXT,0,0),LV_ALIGN_LEFT_MID,52,0);
    lv_obj_align(p2_label(bar,P2("实机测试 · 仅限 DC","Bench test · DC only"),14,F_WARM,0,0),
                 LV_ALIGN_RIGHT_MID,-13,0);
    lv_obj_t *row=p2_box(root,8,45,464,38,F_TILE,6);
    p2_label(row,P2("电源","Input"),14,F_SUB,-194,0);
    d.input=p2_label(row,"",16,F_TXT,-87,0);
    p2_box(row,231,7,1,24,F_EDGE,0);
    p2_label(row,P2("电池","Pack"),14,F_SUB,56,0);
    d.pack=p2_label(row,"",16,F_MINT,158,0);
    p2_label(root,P2("关机后 2 分钟内接入 13.8 V 稳压电源","Connect regulated 13.8 V DC within 2 min of shutdown"),16,F_TXT,0,-36);
    p2_label(root,P2("低电流补电，最长 30 分钟，短按 POWER 停止","Low current, 30 min max. Tap POWER to stop."),14,F_SUB,0,-11);
    p2_label(root,P2("原装电池 · 10 至 40 °C · 全程看护，异常立即断电","Icom pack · 10–40 °C · Stay present. Unplug if abnormal."),14,F_WARM,0,13);
    p2_label(root,P2("橙灯表示正在充电，熄灭不代表充满","Orange means charging. Dark does not mean full."),14,F_SUB,0,36);
    d.note=p2_label(root,"",16,F_ACC,0,63);
    p2_button(root,8,219,192,46,F_BTN,P2("返回","Back"),16,F_TXT,choose,0);
    d.action=p2_button(root,206,219,266,46,F_ACC,0,0,0,choose,1);
    d.word=p2_label(d.action,"",18,F_INK,0,0);
    p2_charge_update();
}

void p2_charge_close(void)
{
    revoke();
    memset(&d,0,sizeof d);
}
