/* MENU 2 > GPS > Position. The GPS page keeps showing sensor data.
 * The overlay is owned by the GUI. Only the SD task can commit a choice. */
#ifndef APP_P2_PLACE_UI_H
#define APP_P2_PLACE_UI_H
#include "input.h"
void p2_place_open(void);
void p2_place_tick(void);
void p2_place_close(void);
int p2_place_input(const struct input_event *e);
void p2_place_card(void);
#endif
