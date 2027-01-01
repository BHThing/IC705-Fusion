/* Source Han Sans CN subsets + original A8 symbols. Constant data resides
 * in APP.BIN. No temporary SD font / icon file is needed to choose a system. */
#include "p2.h"
/* Decode directly into the glyph buffer supplied by LVGL. Pixel values
 * and advances are identical to the four-bit Source Han bitmap. */
static unsigned p2_group(unsigned a) { return !a ? 0u : a==255 ? 1u : 2u; }
static const void *p2_unpack(lv_font_glyph_dsc_t *g,lv_draw_buf_t *buf,const uint8_t *tree)
{
    const lv_font_fmt_txt_dsc_t *f=g->resolved_font->dsc;
    if (!g->gid.index || !buf || !buf->data) return NULL;
    const lv_font_fmt_txt_glyph_dsc_t *ch=f->glyph_dsc+g->gid.index;
    if (!ch->box_w || !ch->box_h) return NULL;
    const uint8_t *src=f->glyph_bitmap+ch->bitmap_index;
    int pitch=(int)lv_draw_buf_width_to_stride(ch->box_w,LV_COLOR_FORMAT_A8);
    unsigned bit=0;
    for (int y=0;y<ch->box_h;y++) {
        uint8_t *row=buf->data+y*pitch;
        for (int x=0;x<ch->box_w;x++) {
            unsigned ctx=(x?p2_group(row[x-1]):0)*3+(y?p2_group(row[x-pitch]):0);
            unsigned k=30;
            while (k>=16) {
                unsigned b=(src[bit/8]>>(7-bit%8))&1u;
                k=tree[ctx*30+2*(k-16)+b];
                bit++;
            }
            row[x]=(uint8_t)(k*17);
        }
    }
    return buf;
}
#include "p2_fonts.inc"
#include "p2_icons.inc"
/* The built-in Contrast palette can be selected in the quick panel
 * or in SET. Match the colors actually loaded, not an unsaved preference. */
static uint32_t color_of(uint32_t c)
{
    if(UI_BG0==0 && UI_EDGE==0xffffff && UI_CYAN==0x00ffff) {
        switch(c) {
        case F_BG: case F_TOP: c=0; break;
        case F_TILE: c=0x141414; break;
        case F_BTN: c=0x303030; break;
        case F_SUB: c=0xe6e6e6; break;
        case F_EDGE: c=0xb9c7cd; break;
        case F_TXT: c=0xffffff; break;
        case F_ACC: c=0x00ffff; break;
        case F_DEEP: c=0x003c70; break;
        case F_INK: c=0; break;
        case F_WARM: c=0xffff00; break;
        }
    }
    return c;
}
const lv_font_t *p2_font(int size)
{
    return size>=22 ? &p2_f22 : size>=18 ? &p2_f18 : size>=16 ? &p2_f16 : &p2_f14;
}
void p2_fill(lv_obj_t *o, uint32_t color, int radius)
{
    lv_obj_set_style_bg_opa(o,LV_OPA_COVER,0);
    lv_obj_set_style_bg_color(o,ui_c(color_of(color)),0);
    lv_obj_set_style_radius(o,radius,0);
}
void p2_edge(lv_obj_t *o, uint32_t color)
{
    lv_obj_set_style_border_width(o,1,0);
    lv_obj_set_style_border_color(o,ui_c(color_of(color)),0);
    lv_obj_set_style_border_post(o,true,0);
}
lv_obj_t *p2_box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color, int radius)
{
    lv_obj_t *o=ui_box(parent,x,y,w,h);
    p2_fill(o,color,radius);
    return o;
}
lv_obj_t *p2_label(lv_obj_t *parent, const char *s, int px, uint32_t color, int cx, int cy)
{
    lv_obj_t *o=ui_text(parent,p2_font(px),color_of(color),s);
    lv_obj_remove_flag(o,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(o,LV_ALIGN_CENTER,cx,cy);
    return o;
}
lv_obj_t *p2_button(lv_obj_t *parent,int x,int y,int w,int h,uint32_t color,
                     const char *s,int px,uint32_t fg,lv_event_cb_t cb,int id)
{
    lv_obj_t *o=p2_box(parent,x,y,w,h,color,8);
    if(cb) {
        lv_obj_add_flag(o,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(o,LV_OBJ_FLAG_PRESS_LOCK);
        lv_obj_add_event_cb(o,cb,LV_EVENT_CLICKED,(void *)(intptr_t)id);
        lv_obj_set_style_bg_color(o,ui_c(color==F_ACC ? 0x7decfa : 0x315475),LV_STATE_PRESSED);
    }
    if(s && s[0])p2_label(o,s,px,fg,0,0);
    return o;
}
lv_obj_t *p2_icon(lv_obj_t *parent, const lv_image_dsc_t *src, int cx, int cy, uint32_t color)
{
    lv_obj_t *o=lv_image_create(parent);
    lv_image_set_src(o,src);
    lv_obj_remove_flag(o,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_image_recolor(o,ui_c(color_of(color)),0);
    lv_obj_set_style_image_recolor_opa(o,LV_OPA_COVER,0);
    lv_obj_align(o,LV_ALIGN_CENTER,cx,cy);
    return o;
}
