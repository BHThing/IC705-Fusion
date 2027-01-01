/* SSTV's on-device picture selector, built only into the SSTV card app.
 * Choosing a picture returns to the operating page. It never keys TX. */
#ifndef SSTV_ALBUM_H
#define SSTV_ALBUM_H
#include "lvgl.h"
void sstv_album_build(lv_obj_t *parent, void (*finish)(int source, int index, const char *name));
int sstv_album_show(int source, int index);
int sstv_album_active(void);
void sstv_album_update(void);
void sstv_album_turn(int steps);
void sstv_album_back(void);
void sstv_album_close(void);
#endif
