/* Read-only. Nothing on this page is needed to arm deep standby.
 * USB diagnostics report the real input level while the APP is awake,
 * never an inference about what happened in the powered-off interval. */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "p2_charge.h"
#include "p2.h"
#include "power.h"
#include "charger.h"
#include "usb.h"
#include "menu_ui.h"
#include "p2_coord.h"
#include "p2_return.h"
#include "remote.h"
#include "duplex.h"
#include "txfreq.h"
#include "tx_guard.h"
#include "p2_filter.h"
#include "p2_clock.h"
#include "p2_sync.h"
#include "ft8_rx.h"
#include "ft8_tx.h"
#include "p2_tools.h"
#include "p2_clock_ui.h"
#include "p2_offset.h"
#include "radio_ui.h"

static struct {
    lv_obj_t *input, *pack, *note, *sense;
    void (*back)(void);
    unsigned last;
} d;

static uint32_t ms(void) { return xTaskGetTickCount()*portTICK_PERIOD_MS; }

/* The PC never drives the battery controller or reads the bus. Copy
 * only the last complete on-screen sample, once a second. Neither the
 * coordinates nor the grid are exposed in this diagnostic record. */
static struct p2_live_status {
    uint32_t when;
    int valid, source, input, pack, current, on, charging, chinese, site, dc, usb;
    const char *page;
    unsigned hz, stored, draft, step, preview;
    int mode, dir, draft_dir, rit, fil, nominal, adjust, shape, pbt, peek;
    char role[16];
    struct radio_ui_report home;
    int clock_source,clock_auto,clock_gps,clock_online,clock_status,clock_view;
    unsigned clock_last,clock_rtt;
    unsigned precision,age,operating_site,site_origin,ft,sequencer,tracking;
    struct panel_edges edges;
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
    struct p2_time_info ti;
    struct utc_now utc;
    v.clock_source=utc_clock_get(&utc);
    p2_clock_info(&ti,v.when);
    v.clock_auto=ti.cfg.automatic;
    v.clock_gps=ti.cfg.gps;
    v.clock_online=ti.online;
    v.clock_status=ti.state;
    v.clock_last=ti.last_sync;
    v.clock_rtt=ti.rtt;
    v.clock_view=p2_time_view();
    struct p2_tick tick;
    struct ft8_rx_status rx;
    p2_radio_read(0,&tick);
    v.precision=tick.kind;
    v.age=tick.age_ms/1000u;
    v.operating_site=p2_place_operating(&site);
    if (v.operating_site) v.site_origin=site.origin;
    else {
        char grid[7],saved[6];
        SETTINGS_FIELD(ft8_grid,&saved);
        if (p2_ft_grid(FT8_M_FT8,saved,grid)==SITE_GRID) v.operating_site=SITE_GRID;
    }
    ft8_rx_status(&rx);
    v.ft=rx.state==FT8_RX_OFF?0:rx.mode+1;
    v.sequencer=!!ft8_tx_hurry();
    v.tracking=p2_tools_tracking();
    v.dc=power_dc_present();
    v.usb=usb_state()!=USB_NO_CABLE;
    v.page=page && !strcmp(page,"WEATHER") ? "WEATHER" :
           page && !strcmp(page,"SAT") ? "SAT" :
           page && !strcmp(page,"MAP") ? "MAP" :
           page && !strcmp(page,"DC CHARGE") ? "CHARGE" : "OTHER";
    /* Snapshot in the GUI task. The serial reader never consults LVGL,
     * the file system, or a knob callback. Expose the committed offset
     * separately from the transient keypad / wheel draft. */
    if (radio.rx && !radio_tx.on && radio.mode>=0 && radio.mode<RADIO_MODES) {
        v.hz=radio.hz;
        v.mode=radio.mode;
        v.rit=radio.rit;
        lv_snprintf(v.role,sizeof v.role,"%s",radio_ui_multi_role());
        for (char *p=v.role;*p;p++) if (*p==' ') *p='_';
        radio_ui_report(&v.home);
        v.dir=duplex_dir_at(v.mode,v.hz,0);
        v.stored=duplex_offset_at(v.hz);
        v.draft=p2_offset_draft();
        v.step=p2_offset_step();
        v.draft_dir=p2_offset_direction();
        v.preview=p2_offset_preview();
        v.pbt=p2_pbt_selected()+1;
        v.peek=p2_pbt_visible();
        v.adjust=p2_filter_active() ? (p2_filter_bandwidth()?2:1) : 0;
        int f=radio.filter;
        v.nominal=p2_filter_width(v.mode,f);
        if (p2_filter_edges(v.mode,f,&v.edges)) {
            v.fil=radio_filter_slot(v.mode,f)+1;
            v.shape=radio_shape_of(v.mode);
        }
        if (v.hz!=radio.hz || v.mode!=radio.mode || !radio.rx || radio_tx.on) v.hz=0;
    }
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
        "lang=%s page=%s site=%s dcin=%d usb=%d wake=%04x keep=1\n",
        valid,source,valid?v.input:0,valid?v.pack:0,valid?v.current:0,
        current && v.on,valid && v.charging,!current?"NA":v.chinese?"ZH":"EN",
        current?v.page:"OTHER",!current?"NA":v.site==SITE_FIXED?"FIXED":
        v.site==SITE_GPS?"GPS":"NONE",current?v.dc:-1,current?v.usb:-1,POWER_WAKE_NORMAL);
    if (!current) return;
    /* Never include the operator's configured server, IP or SSID. */
    say("Fusion time: src=%d gps=%d auto=%d net=%d state=%d last=%u rtt=%u page=%d\n",
        v.clock_source,v.clock_gps,v.clock_auto,v.clock_online,v.clock_status,
        v.clock_last,v.clock_rtt,v.clock_view);
    /* For the PC status only. Do not copy the station identity, locator,
     * peer, satellite name or even a rounded latitude/longitude. */
    say("Fusion sync: clock=%u age=%u site=%u origin=%u ft=%u qso=%u track=%u\n",
        v.precision,v.age,v.operating_site,v.site_origin,v.ft,v.sequencer,v.tracking);
    if (!v.hz) return;
    /* Each line must fit remote/console.c::say's 159 byte budget. */
    say("Fusion panel: hz=%u mode=%s knob=%s rit=%d dup=%d off=%u dir=%d val=%u step=%u tx=%u\n",
        v.hz,p2_mode_name(v.mode),v.role,v.rit,v.dir,v.stored,v.draft_dir,v.draft,v.step,v.preview);
    say("Fusion IF: fil=%d nominal=%d bw=%d sft=%d a=%d b=%d soft=%d page=%d sel=%d peek=%d\n",
        v.fil,v.nominal,v.edges.width,v.edges.shift,v.edges.a,v.edges.b,v.shape,v.adjust,v.pbt,v.peek);
    const struct radio_ui_report *h=&v.home;
    say("Fusion home: vfo=%d lock=%d scale=%d mem=%d call=%d fine=%d qtr=%d scope=%d speed=%d mark=%d ref2=%d\n",
        h->vfo,h->lock,h->scale,h->memory,h->call,h->fine,h->quarter,h->scope,h->speed,h->marker,h->ref2);
    say("Fusion RX: agc=%d notch=%d pos=%d width=%d nbLevel=%d depth=%d blank=%d nr=%d level=%d\n",
        h->agc,h->notch,h->pos,h->width,h->nb,h->depth,h->blank,h->nr,h->level);
}

