/* Scope edges are display preferences, never tuning or transmit targets. */
#ifndef P2_EDGES_H
#define P2_EDGES_H
#include <stdint.h>
enum { P2_EDGE_BANDS=17, P2_EDGE_N=4 };
struct p2_edge_prefs {
    uint32_t slot[P2_EDGE_BANDS][P2_EDGE_N];
    uint8_t selected[P2_EDGE_BANDS];
    uint8_t saved_fix;  /* 1=CENTER or SCROLL-C, 2=FIX or SCROLL-F */
    uint16_t center_khz;
};
int p2_edge_band(uint32_t hz);
uint32_t p2_edge_encode(int band, uint32_t lo, uint32_t hi);
int p2_edge_limits(int band, uint32_t *lo, uint32_t *hi);
int p2_edge_decode(int band,int index,uint32_t packed,uint32_t *lo,uint32_t *hi);
int p2_edge_read(int band,int index,uint32_t *lo,uint32_t *hi);
int p2_edge_write(int band,int index,uint32_t lo,uint32_t hi);
int p2_edge_last(int *center_khz);
void p2_edge_mode(int fix,int center_khz);
#endif
