/* Band registers belong to the card application. No changes to SETTINGS.BIN. */
#ifndef APP_P2_BAND_H
#define APP_P2_BAND_H
#include "band_popup.h"
#include "input.h"
enum { P2_SLOTS=3 };
struct p2_slot { uint32_t hz; uint8_t mode; uint8_t reserved[3]; };
int p2_is_mem(void);
void p2_bank_init(void);
void p2_bank_flush(void);
void p2_bank_track(uint32_t hz, int mode);
void p2_bank_select(int k,int slot);
int p2_bank_slot(int k);
int p2_bank_get(int k, int slot, struct p2_slot *out);
void p2_bands_open(const struct ui_band_item *items, int current, uint32_t hz, int mode,int direct);
int p2_band_input(const struct input_event *e);
int p2_try_entry(uint32_t hz);
int p2_try_split(int32_t khz);
int p2_try_memory(int ch);
void p2_go_register(int k,int slot);
void p2_go_report(void);
#endif