static void choose(lv_event_t *e)
{
    (void)e;
    if (d.back) d.back();
}

void p2_charge_update(void)
{
    if (!d.note) return;
    unsigned now=ms();
    if (d.last && now-d.last<250) return;
    d.last=now;
    int live=charger.ok && charger.polls>=2 && charger.sample_valid;
    int dc=power_dc_present(), usb=usb_state()!=USB_NO_CABLE;
    int mismatch=live && dc!=(charger_power()==CHARGER_ON_DC);
    char s[72];
    if (!live) lv_snprintf(s,sizeof s,"--");
    else if (!charger.source) lv_snprintf(s,sizeof s,"%s",P2("仅电池","Battery"));
    else lv_snprintf(s,sizeof s,"%s  %d.%02d V",charger_power()==CHARGER_ON_DC?"DC":"USB",
                     charger.vbus_mv/1000,(charger.vbus_mv/10)%100);
    lv_label_set_text(d.input,s);
    if (!live || charger_no_battery()) lv_snprintf(s,sizeof s,"--");
    else lv_snprintf(s,sizeof s,"%d.%02d V",charger.vbat_mv/1000,(charger.vbat_mv/10)%100);
    lv_label_set_text(d.pack,s);
    lv_label_set_text(d.sense,dc?P2("已接入","Present"):P2("未接入","Absent"));
    lv_obj_set_style_text_color(d.sense,ui_c(dc?F_MINT:F_TXT),0);
    const char *reason= !live?P2("等待读数","Waiting for power readings"):
        mismatch?P2("DC 检测和输入电压不符，请检查电源","DC sense and voltage differ. Check the supply."):
        charger_no_battery()?P2("未检测到电池","Battery not detected"):
        usb?P2("关机前先拔下 USB 线","Unplug USB before switching off"):
        dc?P2("DC 已接入，正常关机即可，无需拔插","Leave DC connected and switch off normally"):
        P2("关机后可随时接入 DC，无需设置","Connect DC any time after shutdown");
    lv_label_set_text(d.note,reason);
    lv_obj_set_style_text_color(d.note,ui_c(!live||mismatch||charger_no_battery()?F_RED:
                                          usb?F_WARM:F_MINT),0);
}

