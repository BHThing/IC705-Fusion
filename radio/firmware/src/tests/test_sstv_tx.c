/* sstv_tx: SSTV send (app/sstv_tx.c) on the shared path (app/gen_tx.c) on
 * the PC: the refusals (Transmit OFF first, not USB, no such mode, the
 * bench lock, no touch, nothing to send, something else on the air, the
 * radio not ready), the picture borrowed from the page and always given
 * back, one press = one picture (asked once, TXG_SRC_SSTV, 130 s), a stop.
 * With the host build of shackbox-modes (SBX_MODES_HOST_LIB) its own
 * encoder for every mode offered: the table's seconds the library's, the
 * picture's every line pulled, the tones inside SSTV's 1100..2300 Hz with
 * black at 1500 and white at 2300, the length inside the ask; without, a
 * stand-in (SSTVTX_FAKE_LIB) for the rest. The picture is made here
 * (colour bars). */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "lib.h"
#include "FreeRTOS.h"
#include "radio.h"
#include "tx_guard.h"
#include "modes.h"
#include "sstv_pic.h"
#include "sstv_profiles.h"
#include "shackbox_sstv.h"

struct radio_state radio;
struct radio_tx_state radio_tx;
volatile int radio_want_tx = -1, radio_tx_hold, radio_tx_end, radio_tx_digital;
volatile int radio_hold, radio_held, radio_want_dsp_flash;
int dsp_from_sd = 1;
int remote_local(void) { return 1; }
int same_text(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a | 0x20) != (*b | 0x20))
            return 0;
    return *a == *b;
}

static int asks, asked_s, asked_src = -1;

void radio_tx_ask(int seconds, int src)
{
    asks++;
    asked_s = seconds;
    asked_src = src;
    radio_want_tx = seconds;
}

int radio_tx_audio_source(int src) { (void)src; return -1; }
int radio_tx_audio_feed(const int16_t *s, int n) { (void)s; (void)n; return -1; }
int play_ahead_ms(void) { return 0; }

/* the page's picture (sstv_rx.c's, tested in test_sstv_rx.c) */
static uint8_t pic[SSTV_BMP_BYTES];
static int have_pic = 1, lends, unlends, lent;
/* the radio going not ready (the DSP program reloading) while the picture
   is borrowed: after gen_tx_check said yes, before gen_tx_start */
static int lend_then_not_ready;

const uint8_t *sstv_rx_lend(uint32_t *w, uint32_t *h)
{
    *w = SSTV_W;
    *h = SSTV_H;
    if (!have_pic || lent)
        return 0;
    lends++;
    lent = 1;
    if (lend_then_not_ready)
        dsp_from_sd = 0;
    return pic;
}

void sstv_rx_unlend(void)
{
    unlends += lent;
    lent = 0;
}

#ifdef SSTVTX_FAKE_LIB
static int fk_left;
static void (*fk_pic)(int y, uint8_t *rgb);
uint32_t sbx_sstv_seconds(int mode)
{
    const struct sstv_tx_mode *m = sstv_profile(mode);
    return m ? m->seconds : 0;
}
uint32_t sbx_sstv_width(int mode) { return sstv_profile(mode)->width; }
uint32_t sbx_sstv_height(int mode) { return sstv_profile(mode)->height; }
int sbx_sstv_tx_start(int mode, uint32_t rate, void (*picture)(int y, uint8_t *rgb))
{
    fk_pic = picture;
    fk_left = (int)(sbx_sstv_seconds(mode) * rate);
    return fk_left > 0;
}
int sbx_sstv_tx_start_avt90_triple(uint32_t rate, void (*picture)(int y, uint8_t *rgb))
{
    fk_pic = picture;
    fk_left = (int)(98 * rate);
    return fk_left > 0;
}
int sbx_sstv_tx_start_r12_porch(uint32_t rate, void (*picture)(int y, uint8_t *rgb))
{
    return sbx_sstv_tx_start(SSTV_R12_CODE, rate, picture);
}
uint32_t sbx_sstv_tx_read_freq(int16_t *out, uint32_t n)
{
    static uint8_t rgb[800 * 3];
    uint32_t k;

    for (k = 0; k < n && fk_left > 0; k++, fk_left--) {
        if (fk_left % 2000 == 0 && fk_pic)
            fk_pic(fk_left / 2000 % 256, rgb);
        out[k] = 12288;
    }
    return k;
}
#endif

