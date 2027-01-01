/* Original RGB565 illustration and icons. No external images, font or SD I/O. */
#ifndef WX_SCENE_H
#define WX_SCENE_H
#include "lvgl.h"

enum { WX_DETAIL = -1, WX_LOCAL, WX_HF, WX_VU };
enum { WX_SUN, WX_BEACON, WX_CREST, WX_REFRESH, WX_PIN, WX_WIND, WX_HUMID, WX_PRESSURE, WX_ICONS };
enum { WX_CLEAR, WX_CLOUD, WX_RAIN, WX_SNOW, WX_HAZE };

lv_obj_t *wx_scene_new(lv_obj_t *root);
void wx_scene_show(lv_obj_t *canvas, int page, int night, int sky);
lv_obj_t *wx_icon(lv_obj_t *parent, int x, int y, int id, uint32_t color);
void wx_icon_color(lv_obj_t *obj, uint32_t color);
#endif
