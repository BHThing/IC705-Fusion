/* One opt-in inbox for SSTV.BIN. The network task can fill the image
 * buffer, never write the card, arm a transmitter or change the radio. */
#ifndef KIT_PHOTO_H
#define KIT_PHOTO_H
#include <stdint.h>

enum photo_stage {
    PHOTO_IDLE, PHOTO_START, PHOTO_WAIT, PHOTO_CONNECT, PHOTO_ASK,
    PHOTO_RX, PHOTO_COMPLETE, PHOTO_STORE, PHOTO_CANCEL, PHOTO_SAVED,
    PHOTO_OFF, PHOTO_LINK, PHOTO_TIMEOUT, PHOTO_FORMAT, PHOTO_LARGE,
    PHOTO_JPEG, PHOTO_CARD
};

struct photo_status {
    enum photo_stage state;
    uint32_t ip, peer, bytes, total;
    char name[13];                     /* valid only when saved */
};

void kit_photo_get(struct photo_status *out);
int kit_photo_start(void);             /* GUI only. One connection, one picture */
void kit_photo_allow(void);            /* GUI only, at PHOTO_ASK */
void kit_photo_cancel(void);           /* GUI only. Cannot retract a card write */
const uint8_t *kit_photo_take(uint32_t *size);  /* card task: claims PHOTO_COMPLETE */
void kit_photo_finish(enum photo_stage result, const char *name); /* card task */

/* The kit's Wi-Fi task (simulator: card poll), sockets owned by it alone. */
int kit_photo_poll(uint32_t now_ms, uint32_t ip);
void kit_photo_lost(int stopped);
int photo_socket_open(void);
int photo_socket_accept(uint32_t *peer);
int photo_socket_read(uint8_t *p, int n);
int photo_socket_write(const uint8_t *p, int n);
void photo_socket_close(int stopped);
int photo_socket_on(void);
#ifdef SIM
void sim_photo_poll(void);
#endif
#endif
