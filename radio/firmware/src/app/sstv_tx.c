/* SSTV send: see sstv_tx.h */
#include "gen_tx.h"
#include "lib.h"
#include "modes.h"
#include "radio.h"
#include "shackbox_sstv.h"
#include "sstv_pic.h"
#include "sstv_rx.h"
#include "sstv_tx.h"
#include "tx_guard.h"

static int confirmed;                    /* choice + 1, consumed on every request */

int sstv_tx_long(int choice)
{
    return choice >= 0 && choice < SSTV_TX_MODES && sstv_tx_duration(choice, sstv_avt90(choice)) > SSTV_TX_ASK_S;
}

int sstv_tx_tot(void) { return tx_guard_tot_min() * 60; }

void sstv_tx_confirm(int choice)
{
    confirmed = sstv_tx_long(choice) ? choice + 1 : 0;
}

/* The picture and the mode, kept by the gui task before the start and
 * read by the voc task once keyed (gen_tx_start publishes the mode after) */
static struct {
    uint8_t sending;                    /* started, until sstv_tx_poll has seen it over */
    uint8_t choice, alternate;
    volatile uint8_t bad;               /* the voc task: the encoder refused it */
    const uint8_t *pic;                 /* lent, the pixels at SSTV_BMP_OFF */
    uint32_t src_w, src_h;              /* source geometry, immutable during the loan */
    uint32_t w, h;                      /* the mode's picture: the voc task's */
} t;

/* the encoder's line @y of the mode's picture (the voc task, inside
 * sbx_sstv_tx_read_freq): the original picture by the nearest
 * pixel, R, G, B from its RGB565 */
static void line(int y, uint8_t *rgb)
{
    const uint8_t *p = t.pic;
    uint32_t w = t.w, h = t.h;

    if (!p || !w || !h || !t.src_w || !t.src_h || t.src_w > SSTV_FULL_W ||
        t.src_h > SSTV_FULL_H || y < 0 || (uint32_t)y >= h) {
        for (uint32_t x = 0; x < w * 3; x++)
            rgb[x] = 0;
        return;
    }
    {
        const uint8_t *row = p + SSTV_BMP_OFF + (uint32_t)y * t.src_h / h * t.src_w * 2;

        for (uint32_t x = 0; x < w; x++) {
            uint32_t sx = x * t.src_w / w;
            uint16_t v = (uint16_t)(row[sx * 2] | row[sx * 2 + 1] << 8);    /* little-endian, as the BMP */
            int r = v >> 11 & 31, g = v >> 5 & 63, b = v & 31;

            rgb[x * 3] = (uint8_t)(r << 3 | r >> 2);
            rgb[x * 3 + 1] = (uint8_t)(g << 2 | g >> 4);
            rgb[x * 3 + 2] = (uint8_t)(b << 3 | b >> 2);
        }
    }
}

/* the voc task, once keyed: the encoder started on the lent picture; a
 * mode it does not take leaves nothing to send (it ends at once) */
static void start(void)
{
    int code = sstv_tx_modes[t.choice].code;

    t.w = sbx_sstv_width(code);
    t.h = sbx_sstv_height(code);
    t.bad = !t.w || !t.h || t.w > 1024;
    if (t.bad)
        return;
    if (!t.alternate)
        t.bad = !sbx_sstv_tx_start(code, SSTV_TX_RATE, line);
    else if (code == SSTV_AVT90_CODE)
        t.bad = !sbx_sstv_tx_start_avt90_triple(SSTV_TX_RATE, line);
    else if (code == SSTV_R12_CODE)
        t.bad = !sbx_sstv_tx_start_r12_porch(SSTV_TX_RATE, line);
    else
        t.bad = 1;
}

static int freq(int16_t mic, int16_t *out)
{
    uint32_t n = 0;

    (void)mic;
    if (!t.bad)
        n = sbx_sstv_tx_read_freq(out, LINK_TX_PER);
    for (uint32_t k = n; k < LINK_TX_PER; k++)
        out[k] = 0;                     /* the end: the carrier at the dial's offset 0 */
    return n == LINK_TX_PER;
}

