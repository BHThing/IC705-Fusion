/* SSTV receive: see sstv_rx.h */
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "errors.h"
#include "fat.h"
#include "gps.h"
#include "heap_room.h"
#include "lib.h"
#include "log.h"
#include "shackbox_sstv.h"
#include "kit_radio.h"
#include "recfile.h"
#include "remote.h"
#include "sd.h"
#include "sstv_rx.h"
#include "sd_paths.h"
#include "kit_photo.h"
#include "st4001.h"
#include "sstv_jpeg.h"
#include "sstv_profiles.h"

#undef LOG_TAG
#define LOG_TAG "sstv"

#define RING_N  16384u                  /* 1 s of the 16 kHz feed */
#define KEEP_N  (RING_N / 2)            /* fallen behind: this much kept */
#define BLK     240                     /* 20 ms at 12 kHz to the decoder at a time */
#define LEVEL_N 1200                    /* the level over 0.1 s */
#define POLL_MS 20
/* words: 8 kB. The deepest call, from the disassembly: sstv_task 128 bytes,
 * sbx_sstv_rx_push 160 (d8-d15 saved), then Decoder::demod 80, sinf 40
 * and libm's rem_pio2_large 648 (768), or a callback's LOGI (on_end 32,
 * log_write 504, vformat 96): about 1.1 kB, 1.4 kB with the VFP's context.
 * The library's state is in the heap area lent to it (no big frame seen:
 * its largest is 648 bytes); each picture's end logs what was never used. */
#define STACK   2048
#define DATE    0x5B87                  /* 2025-12-07: without the GPS's date (as rec.c) */
#define LBA_N   2048                     /* VIEW: a file of this many clusters at most */
#define LOCK_BYTES 256                  /* a mutex from the heap, and more */

static int16_t ring[RING_N];
static volatile uint32_t ring_w;
static int16_t blk[BLK];
static struct sstv_rs rs;
static TaskHandle_t task;
static SemaphoreHandle_t lock;          /* pic[]'s pixels: the task's lines, the card's jobs */
static uint8_t *pic;                    /* the task's (made, given back); the card's under the lock */
static int clear_pending;               /* the task's: the picture to blank when the lock is free */
/* the picture lent to SSTV send (sstv_tx.c): not written (lines, CLEAR,
   VIEW) nor freed while lent, nor for LEND_GRACE_MS after it is given
   back (the voc task may be finishing a line from it then) */
static volatile uint8_t lent, grace;   /* lent; given back LEND_GRACE_MS ago at most */
static volatile TickType_t unlent_at;
#define LEND_GRACE_MS 100
static volatile int auto_save = 1;
/* The codec handles all 28 profiles. A single VIS detector means an
 * older, already scaled PD decoder cannot take the high resolution rows
 * ahead of it. One statically bounded buffer, no megabyte heap request. */
static const struct sstv_tx_mode *wire_profile;
static struct sstv_source full;
/* shackbox-modes' 28-profile receiver, in memory lent
 * to it from the heap with the picture: none of it held while the page is
 * closed */
#define LIB_MODES 0x0fffffffu          /* all 28 profiles, VIS selected */
#define MRX_BYTES ((size_t)sbx_sstv_rxw_size(LIB_MODES))
static void *mrx;

static struct {
    int on;
    uint32_t gen, clear;
} want;

/* shared: under a critical section */
static struct sstv_status st;
static const uint8_t *shown;            /* pic for the gui, while on */
static struct sstv_file list[SSTV_LIST], photos[SSTV_LIST];
static uint8_t file_jpeg[ST4001_MAX] __attribute__((aligned(4)));
static uint8_t preview[SSTV_BMP_BYTES] __attribute__((aligned(4)));
static int max_photo;
static int clearing;                    /* no new loan until CLEAR is applied */
static int asked;
static char asked_name[13];

/* A gallery pass reads one file per card poll. The displayed thumbnails
 * own their pixels and cannot alias the picture lent to the transmitter.
 * The card task alone sees directory/cluster numbers and file checksums. */
#define SSTV_J_ALBUM 16
struct album_identity {
    uint32_t dir, cluster, stamp, crc;
    int icom;
};
static struct sstv_album_page album;
static struct album_identity identity[SSTV_TILES];
static unsigned album_generation, album_selected, album_session;
static int album_next;
static uint16_t thumbs[SSTV_TILES][SSTV_TILE_W * SSTV_TILE_H] __attribute__((aligned(4)));

/* the remote task's own */
static int max_no;
static uint32_t lba[LBA_N];
static uint8_t sector[512] __attribute__((aligned(4)));
static struct sstv_rd rd;

void sstv_rx_sample(int16_t s)
{
    ring[ring_w % RING_N] = s;
    __asm__ volatile("" ::: "memory");  /* the sample in place before the count */
    ring_w++;
}

/* ------------------------------------------------------------ the decoder's side */

/* the picture lent now, or given back too lately to touch */
static int kept_lent(void)
{
    int k;

    taskENTER_CRITICAL();
    k = lent || (grace && xTaskGetTickCount() - unlent_at < pdMS_TO_TICKS(LEND_GRACE_MS));
    if (!k)
        grace = 0;
    taskEXIT_CRITICAL();
    return k;
}

/* With the picture mutex held. The preview and the source are committed
 * together. Double low scan counts for the intended display aspect. */
static void blank(void)
{
    sstv_bmp_blank(pic);
    full.w = full.h = 0;
    const struct sstv_tx_mode *m = wire_profile;
    if (m && st.state == SSTV_S_RX) {
        uint32_t h = m->height;
        if (h == 120 || h == 128)
            h *= 2;
        uint32_t w = m->width == 160 ? SSTV_W : m->width;
        if ((w != SSTV_W || h != SSTV_H) && sstv_source_begin(&full,w,h))
            memset(full.bmp + SSTV_BMP_OFF, 0, 2 * w * h);
    }
    clear_pending = 0;
}

