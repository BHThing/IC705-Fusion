/* Shared D-STAR and C4FM views. Capture requires the matching radio mode.
 * C4FM reassembly runs only with its RX page selected. D-STAR's original
 * raw capture has its own persistent-in-RAM FAST / ANY / OFF preference.
 * JPEG file selection, details and zoom never start a radio transmission. */
#ifndef PIC_UI_H
#define PIC_UI_H

#include "lvgl.h"

void pic_ui_build(lv_obj_t *root,const char *view,void (*exit)(void));
void pic_ui_update(void);               /* often, while the page is open */
void pic_ui_closed(void);               /* the page's @root deleted */
void pic_ui_dial(int steps);            /* the MAIN dial: the file picked */
int pic_ui_back(void);                  /* EXIT: 1 if it closed the viewer */

#endif
