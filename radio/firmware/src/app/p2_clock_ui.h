#ifndef P2_CLOCK_UI_H
#define P2_CLOCK_UI_H
#include "input.h"
void p2_time_open(void);
void p2_time_tick(void);
int p2_time_input(const struct input_event *e);
int p2_time_view(void);
void p2_time_summary(char *out,int size);
#endif
