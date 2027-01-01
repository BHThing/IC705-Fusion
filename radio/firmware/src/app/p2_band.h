/* Band registers belong to the card application. No changes to SETTINGS.BIN. */
#ifndef APP_P2_BAND_H
#define APP_P2_BAND_H
#include "band_popup.h"
#include "input.h"
enum { P2_SLOTS=3 };
struct p2_slot { uint32_t hz; uint8_t mode; uint8_t reserved[3]; };
/* Home settings in the last 44 reserved bytes of each band snapshot.
 * Frequency of the current VFO still lives in SETTINGS.BIN. */
struct p2_panel {
    uint32_t tag;
    struct p2_slot other;
    uint8_t which,scale,mask,quarter,fine,last_ch,call;
    uint8_t select[25];                 /* 2 bits per Fusion memory */
};
_Static_assert(sizeof(struct p2_panel)==44,"fixed panel preferences");
void p2_panel_load(const struct p2_panel *p);
void p2_panel_save(struct p2_panel *p);
int p2_memory_mark(int ch);
int p2_memory_accept(int ch);
void p2_memory_erased(int ch);
int p2_call_number(void);
int p2_call_select(int index);
int p2_is_mem(void);
void p2_bank_init(void);
int p2_bank_step(int mode,int assign);
void p2_bank_flush(void);
void p2_bank_track(uint32_t hz, int mode);
int p2_band_ref2(int k,int fallback);
int p2_band_ref2_set(int k,int half_db);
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
