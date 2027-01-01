#ifndef P2_OFFSET_H
#define P2_OFFSET_H
#include <stdint.h>
#include "input.h"
void p2_offset_open(void (*refresh)(void));
int p2_offset_active(void);
void p2_offset_poll(void);
/* Previews for the read-only front panel state. Zero when closed. */
int p2_offset_direction(void);
uint32_t p2_offset_preview(void);
uint32_t p2_offset_draft(void);
uint32_t p2_offset_step(void);
int p2_offset_input(const struct input_event *e);
#endif
