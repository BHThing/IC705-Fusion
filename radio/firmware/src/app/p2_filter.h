#ifndef P2_FILTER_H
#define P2_FILTER_H
#include "input.h"
#include "panel_if.h"

struct settings;
void p2_filter_load(const struct settings *s);
int p2_filter_width(int mode,int physical);
int p2_filter_edges(int mode,int physical,struct panel_edges *edges);
int p2_filter_data(void);
void p2_filter_cycle(void);
void p2_filter_open(void);
int p2_filter_active(void);
int p2_filter_bandwidth(void);
void p2_filter_tick(void);
int p2_filter_input(const struct input_event *e);
int p2_pbt_selected(void);
int p2_pbt_visible(void);
void p2_pbt_push(int down);
void p2_pbt_turn(int counts);
#endif