/* every line the encoder asked for, and the colours it was given */
static void (*real_line)(int y, uint8_t *rgb);
static uint8_t seen[1024];
static int lines_seen, bad_y;
static uint32_t max_w;

static void counting_line(int y, uint8_t *rgb);

/* the module's start, its picture callback counted on the way */
static int test_tx_start(int mode, uint32_t rate, void (*picture)(int y, uint8_t *rgb))
{
    real_line = picture;
    return sbx_sstv_tx_start(mode, rate, counting_line);
}
static int test_tx_avt(uint32_t rate, void (*picture)(int y, uint8_t *rgb))
{
    real_line = picture;
    return sbx_sstv_tx_start_avt90_triple(rate, counting_line);
}
static int test_tx_r12(uint32_t rate, void (*picture)(int y, uint8_t *rgb))
{
    real_line = picture;
    return sbx_sstv_tx_start_r12_porch(rate, counting_line);
}
#define sbx_sstv_tx_start test_tx_start
#define sbx_sstv_tx_start_avt90_triple test_tx_avt
#define sbx_sstv_tx_start_r12_porch test_tx_r12

#include "../app/gen_tx.c"
#include "../app/sstv_tx.c"

#define HZ_20 14230000u                 /* 20 m SSTV */

static void reset(void)
{
    memset(&g, 0, sizeof g);
    memset(&t, 0, sizeof t);
    memset(&radio_tx, 0, sizeof radio_tx);
    memset((void *)unlocked, 0, sizeof unlocked);
    memset((void *)armed, 0, sizeof armed);
    radio_want_tx = -1;
    radio_tx_hold = radio_tx_end = radio_tx_digital = 0;
    radio_hold = radio_held = radio_want_dsp_flash = 0;
    radio.rx = 1;
    radio.hz = HZ_20;
    radio.mode = RADIO_USB;
    dsp_from_sd = 1;
    asks = 0;
    asked_src = -1;
    have_pic = 1;
    lent = 0;
    lends = unlends = 0;
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_operator();
    tx_guard_clock(0);
}

static void radio_takes(int keys)
{
    if (radio_want_tx > 0 && keys)
        radio_tx.on = 1;
    if (radio_want_tx == 0)
        radio_tx.on = 0;
    radio_want_tx = -1;
}

/* eight colour bars, white to black, as RGB565 in the BMP's layout */
static void bars(void)
{
    static const uint16_t c[8] = { 0xFFFF, 0xFFE0, 0x07FF, 0x07E0, 0xF81F, 0xF800, 0x001F, 0x0000 };

    for (int y = 0; y < SSTV_H; y++)
        for (int x = 0; x < SSTV_W; x++) {
            uint8_t *p = pic + SSTV_BMP_OFF + ((uint32_t)y * SSTV_W + (uint32_t)x) * 2;
            uint16_t v = c[x * 8 / SSTV_W];

            p[0] = (uint8_t)v;
            p[1] = (uint8_t)(v >> 8);
        }
}

/* the encoder's lines, counted, through the module's own */
static void counting_line(int y, uint8_t *rgb)
{
    if (y >= 0 && y < (int)sizeof seen) {
        lines_seen += !seen[y];
        seen[y] = 1;
    } else {
        bad_y++;
    }
    max_w = t.w > max_w ? t.w : max_w;
    real_line(y, rgb);
}

/* the module's colours from the picture: bar 0 white, bar 7 black */
static void colours(void)
{
    uint8_t rgb[SSTV_FULL_W * 3];

    reset();
    bars();
    t.pic = pic;
    t.src_w = SSTV_W;
    t.src_h = SSTV_H;
    t.w = 320;
    t.h = 256;
    line(10, rgb);
    CHECK_EQ(rgb[0], 255);
    CHECK_EQ(rgb[1], 255);
    CHECK_EQ(rgb[2], 255);
    CHECK_EQ(rgb[319 * 3], 0);
    CHECK_EQ(rgb[319 * 3 + 2], 0);
    CHECK_EQ(rgb[5 * 40 * 3], 255);     /* bar 5 red */
    CHECK_EQ(rgb[5 * 40 * 3 + 1], 0);
    t.w = 640;                          /* PD120's width: each pixel twice */
    t.h = 496;
    line(495, rgb);
    CHECK_EQ(rgb[639 * 3], 0);
    CHECK_EQ(rgb[0], 255);
    /* PD290 uses the high-resolution raster, including the last pixel. */
    static struct sstv_source source;
    t.pic = source.bmp;
    t.src_w = t.w = source.w = 800;
    t.src_h = t.h = source.h = 616;
    sstv_source_row(&source,615)[799] = 0x07E0;
    line(615,rgb);
    CHECK_EQ(rgb[799*3],0);
    CHECK_EQ(rgb[799*3+1],255);
    CHECK_EQ(rgb[799*3+2],0);
    CHECK_EQ(rgb[798*3+1],0);
    line(614,rgb);
    CHECK_EQ(rgb[799*3+1],0);
    t.pic = 0;                          /* given back: black, nothing read */
    line(3, rgb);
    CHECK_EQ(rgb[0], 0);
    line(-1, rgb);
}

