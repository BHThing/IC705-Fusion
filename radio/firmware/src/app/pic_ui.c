/* Native digital picture page. Reuses the existing card-owner JPEG reader
 * and raw-capture viewer. Tapping the image zooms the decoded pixels. */
#include <string.h>
#include "menu_ui.h"
#include "pic.h"
#include "pic_ui.h"
#include "radio.h"
#include "sd_text.h"
#include "p2.h"
#define ROWS 5
enum { K_BACK,K_MODE,K_RX,K_PREP,K_LOG,K_IMAGE,K_CAPTURE,K_FILES,K_PHONE,K_LOCK,
       K_PREV,K_NEXT,K_OPEN,K_ALL,K_ALBUM,K_EXPAND,K_ROW=32 };
static struct {
    lv_obj_t *root,*panel,*photo,*image,*empty,*empty_txt,*title,*state,*detail,*note,*file,*freq;
    lv_obj_t *tab[2],*cap,*cap_txt,*rx_keys,*tx_keys,*list,*list_title,*pages;
    lv_obj_t *row[ROWS],*row_text[ROWS],*row_kind[ROWS],*row_size[ROWS],*full;
    void (*exit)(void);
    int ysf,prep,browse,sel,n,show,have,arm;
    unsigned list_seq,good,view_seq;
    int index[PIC_LIST];
    char selected[13];
    struct pic_status s;
    lv_image_dsc_t dsc;
} p;
/* Last local preview for each mode, not a pending transmission. */
static char previous[2][13];
static void tap(lv_event_t *e);
static void display_file(const char *name);
static lv_obj_t *button(lv_obj_t *root,int x,int y,int w,int h,uint32_t bg,const char *label,int fg,int op)
{
    return p2_button(root,x,y,w,h,bg,label,16,fg,tap,op);
}
static lv_obj_t *word(lv_obj_t *o,const char *s,int x,int y,int px,uint32_t fg)
{
    lv_obj_t *l=p2_label(o,s,px,fg,0,0);
    lv_obj_align(l,LV_ALIGN_TOP_LEFT,x,y);
    return l;
}
static void visible(lv_obj_t *o,int on)
{
    if(on)lv_obj_remove_flag(o,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(o,LV_OBJ_FLAG_HIDDEN);
}
static void str(lv_obj_t *l,const char *s)
{
    if(strcmp(lv_label_get_text(l),s))lv_label_set_text(l,s);
}
static void dismiss_full(void)
{
    if(p.full){lv_obj_delete(p.full);p.full=0;visible(p.panel,1);}
}
static void forget(void)
{
    dismiss_full();
    if(p.image) {
        lv_image_cache_drop(&p.dsc);
        lv_obj_delete(p.image);
        p.image=0;
    }
    if(p.selected[0])pic_ask(PIC_UNVIEW,0);
    p.selected[0]=0;
    p.have=0;
    visible(p.empty,1);
}
static void full(void)
{
    if(!p.selected[0]||(!p.image && p.s.view!=PIC_V_TEXT))return;
    if(p.full){dismiss_full();return;}
    visible(p.panel,0);
    p.full=button(p.root,0,0,480,272,0,0,0,K_EXPAND);
    if(p.image) {
        lv_obj_t *im=lv_image_create(p.full);
        lv_image_set_src(im,&p.dsc);
        lv_obj_center(im);
    } else {
        lv_obj_t *body=p2_box(p.full,8,31,464,232,F_BG,7);
        lv_obj_add_flag(body,LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_t *l=word(body,pic_view_text(),6,4,14,F_TXT);
        lv_obj_set_width(l,448);
        lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);
    }
    word(p.full,p.selected,9,3,16,F_TXT);
    lv_obj_align(p2_label(p.full,P2("返回","Close"),16,F_ACC,0,0),LV_ALIGN_TOP_RIGHT,-9,3);
}
static void display_file(const char *name)
{
    forget();
    if(!name||!name[0])return;
    lv_snprintf(p.selected,sizeof p.selected,"%s",name);
    p.view_seq=p.s.view_seq;
    pic_ask(PIC_VIEW,p.selected);
    str(p.empty_txt,P2("正在读取","Reading"));
}
static void decoded(void)
{
    if(!p.selected[0]||p.have||p.view_seq==p.s.view_seq||p.s.view==PIC_V_BUSY||p.s.view==PIC_V_NONE||
       strcmp(p.s.view_name,p.selected))return;
    p.have=1;
    if(p.s.view==PIC_V_IMAGE && pic_view_pixels() && p.s.view_w>0 && p.s.view_h>0) {
        memset(&p.dsc,0,sizeof p.dsc);
        p.dsc.header.magic=LV_IMAGE_HEADER_MAGIC;
        p.dsc.header.cf=LV_COLOR_FORMAT_RGB565;
        p.dsc.header.w=p.s.view_w;
        p.dsc.header.h=p.s.view_h;
        p.dsc.header.stride=p.s.view_w*2;
        p.dsc.data_size=p.s.view_w*p.s.view_h*2;
        p.dsc.data=(const uint8_t *)pic_view_pixels();
        p.image=lv_image_create(p.photo);
        lv_image_set_src(p.image,&p.dsc);
        unsigned scale=222*256/p.s.view_w,y=166*256/p.s.view_h;
        if(scale>y)scale=y;
        lv_image_set_scale(p.image,scale>256?256:scale);
        lv_obj_center(p.image);
        visible(p.empty,0);
        if(p.prep)lv_snprintf(previous[p.ysf],13,"%s",p.selected);
    } else {
        str(p.empty_txt,p.s.view==PIC_V_TEXT?P2("点按查看记录","Tap for details"):P2("无法显示图片","Cannot display"));
    }
}
static void set_page(int prep)
{
    p.prep=!!prep;
    p.arm=!prep;
    p.browse=0;
    visible(p.panel,1);
    visible(p.list,0);
    visible(p.tx_keys,prep);
    visible(p.rx_keys,!prep);
    visible(p.cap,!prep);
    for(int i=0;i<2;i++) {
        p2_fill(p.tab[i],i==prep?F_DEEP:F_TILE,7);
        lv_obj_set_style_text_color(lv_obj_get_child(p.tab[i],0),ui_c(i==prep?F_ACC:F_SUB),0);
    }
    if(p.ysf)pic_ysf_enable(!prep);
    if(prep) {
        if(p.image)lv_snprintf(previous[p.ysf],13,"%s",p.selected);
        if(!p.image)display_file(previous[p.ysf]);
    } else {
        if(p.ysf&&p.s.air_name[0])display_file(p.s.air_name);
        else forget();
    }
    if(!p.selected[0])str(p.empty_txt,prep?P2("从相册选择","Choose a photo"):
                           p.ysf?P2("等待来图","Waiting"):P2("原始数据","Raw data"));
}
static void redraw_rows(void)
{
    char t[32];
    int pages=(p.n+ROWS-1)/ROWS;
    lv_snprintf(t,sizeof t,"%d / %d",p.sel/ROWS+1,pages?pages:1);
    str(p.pages,t);
    for(int i=0;i<ROWS;i++) {
        int at=p.sel/ROWS*ROWS+i;
        struct pic_file f;
        int valid=at<p.n&&!pic_list(p.index[at],&f);
        p2_fill(p.row[i],valid&&at==p.sel?F_DEEP:F_TILE,7);
        p2_edge(p.row[i],valid&&at==p.sel?F_ACC:F_TILE);
        str(p.row_text[i],valid?f.name:!p.n&&!i?P2("暂无文件","No files"):"");
        str(p.row_kind[i],!valid?"":!f.jpg?"DV RAW":!strncmp(f.name,"YS",2)?"C4FM":
                             !strncmp(f.name,"PH",2)?P2("手机","Phone"):"JPEG");
        if(valid)sd_text_bytes(t,sizeof t,f.bytes);else t[0]=0;
        str(p.row_size[i],t);
    }
}
static void refill(void)
{
    p.n=0;
    for(int i=0;i<p.s.n && i<PIC_LIST;i++) {
        struct pic_file f;
        if(pic_list(i,&f))continue;
        if(p.show&&!f.jpg)continue;
        if(!p.show && p.ysf && (!f.jpg||strncmp(f.name,"YS",2)))continue;
        if(!p.show && !p.ysf && f.jpg)continue;
        p.index[p.n++]=i;
    }
    if(p.sel>=p.n)p.sel=0;
    redraw_rows();
}
static void browse(int jpg)
{
    p.show=jpg;
    p.browse=1;
    p.sel=0;
    str(p.list_title,jpg?P2("相册 · JPEG","Album · JPEG"):
                    p.ysf?P2("C4FM 收图","C4FM received"):P2("D-STAR 接收记录","D-STAR captures"));
    refill();
    visible(p.panel,0);
    visible(p.list,1);
}
static void open_selected(void)
{
    struct pic_file f;
    if(p.sel>=p.n||pic_list(p.index[p.sel],&f))return;
    p.browse=0;
    visible(p.panel,1);
    visible(p.list,0);
    if(!p.show && p.prep)set_page(0);
    display_file(f.name);
}
static __attribute__((noinline)) void on_return(lv_event_t *e)
{
    (void)e;
    if(!pic_ui_back()&&p.exit)p.exit();
}
static void tap(lv_event_t *e)
{
    int k=P2_ID(e);
    if(k>=K_ROW) {
        int at=p.sel/ROWS*ROWS+k-K_ROW;
        if(at<p.n) {
            if(p.sel==at)open_selected();
            else {p.sel=at;redraw_rows();}
        }
        return;
    }
    switch(k) {
    case K_BACK:on_return(e);break;
    case K_MODE:p2_show(P2_PICTURE);break;
    case K_RX:case K_PREP:if(p.prep!=(k==K_PREP))set_page(k==K_PREP);break;
    case K_LOG:case K_ALL:browse(0);break;
    case K_IMAGE:if(!p.selected[0])browse(1);else full();break;
    case K_CAPTURE:
        if(p.ysf){p.arm=!p.arm;pic_ysf_enable(p.arm);}
        else pic_set_capture((p.s.capture+1)%3);
        break;
    case K_FILES:case K_ALBUM:browse(1);break;
    case K_PHONE:menu_ui_launch(P_SSTV,"view=phone");break;
    case K_LOCK:menu_ui_note(P2("仅供选图预览，数字图片发射已锁定","Preview only. Digital picture TX locked."));break;
    case K_PREV:pic_ui_dial(-ROWS);break;
    case K_NEXT:pic_ui_dial(ROWS);break;
    case K_OPEN:open_selected();break;
    case K_EXPAND:full();break;
    }
}
static void list_ui(void)
{
    lv_obj_t *l=p.list=p2_box(p.root,0,0,480,272,F_BG,0);
    lv_obj_add_flag(l,LV_OBJ_FLAG_CLICKABLE);
    p2_icon(button(l,5,3,47,39,F_TILE,0,0,K_BACK),&p2_ic_back,0,0,F_TXT);
    p.list_title=word(l,"",64,10,16,F_TXT);
    p.pages=word(l,"",347,10,16,F_ACC);
    button(l,271,3,60,39,F_BTN,"<",F_TXT,K_PREV);
    button(l,415,3,60,39,F_BTN,">",F_TXT,K_NEXT);
    for(int i=0;i<ROWS;i++) {
        lv_obj_t *b=p.row[i]=button(l,6,47+i*35,468,32,F_TILE,0,0,K_ROW+i);
        p.row_text[i]=word(b,"",8,3,16,F_TXT);
        p.row_kind[i]=word(b,"",214,5,14,F_ACC);
        p.row_size[i]=p2_label(b,"",14,F_SUB,0,0);
        lv_obj_align(p.row_size[i],LV_ALIGN_RIGHT_MID,-10,0);
    }
    button(l,6,226,137,40,F_BTN,P2("接收记录","Received"),F_TXT,K_ALL);
    button(l,149,226,137,40,F_BTN,P2("相册","Album"),F_TXT,K_ALBUM);
    button(l,292,226,182,40,F_ACC,P2("选择并查看","Select and view"),F_INK,K_OPEN);
}
void pic_ui_build(lv_obj_t *root,const char *view,void (*exit)(void))
{
    memset(&p,0,sizeof p);
    p.ysf=view?!strncmp(view,"ysf-",4):radio.mode==RADIO_YSF;
    int prep=view&&(!strcmp(view,"dv-prepare")||!strcmp(view,"ysf-prepare"));
    p.exit=exit;
    p.root=root;
    pic_status(&p.s);
    p.good=p.s.air_good;
    p.list_seq=(unsigned)-1;
    root=p.panel=p2_box(root,0,0,480,272,F_BG,0);
    lv_obj_t *bar=p2_box(root,0,0,480,44,F_TOP,0);
    p2_icon(button(bar,0,2,43,40,F_TOP,0,0,K_BACK),&p2_ic_back,0,0,F_TXT);
    button(bar,44,3,99,38,F_DEEP,p.ysf?"C4FM":"D-STAR",F_ACC,K_MODE);
    p.tab[0]=button(bar,149,3,69,38,F_TILE,P2("收图","RX"),F_TXT,K_RX);
    p.tab[1]=button(bar,220,3,69,38,F_TILE,P2("发图","Prep"),F_TXT,K_PREP);
    p.freq=p2_label(bar,"",14,F_TXT,109,0);
    button(bar,405,3,70,38,F_BTN,P2("历史","Log"),F_TXT,K_LOG);
    p.photo=button(root,8,52,224,168,F_TILE,0,0,K_IMAGE);
    p2_edge(p.photo,F_EDGE);
    p.empty=p2_box(p.photo,2,2,220,164,F_TILE,7);
    lv_obj_t *disc=p2_box(p.empty,62,15,96,96,F_DEEP,48);
    p2_edge(disc,F_ACC);
    p2_icon(disc,&p2_ic_pic,0,0,F_ACC);
    p.empty_txt=p2_label(p.empty,"",16,F_TXT,0,49);
    p.title=word(root,"",246,51,18,F_ACC);
    p.state=word(root,"",246,82,16,F_TXT);
    p.detail=word(root,"",246,109,14,F_SUB);
    p.file=word(root,"",246,133,14,F_TXT);
    p.note=word(root,"",246,158,14,F_SUB);
    p.cap=button(root,244,183,228,37,F_DEEP,0,0,K_CAPTURE);
    p.cap_txt=p2_label(p.cap,"",16,F_ACC,0,0);
    lv_obj_t *a=p.rx_keys=ui_box(root,0,224,480,48);
    button(a,8,1,125,41,F_DEEP,P2("接收记录","Received"),F_ACC,K_LOG);
    button(a,139,1,85,41,F_BTN,P2("放大","Zoom"),F_TXT,K_EXPAND);
    button(a,230,1,99,41,F_BTN,P2("相册","Album"),F_TXT,K_FILES);
    button(a,335,1,137,41,F_BTN,P2("发图准备","Prepare"),F_TXT,K_PREP);
    a=p.tx_keys=ui_box(root,0,224,480,48);
    button(a,8,1,145,41,F_BTN,P2("相册选图","Choose photo"),F_TXT,K_FILES);
    button(a,159,1,145,41,F_DEEP,P2("手机传图","From phone"),F_ACC,K_PHONE);
    button(a,310,1,162,41,0x382c23,P2("发射已锁定","TX locked"),F_WARM,K_LOCK);
    list_ui();
    pic_ask(PIC_LOOK,0);
    set_page(prep);
}
void pic_ui_update(void)
{
    if(!p.root)return;
    pic_status(&p.s);
    if(p.list_seq!=p.s.list_seq) {
        p.list_seq=p.s.list_seq;
        if(p.browse)refill();
    }
    if(!p.prep && p.ysf && p.s.air_good!=p.good) {
        p.good=p.s.air_good;
        if(!p.browse&&!p.full)display_file(p.s.air_name);
    }
    decoded();
    char t[80];
    uint32_t f=radio_want_hz?radio_want_hz:radio.hz;
    lv_snprintf(t,sizeof t,"%u.%03u.%03u",(unsigned)(f/1000000),(unsigned)(f/1000%1000),(unsigned)(f%1000));
    str(p.freq,t);
    int correct=radio.rx && radio.mode==(p.ysf?RADIO_YSF:RADIO_DV);
    if(p.prep) {
        str(p.title,P2("发图准备","Prepare photo"));
        str(p.state,p.ysf?"C4FM · YSF Data FR":"D-STAR · DV");
        str(p.detail,P2("本地预览 · 不会发射","Local preview only"));
        str(p.note,P2("空中传图尚未验证","Over-air TX unverified"));
    } else if(p.ysf) {
        str(p.title,!p.s.air_on?P2("已暂停","Paused"):!correct?P2("等待 C4FM","Awaiting C4FM"):
              p.s.air_total?P2("正在接收","Receiving"):p.s.air_error?P2("未保存","Not saved"):
              p.s.air_name[0]?P2("接收完成","Received"):P2("等待信号","Listening"));
        str(p.state,"YSF Data FR · JPEG");
        lv_snprintf(t,sizeof t,P2("完整 %u 张   异常 %u 次","Saved %u   Errors %u"),p.s.air_good,p.s.air_bad);
        if(p.s.air_total)lv_snprintf(t,sizeof t,"%u / %u B",p.s.air_bytes,p.s.air_total);
        str(p.detail,t);
        str(p.note,p.s.air_error? (p.s.air_error==-1?P2("帧丢失或校验失败","Frame or checksum error"):
                      P2("检查 SD 卡和剩余空间","Check SD card and space")):P2("仅保存校验通过的整图","Only checked images saved"));
        str(p.cap_txt,p.s.air_on?P2("接收并保存   开","Receive & save   ON"):P2("接收并保存   关","Receive & save   OFF"));
    } else {
        str(p.title,!p.s.capture?P2("已暂停","Paused"):!correct?P2("等待 D-STAR","Awaiting D-STAR"):
                p.s.capturing?P2("正在保存","Saving"):p.s.in_call?P2("正在接收","Receiving"):P2("等待信号","Listening"));
        str(p.state,"D-STAR · DV RAW");
        lv_snprintf(t,sizeof t,"%s   %u B",p.s.from[0]?p.s.from:"DV",p.s.fast_bytes+p.s.simple_bytes);
        str(p.detail,t);
        str(p.note,p.s.error?P2("检查存储卡","Check SD card"):P2("保存原始数据，未还原图像","Raw data only, no image"));
        str(p.cap_txt,!p.s.capture?P2("原始记录   关","Capture   OFF"):
                       p.s.capture==PIC_CAP_FAST?P2("原始记录   快速","Capture   FAST"):P2("原始记录   全部","Capture   ALL"));
    }
    if(p.image)lv_snprintf(t,sizeof t,"%s  %d x %d",p.selected,p.s.pic_w,p.s.pic_h);
    else lv_snprintf(t,sizeof t,"%s",p.selected[0]?p.selected:p.prep?"--":p.ysf?p.s.air_name:p.s.name);
    str(p.file,t);
}
void pic_ui_dial(int steps)
{
    if(!p.browse||!steps)return;
    int at=p.sel+steps;
    p.sel=at<0?0:at>=p.n?(p.n?p.n-1:0):at;
    redraw_rows();
}
int pic_ui_back(void)
{
    if(p.full){dismiss_full();return 1;}
    if(p.browse){p.browse=0;visible(p.panel,1);visible(p.list,0);return 1;}
    return 0;
}
void pic_ui_closed(void)
{
    if(p.ysf)pic_ysf_enable(0);
    if(p.image)lv_image_cache_drop(&p.dsc);
    if(p.selected[0])pic_ask(PIC_UNVIEW,0);
    p.root=0;
}
