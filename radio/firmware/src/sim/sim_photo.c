/* A synthetic ST-4001 sender for the screen simulator only. Set
 * SSTV_SIM_JPEG to a local test fixture. It never uses the network, never
 * approves the sender and exercises the same parser and card task. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "kit_photo.h"
#include "st4001.h"

static uint8_t frames[ST4001_MAX + ST4001_MAX / ST4001_BLOCK * 11 + 12];
static unsigned length, offset;
static uint32_t opened;

static uint32_t tick(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

int photo_socket_on(void) { return getenv("SSTV_SIM_JPEG") != 0; }

int photo_socket_open(void)
{
    const char *path = getenv("SSTV_SIM_JPEG");
    FILE *f = path ? fopen(path, "rb") : 0;
    if (!f)
        return -1;
    uint32_t n = 0;
    length = 12;
    offset = 0;
    frames[0] = 1;
    frames[5] = 4;
    while (n < ST4001_MAX) {
        uint8_t *p = frames + length;
        unsigned r = (unsigned)fread(p + 11, 1, ST4001_BLOCK, f);
        if (!r)
            break;
        p[0] = 1; p[1] = 3;
        p[2] = p[3] = p[6] = p[7] = 0;
        p[4] = (uint8_t)((r + 3) >> 8);
        p[5] = (uint8_t)(r + 3);
        p[8] = 1;
        p[9] = (uint8_t)(r >> 8); p[10] = (uint8_t)r;
        length += 11 + r;
        n += r;
        if (r != ST4001_BLOCK)
            break;
    }
    int ok = n && !ferror(f) && fgetc(f) == EOF;
    fclose(f);
    if (!ok)
        return -1;
    for (int i = 0; i < 4; ++i)
        frames[11 - i] = (uint8_t)(n >> (8 * i));
    opened = tick();
    return 0;
}

int photo_socket_accept(uint32_t *peer)
{
    if (tick() - opened < 1300u)
        return 0;
    *peer = 0xc0000218u;                /* TEST-NET-1, example only */
    return 1;
}

int photo_socket_read(uint8_t *p, int n)
{
    if (n > 241)
        n = 241;                        /* segmented TCP payload */
    if (offset + n > length)
        return -1;
    memcpy(p, frames + offset, (unsigned)n);
    offset += (unsigned)n;
    return n;
}
int photo_socket_write(const uint8_t *p, int n) { (void)p; return n; }
void photo_socket_close(int stopped) { (void)stopped; }
void sim_photo_poll(void)
{
    /* Multiple chunks per simulator tick, as on the network task. */
    for (int n = 0; n < 8 && kit_photo_poll(tick(), 0xc0000205u); ++n)
        ;
}