/* each mode offered: the library's own picture and tones */
static void each_mode(void)
{
    int16_t out[LINK_TX_PER];

    for (int step = 0; step < SSTV_TX_MODES + 2; step++) {
        int alternate = step >= SSTV_TX_MODES;
        int code = step == SSTV_TX_MODES ? SSTV_AVT90_CODE : SSTV_R12_CODE;
        int i = alternate ? (int)(sstv_profile(code) - sstv_tx_modes) : step;
        const struct sstv_tx_mode *m = &sstv_tx_modes[i];
        const struct dv_mode *d;
        long n = 0, lo = 1L << 30, hi = -(1L << 30);
        int result = -1;

        CHECK_EQ(sbx_sstv_seconds(m->code), m->seconds);
        CHECK(sstv_frame_seconds(i, alternate) + 2 <= sstv_tx_duration(i, alternate));
        CHECK(sstv_tx_duration(i, alternate) <= TXG_SSTV_LONG_MAX);
        CHECK_EQ(m->height, sbx_sstv_height(m->code));
        CHECK_EQ(m->width, sbx_sstv_width(m->code));
        CHECK(alternate || i == 0 || m->seconds >= sstv_tx_modes[i - 1].seconds);     /* the shortest first */
        reset();
        bars();
        CHECK_EQ(gen_tx_unlock(GEN_TX_SSTV, 1, 1), 0);
        CHECK(sstv_tx_min_tot(i, alternate) >= 1 && sstv_tx_min_tot(i, alternate) <= 7);
        if (sstv_tx_min_tot(i, alternate) > 1) {
            tx_guard_set_tot(sstv_tx_min_tot(i, alternate) - 1);
            CHECK_EQ(sstv_tx_send(i, HZ_20, RADIO_USB, alternate), SSTV_TX_TOT);
            CHECK_EQ(asks, 0);
            CHECK_EQ(lends, 0);
        }
        tx_guard_set_tot(sstv_tx_min_tot(i, alternate));
        if (sstv_tx_long(i)) {
            CHECK_EQ(sstv_tx_send(i, HZ_20, RADIO_USB, alternate), SSTV_TX_CONFIRM);
            CHECK_EQ(asks, 0);
            CHECK_EQ(lends, 0);
            sstv_tx_confirm(i);
        }
        CHECK_EQ(sstv_tx_send(i, HZ_20, RADIO_USB, alternate), TXG_OK);
        CHECK_EQ(asks, 1);
        CHECK_EQ(asked_s, sstv_tx_duration(i, alternate));
        CHECK_EQ(sstv_tx_sent_seconds(), asked_s - 2);
        if (sstv_r12(i)) {
            CHECK_EQ(asked_s, 15);
            CHECK_EQ(sstv_tx_min_tot(i, alternate), 1);
        }
        if (sstv_avt90(i)) {
            CHECK_EQ(asked_s, alternate ? 101 : 99);
            CHECK_EQ(sstv_tx_min_tot(i, alternate), 2);
        }
        CHECK(tx_guard_ask_max(TXG_SRC_SSTV) >= asked_s);
        CHECK_EQ(asked_src, TXG_SRC_SSTV);
        CHECK_EQ(radio_tx_digital, 1);
        CHECK_EQ(lends, 1);
        CHECK(sstv_tx_on_air());
        radio_takes(1);
        gen_tx_poll();
        CHECK_EQ(gen_tx_state(), GEN_TX_ON);
        d = gen_tx_voc_mode();
        CHECK(d != 0);
        if (!d)
            return;
        memset(seen, 0, sizeof seen);
        lines_seen = bad_y = 0;
        max_w = 0;
        d->tx_start();
        CHECK(!t.bad);
        radio_tx_hold = 1;
        gen_tx_poll();
        while (n < 24000L * (TXG_SSTV_LONG_MAX + 1)) {
            int r = d->tx_sample(0, out);

            if (!r)
                break;
            for (int k = 0; k < LINK_TX_PER; k++) {
                long mhz = (long)out[k] * 4000000L / 32768;

                lo = mhz < lo ? mhz : lo;
                hi = mhz > hi ? mhz : hi;
            }
            n += LINK_TX_PER;
        }
#ifndef SSTVTX_FAKE_LIB
        CHECK_EQ(lines_seen, (int)sbx_sstv_height(m->code));
        CHECK_EQ(bad_y, 0);
        CHECK_EQ(max_w, sbx_sstv_width(m->code));
        CHECK(lo >= 1100000L - 2000 && hi <= 2300000L + 2000);       /* SSTV's tones, the VIS's 1100 the lowest */
        CHECK(hi >= 2200000L);          /* white (the PD modes' luma tops out about 2250 Hz) */
        int floor_s = (int)m->seconds + (alternate && sstv_avt90(i) ? 2 : 0);
        CHECK(n / 24000 <= floor_s + 1 && n / 24000 + 2 >= floor_s);
        CHECK(n <= 24000L * (sstv_tx_duration(i, alternate) - 2));
        CHECK(labs(n - ((long)m->frame_ms + (alternate && sstv_avt90(i) ? 1820 : 0)) * 24) <= LINK_TX_PER + 24);
        printf("%-10s %3u x %3u: %6.2f s, tones %.1f..%.1f Hz, %d lines\n", m->name,
               (unsigned)sbx_sstv_width(m->code), (unsigned)sbx_sstv_height(m->code), n / 24000.0, lo / 1000.0,
               hi / 1000.0, lines_seen);
#endif
        radio_tx_hold = 0;
        gen_tx_poll();
        CHECK_EQ(radio_want_tx, 0);
        radio_takes(0);
        gen_tx_poll();
        CHECK_EQ(gen_tx_result(), GEN_TX_DONE);
        CHECK_EQ(unlends, 1);           /* given back when gen_tx let go */
        CHECK_EQ(sstv_tx_poll(&result), 1);
        CHECK_EQ(result, GEN_TX_DONE);
        CHECK(!sstv_tx_on_air());
        CHECK_EQ(gen_tx_armed(GEN_TX_SSTV), 0);     /* one press, one picture */
        CHECK_EQ(sstv_tx_poll(&result), 0);
        gen_tx_poll();
        CHECK_EQ(asks, 1);              /* not again by itself */
        CHECK_EQ(sstv_tx_choice(), i);
        CHECK_EQ(tx_guard_ask_max(TXG_SRC_SSTV), 120);
    }
}

