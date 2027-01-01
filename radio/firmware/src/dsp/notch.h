/* 5D 04: receive-only line rejection. See rxopt.h, drivers/rx_dsp.c. */
#ifndef FUSION_NOTCH_H
#define FUSION_NOTCH_H

extern int notch_on;
void notch_word(int v);
float notch_frame(float sample, int mode);

#endif
