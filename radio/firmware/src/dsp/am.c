/* The AM receive machine (rx.h).

   The 20 word is symmetric at rest (4.5, 3 or 1.5 kHz per side).
   After a Twin PBT adjustment, translate the centre of the intersection
   to baseband before low-passing. The magnitude gives the envelope.
   A DC blocker (a high-pass at about 30 Hz) takes the carrier out; the
   AGC, on the envelope, keeps the level whatever the carrier.

       z --> centre --> low-pass half width --> |y| --> DC blocker --> x AGC gain */

#include "rx.h"
#include "filt.h"

#define K_DC 0.996f             /* DC blocker pole: about 30 Hz */

static struct lp lp_i, lp_q;
static float e1, h;             /* the envelope's last value; the blocker */
static float pwr;
static struct nco centre;
static int shifted;

static void am_reset(const struct rx_setup *s)
{
  float half = 0.5f * (s->hi - s->lo);
  float offset = 0.5f * (s->hi + s->lo);

  /* Twin PBT may leave different lower and upper skirts. Translate
   * their centre before filtering. The envelope is phase invariant.
   * For all symmetric filters the original fast path is unchanged. */
  shifted = offset != 0.0f;
  if (shifted)
    nco_set(&centre, -offset);
  lp_design_shape(&lp_i, half > 0.0f ? half : 3000.0f, s->shape);
  lp_copy(&lp_q, &lp_i);
  agc_reset(s->agc_s);
  e1 = h = pwr = 0.0f;
}

static float am_frame(const struct rx_frame *f)
{
  float x, y, a, b, e;

  rx_iq(f, &x, &y);
  if (shifted) {
    a = lp_run(&lp_i, x * centre.c - y * centre.s);
    b = lp_run(&lp_q, x * centre.s + y * centre.c);
    nco_step(&centre);
  } else {
    a = lp_run(&lp_i, x);
    b = lp_run(&lp_q, y);
  }
  pwr = a * a + b * b;
  e = sqrt_(pwr);
  h = e - e1 + K_DC * h;
  e1 = e;
  return h * agc_gain(e);
}

static float am_power(void)
{
  return pwr;
}

const struct rx_machine rx_am = { "AM", am_reset, am_frame, am_power };