/* the picture blanked, if the card does not have it now (nor SSTV send) */
static void try_clear(void)
{
    if (!clear_pending || kept_lent() || xSemaphoreTake(lock, 0) != pdTRUE)
        return;
    if (pic)
        blank();
    xSemaphoreGive(lock);
    taskENTER_CRITICAL();
    st.seq++;
    taskEXIT_CRITICAL();
}

static uint32_t stack_free(void)
{
    return (uint32_t)uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t);
}

/* the mode's name: "Martin M1", "PD120"; "" none */
const char *sstv_rx_mode_name(int mode)
{
    const struct sstv_tx_mode *m = sstv_profile(mode);
    return m ? m->name : "";
}

static void on_codec_start(int mode)
{
    const struct sstv_tx_mode *m = sstv_profile(mode);
    if (!m)
        return;
    taskENTER_CRITICAL();
    if (st.hold || kept_lent()) {
        taskEXIT_CRITICAL();
        return;
    }
    wire_profile = m;
    st.state = SSTV_S_RX;
    st.mode = mode;
    st.seconds = (int)((m->frame_ms + 999u) / 1000u);
    st.rows = m->height;
    st.line = st.lines = st.missed = 0;
    st.has = st.saved = 0;
    st.name[0] = 0;
    st.pictures++;
    taskEXIT_CRITICAL();
    clear_pending = 1;
    try_clear();
    LOGI("%s: a picture begins", sstv_rx_mode_name(mode));
}

/* Callback width is the profile's wire width, not necessarily 320.
 * Scale in place while the decoder still owns the line. Never read a
 * short 160 or 256 pixel callback as if it were the old Martin width. */
static void on_codec_line(int y, const uint8_t *rgb)
{
    const struct sstv_tx_mode *m = wire_profile;
    int kept = 0;
    if (!m || y < 0 || y >= m->height || st.hold || st.state != SSTV_S_RX)
        return;
    int h = m->height == 120 || m->height == 240 ? 240 : SSTV_H;
    int top = (SSTV_H - h) / 2, from = top + y * h / m->height, to = top + (y + 1) * h / m->height;
    if (!kept_lent() && xSemaphoreTake(lock, 0) == pdTRUE) {
        if (pic) {
            if (clear_pending)
                blank();
            if (full.w && full.h) {
                unsigned first = (unsigned)y * full.h / m->height;
                unsigned end = (unsigned)(y + 1) * full.h / m->height;
                for (unsigned dy = first; dy < end; dy++) {
                    uint16_t *native = sstv_source_row(&full,dy);
                    if (full.w == m->width)
                        sstv_line_565(rgb,native,m->width);
                    else
                        for (unsigned x = 0; x < full.w; x++) {
                            const uint8_t *v = rgb + 3u * (x * m->width / full.w);
                            native[x] = sstv_565(v[0],v[1],v[2]);
                        }
                }
            }
            for (int dy = from; dy < to; ++dy) {
                uint16_t *row = sstv_row(pic, dy);
                for (int x = 0; x < SSTV_W; ++x) {
                    const uint8_t *px = rgb + (x * m->width / SSTV_W) * 3;
                    row[x] = sstv_565(px[0], px[1], px[2]);
                }
            }
            kept = 1;
        }
        xSemaphoreGive(lock);
    }
    taskENTER_CRITICAL();
    st.line = y + 1;
    st.lines++;
    st.missed += !kept;
    st.has |= kept;
    st.saved = 0;
    st.seq++;
    taskEXIT_CRITICAL();
}

static void ask_save_if(int lines)
{
    if (auto_save && lines >= SSTV_SAVE_MIN)
        sstv_rx_ask(SSTV_J_SAVE, 0);
}

static void on_codec_end(int lost)
{
    int lines, missed;

    taskENTER_CRITICAL();
    if (st.hold || st.state != SSTV_S_RX) {
        taskEXIT_CRITICAL();
        return;
    }
    st.state = lost ? SSTV_S_LOST : SSTV_S_DONE;
    lines = st.lines;
    missed = st.missed;
    st.stack_free = stack_free();
    taskEXIT_CRITICAL();
    LOGI("%s: %s, %d lines (%d not kept); %lu bytes of stack never used", sstv_rx_mode_name(st.mode),
         lost ? "sync lost" : "done", lines, missed, (unsigned long)st.stack_free);
    ask_save_if(lines);
}

static void decoders_reset(void)
{
    if (mrx)
        sbx_sstv_rxw_reset(mrx);
    wire_profile = 0;
}

/* The fixed preview and the decoder memory are one heap loan. */
static void take_memory(void)
{
    if (!pic && heap_room(SSTV_BMP_BYTES + MRX_BYTES) && (pic = pvPortMalloc(SSTV_BMP_BYTES)) != 0) {
        mrx = pvPortMalloc(MRX_BYTES);
        if (!mrx || sbx_sstv_rxw_init(mrx, (uint32_t)MRX_BYTES, LIB_MODES)) {
            vPortFree(mrx);
            vPortFree(pic);
            mrx = 0;
            pic = 0;
        } else {
            sbx_sstv_rxw_set(mrx, on_codec_start, on_codec_line, on_codec_end);
            sstv_bmp_blank(pic);
            LOGI("%u bytes for the preview, %u for SSTV, %u left",
                 (unsigned)SSTV_BMP_BYTES, (unsigned)MRX_BYTES,
                 (unsigned)xPortGetFreeHeapSize());
        }
    }
    taskENTER_CRITICAL();
    shown = pic;
    st.no_mem = !pic;
    st.has = st.saved = 0;
    st.name[0] = 0;
    taskEXIT_CRITICAL();
    if (!pic)
        LOGW("no heap for the picture and receiver (%u bytes; %u free)",
             (unsigned)(SSTV_BMP_BYTES + MRX_BYTES), (unsigned)xPortGetFreeHeapSize());
}

