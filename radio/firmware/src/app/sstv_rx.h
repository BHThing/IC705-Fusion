/* The 16 kHz kit RX feed is resampled to 12 kHz in the SSTV task.
 * One shackbox-modes VIS detector selects among all 28 profiles. The
 * squelch must be open. No hardware interoperability is implied.
 *
 * A 320 x 256 working BMP drives the screen. A separate bounded source
 * retains all rows up to 800 x 616 for saving and retransmission. 120/128
 * line formats use doubled lines and a 320 pixel display width. The
 * card task lists \SHACKBOX and \IC-705, with distinct RX (SSTV) and
 * phone (PICTURE) galleries. AUTO SAVE keeps frames with >=32 rows.
 *
 * TX borrows the selected source. For the entire loan plus a short
 * grace period, changes of picture, decoding and CLEAR are held off.
 * No receive or file operation can start a transmission. */
#ifndef SSTV_RX_H
#define SSTV_RX_H

#include <stdint.h>
#include "sstv_pic.h"

enum { SSTV_J_LOOK = 1, SSTV_J_SAVE = 2, SSTV_J_VIEW = 4, SSTV_J_PHOTO = 8 };     /* the card's jobs, any together */
enum { SSTV_S_WAIT, SSTV_S_RX, SSTV_S_DONE, SSTV_S_LOST, SSTV_S_FILE };

#define SSTV_LIST     256                /* the files listed: the newest */
#define SSTV_SAVE_MIN 32                /* AUTO SAVE: a picture with this many lines or more */

struct sstv_file {
    char name[13];
    uint32_t bytes;
};

struct sstv_status {
    int on;                             /* the task decoding */
    int no_mem;                         /* not the room in the heap for the task or the picture */
    int state;                          /* SSTV_S_* */
    int mode;                           /* sstv_profiles.inc mode code, 0 none yet */
    int rows;                           /* the mode's wire rows */
    int seconds;                        /* a whole picture of the mode takes; 0 unknown */
    int line;                           /* the last line in, 1..rows; 0 none */
    int lines;                          /* lines in this picture */
    int missed;                         /* ... of them not kept (the card had the picture) */
    int has;                            /* the picture holds something to save */
    int saved;                          /* ... and it is on the card, as name[] */
    char name[13];                      /* saved as, or the file shown */
    int level10;                        /* the audio, tenths of a dB under full scale */
    uint32_t pictures;                  /* begun since start */
    uint32_t seq;                       /* moves on when the pixels change */
    uint32_t lost;                      /* audio dropped: the task fell behind, samples */
    uint32_t stack_free;                /* the task's stack never used, bytes */
    /* the card's side */
    int open;                           /* \IC-705 open (card_open) */
    int looked;                         /* the folder read */
    int busy;                           /* SSTV_J_* waiting */
    int n;                              /* received BMPs */
    int njpg;                           /* phone and card JPEGs */
    int hold;                           /* operator in album or accepting an upload */
    unsigned list_seq;                  /* moves on when the list changes */
    int error;                          /* the last job's E_ code, 0 none */
    char note[64];                      /* what the last job came to */
};

void sstv_rx_sample(int16_t s);         /* the radio task: a sample of the feed */
/* the gui task */
void sstv_rx_on(int on);                /* the page open (the task made the first time) or closed */
int sstv_rx_hold(void);                 /* pause the decoder until CLEAR */
int sstv_rx_photo(int i, struct sstv_file *out);
void sstv_rx_clear(void);               /* the picture blanked, the decoder looking anew */
void sstv_rx_auto(int on);              /* AUTO SAVE */
int sstv_rx_auto_on(void);
/* any task: a card job; @name for SSTV_J_VIEW */
void sstv_rx_ask(int job, const char *name);
void sstv_rx_status(struct sstv_status *out);
int sstv_rx_list(int i, struct sstv_file *out);    /* the @i-th, newest first: 0, or -1 */
/* Local gallery. Only the eight decoded, visible files on one page are
 * addressable by the selection mask. The GUI cannot submit a path.
 * Files are read and (after confirmation) removed by the card task. */
enum { SSTV_ALBUM_RX = 1, SSTV_ALBUM_PHONE = 2,
       SSTV_TILES = 8, SSTV_TILE_W = 80, SSTV_TILE_H = 64 };
enum { SSTV_A_IDLE, SSTV_A_READ, SSTV_A_READY, SSTV_A_ZOOM, SSTV_A_CHECK,
       SSTV_A_DELETE, SSTV_A_DONE, SSTV_A_ERROR };
struct sstv_album_entry {
    struct sstv_file file;
    int icom;                           /* file in the older IC-705 directory */
};
struct sstv_album_page {
    unsigned id, list_seq, valid, removed;
    int source, first, count, ready, state, zoom, error;
    struct sstv_album_entry item[SSTV_TILES];
};
unsigned sstv_rx_album_open(int source, int first); /* first is page-aligned */
void sstv_rx_album_status(struct sstv_album_page *out);
int sstv_rx_album_zoom(unsigned id, int slot);
int sstv_rx_album_delete(unsigned id, unsigned selected);
const uint16_t *sstv_rx_album_thumb(int slot);  /* valid after 'ready' passes this slot */
const uint8_t *sstv_rx_album_pixels(void);     /* 320 x 256 RGB565 when zoom is ready */
/* the picture's buffer (SSTV_BMP_BYTES, the pixels at SSTV_BMP_OFF), or 0:
 * the gui task's, valid while the page it opened is open */
const uint8_t *sstv_rx_pixels(void);
/* The gui task borrows the original RGB565 BMP and its dimensions for
 * sending, falling back to the preview for third-party BMPs. Returns 0:
 * the page closed, nothing in it, one coming in, the card about to read
 * one into it, or lent already. Until sstv_rx_unlend (any task) it is not
 * written or freed. */
const uint8_t *sstv_rx_lend(uint32_t *w, uint32_t *h);
void sstv_rx_unlend(void);
void sstv_rx_poll(void);                /* the remote task */
const char *sstv_rx_mode_name(int mode);    /* "Martin M1", "Scottie S1", "PD120"; "" none */

#endif
