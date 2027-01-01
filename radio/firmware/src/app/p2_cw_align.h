/* IM 4-12 AUTO TUNE. A pure receive audio estimator. */
#ifndef APP_P2_CW_ALIGN_H
#define APP_P2_CW_ALIGN_H
#include <stdint.h>
#define CW_ZERO_N 1026
struct p2_tone {
    int correction;
    int count;
};
int p2_cw_peak(const int16_t *audio,int pitch,int reverse,int lo,int hi,int *delta);
int p2_cw_agree(struct p2_tone *tone,int delta,int fine,int *adjust);
#endif
