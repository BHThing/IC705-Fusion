#ifndef SSTV_PROFILES_H
#define SSTV_PROFILES_H
#include <stdint.h>

struct sstv_tx_mode {
    uint16_t code, seconds, width, height, vis;
    uint32_t frame_ms;                  /* preamble + VIS + header + scans */
    const char *name;
};

#define SSTV_TX_MODES 28
static const struct sstv_tx_mode sstv_tx_modes[SSTV_TX_MODES] = {
#include "sstv_profiles.inc"
};

static inline const struct sstv_tx_mode *sstv_profile(int code)
{
    for (unsigned i = 0; i < SSTV_TX_MODES; ++i)
        if (sstv_tx_modes[i].code == code)
            return sstv_tx_modes + i;
    return 0;
}

#define SSTV_R12_CODE 19
#define SSTV_AVT90_CODE 28
#define SSTV_AVT_EXTRA_MS 1820u        /* two 910 ms VIS frames, one picture */

static inline int sstv_avt90(int i)
{
    return i >= 0 && i < SSTV_TX_MODES && sstv_tx_modes[i].code == SSTV_AVT90_CODE;
}

static inline int sstv_r12(int i)
{
    return i >= 0 && i < SSTV_TX_MODES && sstv_tx_modes[i].code == SSTV_R12_CODE;
}

static inline int sstv_has_variant(int i)
{
    return sstv_avt90(i) || sstv_r12(i);
}

static inline int sstv_frame_seconds(int i, int alternate)
{
    uint32_t extra = alternate && sstv_avt90(i) ? SSTV_AVT_EXTRA_MS : 0;
    return (int)((sstv_tx_modes[i].frame_ms + extra + 999u) / 1000u);
}
#endif
