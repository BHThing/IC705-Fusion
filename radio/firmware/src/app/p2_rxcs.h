/* IM 11-8. Select a D-STAR destination from local receive history. */
#ifndef APP_P2_RXCS_H
#define APP_P2_RXCS_H
#include "input.h"
void cs_rx_key(int last);
int cs_rx_input(const struct input_event *e);
const char *cs_rx_selected(void);
#endif