/* the page closed: the buffer back once no save waits for it */
static void give_memory(void)
{
    int keep;

    if (!pic)
        return;
    taskENTER_CRITICAL();
    keep = want.on || (asked & SSTV_J_SAVE) || (st.busy & SSTV_J_SAVE) || kept_lent();
    if (!keep)
        shown = 0;
    taskEXIT_CRITICAL();
    if (keep)
        return;
    xSemaphoreTake(lock, portMAX_DELAY);    /* any card job on it done */
    vPortFree(pic);
    pic = 0;
    xSemaphoreGive(lock);
    sbx_sstv_rxw_done(mrx);
    vPortFree(mrx);
    mrx = 0;
    LOGI("the picture and receiver heap given back");
}

static void start_decoding(void)
{
    take_memory();
    kit_rx_audio(KIT_RX_MAIN, sstv_rx_sample);
    sstv_rs_reset(&rs);
    decoders_reset();
    taskENTER_CRITICAL();
    st.on = 1;
    st.state = SSTV_S_WAIT;
    st.mode = st.line = st.lines = st.missed = 0;
    taskEXIT_CRITICAL();
    clear_pending = 1;
    try_clear();
}

static void stop_decoding(void)
{
    int rx, lines;

    kit_rx_audio(KIT_RX_MAIN, 0);
    taskENTER_CRITICAL();
    rx = st.state == SSTV_S_RX;
    lines = st.lines;
    st.on = 0;
    if (rx)
        st.state = SSTV_S_LOST;
    st.stack_free = stack_free();
    taskEXIT_CRITICAL();
    decoders_reset();
    if (rx)
        ask_save_if(lines);             /* cut short by the page closing */
    LOGI("stopped, %lu bytes of stack never used", (unsigned long)st.stack_free);
}

/* off, the picture given back, and still not wanted: the task ends. Its
 * handle let go first (in the critical section that reads the request),
 * so that sstv_rx_on makes a new one from then on. The lock stays: the
 * card's jobs (the remote task) take it at any time. */
static int leave(void)
{
    int bye;

    taskENTER_CRITICAL();
    bye = !want.on;
    if (bye)
        task = 0;
    taskEXIT_CRITICAL();
    return bye;
}

static void push(const int16_t *x, int n)
{
    if (mrx)
        sbx_sstv_rxw_push(mrx, x, (uint32_t)n);
}

static void sstv_task(void *arg)
{
    uint32_t gen = 0, cleared = 0, r = 0;
    uint64_t sum = 0;
    int on = 0, ln = 0;

    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* the decoder is built hard-float */
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        if (want.gen != gen) {
            int w, c;

            taskENTER_CRITICAL();
            gen = want.gen;
            w = want.on;
            c = want.clear != cleared;
            cleared = want.clear;
            taskEXIT_CRITICAL();
            if (w && !on) {
                start_decoding();
                r = ring_w;             /* from now: nothing heard before */
                sum = 0;
                ln = 0;
            } else if (!w && on) {
                stop_decoding();
            }
            on = w;
            if (c && on) {
                decoders_reset();
                taskENTER_CRITICAL();
                st.hold = clearing = 0;
                st.state = SSTV_S_WAIT;
                st.mode = st.line = st.lines = st.missed = 0;
                st.has = st.saved = 0;
                st.name[0] = 0;
                taskEXIT_CRITICAL();
                clear_pending = 1;
            }
        }
        if (!on) {
            give_memory();              /* once no save waits for it */
            if (!pic && leave())
                break;
            continue;
        }
        if (st.hold || kept_lent()) {
            r = ring_w;                 /* no audio backfill over a chosen picture */
            ln = 0;
            sum = 0;
            continue;
        }
        try_clear();
        {
            uint32_t w = ring_w, lost = 0;
            int n = 0;
            int16_t y;

            if (w - r > RING_N - BLK * 2) {     /* fallen behind: the oldest gone */
                lost = w - r - KEEP_N;
                r = w - KEEP_N;
            }
            while (r != w) {
                if (!sstv_rs_put(&rs, ring[r++ % RING_N], &y))
                    continue;
                sum += (uint64_t)((int32_t)y * y);
                if (++ln == LEVEL_N) {
                    int db = sstv_db10((uint32_t)(sum / LEVEL_N));

                    taskENTER_CRITICAL();
                    st.level10 = db;
                    taskEXIT_CRITICAL();
                    sum = 0;
                    ln = 0;
                }
                blk[n++] = y;
                if (n == BLK) {
                    push(blk, n);
                    n = 0;
                }
            }
            if (n)
                push(blk, n);
            if (lost) {
                taskENTER_CRITICAL();
                st.lost += lost;
                taskEXIT_CRITICAL();
            }
        }
    }
    vTaskDelete(0);                     /* the stack back to the heap (the idle task frees it) */
}

/* ------------------------------------------------------------ the gui's side */

/* on: the task, made if it has ended (or is ending: leave()); off: it
 * stops, gives the picture back and ends */
void sstv_rx_on(int on)
{
    int make;

    if (on && !lock && (!heap_room(LOCK_BYTES) || !(lock = xSemaphoreCreateMutex()))) {    /* once: kept */
        LOGE("no room for the lock");
        taskENTER_CRITICAL();
        st.no_mem = 1;
        taskEXIT_CRITICAL();
        return;
    }
    taskENTER_CRITICAL();
    if (!on)
        st.hold = clearing = 0;
    want.on = on;
    want.gen++;
    make = on && !task;
    taskEXIT_CRITICAL();
    if (make && (!heap_room(HEAP_TASK(STACK) + SSTV_BMP_BYTES + MRX_BYTES) ||
                 xTaskCreate(sstv_task, "sstv", STACK, 0, tskIDLE_PRIORITY + 1, &task) != pdPASS)) {
        task = 0;                       /* as dig and aprs: time-sliced with ft8 */
        LOGE("no room for the decoder and its picture (%u bytes free)", (unsigned)xPortGetFreeHeapSize());
        taskENTER_CRITICAL();
        want.on = 0;
        st.no_mem = 1;
        taskEXIT_CRITICAL();
    }
}

