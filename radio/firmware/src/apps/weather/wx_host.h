/* Services supplied by the standalone app or by the resident menu.
 * A null background means no illustration; all text and controls remain. */
#ifndef WX_HOST_H
#define WX_HOST_H
#include <stdint.h>
enum { WX_PIXELS = 480 * 141 };
uint16_t *wx_host_pixels(void);
void wx_host_net(int *on,int *joined,int *checked);
uint32_t wx_host_utc(void);
void wx_host_note(const char *text);
const char *wx_host_tab(void);
#endif
