/* One ST-4001-compatible image transfer. No file names, commands, radio
 * control, storage or sockets here. The caller owns an ST4001_MAX buffer.
 * See docs/FUSION-P1.zh.md for the public wire reference and limitations. */
#ifndef ST4001_H
#define ST4001_H

#include <stdint.h>

#define ST4001_PORT 60000
#define ST4001_MAX (200u * 1024u)
#define ST4001_BLOCK 1024

enum st4001_phase {
    ST_HELLO, ST_ACK, ST_ASK, ST_READY, ST_HEADER, ST_DATA, ST_LAST,
    ST_DONE, ST_INVALID, ST_SIZE
};

struct st4001 {
    uint8_t *image;
    uint32_t size, received;
    enum st4001_phase phase;
    uint16_t pos, block;
    uint8_t head[12];
};

void st4001_init(struct st4001 *s, uint8_t *buffer);
void st4001_accept(struct st4001 *s);   /* only at ST_ASK, by the operator */
/* Return the number of bytes wanted next from TCP, or to send. At most
 * one is positive. Commit only the part actually transferred with advance.
 * Zero in both directions means consent needed, finished, or invalid. */
int st4001_input(struct st4001 *s, uint8_t **dst);
int st4001_output(const struct st4001 *s, const uint8_t **src);
void st4001_advance(struct st4001 *s, int n);
#endif
