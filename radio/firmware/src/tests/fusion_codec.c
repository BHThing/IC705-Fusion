/* Host-only codec bridge. Link just the real ShackBox library, no radio
 * or keying symbols. tx: raw RGB -> mono PCM, rx: mono PCM -> raw RGB.
 * The transmit side takes the 24 kHz frequency stream used by the radio
 * and integrates its phase before decimating to the receiver's 12 kHz. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sstv_profiles.h"
#include "shackbox_sstv.h"

#define ALL 0x0fffffffu
static const struct sstv_tx_mode *m;
static uint8_t rgb[800 * 616 * 3];
static int started, rows, ended;

static void fail(const char *msg)
{
    fprintf(stderr, "%s: %s (%d rows)\n", m ? m->name : "codec", msg, rows);
    exit(1);
}

static void picture(int y, uint8_t *line)
{
    if (y < 0 || y >= m->height)
        fail("bad source row");
    memcpy(line, rgb + y * m->width * 3, m->width * 3);
}

static void send_pcm(int triple_vis, int r12_porch)
{
    int16_t tones[640], buf[320];
    double phase = 0;
    int total = 0;
    size_t size = (size_t)m->height * m->width * 3;
    if (size > sizeof rgb || fread(rgb, 1, size, stdin) != size || fgetc(stdin) != EOF)
        fail("invalid raw RGB input");
    if (triple_vis && m->code != SSTV_AVT90_CODE)
        fail("triple VIS is for AVT 90 only");
    if (r12_porch && m->code != SSTV_R12_CODE)
        fail("alternate porch is for Robot 12 only");
    if (!(r12_porch ? sbx_sstv_tx_start_r12_porch(24000, picture)
                     : triple_vis ? sbx_sstv_tx_start_avt90_triple(24000, picture)
                     : sbx_sstv_tx_start(m->code, 24000, picture)))
        fail("encoder unavailable");
    for (;;) {
        int n = (int)sbx_sstv_tx_read_freq(tones, 640);
        if (!n)
            break;
        for (int k = 0; k < n; ++k) {
            if (tones[k] < 8990 || tones[k] > 18850)
                fail("tone out of range");
            phase += (double)tones[k] / (6 * 32768);
            phase -= (phase >= 1.0);
            if (!(k % 2))
                buf[k / 2] = (int16_t)lrint(28000.0 * sin(phase * 6.283185307179586));
        }
        size_t count = (size_t)(n + 1) / 2;
        if (fwrite(buf, sizeof(int16_t), count, stdout) != count)
            fail("PCM output error");
        total += n;
    }
    if (abs(total - ((int)m->frame_ms + (triple_vis ? 1820 : 0)) * 24) > 24)
        fail("duration mismatch");
}

static void start(int code)
{
    if (++started != 1 || code != m->code)
        fail("unexpected VIS");
}

static void receive(int y, const uint8_t *line)
{
    if (started != 1 || ended || y != rows || y >= m->height)
        fail("missing or duplicate line");
    memcpy(rgb + y * m->width * 3, line, m->width * 3);
    ++rows;
}

static void end(int lost)
{
    if (lost || ++ended != 1 || rows != m->height)
        fail("sync lost or incomplete image");
}

static void receive_pcm(void)
{
    int16_t buf[733];
    uint32_t n = sbx_sstv_rxw_size(ALL);
    void *state = malloc(n);
    if (!state || sbx_sstv_rxw_init(state, n, ALL) || sbx_sstv_rxw_modes(state, ALL) != ALL)
        fail("decoder unavailable");
    sbx_sstv_rxw_set(state, start, receive, end);
    while ((n = (uint32_t)fread(buf, sizeof buf[0], 733, stdin)) != 0)
        sbx_sstv_rxw_push(state, buf, n);
    if (ferror(stdin) || !ended || sbx_sstv_rxw_busy(state))
        fail("no complete image");
    sbx_sstv_rxw_done(state);
    free(state);
    if (fwrite(rgb, 3 * m->width, m->height, stdout) != m->height)
        fail("RGB output error");
}

int main(int argc, char **argv)
{
    if (argc != 3 || !(m = sstv_profile(atoi(argv[2]))) ||
        m->width != sbx_sstv_width(m->code) || m->height != sbx_sstv_height(m->code) ||
        m->width > 800 || m->height > 616)
        fail("specify tx or rx and a valid code");
    if (!strcmp(argv[1], "tx"))
        send_pcm(0, 0);
    else if (!strcmp(argv[1], "tx3"))
        send_pcm(1, 0);
    else if (!strcmp(argv[1], "txp"))
        send_pcm(0, 1);
    else if (!strcmp(argv[1], "rx"))
        receive_pcm();
    else
        fail("expected tx, tx3, txp or rx");
    return 0;
}
