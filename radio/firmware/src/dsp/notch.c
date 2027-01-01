/* Narrow audio interference rejection after the analogue demodulator.
   MN is a two-pole IIR band stop. AN subtracts a prediction from delayed
   samples so that a persistent sinusoid is removed while uncorrelated
   audio is left alone. All processing is at 48 kHz. C89 for g21k. */
#include "notch.h"
#include "rx.h"
#include "filt.h"

#define NTAP 8
#define GAP  384
#define MASK 511
#define STRIDE 4
#define STEP 0.016f
#define LEAK 0.999973f

int notch_on;
static int last_mode = -1;
static int cursor, seen;
static float samples[MASK+1], weight[NTAP];
static float b, a1, a2, z1, z2;

static void reset_state(void)
{
  int k;
  for (k = 0; k < NTAP; ++k)
    weight[k] = 0.0f;
  /* Delay activation instead of clearing a whole ring in one frame. */
  cursor = seen = 0;
  z1 = z2 = 0.0f;
}

void notch_word(int v)
{
  int kind = (v >> 14) & 3;
  int width = (v >> 12) & 3;
  int pos = v & 4095;
  float hz, bw, w, alpha, half;

  notch_on = 0;
  last_mode = -1;
  if (kind == 1) {
    notch_on = 1;
    return;
  }
  if (kind != 2 || width >= 3 || pos < 10 || pos > 500)
    return;                        /* malformed inputs bypass */
  hz = (float)pos * 10.0f;
  bw = width == 0 ? 180.0f : width == 1 ? 80.0f : 35.0f;
  w = hz * (6.28318530718f / FS);
  alpha = sin_(w) * bw / (2.0f * hz);
  half = sin_(0.5f * w);
  b = 1.0f / (1.0f + alpha);
  a1 = -2.0f * (1.0f - 2.0f * half * half) * b;
  a2 = (1.0f - alpha) * b;
  notch_on = 2;
}

static float auto_line(float x)
{
  int k, p;
  float y = 0.0f, den = 0.000001f, u, e, update;
  samples[cursor] = x;
  p = cursor - GAP;
  cursor = (cursor+1) & MASK;
  if (seen < GAP+STRIDE*(NTAP-1)) {
    ++seen;
    return x;
  }
  /* Sparse taps span 0.58 ms. Adapt at 12 kHz, but never decimate the
     audio or the estimate. Rounding the delay down gives a stale tap. */
  for (k = 0; k < NTAP; ++k) {
    u = samples[(p-k*STRIDE) & MASK];
    y += u * weight[k];
    den += u * u;
  }
  e = x - y;
  if (!(cursor & 3)) {
    update = STEP * e / den;
    for (k = 0; k < NTAP; ++k) {
      u = LEAK * weight[k] + update * samples[(p-k*STRIDE) & MASK];
      weight[k] = u < -1.0f ? -1.0f : u > 1.0f ? 1.0f : u;
    }
  }
  return e;
}

float notch_frame(float x, int mode)
{
  float y, t;
  if (!notch_on)
    return x;
  if (mode != last_mode) {
    reset_state();
    last_mode = mode;
  }
  if (notch_on == 1) {
    if (mode == RX_USB || mode == RX_LSB || mode == RX_AM || mode == RX_FM || mode == RX_FMN)
      return auto_line(x);
    return x;
  }
  if (mode != RX_USB && mode != RX_LSB && mode != RX_AM &&
      mode != RX_CW && mode != RX_CWR && mode != RX_RTTY && mode != RX_RTTYR)
    return x;
  y = b * x + z1;
  t = a1 * (x - y);
  z1 = z2 + t;
  z2 = b * x - a2 * y;
  return y;
}
