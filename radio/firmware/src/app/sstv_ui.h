/* The SSTV card page (sstv_ui.c) for MENU's DIGITAL list. The receive
 * decoder identifies the 28 profiles in sstv_profiles.h by VIS. The
 * operator can also pick stored phone JPGs and received BMPs. Real
 * phone, touch panel and over-the-air testing is still pending.
 *
 *   14.230.00 USB               SSTV
 *   +----------------------+  RECEIVING                  [  SAVE   ]
 *   |                      |  Martin M1                  [AUTO SAVE]
 *   |  the picture, 320 x  |  Line 123 of 256            [   ON    ]
 *   |  256 shown whole at  |  Audio -23 dB  [=====    ]  [  CLEAR  ]
 *   |  240 x 192 as its    |  SSTV0003.BMP               [  VIEW   ]
 *   |  lines come          |  what the card did          [  SEND   ]
 *   +----------------------+  Martin, Scottie, Robot...  [ return  ]
 *                             TX locked (bench check first)
 *   the squelch, the mode, or what is going on
 *
 * SAVE writes to \SHACKBOX\SSTV\SSTVnnnn.BMP. AUTO SAVE writes a
 * completed picture. The gallery supports preview, use and deletion.
 * MULTI or a touch on the picture steps through the selected album.
 * SEND (sstv_tx.h; locked until its bench check, the key says so): the
 * picture on the page, received or VIEWed from the card, sent as SSTV.
 * The first press prepares a single picture. SELECT MODE opens a
 * scrollable list. Scroll by touch or MULTI and tap a row to return.
 * EXIT cancels the list first, then preparation. A separate SEND is
 * required in USB, with one more confirmation for a long frame.
 * A press while sending (or closing the page) stops it. */
#ifndef SSTV_UI_H
#define SSTV_UI_H

#include "lvgl.h"

void sstv_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void sstv_ui_update(void);              /* often, while the page is open */
void sstv_ui_closed(void);              /* the page's @root deleted: decoding stops */
void sstv_ui_dial(int steps);           /* pictures, mode shortcut or scroll the list */
int sstv_ui_back(void);                 /* EXIT: 1 when consumed by the page */

#endif
