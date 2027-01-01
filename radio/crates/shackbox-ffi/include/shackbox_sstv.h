/* SSTV. Stable mode codes are listed in firmware/src/app/sstv_profiles.inc.
 * 1..18 retain the upstream numbering. 19/20 Robot 12/24 colour, 21..23
 * Robot BW 8/12/24, 24 PD290, 25..27 Pasokon P3/P5/P7, 28 AVT 90.
 * Ask sbx_sstv_width() / sbx_sstv_height() before copying a line.
 * Width is 160..800 pixels, height 120..616. With no mask set only Martin
 * M1 and M2 are enabled.
 *
 * Receive: 12 kHz audio in (sbx_audio_add(12000, ...) feeds it), a
 * callback per line out. Transmit: PCM or the 24 kHz frequency stream
 * used by the IC-705, with the picture pulled a line at a time.
 * Pixels are R, G, B bytes, width x 3 bytes a line.
 * Integers and pointers only. One task; callbacks must not call back in.
 *
 * See firmware/docs/FUSION-P1.md for profile sources, variants and
 * the scope of audio interoperability tests. The receiver needs about 50 ms
 * of audio after the last line to finish it.
 */
#ifndef SHACKBOX_SSTV_H
#define SHACKBOX_SSTV_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* start(mode): a picture begins. line(y, rgb): line y (0..height-1) is in,
 * width x 3 bytes, valid during the call only; lines come in order (Robot 36
 * and PD hand over two at a time). end(lost): 0 = all lines, 1 = sync lost. */
void sbx_sstv_rx_set(void (*start)(int mode),
                      void (*line)(int y, const uint8_t *rgb),
                      void (*end)(int lost));
void sbx_sstv_rx_reset(void);
int  sbx_sstv_rx_busy(void);
void sbx_sstv_rx_push(const int16_t *x, uint32_t n);
/* Modes that may start a received picture: bit (code - 1) for each. At start
 * 0x3 (M1, M2). Returns the mask now in force; 0x0fffffff is every mode. */
uint32_t sbx_sstv_rx_modes(uint32_t mask);

/* picture(y, rgb) must fill rgb[0 .. width x 3) with line y. Returns 1 if
 * started. */
int      sbx_sstv_tx_start(int mode, uint32_t rate, void (*picture)(int y, uint8_t *rgb));
/* AVT 90 only: three VIS 68 frames instead of one, adds exactly 1820 ms. */
int      sbx_sstv_tx_start_avt90_triple(uint32_t rate, void (*picture)(int y, uint8_t *rgb));
/* Robot 12 colour: 7/3/60/30 ms instead of 7/60/3/30 ms. */
int      sbx_sstv_tx_start_r12_porch(uint32_t rate, void (*picture)(int y, uint8_t *rgb));
/* Up to n samples; 0 when finished. */
uint32_t sbx_sstv_tx_read(int16_t *out, uint32_t n);
/* As sbx_sstv_tx_read, but frequency samples for Open705's transmit path
 * (start at rate 24000): Q15 of 4000 Hz, the tone the audio would have
 * (1100..2300 Hz). SSTV is constant-envelope FM, so this needs no SSB
 * audio path. Use this or sbx_sstv_tx_read for a picture, not both.
 * Samples only: whether they go out is the firmware's transmit check. */
uint32_t sbx_sstv_tx_read_freq(int16_t *out, uint32_t n);

/* Receive in memory the caller gives (from its heap while the SSTV page is
 * open, say) instead of this library's static state: a program that
 * receives only through these links none of the sbx_sstv_rx_* state (about
 * 31 kB of RAM). Same receiver, same callbacks, one per area.
 *   size: bytes needed for a receiver taking `modes` (bits as in
 *     sbx_sstv_rx_modes): about 14 kB when they are all among M1, M2, S1,
 *     S2, Robot 36 and 72, about 31 kB with Scottie DX or a PD mode.
 *   init: make one in mem (len bytes, any alignment), taking `modes`, no
 *     callbacks; 0, -1 mem is NULL, -2 len under size(modes).
 *   modes: as sbx_sstv_rx_modes; leaves out modes the area's size does not
 *     take (a 14 kB area never takes Scottie DX or PD).
 *   done: mark the area unused before freeing it.
 * With a mem not made by init (or after done) every call does nothing and
 * returns 0. */
uint32_t sbx_sstv_rxw_size(uint32_t modes);
int      sbx_sstv_rxw_init(void *mem, uint32_t len, uint32_t modes);
uint32_t sbx_sstv_rxw_modes(void *mem, uint32_t mask);
void     sbx_sstv_rxw_set(void *mem, void (*start)(int mode),
                          void (*line)(int y, const uint8_t *rgb),
                          void (*end)(int lost));
void     sbx_sstv_rxw_reset(void *mem);
int      sbx_sstv_rxw_busy(void *mem);
void     sbx_sstv_rxw_push(void *mem, const int16_t *x, uint32_t n);
void     sbx_sstv_rxw_done(void *mem);

/* Seconds a whole picture takes; 0 for an unknown mode. */
uint32_t sbx_sstv_seconds(int mode);
/* Pixels a line and lines a picture; 0 for an unknown mode. */
uint32_t sbx_sstv_width(int mode);
uint32_t sbx_sstv_height(int mode);

#ifdef __cplusplus
}
#endif

#endif