int sstv_rx_hold(void)
{
    int ok = 0;
    taskENTER_CRITICAL();
    if (want.on && st.on && shown && !st.busy && st.state != SSTV_S_RX && !kept_lent() && !clearing) {
        st.hold = 1;
        st.has = st.saved = 0;
        st.name[0] = 0;
        st.note[0] = 0;
        st.error = 0;
        clear_pending = 0;
        ok = 1;
    }
    taskEXIT_CRITICAL();
    return ok;
}

void sstv_rx_clear(void)
{
    taskENTER_CRITICAL();
    clearing = 1;
    want.clear++;
    want.gen++;
    taskEXIT_CRITICAL();
}

void sstv_rx_auto(int on)
{
    auto_save = on;
}

int sstv_rx_auto_on(void)
{
    return auto_save;
}

const uint8_t *sstv_rx_lend(uint32_t *w, uint32_t *h)
{
    const uint8_t *p = 0;

    taskENTER_CRITICAL();
    if (want.on && shown && st.has && !clearing && st.state != SSTV_S_RX && !kept_lent() &&
        !((asked | st.busy) & (SSTV_J_VIEW | SSTV_J_PHOTO | SSTV_J_ALBUM))) {
        lent = 1;
        grace = 0;
        p = full.w ? full.bmp : shown;
        if (w)
            *w = full.w ? full.w : SSTV_W;
        if (h)
            *h = full.w ? full.h : SSTV_H;
    }
    taskEXIT_CRITICAL();
    return p;
}

void sstv_rx_unlend(void)
{
    taskENTER_CRITICAL();
    if (lent) {
        lent = 0;
        grace = 1;
        unlent_at = xTaskGetTickCount();
    }
    taskEXIT_CRITICAL();
}

const uint8_t *sstv_rx_pixels(void)
{
    const uint8_t *p;

    taskENTER_CRITICAL();
    p = want.on ? shown : 0;
    taskEXIT_CRITICAL();
    return p;
}

void sstv_rx_status(struct sstv_status *out)
{
    taskENTER_CRITICAL();
    *out = st;
    taskEXIT_CRITICAL();
}

int sstv_rx_list(int i, struct sstv_file *out)
{
    int r = -1;

    taskENTER_CRITICAL();
    if (i >= 0 && i < st.n) {
        *out = list[i];
        r = 0;
    }
    taskEXIT_CRITICAL();
    return r;
}

int sstv_rx_photo(int i, struct sstv_file *out)
{
    int r = -1;
    taskENTER_CRITICAL();
    if (i >= 0 && i < st.njpg) {
        *out = photos[i];
        r = 0;
    }
    taskEXIT_CRITICAL();
    return r;
}

void sstv_rx_ask(int job, const char *name)
{
    taskENTER_CRITICAL();
    /* No generic job (including a console job) can enter the gallery's
     * mutation path or replace a gallery read that is in progress. */
    if (!job || (job & ~(SSTV_J_VIEW | SSTV_J_PHOTO | SSTV_J_LOOK | SSTV_J_SAVE)) ||
        ((asked | st.busy) & SSTV_J_ALBUM)) {
        taskEXIT_CRITICAL();
        return;
    }
    album.id = 0;
    if (job & (SSTV_J_VIEW | SSTV_J_PHOTO)) {
        asked &= ~(SSTV_J_VIEW | SSTV_J_PHOTO);   /* one name, latest turn wins */
        if (st.hold) {
            st.has = st.saved = 0;
            st.name[0] = 0;
        }
    }
    asked |= job;
    if (name)
        format(asked_name, sizeof asked_name, "%s", name);
    st.busy |= job;
    taskEXIT_CRITICAL();
}

static int album_held(void)
{
    return want.on && st.on && st.hold && st.open && !clearing &&
           !kept_lent() && st.state != SSTV_S_RX && !st.has;
}

static int album_current(void)
{
    return album_held() && album.id && album.list_seq == st.list_seq &&
           album_session == want.gen && ic705_dir;
}

static void queue_album(int state, int index, unsigned mask)
{
    album_next = index;
    album_selected = mask;
    album.state = state;
    album.error = 0;
    album.zoom = -1;
    asked = st.busy = SSTV_J_ALBUM;
}

unsigned sstv_rx_album_open(int source, int first)
{
    unsigned id = 0;
    if ((source != SSTV_ALBUM_PHONE && source != SSTV_ALBUM_RX) ||
        first < 0 || first >= SSTV_LIST || first % SSTV_TILES)
        return 0;
    taskENTER_CRITICAL();
    int n = source == SSTV_ALBUM_PHONE ? st.njpg : st.n;
    if (album_held() && !st.busy && !asked && st.looked && ic705_dir &&
        (!first || first < n)) {
        memset(&album, 0, sizeof album);
        if (!++album_generation)
            ++album_generation;
        id = album.id = album_generation;
        album_session = want.gen;
        album.list_seq = st.list_seq;
        album.first = first;
        album.source = source;
        album.count = n - first > SSTV_TILES ? SSTV_TILES : n - first;
        for (int i = 0; i < album.count; ++i)
            album.item[i].file = (source == SSTV_ALBUM_PHONE ? photos : list)[first+i];
        queue_album(SSTV_A_READ, 0, 0);
    }
    taskEXIT_CRITICAL();
    return id;
}

void sstv_rx_album_status(struct sstv_album_page *out)
{
    taskENTER_CRITICAL();
    *out = album;
    taskEXIT_CRITICAL();
}

