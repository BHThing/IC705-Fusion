/* First interactive frame of APP.BIN. The original loader and BOOT.BIN
 * have already run. There is deliberately no "jump to ROM" or SD rename.
 * Off hands control to the regular power task which flushes pending writes. */
#include "p2.h"
#include "keys.h"
#include "dials.h"
enum { START_FUSION, START_FACTORY, START_LANG, START_CANCEL, START_OFF };
static struct {
    lv_obj_t *root, *fusion, *factory;
    int en, confirm, busy, focus;
    volatile int off;
} boot;
#define B(z,e) (boot.en ? (e) : (z))
static void paint(void);
static void pick(int id)
{
    if(!boot.root || boot.busy)return;
    switch(id){
    case START_FUSION: {
        lv_obj_t *old=boot.root;
        boot.root=boot.fusion=boot.factory=0;
        lv_obj_delete(old);
        return;
    }
    case START_FACTORY: boot.confirm=1;break;
    case START_CANCEL: boot.confirm=0;break;
    case START_LANG: boot.en=!boot.en;break;
    case START_OFF:
        if(!boot.confirm)return;
        boot.busy=1;
        paint();
        boot.off=1;
        return;
    default: return;
    }
    paint();
}
static void tap(lv_event_t *e) { pick(P2_ID(e)); }
static void choice(int which)
{
    int left=which==START_FUSION;
    lv_obj_t *o=p2_button(boot.root,left?10:245,56,225,158,left?F_DEEP:F_TILE,
                          0,0,0,tap,which);
    if(left)boot.fusion=o;
    else boot.factory=o;
    lv_obj_set_style_radius(o,12,0);
    p2_edge(o,left?F_ACC:F_EDGE);
    p2_icon(o,left?&p2_ic_sd:&p2_ic_radio,0,-34,left?F_ACC:F_BLUE);
    p2_icon(o,&p2_ic_next,92,-57,left?F_ACC:F_SUB);
    p2_label(o,left?"Fusion P2.2":B("原厂 1.40","Icom 1.40"),22,F_TXT,0,19);
    p2_label(o,left?B("从 SD 卡继续启动","Continue from SD"):B("关机后按住 POWER","Power cycle required"),
             16,left?0xa7edf7:0xc0d0e3,0,52);
}
static void mark(int index)
{
    if(!boot.fusion||!boot.factory)return;
    boot.focus=index;
    p2_edge(boot.fusion,index==0?F_ACC:F_EDGE);
    p2_fill(boot.fusion,index==0?F_DEEP:F_TILE,12);
    p2_edge(boot.factory,index==1?F_ACC:F_EDGE);
    p2_fill(boot.factory,index==1?F_DEEP:F_TILE,12);
}
static void paint(void)
{
    lv_obj_t *o, *base=boot.root;
    boot.factory=boot.fusion=0;
    lv_obj_clean(base);
    if(boot.busy){
        p2_icon(base,&p2_ic_power,0,-24,F_ACC);
        p2_label(base,B("正在关机，请稍候","Switching off..."),18,F_TXT,0,15);
        p2_label(base,B("请勿取出存储卡","Leave the SD card in place"),16,F_SUB,0,51);
        return;
    }
    o=p2_box(base,0,0,480,45,F_TOP,0);
    p2_box(base,0,44,480,1,F_EDGE,0);
    p2_label(o,boot.confirm?B("启动原厂 1.40","Start Icom 1.40"):B("选择启动系统","Choose system"),18,F_TXT,0,0);
    if(!boot.confirm)p2_label(o,"IC-705",16,F_SUB,-199,0);
    else p2_icon(p2_button(o,3,2,52,40,F_TOP,0,0,0,tap,START_CANCEL),&p2_ic_back,0,0,F_TXT);
    o=p2_button(base,407,3,67,38,F_DEEP,0,0,0,tap,START_LANG);
    p2_icon(o,&p2_ic_lang,-14,0,F_ACC);
    p2_label(o,B("EN","中"),16,F_ACC,11,0);
    if(!boot.confirm){
        choice(START_FUSION);
        choice(START_FACTORY);
        mark(boot.focus);
        p2_icon(base,&p2_ic_power,B(-132,-179),111,F_SUB);
        p2_label(base,B("开机时长按 POWER 可直接进入原厂","Hold POWER at startup for Icom"),16,F_SUB,12,111);
        return;
    }
    for(int i=0;i<2;++i){
        o=p2_box(base,14,56+62*i,452,54,F_TILE,9);
        p2_label(p2_box(o,10,12,30,30,F_DEEP,15),i?"2":"1",18,F_ACC,0,0);
        const char *s=i?B("按住 POWER 约 0.5 秒，再松手。","Hold POWER for 0.5 s, then release.")
                       :B("点「确认关机」，等待屏幕熄灭。","Tap Power off. Wait for a dark screen.");
        lv_obj_align(p2_label(o,s,16,i?F_ACC:F_TXT,0,0),LV_ALIGN_LEFT_MID,52,0);
    }
    p2_label(base,B("保留卡上的 Fusion 和个人文件","Fusion and your SD files stay in place"),14,F_SUB,0,57);
    p2_button(base,10,216,193,47,F_BTN,B("取消","Cancel"),18,F_TXT,tap,START_CANCEL);
    o=p2_button(base,212,216,258,47,F_ACC,0,0,0,tap,START_OFF);
    p2_icon(o,&p2_ic_power,-48,0,F_INK);
    p2_label(o,B("确认关机","Power off"),18,F_INK,14,0);
}
void p2_start_open(int en)
{
    if(boot.root)return;
    boot.off=0;
    boot.en=!!en;
    boot.focus=boot.confirm=boot.busy=0;
    boot.root=p2_box(lv_layer_top(),0,0,480,272,F_BG,0);
    lv_obj_add_flag(boot.root,LV_OBJ_FLAG_CLICKABLE);
    paint();
}
int p2_start_off(void){return boot.off;}
int p2_start_active(void){return boot.root!=0;}
int p2_start_input(const struct input_event *e)
{
    if(!boot.root)return 0;
    if(boot.busy||e->from_start)return 1;
    if(e->type==INPUT_KEY && e->value) {
        if(e->id==KEY_EXIT && boot.confirm)pick(START_CANCEL);
        else if(e->id==KEY_MULTI_PUSH && !boot.confirm)pick(boot.focus?START_FACTORY:START_FUSION);
    }
    if(!boot.confirm && e->type==INPUT_DIAL && (e->id==DIAL_MAIN||e->id==DIAL_MULTI))
        mark(e->value>0);
    /* Touch events are passed on to lv_port_touch by the host. */
    return 1;
}
