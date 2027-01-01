#ifndef P2_CHARGE_H
#define P2_CHARGE_H
#include "lvgl.h"

void p2_charge_open(lv_obj_t *root, void (*back)(void));
void p2_charge_update(void);
void p2_charge_close(void);
int p2_charge_armed(void);
void p2_live_capture(void);       /* GUI, after the normal charger poll */
void p2_live_info(void);          /* read only, from the existing info command */
#endif
