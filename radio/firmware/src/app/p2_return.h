/* Returning from a separate SD program. Only the card task calls ready().
 * The remaining calls belong to the GUI task, including panel input. */
#ifndef APP_P2_RETURN_H
#define APP_P2_RETURN_H
#include <stdint.h>
void p2_return_language(int chinese);
int p2_return_chinese(void);
void p2_return_ready(void);
void p2_return_begin(uint32_t now, int saved_page, const char *notice);
int p2_return_active(void);
void p2_return_poll(uint32_t now);
void p2_return_cancel(void);
#endif
