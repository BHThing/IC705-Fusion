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
/* XFC is an RX audio monitor. Never alters the busy-channel decision. */
int panel_step_factor(int setting,unsigned step,int fast);
int panel_monitor(int mode,int held,int rx,int tx,int rit,int dtx,int split,int duplex);
#define PANEL_DATA_N 4
int panel_data_bank(int mode);
int panel_data_on(int mode);
int panel_data_code(int mode,int slot,int ordinary);
int panel_data_nominal(int mode,int slot);
int panel_data_change(int mode,int slot,int code);
int panel_data_toggle(int mode);
void panel_data_restore(int i,int on,const uint8_t code[3]);
int panel_data_export(int i,uint8_t code[3]);
struct panel_edges { int a,b,lo,hi,width,shift; };
/* Preference for the two modes that support both, plus MN controls.
 * NOTCH on/off still belongs to the existing per-mode settings. */
extern volatile int panel_notch_preferred, panel_notch_hz, panel_notch_width;
int panel_notch_modes(int mode);        /* bit 0 auto, bit 1 manual */
int panel_notch_kind(int mode,int on);
#define PANEL_AGC_BANKS 4
extern volatile uint8_t panel_agc_value[PANEL_AGC_BANKS][3];
int panel_agc_bank(int m);
int panel_agc_code(int mode, int sel);
void panel_agc_step(int m,int sel,int steps,int reset);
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