/* any task, once gen_tx has let go (or the voc task's mode ended): the
 * picture given back to the receiver; the encoder is not pulled again */
static void stop(void)
{
    t.pic = 0;
    sstv_rx_unlend();
}

static struct gen_tx_mode sstv_mode = {
    .name    = "SSTV",
    .kind    = GEN_TX_SSTV,
    .src     = TXG_SRC_SSTV,
    .carrier = GEN_TX_FREQ,
    .modes   = 1u << RADIO_USB,
    .ask_s   = SSTV_TX_ASK_S,
    .start   = start,
    .stop    = stop,
    .freq    = freq,
};

int sstv_tx_send(int choice, uint32_t hz, int radio_mode, int alternate)
{
    const uint8_t *p;
    int why, approved = confirmed;

    confirmed = 0;
    if (!tx_guard_enabled())
        return TXG_TX_OFF;              /* the master switch first */
    sstv_tx_poll(0);                    /* the last one over (the page may have been closed) */
    if (!sstv_tx_mode_ok(radio_mode))
        return TXG_NO_MODE;
    if (choice < 0 || choice >= SSTV_TX_MODES || (alternate && !sstv_has_variant(choice)))
        return TXG_NO_MODE;
    if (t.sending || gen_tx_now() || radio_tx.on)
        return GEN_TX_BUSY;             /* arming now would stop another mode's transmission */
    why = gen_tx_check(&sstv_mode, hz, radio_mode);   /* the rest of the refusals before arming, which */
    if (why != TXG_OK)                  /* disarms every other mode (#109 A4) */
        return why;
    sstv_mode.ask_s = (uint16_t)sstv_tx_duration(choice, alternate);
    if (sstv_mode.ask_s + 1 > sstv_tx_tot())
        return SSTV_TX_TOT;
    if (sstv_tx_long(choice) && approved != choice + 1)
        return SSTV_TX_CONFIRM;
    why = gen_tx_arm(GEN_TX_SSTV);
    if (why != TXG_OK)
        return why;
    p = sstv_rx_lend(&t.src_w, &t.src_h);
    if (!p) {
        gen_tx_disarm(GEN_TX_SSTV);
        return SSTV_TX_NO_PICTURE;
    }
    t.pic = p;
    t.choice = (uint8_t)choice;
    t.alternate = !!alternate;
    t.bad = 0;
    why = tx_guard_sstv_once(sstv_tx_long(choice) ? sstv_mode.ask_s : 0);
    if (why == TXG_OK)
        why = gen_tx_start(&sstv_mode, hz, radio_mode);
    if (why != TXG_OK) {
        tx_guard_sstv_once(0);
        t.pic = 0;
        sstv_rx_unlend();
        gen_tx_disarm(GEN_TX_SSTV);
        return why;
    }
    t.sending = 1;
    return TXG_OK;
}

int sstv_tx_poll(int *result)
{
    if (!t.sending || gen_tx_now() == &sstv_mode)
        return 0;
    t.sending = 0;
    tx_guard_sstv_once(0);
    gen_tx_disarm(GEN_TX_SSTV);         /* one press, one picture */
    if (result)
        *result = t.bad ? GEN_TX_STOPPED : gen_tx_result();
    return 1;
}

void sstv_tx_stop(void)
{
    confirmed = 0;
    tx_guard_sstv_once(0);
    if (t.sending)
        gen_tx_disarm(GEN_TX_SSTV);     /* gen_tx ends it at its next poll */
}

int sstv_tx_on_air(void)
{
    return t.sending;
}

int sstv_tx_locked(void)
{
    return gen_tx_locked(GEN_TX_SSTV);
}

int sstv_tx_mode_ok(int mode)
{
    return mode == RADIO_USB;
}

int sstv_tx_sent_seconds(void)
{
    return sstv_frame_seconds(t.choice, t.alternate);
}

int sstv_tx_choice(void)
{
    return t.choice;
}
