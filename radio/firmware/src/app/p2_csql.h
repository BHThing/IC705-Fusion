#ifndef APP_P2_CSQL_H
#define APP_P2_CSQL_H
#include "input.h"
void p2_csql_cycle(void);
void p2_csql_open(void (*refresh)(void));
int p2_csql_input(const struct input_event *e);
#endif
