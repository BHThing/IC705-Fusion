/* SSTV.BIN uses the same protected, USB-only FREQ path for live images
 * and album files. Each request is one frame. Extended durations also
 * require a separate confirmation and sufficient configured TOT. */
#ifndef SSTV_TX_H
#define SSTV_TX_H

#include <stdint.h>

#define SSTV_TX_ASK_S  118              /* the short-frame limit (radio tail below 120 s) */
#define SSTV_TX_RATE   24000            /* the FREQ path's rate */

#include "sstv_profiles.h"

static inline int sstv_tx_duration(int choice, int alternate)
{
    return sstv_frame_seconds(choice, alternate) + 2;  /* ramp and dispatch margin */
}

static inline int sstv_tx_min_tot(int choice, int alternate)
{
    return (sstv_tx_duration(choice, alternate) + 1 + 59) / 60;  /* radio tail and round up */
}
/* Long frames need an additional press for this choice only. */
int sstv_tx_long(int choice);
int sstv_tx_tot(void);
void sstv_tx_confirm(int choice);

/* the gui task. One picture in sstv_tx_modes[@choice] at @hz, @radio_mode:
 * TXG_OK (asked for; sstv_tx_poll says how it went), or why not, nothing
 * asked, nothing lent:
 *   TXG_TX_OFF       Transmit OFF (first)
 *   TXG_NO_MODE      not USB
 *   SSTV_TX_NO_PICTURE  no picture to lend: none on the page, one coming
 *                    in, or the card reading one
 *   GEN_TX_BUSY      it, or another transmission, on or asked
 *   TXG_LOCKED, TXG_NO_OPERATOR  gen_tx_arm's
 *   ... and gen_tx_start's (gen_tx.h) */
enum { SSTV_TX_NO_PICTURE = 100, SSTV_TX_CONFIRM, SSTV_TX_TOT };
/* Optional one-picture profile: AVT 90 VIS x3 or Robot 12 with a black porch. */
int sstv_tx_send(int choice, uint32_t hz, int radio_mode, int alternate);
/* the gui task, often: the end seen, the picture given back; 1 once with
 * the transmission's gen_tx_result in *@result when one ended */
int sstv_tx_poll(int *result);
void sstv_tx_stop(void);                /* any task: gen_tx ends it at its next poll */
int sstv_tx_on_air(void);               /* sent and not yet seen over by sstv_tx_poll */
int sstv_tx_locked(void);
/* 1 if sstv_tx_send keys in radio mode @mode: USB only (receive works in
 * LSB and FM too), so the page says "USB only" before picking (#109 A8) */
int sstv_tx_mode_ok(int mode);
int sstv_tx_choice(void);               /* the mode the last send used (or the first) */
int sstv_tx_sent_seconds(void);         /* includes the selected AVT preamble */

#endif