/* #109 A8: the page's check (sstv_tx_mode_ok, asked before the
 * page takes a picture) is the sender's: the radio modes it keys in are
 * the mode's own (USB), LSB and FM refused with TXG_NO_MODE,
 * nothing armed or asked */
static void page_modes(void)
{
    for (int m = 0; m < 16; m++)
        CHECK_EQ(sstv_tx_mode_ok(m), (sstv_mode.modes >> m) & 1);
    CHECK_EQ(sstv_tx_mode_ok(RADIO_USB), 1);
    CHECK_EQ(sstv_tx_mode_ok(RADIO_LSB), 0);
    CHECK_EQ(sstv_tx_mode_ok(RADIO_FM), 0);
    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_SSTV, 1, 1), 0);
    tx_guard_operator();
    CHECK_EQ(sstv_tx_send(0, HZ_20, RADIO_LSB, 0), TXG_NO_MODE);
    CHECK_EQ(gen_tx_armed(GEN_TX_SSTV), 0);
    CHECK_EQ(asks, 0);
}

/* #109 A4: a send the radio cannot make (not ready, out of the band
 * plan) is refused before arming, so the BBS's AUTO and the timed APRS
 * beacon stay armed */
static void others_kept(void)
{
    static const int kinds[] = { GEN_TX_BBS, GEN_TX_TBEACON };

    for (unsigned i = 0; i < 2; i++) {
        reset();
        CHECK_EQ(gen_tx_unlock(GEN_TX_SSTV, 1, 1), 0);
        CHECK_EQ(gen_tx_unlock(kinds[i], 1, 1), 0);
        tx_guard_operator();
        CHECK_EQ(gen_tx_arm(kinds[i]), TXG_OK);
        dsp_from_sd = 0;
        CHECK_EQ(sstv_tx_send(0, HZ_20, RADIO_USB, 0), GEN_TX_NOT_READY);
        CHECK_EQ(gen_tx_armed(kinds[i]), 1);
        dsp_from_sd = 1;
        CHECK_EQ(sstv_tx_send(0, 14400000u, RADIO_USB, 0), TXG_OUT_OF_BAND);
        CHECK_EQ(gen_tx_armed(kinds[i]), 1);
        CHECK_EQ(gen_tx_armed(GEN_TX_SSTV), 0);
        CHECK_EQ(asks, 0);
    }
}

