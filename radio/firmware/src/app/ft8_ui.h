/* Fusion weak-signal page: direct FT8, FT4 and JT65 tabs. Mode changes
 * stop the active QSO, keep the dial and apply on the next period.
 * The live waterfall, per-slot UTC, SNR, audio frequency, needed marks,
 * message and distance are supplied by the existing receiver. Hold a
 * decode to open its station. Touch or turn MULTI to select. REPLY,
 * a second touch or MULTI push requests a reply subject to TX guards.
 * A long press on the waterfall toggles two more decode rows. */
#ifndef FT8_UI_H
#define FT8_UI_H

#include "lvgl.h"

void ft8_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void ft8_ui_update(void);               /* often, while the page is open */
/* the page's @root deleted: its decoding (and TX) stops; FT8 in background
 * (SET > Function, ft8_bg.h) may go on decoding, receive only */
void ft8_ui_closed(void);
void ft8_ui_dial(int steps);            /* MULTI turned: the decode picked */
void ft8_ui_push(void);                 /* MULTI pushed: answer it */

#endif
