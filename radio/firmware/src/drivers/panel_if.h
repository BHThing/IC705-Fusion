/* RX only. IC-705 normal FIL1..3 widths and Twin PBT. Shared by the
 * control path that sends SHARC words, LVGL and the panel simulator. */
#ifndef PANEL_IF_H
#define PANEL_IF_H
#include <stdint.h>
#include "radio.h"
#define IF_FINE_CODE 128
/* FL1 and FL2 shifts are in Hz. First uses the existing radio_pbt[].
 * RTTY-R uses RTTY's receive width bank, with opposite sideband. */
extern volatile int panel_pbt2[RADIO_MODES];
struct panel_edges { int a,b,lo,hi,width,shift; };
int panel_if_mode(int mode);
int panel_if_count(int mode);
int panel_if_width(int mode,int pos);
int panel_if_turn(int mode,int width,int steps);
int panel_if_code(int mode,int hz);         /* 1..n old, 128+ extended, -1 invalid */
int panel_if_decode(int mode,int code);     /* Hz, 0 for default or invalid */
int panel_if_step(int mode);                /* PBT step in Hz */
uint32_t panel_if_stock(int mode,int f);    /* physical slot, including wide SSB */
uint32_t panel_if_base(int mode,int f,int code);
uint32_t panel_if_clip(int mode,uint32_t w,int hpf,int lpf);
uint32_t panel_if_twin(int mode,uint32_t w,int a,int b,struct panel_edges *edges);
#endif