static void refusals(void)
{
    reset();
    /* locked (no unlock): nothing borrowed, nothing asked */
    CHECK_EQ(sstv_tx_locked(), 1);
    CHECK_EQ(sstv_tx_send(0, HZ_20, RADIO_USB, 0), TXG_LOCKED);
    CHECK_EQ(gen_tx_unlock(GEN_TX_SSTV, 1, 1), 0);
    CHECK_EQ(sstv_tx_locked(), 0);
    /* Transmit OFF first, whatever else is wrong */
    tx_guard_set_enabled(0);
    CHECK_EQ(sstv_tx_send(-1, HZ_20, RADIO_LSB, 0), TXG_TX_OFF);
    tx_guard_set_enabled(1);
    tx_guard_operator();
    CHECK_EQ(sstv_tx_send(0, HZ_20, RADIO_LSB, 0), TXG_NO_MODE);
    CHECK_EQ(sstv_tx_send(0, 145500000u, RADIO_FM, 0), TXG_NO_MODE);
    CHECK_EQ(sstv_tx_send(-1, HZ_20, RADIO_USB, 0), TXG_NO_MODE);
    CHECK_EQ(sstv_tx_send(SSTV_TX_MODES, HZ_20, RADIO_USB, 0), TXG_NO_MODE);
    CHECK_EQ(sstv_tx_send(0, HZ_20, RADIO_USB, 1), TXG_NO_MODE);   /* no extra VIS on other modes */
    /* nothing on the page to send */
    have_pic = 0;
    CHECK_EQ(sstv_tx_send(0, HZ_20, RADIO_USB, 0), SSTV_TX_NO_PICTURE);
    CHECK_EQ(gen_tx_armed(GEN_TX_SSTV), 0);
    have_pic = 1;
    /* another transmission on */
    radio_tx.on = 1;
    CHECK_EQ(sstv_tx_send(0, HZ_20, RADIO_USB, 0), GEN_TX_BUSY);
    radio_tx.on = 0;
    /* the radio not ready: refused before arming (gen_tx_check, #109 A4),
       so nothing borrowed */
    dsp_from_sd = 0;
    CHECK_EQ(sstv_tx_send(0, HZ_20, RADIO_USB, 0), GEN_TX_NOT_READY);
    CHECK_EQ(lends, 0);
    CHECK_EQ(unlends, 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_SSTV), 0);
    dsp_from_sd = 1;
    /* out of the band plan: the same */
    CHECK_EQ(sstv_tx_send(0, 14400000u, RADIO_USB, 0), TXG_OUT_OF_BAND);
    CHECK_EQ(lends, 0);
    CHECK_EQ(unlends, 0);
    /* not ready by the start (after the check): borrowed, then given back
       at once, disarmed */
    lend_then_not_ready = 1;
    CHECK_EQ(sstv_tx_send(0, HZ_20, RADIO_USB, 0), GEN_TX_NOT_READY);
    lend_then_not_ready = 0;
    dsp_from_sd = 1;
    CHECK_EQ(lends, 1);
    CHECK_EQ(unlends, 1);
    CHECK_EQ(lent, 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_SSTV), 0);
    /* no touch for longer than gen_tx's press time */
    tx_guard_clock(GEN_TX_PRESS_MS + 1);
    CHECK_EQ(sstv_tx_send(0, HZ_20, RADIO_USB, 0), TXG_NO_OPERATOR);
    CHECK_EQ(asks, 0);
    CHECK_EQ(lent, 0);
}

/* a second press while sending: refused (the page's STOP is sstv_tx_stop);
   the stop ends it at gen_tx's next poll, the picture given back */