void p2_charge_open(lv_obj_t *root,void (*back)(void))
{
    p2_charge_close();
    d.back=back;
    lv_obj_t *bar=p2_box(root,0,0,480,41,F_TOP,0);
    p2_icon(p2_button(bar,0,0,46,41,F_TOP,0,0,0,choose,0),&p2_ic_back,0,0,F_TXT);
    lv_obj_align(p2_label(bar,P2("关机充电","DC charging"),18,F_TXT,0,0),LV_ALIGN_LEFT_MID,52,0);
    lv_obj_align(p2_label(bar,P2("自动接管测试","Auto · Test"),16,F_MINT,0,0),LV_ALIGN_RIGHT_MID,-13,0);
    lv_obj_t *row=p2_box(root,8,46,464,61,F_TILE,6);
    for (int i=1;i<3;i++) p2_box(row,155*i,9,1,43,F_EDGE,0);
    p2_label(row,P2("电源","Input"),14,F_SUB,-155,-13);
    p2_label(row,P2("电池","Battery"),14,F_SUB,0,-13);
    p2_label(row,P2("DC 检测","DC sense"),14,F_SUB,155,-13);
    d.input=p2_label(row,"",16,F_TXT,-155,12);
    d.pack=p2_label(row,"",16,F_ACC,0,12);
    d.sense=p2_label(row,"",16,F_TXT,155,12);
    d.note=p2_label(root,"",16,F_ACC,0,-9);
    p2_label(root,P2("关机时尝试交给原厂充电，切换时可能短暂停充","OEM handoff may briefly pause charging"),16,F_TXT,0,21);
    p2_label(root,P2("应在充电时亮橙灯，充满后熄灯，需实机确认","Check on radio · Orange while charging, off when full"),14,F_SUB,0,45);
    p2_label(root,P2("使用原装电池和稳压 13.8 V 电源，首次请在场观察","Icom pack · Regulated 13.8 V · Supervise first use"),14,F_WARM,0,66);
    p2_button(root,8,219,464,46,F_BTN,P2("返回","Back"),16,F_TXT,choose,0);
    p2_charge_update();
}

void p2_charge_close(void)
{
    memset(&d,0,sizeof d);
}
