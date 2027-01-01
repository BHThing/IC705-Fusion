/* YSF (System Fusion) on the ARM (ysf.c): receiver and transmitter, the
 * mode dv_ysf (modes.h). */
#ifndef YSF_H
#define YSF_H
#include <stdint.h>

struct ysf_stats {
    uint32_t syncs, lost, fichs, fich_bad, voice, voice_bad, calls;
    uint32_t last_fich;                 /* dt << 8 | fi << 4 | the sync's wrong dibits */
    uint32_t tx_starts, tx_frames, underruns;
    int tx_peak;
};
extern struct ysf_stats ysf_stats;
/* Optional observer for the two DCHs of DG-ID accepted Data FR CC frames.
 * Only assigned by APP.BIN. This does not consume, mute or key the radio. */
typedef void (*ysf_picture_cb)(unsigned fn,unsigned ft,unsigned sc,int ok,
                               const uint8_t dch[2][20]);
extern ysf_picture_cb ysf_picture_tap;

#endif