static void stopping(void)
{
    int result = -1;

    reset();
    bars();
    CHECK_EQ(gen_tx_unlock(GEN_TX_SSTV, 1, 1), 0);
    CHECK_EQ(sstv_tx_send(0, HZ_20, RADIO_USB, 0), TXG_OK);
    radio_takes(1);
    gen_tx_poll();
    tx_guard_operator();
    CHECK_EQ(sstv_tx_send(1, HZ_20, RADIO_USB, 0), GEN_TX_BUSY);
    CHECK_EQ(lends, 1);
    sstv_tx_stop();
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, 0);
    radio_takes(0);
    gen_tx_poll();
    CHECK_EQ(unlends, 1);
    CHECK_EQ(sstv_tx_poll(&result), 1);
    CHECK_EQ(result, GEN_TX_STOPPED);
    CHECK_EQ(asks, 1);
    /* closed before gen_tx keyed: the same */
    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_SSTV, 1, 1), 0);
    CHECK_EQ(sstv_tx_send(2, HZ_20, RADIO_USB, 0), TXG_OK);
    sstv_tx_stop();
    gen_tx_poll();
    radio_takes(0);
    gen_tx_poll();
    CHECK_EQ(unlends, 1);
    CHECK(sstv_tx_poll(&result) == 1 && result != GEN_TX_DONE);
    CHECK_EQ(lent, 0);
    /* sstv_tx_send sees the last one over by itself (the page closed) */
    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_SSTV, 1, 1), 0);
    CHECK_EQ(sstv_tx_send(0, HZ_20, RADIO_USB, 0), TXG_OK);
    sstv_tx_stop();
    gen_tx_poll();
    radio_takes(0);
    gen_tx_poll();
    CHECK(!gen_tx_now());
    tx_guard_clock(300000);             /* past TXG_SRC_SSTV's gap */
    tx_guard_operator();
    CHECK_EQ(sstv_tx_send(0, HZ_20, RADIO_USB, 0), TXG_OK);
    CHECK_EQ(asks, 2);
    sstv_tx_stop();
    gen_tx_poll();
    radio_takes(0);
    gen_tx_poll();
}

static void long_window(void)
{
    reset();
    CHECK_EQ(tx_guard_sstv_once(TXG_SSTV_LONG_MAX), TXG_TIME_OUT);
    tx_guard_set_tot(7);
    CHECK_EQ(tx_guard_sstv_once(TXG_SSTV_LONG_MAX + 1), TXG_TIME_OUT);
    CHECK_EQ(tx_guard_sstv_once(410), TXG_OK);
    CHECK_EQ(tx_guard_ask_max(TXG_SRC_SSTV), 411);
    CHECK_EQ(tx_guard_ask_max(TXG_SRC_WSPR), 120);
    tx_guard_clock(5000);
    CHECK_EQ(tx_guard_ask_max(TXG_SRC_SSTV), 120);
    tx_guard_operator();
    tx_guard_clock(0);
    CHECK_EQ(tx_guard_sstv_once(410), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SSTV, HZ_20, RADIO_USB, 1), TXG_OK);
    tx_guard_keyed(1);
    CHECK_EQ(tx_guard_elapse(410999), TXG_OK);
    CHECK_EQ(tx_guard_elapse(1), TXG_TIME_OUT);
    tx_guard_keyed(0);
    CHECK_EQ(tx_guard_ask_max(TXG_SRC_SSTV), 120);
    tx_guard_clock(420000);
    tx_guard_operator();
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SSTV, HZ_20, RADIO_USB, 1), TXG_TOO_SOON);
    tx_guard_clock(410000);
    tx_guard_operator();
    CHECK_EQ(tx_guard_sstv_once(410), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SSTV, HZ_20, RADIO_USB, 1), TXG_OK);
    tx_guard_keyed(1);
    tx_guard_set_tot(1);
    CHECK_EQ(tx_guard_elapse(60000), TXG_TIME_OUT);   /* live TOT still wins */
    tx_guard_keyed(0);
    tx_guard_clock(900000);
    tx_guard_operator();
    tx_guard_set_tot(7);
    CHECK_EQ(tx_guard_sstv_once(410), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SSTV, HZ_20, RADIO_USB, 1), TXG_BUDGET);
    tx_guard_init();
    CHECK_EQ(tx_guard_ask_max(TXG_SRC_SSTV), 120);
}

int main(void)
{
#ifdef SSTVTX_FAKE_LIB
    printf("encoder: a stand-in (no SBX_MODES_HOST_LIB)\n");
#else
    printf("encoder: shackbox-modes' own (its host build)\n");
#endif
    colours();
    refusals();
    others_kept();
    page_modes();
    stopping();
    long_window();
    each_mode();
    return check_done("test_sstv_tx");
}
