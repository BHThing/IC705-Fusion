/* Bounded reader for the public PSK Reporter retrieval format.
 * One instance belongs to the WEATHER application, never to the task stack.
 * The application discards the scratch space when the connection ends. */
#ifndef VU_PSK_H
#define VU_PSK_H
#include "vu_ref.h"
#define VU_PSK_HOST "retrieve.pskreporter.info"
#define VU_PSK_BYTES (224 * 1024)
#define VU_PSK_PATH "/query?frange=144000000-440000000&flowStartSeconds=-7200&rptlimit=500&rronly=1&noactive=1"

struct vu_pair {
    char sender[17], receiver[17];
    uint8_t band, dx;
};
struct vu_psk {
    struct vu_site site;
    uint32_t now;
    struct vu_reports reports[2];
    int bytes, state, reading, quote, used, count, pairs, declaration;
    char tag[1024];
    struct vu_pair seen[VU_PSK_LIMIT];
};

void vu_psk_begin(struct vu_psk *s, struct vu_site site, uint32_t now);
int vu_psk_feed(struct vu_psk *s, const uint8_t *p, int n);
int vu_psk_finish(struct vu_psk *s, uint32_t now, struct vu_ref *r);
#endif
