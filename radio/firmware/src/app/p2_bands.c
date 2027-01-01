/* Band stacking register, propagation cache and integer-Hz F-INP.
 * No RF change before ENT, MEMO, SPLIT or an actual recall. */
#include <string.h>
#include "p2.h"
#include "p2_band.h"
#include "popup.h"
#include "keys.h"
#include "radio_ui.h"
#include "radio.h"
#include "menu_ui.h"

enum { GRID, INPUT, SLOTS };
enum { ACT_ENTER=256,ACT_BACK,ACT_REPORT,ACT_SPLIT,ACT_MEMO,ACT_UNIT,ACT_HELP };
static struct {
    struct ui_band_item item[UI_BAND_KEYS];
    int current,mode,id,view,band,unit,held,down,n;
    uint32_t hz,at;
    char digits[11];
    lv_obj_t *card,*number,*hint,*unit_text;
} b;
static const char *band_name(int i)
{
    if(i==3)return P2("FM 广播","FM BC");
    if(i==7)return P2("航空","AIR");
    if(i==11)return P2("通用","GENE");
    return b.item[i].name;
}
static lv_obj_t *popup(int y)
{
    b.card=ui_popup_open(0,y,480,272-y,"",0);
    b.id=ui_popup_id();
    lv_obj_add_flag(lv_obj_get_child(b.card,-1),LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_grad_dir(b.card,LV_GRAD_DIR_NONE,0);
    p2_fill(b.card,F_BG,0);
    lv_obj_set_style_border_width(b.card,0,0);
    return b.card;
}
static lv_obj_t *txt(lv_obj_t *parent,const char *label,int px,int color,int x,int y,int right)
{
    lv_obj_t *o=p2_label(parent,label,px,color,0,0);
    lv_obj_align(o,right?LV_ALIGN_TOP_RIGHT:LV_ALIGN_TOP_LEFT,x,y);
    return o;
}
static void grid(void);
static void keypad(void);
static void registers(int k);
static void act(lv_event_t *e);
static void go_back(void)
{
    if(b.view==GRID){ui_popup_close();b.id=0;}
    else grid();
}
static void recall(int k,int j)
{
    if(k<0||k>=UI_BAND_KEYS||!b.item[k].enabled)return;
    ui_popup_close();
    b.id=0;
    p2_go_register(k,j);
}
static void slot_tap(lv_event_t *e){recall(b.band,P2_ID(e));}
static void registers(int k)
{
    if(!b.item[k].enabled)return;
    b.band=k;b.view=SLOTS;
    lv_obj_t *p=popup(168);
    char text[48];
    lv_snprintf(text,sizeof text,"%s  ·  %s%s",P2("波段寄存器","Band register"),band_name(k),
                b.item[k].colour?" MHz":"");
    p2_label(p,text,18,F_TXT,0,-34);
    for(int j=0;j<P2_SLOTS;j++) {
        struct p2_slot s;
        int ok=p2_bank_get(k,j,&s),picked=j==p2_bank_slot(k);
        lv_obj_t *o=p2_button(p,6+j*131,36,126,60,picked?F_DEEP:F_BTN,0,0,0,slot_tap,j);
        if(picked)p2_edge(o,F_ACC);
        if(ok) lv_snprintf(text,sizeof text,"%u.%06u",(unsigned)(s.hz/1000000),(unsigned)(s.hz%1000000));
        else lv_snprintf(text,sizeof text,"%s %d",P2("寄存器","Slot"),j+1);
        p2_label(o,text,18,picked?F_ACC:F_TXT,0,-10);
        p2_label(o,ok?p2_mode_name(s.mode):j?P2("新建","New"):P2("最近 / 默认","Last / default"),
                 14,picked?F_ACC:F_SUB,0,13);
    }
    p2_icon(p2_button(p,400,36,72,60,F_BTN,0,0,0,act,ACT_BACK),&p2_ic_back,0,0,F_TXT);
}
static void band_hold(lv_event_t *e)
{
    int k=P2_ID(e);
    lv_event_code_t c=lv_event_get_code(e);
    if(c==LV_EVENT_PRESSED){b.down=k;b.at=lv_tick_get();b.held=0;}
    if(c==LV_EVENT_PRESS_LOST){b.down=-1;b.held=1;}
    if(c==LV_EVENT_PRESSING && b.down==k && !b.held && lv_tick_elaps(b.at)>=980u) {
        b.held=1;
        registers(k);
    }
    if(c==LV_EVENT_CLICKED && !b.held && b.view==GRID && b.down==k)recall(k,p2_bank_slot(k));
}
static const char *grade(int n)
{
    return n==3?P2("良好","Good"):n==2?P2("一般","Fair"):n==1?P2("较差","Poor"):P2("未知","N/A");
}
static void grid(void)
{
    b.view=GRID;
    lv_obj_t *p=popup(0),*bar=p2_box(p,0,0,480,55,F_TOP,0);
    p2_box(bar,0,54,480,1,F_EDGE,0);
    txt(bar,P2("波段寄存器","Band register"),18,F_TXT,10,14,0);
    char where[42];
    lv_snprintf(where,sizeof where,"%s   %u.%03u.%03u",p2_mode_name(b.mode),
                (unsigned)(b.hz/1000000),(unsigned)(b.hz/1000%1000),(unsigned)(b.hz%1000));
    txt(bar,where,18,F_ACC,-56,14,1);
    lv_obj_t *o=p2_button(bar,435,6,39,42,F_TILE,"i",18,F_SUB,act,ACT_HELP);
    lv_obj_set_style_radius(o,16,0);
    for(int i=0;i<UI_BAND_KEYS;i++) {
        struct ui_band_item *it=&b.item[i];
        int x=7+(i%4)*98,y=60+(i/4)*53,w=i%4==3?84:93;
        int on=i==b.current && it->enabled;
        o=p2_button(p,x,y,w,48,on?F_DEEP:F_TILE,0,0,0,0,0);
        if(on){p2_edge(o,F_ACC);lv_obj_set_style_border_width(o,2,0);}
        if(it->colour) {
            p2_label(o,band_name(i),18,it->enabled?F_TXT:F_SUB,-20,-4);
            p2_label(o,grade(it->level),14,it->colour,21,-3);
        } else p2_label(o,band_name(i),16,F_TXT,0,-3);
        p2_box(o,10,39,w-20,4,it->colour?it->colour:0x70849b,2);
        if(it->enabled) {
            lv_obj_add_flag(o,LV_OBJ_FLAG_CLICKABLE);
            lv_obj_remove_flag(o,LV_OBJ_FLAG_PRESS_LOCK);
            lv_obj_set_style_bg_color(o,ui_c(0x244962),LV_STATE_PRESSED);
            lv_obj_add_event_cb(o,band_hold,LV_EVENT_ALL,(void *)(intptr_t)i);
        }
    }
    o=p2_button(p,301,219,84,48,F_DEEP,0,0,0,act,ACT_REPORT);
    p2_edge(o,0x236277);
    p2_label(o,b.hz>=50000000u?"V/U":"HF",14,F_ACC,0,-10);
    p2_label(o,P2("传播信息","Prop"),14,F_ACC,0,10);
    o=p2_button(p,390,60,83,48,F_ACC,0,0,0,act,ACT_ENTER);
    p2_label(o,"F-INP",18,F_INK,0,-10);
    p2_label(o,P2("频率输入","Direct"),14,F_INK,0,10);
    p2_label(p,"MHz",14,F_SUB,192,27);
    p2_icon(p2_button(p,390,219,83,48,F_BTN,0,0,0,act,ACT_BACK),&p2_ic_back,0,0,F_TXT);
}
static void say(const char *s,int bad)
{
    lv_label_set_text(b.hint,s);
    lv_obj_set_style_text_color(b.hint,ui_c(bad?F_RED:F_SUB),0);
}
static void update(void)
{
    char line[16];
    lv_snprintf(line,sizeof line,"%s_",b.digits);
    lv_label_set_text(b.number,line);
    lv_label_set_text(b.unit_text,b.unit=='M'?"MHz":"kHz");
    say(!b.n?P2("输入频率","Enter frequency"):
        b.digits[0]=='.'&&b.unit=='M'?P2("保留 MHz 位","Keep MHz") :
        P2("按 ENT 确认","ENT to tune"),0);
}
static int integer(const char *s)
{
    int n=0;
    if(!*s)return -1;
    for(int i=0;s[i];i++){
        if(s[i]<'0'||s[i]>'9'||i>3)return -1;
        n=n*10+s[i]-'0';
    }
    return n;
}
static void enter(int key)
{
    const char *s=b.digits;
    int success=0;
    if(!b.n||!strcmp(s,".")){say(P2("请先输入数值","Enter a value"),1);return;}
    if(key==ACT_MEMO) {
        success=p2_call_number()?p2_call_select(integer(s)):p2_try_memory(integer(s));
        if(!success)say(P2("信道为空或不可用","Channel unavailable"),1);
    } else if(key==ACT_SPLIT) {
        int neg=*s=='.',n=integer(s+neg);
        success=n>0&&p2_try_split(neg?-n:n);
        if(!success)say(P2("偏移或波段无效","Check offset / band"),1);
    } else {
        uint32_t hz=ui_finp_hz(s,b.unit);
        if(*s=='.' && b.unit=='M')hz+=(b.hz/1000000u)*1000000u;
        success=hz && p2_try_entry(hz);
        if(!success)say(P2("超出接收范围","Outside RX range"),1);
    }
    if(success){ui_popup_close();b.id=0;}
}
static void ce_hold(lv_event_t *e)
{
    (void)e;
    b.n=0;b.digits[0]=0;
    update();
}
static void act(lv_event_t *e)
{
    int k=P2_ID(e);
    if(k==ACT_BACK){go_back();return;}
    if(k==ACT_HELP){
        menu_ui_note(P2("长按波段 1 秒，选择三个寄存器","Hold a band 1 s for three registers"));
        return;
    }
    if(k==ACT_REPORT){ui_popup_close();b.id=0;p2_go_report();return;}
    if(b.view==GRID&&k==ACT_ENTER){
        b.n=0;b.unit='M';b.digits[0]=0;
        keypad();
        return;
    }
    if(k==ACT_ENTER||k==ACT_SPLIT||k==ACT_MEMO){enter(k);return;}
    if(k==ACT_UNIT){
        if(b.n){say(P2("先长按 CE 清空","Hold CE first"),1);return;}
        b.unit=b.unit=='M'?'K':'M';
    } else if(k=='C'){
        if(b.n)b.digits[--b.n]=0;
    } else {
        const char *dot=strchr(b.digits,'.');
        if(k=='.' && dot)return;
        if(b.n>=10 || (dot && (int)strlen(dot+1)>=(b.unit=='M'?6:3)) ||
           (!dot && k!='.' && b.n>=(b.unit=='M'?4:6)) || (k=='.' && b.unit=='M' && b.n>3)){
            say(P2("位数超限","Too many digits"),1);
            return;
        }
        b.digits[b.n++]=(char)k;b.digits[b.n]=0;
    }
    update();
}
static void keypad(void)
{
    b.view=INPUT;
    lv_obj_t *p=popup(0),*bar=p2_box(p,0,0,480,63,F_TOP,0);
    p2_box(bar,0,62,480,1,F_EDGE,0);
    txt(bar,"F-INP",16,F_ACC,10,1,0);
    txt(bar,P2("直接输入频率","Direct entry"),14,F_SUB,73,3,0);
    char where[44];
    lv_snprintf(where,sizeof where,"%u.%03u.%03u  %s",(unsigned)(b.hz/1000000),
                (unsigned)(b.hz/1000%1000),(unsigned)(b.hz%1000),p2_mode_name(b.mode));
    txt(bar,where,16,F_TXT,-10,1,1);
    b.number=txt(bar,"_",22,F_TXT,10,26,0);
    b.hint=txt(bar,"",14,F_SUB,-10,32,1);
    lv_obj_t *u=p2_button(bar,177,24,71,35,F_DEEP,0,0,0,act,ACT_UNIT);
    b.unit_text=p2_label(u,"MHz",16,F_ACC,0,0);
    static const char digits[]="123456789.0C";
    for(int i=0;i<12;i++){
        int id=digits[i];char s[2]={(char)id,0};
        lv_obj_t *k=p2_button(p,7+(i%3)*115,67+(i/3)*51,110,46,id=='C'?F_DEEP:F_BTN,
                              id=='C'?"CE":id=='.'?".   (-)":s,id=='C'||id=='.'?18:22,
                              id=='C'?F_ACC:F_TXT,act,id);
        if(id=='C')lv_obj_add_event_cb(k,ce_hold,LV_EVENT_LONG_PRESSED,0);
    }
    p2_button(p,352,67,121,46,F_BTN,"SPLIT",18,F_TXT,act,ACT_SPLIT);
    p2_button(p,352,118,121,46,F_BTN,"MEMO",18,F_TXT,act,ACT_MEMO);
    p2_button(p,352,169,121,46,F_ACC,"ENT",18,F_INK,act,ACT_ENTER);
    p2_icon(p2_button(p,352,220,121,46,F_BTN,0,0,0,act,ACT_BACK),&p2_ic_back,0,0,F_TXT);
    update();
}
void p2_bands_open(const struct ui_band_item *items,int current,uint32_t hz,int mode,int direct)
{
    memcpy(b.item,items,sizeof b.item);
    b.current=current;b.hz=hz;b.mode=mode;
    if(direct) {
        b.n=0;b.unit='M';b.digits[0]=0;
        keypad();
    } else grid();
}
int p2_band_input(const struct input_event *e)
{
    if(!b.id||b.id!=ui_popup_id()||e->type!=INPUT_KEY||e->id!=KEY_EXIT)return 0;
    if(e->value)go_back();
    return 1;
}
