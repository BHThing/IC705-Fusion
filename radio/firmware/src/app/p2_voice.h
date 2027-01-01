/* SPEECH key, receive speaker only. Caller: the GUI, poll: DSP task. */
#ifndef P2_VOICE_H
#define P2_VOICE_H
#include <stdint.h>
int p2_voice_say(uint32_t hz,int mode,int chinese,int fine);
int p2_voice_busy(void);
void p2_voice_stop(void);
void p2_voice_poll(void);
#endif