int sstv_rx_album_zoom(unsigned id, int slot)
{
    int ok = 0;
    taskENTER_CRITICAL();
    if (album_current() && album.id == id && album.state == SSTV_A_READY &&
        !st.busy && !asked && slot >= 0 && slot < album.count && (album.valid & (1u << slot))) {
        queue_album(SSTV_A_ZOOM, slot, 0);
        ok = 1;
    }
    taskEXIT_CRITICAL();
    return ok;
}

int sstv_rx_album_delete(unsigned id, unsigned selected)
{
    int ok = 0;
    taskENTER_CRITICAL();
    if (album_current() && album.id == id && album.state == SSTV_A_READY &&
        !st.busy && !asked && selected && !(selected & ~album.valid)) {
        queue_album(SSTV_A_CHECK, 0, selected);
        ok = 1;
    }
    taskEXIT_CRITICAL();
    return ok;
}

const uint16_t *sstv_rx_album_thumb(int slot)
{
    return slot >= 0 && slot < SSTV_TILES ? thumbs[slot] : 0;
}

const uint8_t *sstv_rx_album_pixels(void)
{
    return preview + SSTV_BMP_OFF;
}

/* ------------------------------------------------------------ the card's side */

static void note(int error, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void note(int error, const char *fmt, ...)
{
    char t[sizeof st.note];
    va_list ap;

    va_start(ap, fmt);
    vformat(t, sizeof t, fmt, ap);
    va_end(ap);
    if (error)
        LOGW("%s (%s)", t, error_name(error));
    else
        LOGI("%s", t);
    taskENTER_CRITICAL();
    memcpy(st.note, t, sizeof t);
    st.error = error;
    taskEXIT_CRITICAL();
}

/* the GPS's date and time if it has them */
static void stamp(uint16_t *date, uint16_t *time)
{
    if (gps.time_ok && gps.year >= 2020 && gps.year < 2100) {
        *date = rec_fat_date(gps.year, gps.month, gps.day);
        *time = rec_fat_time(gps.hh, gps.mm, gps.ss);
    } else {
        *date = DATE;
        *time = 0;
    }
}

struct names {
    int n;
    struct sstv_file f[SSTV_LIST];
};

/* SSTV's files, the newest (highest number) SSTV_LIST kept */
static void each(const char *name, uint32_t size, int is_dir, void *ctx)
{
    struct names *x = ctx;
    int no = sstv_number(name), at;

    if (is_dir || no < 0)
        return;
    if (no > max_no)
        max_no = no;
    for (at = 0; at < x->n && sstv_number(x->f[at].name) > no; at++)
        ;
    if (at >= SSTV_LIST || (at < x->n && sstv_number(x->f[at].name) == no))
        return;
    if (x->n < SSTV_LIST)
        x->n++;
    memmove(&x->f[at + 1], &x->f[at], (size_t)(x->n - 1 - at) * sizeof x->f[0]);
    format(x->f[at].name, sizeof x->f[at].name, "%s", name);
    x->f[at].bytes = size;
}

static int photo_number(const char *name)
{
    if (strlen(name) != 12 || strncmp(name, "PH", 2) || strcmp(name + 8, ".JPG"))
        return 0;
    int n = 0;
    for (int i = 2; i < 8; ++i) {
        if (name[i] < '0' || name[i] > '9')
            return 0;
        n = n * 10 + name[i] - '0';
    }
    return n;
}

/* Phone uploads first by decreasing sequence, other .JPG files by name.
 * The two supported card directories share one namespace (sdp_find). */
static void each_photo(const char *name, uint32_t size, int is_dir, void *ctx)
{
    struct names *x = ctx;
    int n = (int)strlen(name);
    if (is_dir || n < 5 || n > 12 || (strcmp(name + n - 4, ".JPG") && strcmp(name + n - 4, ".jpg")))
        return;
    int num = photo_number(name), at = 0;
    if (num > max_photo)
        max_photo = num;
    while (at < x->n) {
        int cmp = strcmp(name, x->f[at].name);
        int prior = photo_number(x->f[at].name);
        if (!cmp)
            return;
        if (num > prior || (num == prior && cmp > 0))
            break;
        ++at;
    }
    if (at >= SSTV_LIST)
        return;
    if (x->n < SSTV_LIST)
        ++x->n;
    memmove(x->f + at + 1, x->f + at, (unsigned)(x->n - 1 - at) * sizeof x->f[0]);
    format(x->f[at].name, sizeof x->f[at].name, "%s", name);
    x->f[at].bytes = size;
}

static void look(void)
{
    static struct names x;

    x.n = 0;
    max_no = 0;
    sdp_each(SDP_SSTV, each, &x);       /* \SHACKBOX\SSTV, \IC-705\SSTV: none yet is made at the first save */
    taskENTER_CRITICAL();
    memcpy(list, x.f, sizeof list);
    st.n = x.n;
    taskEXIT_CRITICAL();
    x.n = max_photo = 0;
    sdp_each(SDP_PICTURE, each_photo, &x);
    taskENTER_CRITICAL();
    memcpy(photos, x.f, sizeof photos);
    st.njpg = x.n;
    st.list_seq++;
    st.looked = 1;
    taskEXIT_CRITICAL();
}

static void save(void)
{
    uint16_t date, time;
    uint32_t pictures, dir;
    char name[13];
    int r, has, saved;

    taskENTER_CRITICAL();
    has = st.has;
    saved = st.saved;
    memcpy(name, st.name, sizeof name);
    taskEXIT_CRITICAL();
    if (!has) {
        note(0, "Nothing to save");
        return;
    }
    if (saved) {
        note(0, "Saved already, as %s", name);
        return;
    }
    stamp(&date, &time);
    look();                             /* the highest number in either folder, as it is now */
    if ((r = sdp_write_dir(SDP_SSTV, date, time, &dir))) {
        char where[24];

        sdp_path(SDP_SSTV, SDP_AT_WRITE, where, sizeof where);
        note(r, "%s not made", where);
        return;
    }
    if (max_no >= SSTV_MAX_NO) {
        note(E_DIRFULL, "No names left: delete SSTV9999.BMP");
        return;
    }
    sstv_name(name, max_no + 1);
    /* A failed directory walk must never turn append into replacement. */
    uint32_t cluster, bytes;
    if (fat_find_in(dir, name, 0, &cluster, &bytes) != E_NOFILE) {
        note(E_UNUSABLE, "%s not written", name);
        return;
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    if (!pic) {
        xSemaphoreGive(lock);
        note(0, "Nothing to save");
        return;
    }
    taskENTER_CRITICAL();
    pictures = st.pictures;
    taskEXIT_CRITICAL();
    const uint8_t *src = full.w ? full.bmp : pic;
    uint32_t n = full.w ? sstv_source_size(&full) : SSTV_BMP_BYTES;
    r = fat_done(fat_write(dir, name, src, n, date, time));
    if (!r && (fat_find_in(dir, name, 0, &cluster, &bytes) || bytes != n))
        r = E_UNUSABLE;
    xSemaphoreGive(lock);
    if (r) {
        note(r, r == E_DIRFULL ? "The SSTV folder is full" : "%s not written", name);
        return;
    }
    taskENTER_CRITICAL();
    if (st.pictures == pictures) {      /* the same picture still (a new one is not saved) */
        st.saved = 1;
        memcpy(st.name, name, sizeof name);
    }
    taskEXIT_CRITICAL();
    note(0, "Saved %s", name);
}

/* Keep 240-line pictures centred on the same display rows in the grid,
 * in the large preview and in the operating page. */
static void album_frame(const uint8_t *head, uint32_t bytes)
{
    if (bytes < 26)
        return;
    const uint8_t *h = head + 22;
    uint32_t height = h[0] | (uint32_t)h[1]<<8 | (uint32_t)h[2]<<16 | (uint32_t)h[3]<<24;
    if (height == 240u || height == 0u-240u)
        sstv_rd_init_to(&rd, SSTV_W, 240, SSTV_BMP_OFF + 8*SSTV_W*2);
}

static void view(const char *name)
{
    uint32_t dir, cluster, size, spc, pictures;
    int k, r = 0, got = SSTV_RD_MORE;

    taskENTER_CRITICAL();
    k = st.state == SSTV_S_RX;
    pictures = st.pictures;
    taskEXIT_CRITICAL();
    if (k) {
        note(0, "A picture is coming in: VIEW after it");
        return;
    }
    if (kept_lent()) {
        note(0, "Sending the picture: VIEW after it");
        return;
    }
    if (sstv_number(name) < 0 || sdp_find(SDP_SSTV, name, &dir, &cluster, &size)) {
        note(E_NOFILE, "%s not found", name);
        return;
    }
    k = fat_map(cluster, size, lba, LBA_N, &spc);
    if (k < 0) {
        note(k, "%s not read", name);
        return;
    }
    if ((uint64_t)k * spc * 512 < size) {
        note(E_TOOBIG, "%s is too big to show", name);
        return;
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    if (!pic || clearing || !want.on || st.pictures != pictures || st.state == SSTV_S_RX ||
        kept_lent() || (asked & (SSTV_J_VIEW | SSTV_J_PHOTO))) {
        xSemaphoreGive(lock);
        return;                         /* page closed, file superseded, or receiver resumed */
    }
    sstv_bmp_blank(pic);
    sstv_rd_init(&rd);
    full.w = full.h = 0;
    for (uint32_t o = 0; o < size && got == SSTV_RD_MORE; o += 512) {
        uint32_t s = o / 512;

        if ((r = sd_read(lba[s / spc] + s % spc, 1, sector)))
            break;
        uint32_t bytes = size - o < 512 ? size - o : 512;
        if (!o) {
            sstv_source_header(&full, sector, size);
            album_frame(sector, size);
        }
        if (full.w)
            memcpy(full.bmp + o, sector, bytes);
        got = sstv_rd_feed(&rd, sector, bytes, pic);
    }
    xSemaphoreGive(lock);
    taskENTER_CRITICAL();
    if (st.pictures == pictures && !clearing && !(asked & (SSTV_J_VIEW | SSTV_J_PHOTO))) {
        st.state = SSTV_S_FILE;
        st.mode = st.line = st.lines = st.missed = 0;
        st.has = st.saved = !r && got == SSTV_RD_DONE;
        format(st.name, sizeof st.name, "%s", st.has ? name : "");
    }
    st.seq++;
    taskEXIT_CRITICAL();
    if (r)
        note(r, "%s: the card failed", name);
    else if (got == SSTV_RD_BAD)
        note(0, "%s: not a BMP this can show", name);
    else if (got == SSTV_RD_MORE)
        note(0, "%s: cut short", name);
    else
        note(0, "%s, %d x %d", name, rd.w, rd.h);
}

/* Read the file outside the mutex. Decoding also writes the native
 * source: keep it under the same lock as the receiver, including if
 * the operator leaves the album while the JPEG is being decoded. */
static void view_photo(const char *name)
{
    uint32_t dir, cluster, size;
    int r;
    if (!st.hold || clearing || kept_lent())
        return;
    if ((r = sdp_find(SDP_PICTURE, name, &dir, &cluster, &size)) ||
        size > ST4001_MAX || (r = fat_load(cluster, size, file_jpeg, sizeof file_jpeg))) {
        note(r ? r : E_UNUSABLE, "%s: JPEG", name);
        return;
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    if (!pic || !want.on || !st.hold || clearing || kept_lent() || (asked & (SSTV_J_VIEW | SSTV_J_PHOTO))) {
        xSemaphoreGive(lock);
        return;
    }
    if (!sstv_jpeg(file_jpeg, size, preview, &full)) {
        xSemaphoreGive(lock);
        note(E_UNUSABLE, "%s: JPEG", name);
        return;
    }
    if (want.on && st.hold && !clearing && !kept_lent()) {
        memcpy(pic, preview, sizeof preview);
        taskENTER_CRITICAL();
        if (st.hold && !clearing && !(asked & (SSTV_J_VIEW | SSTV_J_PHOTO))) {
            st.state = SSTV_S_FILE;
            st.has = st.saved = 1;
            st.mode = st.line = st.lines = st.missed = 0;
            format(st.name, sizeof st.name, "%s", name);
            st.seq++;
        }
        taskEXIT_CRITICAL();
    }
    xSemaphoreGive(lock);
    note(0, "JPEG  %lu KB", (unsigned long)((size + 1023) / 1024));
}

/* A directory full of entries is distinct from a media failure. Only
 * E_DIRFULL before the write allows switching to the other album. Never
 * retry an ambiguous write. Verify the bytes in the selected directory. */
static int append_photo(uint32_t dir, const char *name, const uint8_t *data,
                        uint32_t size, uint16_t date, uint16_t time)
{
    uint32_t cluster, saved;
    int r;

    if (fat_find_in(dir, name, 0, &cluster, &saved) != E_NOFILE)
        return E_UNUSABLE;
    r = fat_done(fat_write(dir, name, data, size, date, time));
    if (r)
        return r;
    if (fat_find_in(dir, name, 0, &cluster, &saved) || saved != size ||
        fat_load(cluster, saved, file_jpeg, sizeof file_jpeg) || memcmp(data, file_jpeg, saved))
        return E_UNUSABLE;
    return 0;
}

/* Card task only. Prefer Icom's folder and fall back only when it has
 * no directory slots. Both locations are visible in the phone album. */
static void receive_photo(const uint8_t *data, uint32_t size)
{
    uint32_t dir;
    uint16_t date, time;
    char name[13];
    int r;

    if (!ic705_dir || !st.hold || clearing || kept_lent()) {
        kit_photo_finish(PHOTO_CARD, 0);
        return;
    }
    if (!sstv_jpeg(data, size, preview, 0)) {
        kit_photo_finish(PHOTO_JPEG, 0);
        return;
    }
    stamp(&date, &time);
    look();
    if (max_photo == 999999)
        goto fail;
    format(name, sizeof name, "PH%06d.JPG", max_photo + 1);
    r = fat_mkdir_n(ic705_dir, PIC_DIR, SSTV_LIST + 2, date, time, &dir);
    if (!r)
        r = append_photo(dir, name, data, size, date, time);
    if (r == E_DIRFULL && !sdp_new_dir(SDP_PICTURE, &dir))
        r = append_photo(dir, name, data, size, date, time);
    if (r)
        goto fail;
    look();
    kit_photo_finish(PHOTO_SAVED, name);
    return;
fail:
    kit_photo_finish(PHOTO_CARD, 0);
}

/* Resolve one exact 8.3 file, using the same precedence as sdp_find().
 * Fall back only if the primary file really is absent. In particular a
 * card error must not redirect a deletion to a namesake in the other tree. */
static int album_find(int i, struct album_identity *entry)
{
    const struct sstv_file *f = &album.item[i].file;
    int jpg = album.source == SSTV_ALBUM_PHONE;
    int kind = jpg ? SDP_PICTURE : SDP_SSTV;
    int n = (int)strlen(f->name);
    if (n < 5 || n > 12 || !f->bytes ||
        (jpg ? (strcmp(f->name+n-4, ".JPG") && strcmp(f->name+n-4, ".jpg")) :
               sstv_number(f->name) < 0))
        return E_UNUSABLE;
    if (f->bytes > (jpg ? ST4001_MAX : 16u * 1024u * 1024u))
        return E_TOOBIG;
    for (int old = 0; old < 2; ++old) {
        uint32_t size;
        int r = old ? sdp_old_dir(kind, &entry->dir) : sdp_new_dir(kind, &entry->dir);
        if (!r)
            r = fat_find_stamp(entry->dir, f->name, 0, &entry->cluster, &size, &entry->stamp);
        if (r == E_NOFILE)
            continue;
        if (r)
            return r;
        if (entry->dir < 2 || entry->cluster < 2 || f->bytes != size)
            return E_VERIFY;
        entry->icom = old;
        return 0;
    }
    return E_NOFILE;
}

/* The JPEG staging area also accommodates a run of BMP sectors. Only
 * card_poll touches it. Consume the entire file, including any padding
 * after its image. A checksum is a stale-file check, not authentication. */
static int album_read(int i, int render, int first)
{
    struct album_identity f = {0};
    int r = album_find(i, &f);
    uint32_t size = album.item[i].file.bytes;
    if (r)
        return r;
    if (!first && (f.dir != identity[i].dir || f.cluster != identity[i].cluster ||
                   f.icom != identity[i].icom || f.stamp != identity[i].stamp))
        return E_VERIFY;
    if (album.source == SSTV_ALBUM_PHONE) {
        r = fat_load(f.cluster, size, file_jpeg, sizeof file_jpeg);
        if (r)
            return r;
        f.crc = crc32(file_jpeg, size);
        if (render && !sstv_jpeg(file_jpeg, size, preview, 0))
            return E_UNUSABLE;
    } else {
        uint32_t spc;
        int k = fat_map(f.cluster, size, lba, LBA_N, &spc);
        if (k < 0)
            return k;
        if (!spc || (uint64_t)k * spc * 512u < size)
            return E_CHAIN;
        int got = SSTV_RD_MORE;
        if (render) {
            sstv_bmp_blank(preview);
            sstv_rd_init(&rd);
        }
        for (uint32_t off = 0; off < size; ) {
            uint32_t s = off / 512u, count = spc - s % spc;
            uint32_t left = (size - off + 511u) / 512u;
            if (count > left)
                count = left;
            if (count > sizeof file_jpeg / 512u)
                count = sizeof file_jpeg / 512u;
            r = sd_read(lba[s/spc] + s % spc, count, file_jpeg);
            if (r)
                return r;
            uint32_t len = size - off < count*512u ? size - off : count*512u;
            f.crc = crc32_more(f.crc, file_jpeg, len);
            if (render && got == SSTV_RD_MORE) {
                if (!off)
                    album_frame(file_jpeg, len);
                got = sstv_rd_feed(&rd, file_jpeg, len, preview);
                if (got == SSTV_RD_BAD)
                    return E_UNUSABLE;
            }
            off += len;
        }
        if (render && got != SSTV_RD_DONE)
            return E_UNUSABLE;
    }
    if (first)
        identity[i] = f;
    else if (f.crc != identity[i].crc)
        return E_VERIFY;
    return 0;
}

/* The 4 x 4 box filter keeps thin SSTV lines visible in the grid. */
static void album_shrink(int i)
{
    _Static_assert(SSTV_TILE_W*4 == SSTV_W && SSTV_TILE_H*4 == SSTV_H, "album scale");
    const uint8_t *src = preview + SSTV_BMP_OFF;
    for (int y = 0; y < SSTV_TILE_H; ++y)
        for (int x = 0; x < SSTV_TILE_W; ++x) {
            unsigned red = 8, green = 8, blue = 8;
            for (int j = 0; j < 4; ++j) {
                const uint8_t *p = src + ((4*y+j)*SSTV_W + x*4)*2;
                for (int a = 0; a < 4; ++a) {
                    unsigned c = p[2*a] | ((unsigned)p[2*a+1] << 8);
                    red += c >> 11;
                    green += (c >> 5) & 63;
                    blue += c & 31;
                }
            }
            thumbs[i][y*SSTV_TILE_W+x] = (uint16_t)(((red >> 4) << 11) |
                                            ((green >> 4) << 5) | (blue >> 4));
        }
}

/* Check the entire selection before the first unlink. Check each file
 * again immediately before its own unlink. A media failure stops the
 * sequence, reports exactly the completed subset and never auto-retries. */
static void album_poll(void)
{
    int state = album.state, i = album_next;
    int r = album_current() ? 0 : E_BUSY;
    if (!r && state == SSTV_A_READ) {
        if (i < album.count) {
            int err = album_read(i, 1, 1);
            if (!err)
                album_shrink(i);
            taskENTER_CRITICAL();
            if (!err) {
                album.item[i].icom = identity[i].icom;
                album.valid |= 1u << i;
            }
            album.ready = ++i;
            taskEXIT_CRITICAL();
        }
        if (i >= album.count)
            state = SSTV_A_READY;
    } else if (!r && state == SSTV_A_ZOOM) {
        r = album_read(i, 1, 0);
        state = SSTV_A_READY;
    } else if (!r && (state == SSTV_A_CHECK || state == SSTV_A_DELETE)) {
        while (i < album.count && !(album_selected & (1u << i)))
            ++i;
        if (i < album.count) {
            r = album_read(i, 0, 0);
            if (!r && state == SSTV_A_DELETE) {
                uint32_t c, n;
                const char *name = album.item[i].file.name;
                if (!album_current())
                    r = E_BUSY;
                else {
                    int err = fat_delete(identity[i].dir, name);
                    r = fat_done(err);
                    if (!r && fat_find_in(identity[i].dir, name, 0, &c, &n) != E_NOFILE)
                        r = E_VERIFY;
                    if (!r) {
                        taskENTER_CRITICAL();
                        album.removed |= 1u << i;
                        taskEXIT_CRITICAL();
                        if (err == E_NOTFREED)
                            r = err;
                    }
                }
            }
            ++i;
        }
        if (i >= album.count) {
            state = state == SSTV_A_CHECK ? SSTV_A_DELETE : SSTV_A_DONE;
            i = 0;
        }
    } else if (!r)
        r = E_UNUSABLE;
    if (r || state == SSTV_A_DONE) {
        if (ic705_dir && want.on)
            look();
        note(r, "Album: %s", r ? "check card / selection" : "selection deleted");
    }
    taskENTER_CRITICAL();
    if (!r && album.state == SSTV_A_ZOOM)
        album.zoom = i;
    album_next = i;
    album.state = r ? SSTV_A_ERROR : state;
    album.error = r;
    if (!r && state != SSTV_A_READY && state != SSTV_A_DONE)
        asked = SSTV_J_ALBUM;
    /* Publish the result and release the card reservation together.
     * The UI can request the next page immediately on seeing DONE. */
    st.busy = asked;
    taskEXIT_CRITICAL();
}

void sstv_rx_poll(void)
{
    int job;
    char name[13];
    uint32_t bytes;
    const uint8_t *upload = kit_photo_take(&bytes);
    if (upload)
        receive_photo(upload, bytes);

    taskENTER_CRITICAL();
    job = asked;
    asked = 0;
    memcpy(name, asked_name, sizeof name);
    st.open = ic705_dir != 0;
    taskEXIT_CRITICAL();
    if (!job)
        return;
    if (job == SSTV_J_ALBUM) {
        album_poll();
        return;
    } else if (!ic705_dir) {
        note(E_NOCARD, "No card");
    } else {
        if (job & SSTV_J_SAVE)
            save();
        if (job & SSTV_J_VIEW)
            view(name);
        if (job & SSTV_J_PHOTO)
            view_photo(name);
        if (job & (SSTV_J_LOOK | SSTV_J_SAVE))
            look();
    }
    taskENTER_CRITICAL();
    st.busy = asked;                    /* anything asked meanwhile */
    taskEXIT_CRITICAL();
}
