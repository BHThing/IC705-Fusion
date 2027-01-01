#include "st4001.h"

static const uint8_t ack[] = {1, 1, 0, 0, 0, 4, 0, 0, 0, 0, 0, 0};
static const uint8_t ready[] = {1, 2, 0, 0, 0, 2, 0, 0, 4, 0};

static unsigned be16(const uint8_t *p)
{
    return (unsigned)p[0] * 256u + p[1];
}

void st4001_init(struct st4001 *s, uint8_t *buffer)
{
    *s = (struct st4001){ .image = buffer, .phase = buffer ? ST_HELLO : ST_INVALID };
}

void st4001_accept(struct st4001 *s)
{
    if (s->phase == ST_ASK)
        s->phase = ST_READY;
}

static int length(const struct st4001 *s)
{
    switch (s->phase) {
    case ST_HELLO:  return 12;
    case ST_HEADER: return 11;
    case ST_DATA:   return s->block;
    case ST_ACK:    return sizeof ack;
    case ST_READY:
    case ST_LAST:   return sizeof ready;
    default:        return 0;
    }
}

int st4001_input(struct st4001 *s, uint8_t **dst)
{
    if (s->phase == ST_DATA)
        *dst = s->image + s->received + s->pos;
    else if (s->phase == ST_HELLO || s->phase == ST_HEADER)
        *dst = s->head + s->pos;
    else
        return 0;
    return length(s) - s->pos;
}

int st4001_output(const struct st4001 *s, const uint8_t **src)
{
    if (s->phase == ST_ACK)
        *src = ack + s->pos;
    else if (s->phase == ST_READY || s->phase == ST_LAST)
        *src = ready + s->pos;
    else
        return 0;
    return length(s) - s->pos;
}

static int header(const uint8_t *p, int op)
{
    return p[0] == 1 && p[1] == op && !p[2] && !p[3] && !p[6] && !p[7];
}

void st4001_advance(struct st4001 *s, int n)
{
    const uint8_t *p = s->head;
    unsigned outer = be16(p + 4);
    int left = length(s) - s->pos;

    if (n <= 0 || n > left) {
        s->phase = ST_INVALID;
        return;
    }
    s->pos += n;
    if (n < left)
        return;
    s->pos = 0;
    switch (s->phase) {
    case ST_HELLO:
        if (!header(p, 0) || outer != 4) {
            s->phase = ST_INVALID;
            break;
        }
        s->size = (uint32_t)be16(p + 8) << 16 | be16(p + 10);
        s->phase = s->size >= 4 && s->size <= ST4001_MAX ? ST_ACK : ST_SIZE;
        break;
    case ST_ACK:
        s->phase = ST_ASK;              /* withhold the first credit until approved */
        break;
    case ST_READY:
        s->phase = ST_HEADER;
        break;
    case ST_HEADER: {
        unsigned remaining = s->size - s->received;
        unsigned count = be16(p + 9);
        /* sq5t/wit uses a constant 0x74 for the last short outer length.
         * Accept that one convention only with the exact inner length. */
        int tail = count == remaining && count < ST4001_BLOCK;

        if (!header(p, 3) || p[8] != 1 || !count || count > ST4001_BLOCK ||
            count > remaining || (!tail && count != ST4001_BLOCK) ||
            (outer != count + 3 && !(tail && outer == 0x74))) {
            s->phase = ST_INVALID;
            break;
        }
        s->block = (uint16_t)count;
        s->phase = ST_DATA;
        break;
    }
    case ST_DATA:
        s->received += s->block;
        if (s->received != s->size)
            s->phase = ST_READY;
        else
            s->phase = s->block == ST4001_BLOCK ? ST_LAST : ST_DONE;
        break;
    case ST_LAST:
        s->phase = ST_DONE;
        break;
    default:
        s->phase = ST_INVALID;
        break;
    }
}
