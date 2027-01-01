/* IC-705 Fusion — modal MODE, digital voice variants and picture routes.
 * Only explicit actions commit a choice. Drawing or turning the dial never
 * changes the radio. The card apps get typed launch arguments, never PTT. */
#include "p2.h"
#include "p2_filter.h"
#include "press.h"
#include "menu_ui.h"
#include "radio_ui.h"
#include "radio.h"
#include "keys.h"
#include "dials.h"
#include "popup.h"

enum { BACK=100, FT_TILE, DV_TILE, DATA_TILE, GPS_TILE, DPMR_TILE, FDV_TILE, NXDN_TILE,
       FDV_D,FDV_E,FDV_16, PIC_SSTV,PIC_DSTAR,PIC_YSF, PIC_ALBUM,PIC_RX,PIC_TX };
static struct {
    enum p2_sheet kind;
    int id, n, focus, selected, h;
    lv_obj_t *card, *key[12];
    int op[12], live[12];
    int picture, detected;
} sh;
static int ssb=RADIO_USB, cw=RADIO_CW, fsk=RADIO_RTTY;
static const char *const kind_name[] = {"SSTV","D-STAR","C4FM"};
static const char *const variant_args[] = {"mode=700D","mode=700E","mode=1600"};
static int mode(void)
{
    return radio_want_mode>=0?radio_want_mode:radio.rx?radio.mode:radio_ui_start_mode();
}
static uint32_t hz_now(void)
{
    return radio_want_hz?radio_want_hz:radio.hz?radio.hz:radio_ui_start_hz();
}
const char *p2_mode_name(int m)
{
    static const char *const names[RADIO_MODES] = {
        "LSB","USB","CW","CW-R","RTTY","AM","FM","WFM","D-STAR","DMR","C4FM",
        "P25","M17","NXDN48","NXDN96","RTTY-R","FreeDV" };
    if(panel_data_on(m))
        return m==RADIO_LSB?"LSB-D":m==RADIO_USB?"USB-D":m==RADIO_AM?"AM-D":"FM-D";
    return m>=0&&m<RADIO_MODES ? names[m] : "--";
}
static int is_audio(int m) { return m==RADIO_USB||m==RADIO_LSB||m==RADIO_AM||m==RADIO_FM; }
static int guess(int m){return m==RADIO_DV ? 1 : m==RADIO_YSF ? 2 : 0;}
static void render(enum p2_sheet kind);
static void choose(int op);
static void press(lv_event_t *e)
{
    if(sh.id && sh.id==ui_popup_id()) choose(P2_ID(e));
}
static void leave(void)
{
    if(sh.id && sh.id==ui_popup_id())ui_popup_close();
    sh.id=0;
}
static void back(void)
{
    if(sh.kind==P2_NXDN||sh.kind==P2_FDV)render(P2_DV);
    else if(sh.kind==P2_DV||sh.kind==P2_DATA)render(P2_MODE);
    else leave();
}
static int apply(int m)
{
    if(!radio_mode_ok(m,hz_now())){
        menu_ui_note(m==RADIO_CWR ? P2("当前驱动不支持 CW-R","CW-R unavailable") :
                     P2("当前 DSP 或频率不支持此模式","Mode unavailable with this DSP / frequency"));
        return 0;
    }
    radio_request(hz_now(),m);
    if (m==RADIO_CWR) menu_ui_note(P2("CW-R 仅接收","CW-R is receive only"));
    return 1;
}
static void picture_entry(int op)
{
    int which=sh.picture, m=mode();
    if(op==PIC_ALBUM){
        leave();
        menu_ui_launch(P_SSTV,"view=album");
        return;
    }
    int to=which==1?RADIO_DV:which==2?RADIO_YSF:is_audio(m)?m:RADIO_USB;
    if(m!=to && !apply(to))return;
    leave();
    if(!which)menu_ui_launch(P_SSTV,op==PIC_TX?"view=send":"view=rx");
    else if(which==1)menu_ui_launch(P_PIC,op==PIC_TX?"dv-prepare":"dv-receive");
    else menu_ui_launch(P_PIC,op==PIC_TX?"ysf-prepare":"ysf-receive");
}
static void choose(int op)
{
    if(op>=0&&op<RADIO_MODES) {
        if(apply(op))leave();
        return;
    }
    switch(op){
    case BACK:back();break;
    case DV_TILE:render(P2_DV);break;
    case NXDN_TILE:render(P2_NXDN);break;
    case FDV_TILE:render(P2_FDV);break;
    case DPMR_TILE:leave();menu_ui_launch(P_DPMR,0);break;
    case FT_TILE:leave();menu_ui_launch(P_FT8,0);break;
    case GPS_TILE:leave();menu_ui_launch(P_GPS,0);break;
    case DATA_TILE: {
        int result=p2_filter_data();
        leave();
        if(result<0) menu_ui_note(P2("请先返回模拟 VFO 接收","Return to analog VFO reception"));
        else if(result && (mode()==RADIO_USB || mode()==RADIO_LSB)) menu_ui_note(P2("数据接收 · 长按 DATA 进入电脑发射","DATA RX  ·  Hold DATA for PC TX"));
        break;
    }
    case FDV_D: case FDV_E: case FDV_16:
#ifdef SBX_FREEDV
        if(apply(RADIO_FDV)) {
            radio_set_fdv_mode(op-FDV_D);
            leave();
        }
#else
        leave();
        menu_ui_launch(P_FREEDV,variant_args[op-FDV_D]);
#endif
        break;
    case PIC_SSTV: case PIC_DSTAR: case PIC_YSF:
        sh.picture=op-PIC_SSTV;
        render(P2_PICTURE);
        break;
    case PIC_ALBUM: case PIC_RX: case PIC_TX:picture_entry(op);break;
    default:break;
    }
}
static void align_text(const char *text, int px, int rgb, int side, int x, int y)
{
    lv_obj_t *t=p2_label(sh.card,text,px,rgb,0,0);
    lv_obj_align(t,side?LV_ALIGN_TOP_RIGHT:LV_ALIGN_TOP_LEFT,x,y);
}
static void data_touch(lv_event_t *e)
{
    int action=ui_press(e);
    if (!sh.id || sh.id!=ui_popup_id()) return;
    if (action==UI_PRESS_HOLD) {
        int ssb_mode=mode()==RADIO_USB || mode()==RADIO_LSB;
        leave(); menu_ui_launch(ssb_mode?P_PCTX:P_CONN,0);
    }
    else if (action==UI_PRESS_TAP) choose(DATA_TILE);
}
static lv_obj_t *tile(int x,int y,int w,int h,int op,const char *label,const char *sub,int active,int px)
{
    int i=sh.n++;
    int ok=op>=RADIO_MODES || radio_mode_ok(op,hz_now());
    lv_obj_t *k=p2_button(sh.card,x,y,w,h,active?F_DEEP:F_BTN,0,0,0,op==DATA_TILE?0:press,op);
    if(op==DATA_TILE) {
        lv_obj_add_flag(k,LV_OBJ_FLAG_CLICKABLE);
        ui_press_bind(k,data_touch,op);
    }
    sh.key[i]=k;sh.op[i]=op;sh.live[i]=active;
    if(active) {
        p2_edge(k,F_ACC);
        sh.focus=i;
    }
    if(op==BACK && !label)p2_icon(k,&p2_ic_back,0,0,F_TXT);
    if(label)p2_label(k,label,px,!ok?F_SUB:active?F_ACC:F_TXT,0,sub?-9:0);
    if(sub)p2_label(k,sub,14,op==DPMR_TILE?F_WARM:active?F_ACC:F_SUB,0,11);
    return k;
}
static void head(const char *caption,int m)
{
    uint32_t hz=hz_now();
    char s[44];
    lv_snprintf(s,sizeof s,"%u.%03u.%03u  %s",(unsigned)(hz/1000000),
                (unsigned)(hz/1000%1000),(unsigned)(hz%1000),p2_mode_name(m));
    align_text(caption,18,F_TXT,0,12,7);
    align_text(s,16,F_ACC,1,-12,9);
}
static void modes(int m)
{
    int s=m==RADIO_USB||m==RADIO_LSB, c=m==RADIO_CW||m==RADIO_CWR;
    int r=m==RADIO_RTTY||m==RADIO_RTTYR, dv=RADIO_MODE_DV(m)||m==RADIO_FDV;
    if(s)ssb=m;
    if(c)cw=m;
    if(r)fsk=m;
    int op[]={s?(ssb==RADIO_USB?RADIO_LSB:RADIO_USB):ssb,
              c?(cw==RADIO_CW?RADIO_CWR:RADIO_CW):cw,
              r?(fsk==RADIO_RTTY?RADIO_RTTYR:RADIO_RTTY):fsk,RADIO_AM,FT_TILE,
              RADIO_FM,DV_TILE,RADIO_WFM,dv?GPS_TILE:DATA_TILE,BACK};
    const char *labels[]={"SSB","CW","RTTY","AM","FT8/FT4","FM","DV","WFM",dv?"GPS":"DATA",0};
    int active[]={s,c,r,m==RADIO_AM,0,m==RADIO_FM,dv,m==RADIO_WFM,panel_data_on(m),0};
    p2_label(sh.card,"MODE",18,F_TXT,0,18-sh.h/2);
    for(int i=0;i<10;i++) {
        if(i==8 && !dv && !is_audio(m))continue;
        lv_obj_t *k=tile(6+(i%5)*94,35+(i/5)*52,89,47,op[i],labels[i],0,active[i],16);
        if(i==6) p2_icon(k,&p2_ic_next,23,0,active[i]?F_ACC:F_SUB);
    }
}
static void dv_modes(int m)
{
    const char *labels[]={"D-STAR","C4FM","DMR","P25","M17","dPMR","NXDN","FreeDV",0};
    const char *sub[]={P2("原厂 DV","DV"),"YSF · DN",P2("双时隙","2 slots"),"Phase 1","Codec2",
                       P2("SD · 仅接收","SD · RX only"),"48 / 96","700D / 700E / 1600",0};
    int op[]={RADIO_DV,RADIO_YSF,RADIO_DMR,RADIO_P25,RADIO_M17,DPMR_TILE,NXDN_TILE,FDV_TILE,BACK};
    head(P2("DV  数字语音","DV  Digital voice"),m);
    for(int i=0;i<9;i++){
        int on=op[i]==m || (i==6 && (m==RADIO_NXDN48||m==RADIO_NXDN96)) || (i==7 && m==RADIO_FDV);
        lv_obj_t *k=tile(6+156*(i%3),42+56*(i/3),151,51,op[i],labels[i],sub[i],on,18);
        if(i==6||i==7)p2_icon(k,&p2_ic_next,48,-9,F_ACC);
    }
}
static void variants(int m, int fdv)
{
    int dx=fdv?117:156;
    head(fdv?P2("DV  /  FreeDV  ·  SD 应用","DV  /  FreeDV  ·  SD"):"DV  /  NXDN",m);
    if(fdv) {
        for(int i=0;i<3;i++)
            tile(6+i*dx,45,112,74,FDV_D+i,variant_args[i]+5,0,radio_fdv_mode()==i,22);
    } else {
        tile(6,45,151,74,RADIO_NXDN48,"NXDN48","6.25 kHz",m==RADIO_NXDN48,18);
        tile(162,45,151,74,RADIO_NXDN96,"NXDN96","12.5 kHz",m==RADIO_NXDN96,18);
    }
    tile(6+(fdv?3:2)*dx,45,dx-5,74,BACK,0,0,0,18);
}
static void pictures(int m)
{
    const lv_image_dsc_t *symbol[]={&p2_ic_sstv,&p2_ic_dstarPic,&p2_ic_digital};
    const char *sub[]={P2("28 种制式","28 modes"),P2("DV 原始数据","DV raw data"),"YSF Data FR"};
    char line[80];
    head(P2("传图模式","Picture mode"),m);
    for(int i=0;i<3;i++){
        int on=i==sh.picture;
        lv_obj_t *k=tile(8+i*156,44,150,90,PIC_SSTV+i,0,0,on,18);
        if(on)lv_obj_set_style_border_width(k,2,0);
        p2_icon(k,symbol[i],0,-24,on?F_ACC:F_SUB);
        p2_label(k,kind_name[i],18,on?F_ACC:F_TXT,0,5);
        p2_label(k,sub[i],14,on?F_ACC:F_SUB,0,29);
    }
    int a=sh.picture==sh.detected;
    const char *state=a?P2("自动匹配","Auto"):P2("手动选择","Manual");
    const char *cap=sh.picture?P2("图片发射锁定","Image TX locked"):
                    is_audio(m)?P2("发射需 USB","USB for TX"):P2("进入时切到 USB","Switches to USB");
    lv_snprintf(line,sizeof line,"%s  ·  %s",state,kind_name[sh.picture]);
    align_text(line,16,a?F_MINT:F_WARM,0,13,141);
    align_text(cap,14,F_SUB,1,-13,143);
    tile(8,174,84,44,BACK,P2("取消","Cancel"),0,0,16);
    tile(98,174,102,44,PIC_ALBUM,P2("相册","Album"),0,0,16);
    lv_obj_t *k=tile(206,174,129,44,PIC_RX,0,0,0,16);
    p2_fill(k,F_ACC,8);
    p2_label(k,P2("收图","Receive"),16,F_INK,0,0);
    k=tile(341,174,129,44,PIC_TX,0,0,0,16);
    p2_fill(k,0x3c3020,8);
    p2_label(k,sh.picture?P2("发图准备","Prepare"):P2("发图","Send"),16,F_WARM,0,0);
}
static void render(enum p2_sheet kind)
{
    int m=mode();
    sh.n=sh.focus=0;
    sh.kind=kind;
    sh.h=kind==P2_MODE?144:kind==P2_DV?213:kind==P2_PICTURE?228:128;
    sh.card=ui_popup_open(0,272-sh.h,480,sh.h,"",0);
    sh.id=ui_popup_id();
    /* The standard return key stays owned by the popup manager. This
     * modal has its own wider back key with a parent page. */
    lv_obj_add_flag(lv_obj_get_child(sh.card,-1),LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_grad_dir(sh.card,LV_GRAD_DIR_NONE,0);
    p2_fill(sh.card,F_TOP,10);
    p2_edge(sh.card,F_EDGE);
    if(kind==P2_MODE)modes(m);
    else if(kind==P2_DV)dv_modes(m);
    else if(kind==P2_PICTURE)pictures(m);
    else variants(m,kind==P2_FDV);
}
void p2_show(enum p2_sheet kind)
{
    if(kind==P2_FORECAST){menu_ui_launch(P_WEATHER,"tab=local");return;}
    if(kind==P2_PICTURE)sh.detected=sh.picture=guess(mode());
    render(kind);
}
int p2_sheet_active(void)
{
    return sh.id && ui_popup_id()==sh.id;
}
int p2_sheet_input(const struct input_event *e)
{
    if(!p2_sheet_active())return 0;
    if(e->type==INPUT_KEY && e->value) {
        if(e->id==KEY_EXIT)back();
        else if(e->id==KEY_MULTI_PUSH)choose(sh.op[sh.focus]);
        else if(e->id==KEY_MENU){leave();menu_ui_open();}
        return 1;
    }
    if(e->type==INPUT_DIAL && (e->id==DIAL_MAIN||e->id==DIAL_MULTI)) {
        if(!e->value)return 1;
        int dir=e->value<0?-1:1;
        if(sh.kind==P2_PICTURE && e->id==DIAL_MAIN) {
            sh.picture=(sh.picture+dir+3)%3;
            render(P2_PICTURE);
        } else {
            int old=sh.focus;
            sh.focus=(old+dir+sh.n)%sh.n;
            lv_obj_set_style_border_width(sh.key[old],sh.live[old]?1:0,0);
            lv_obj_set_style_border_color(sh.key[old],ui_c(F_ACC),0);
            p2_edge(sh.key[sh.focus],F_WARM);
            lv_obj_set_style_border_width(sh.key[sh.focus],2,0);
        }
        return 1;
    }
    return e->type==INPUT_KEY;
}
