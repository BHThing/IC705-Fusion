/* PICTURE: see pic.h */
#define LOG_TAG "pic"
#include "FreeRTOS.h"
#include "task.h"
#include "heap_room.h"
#include "errors.h"
#include "fat.h"
#include "gps.h"
#include "lib.h"
#include "log.h"
#include "pic.h"
#include "recfile.h"
#include "remote.h"
#include "sd.h"
#include "watchdog.h"
#include "../modes/dstar.h"
#include "../modes/ysf.h"
#include "p2_air_core.h"
/* The simulator links LVGL's real decoder. Its JDEC must have the same
 * size here as in tjpgd.c. Only test_pic uses the stub in tests/host. */
#if defined(SIM_PRE_H)
#include "../third_party/lvgl/src/libs/tjpgd/tjpgd.h"
#else
#include "src/libs/tjpgd/tjpgd.h"
#endif
#include "sd_paths.h"

#define DATE       0x5B87               /* 2025-12-07: without the GPS's date (as rec.c) */
#define RING_N     2048u                /* 2.7 s of frames (15 bytes each, 50 a second) */
#define PRE_FRAMES 64                   /* 1.3 s (3 superframes) kept before a call's data is heard */
#define FRAME_REC  (2 + 13)
#define HEAD_MAX   64                   /* the call's 'B' and 'H' records */
#define TURN       256                  /* records taken a turn at most */
#define BLOCK      65536u               /* a part written: whole clusters on any card */
#define MAX_FILE   (4u << 20)           /* a capture ends there (some 80 minutes) */
#define JPG_MAX    (1u << 20)           /* a JPEG shown, at most (stock's are 200 KB) */
#define JPG_SIDE   2048                 /* ... and its sides */
#define POOL       8192                 /* same as SSTV. Includes JD_FASTDECODE tables */
#define LBA_N      512                  /* clusters of a JPEG mapped */

#if PIC_REC_MAX < FRAME_REC
#error "a frame's record is the longest"
#endif

/* The buffers, from the FreeRTOS heap once at the start (pic_init): the
 * program's image has no room left for them */
struct names {
    int n, count[3];
    struct pic_file f[PIC_LIST];
};
static struct bufs {
    uint8_t ring[RING_N];
    uint8_t pre[PRE_FRAMES][FRAME_REC];         /* the remote task's */
    struct pic_file list[PIC_LIST];             /* shared */
    struct names x;                             /* the remote task's */
    char text[PIC_TEXT + 4] __attribute__((aligned(4)));    /* shared */
} *b;
static struct pic_ring ring = { 0, RING_N, 0, 0, 0 };
static volatile int capture_mode = PIC_CAP_FAST;

/* shared with the page: under a critical section */
static struct pic_status st;
static int asked, reread;
static char asked_name[13];
static uint16_t *pixels;                /* the remote task's: given out while PIC_V_IMAGE */

/* the remote task's own */
static uint8_t rec[PIC_REC_MAX];
static struct pic_data data;
static struct pic_side side;
static uint8_t head[HEAD_MAX];
static int head_n, head_h;              /* bytes; where the 'H' record is, 0 none */
static uint32_t pre_n;                  /* frames put in pre[] */
static int in_call, tried;              /* tried: this call's capture begun or refused */
static uint8_t *block;                  /* from the heap while capturing */
static uint32_t fill, total;
static struct fat_stream stream;
static uint32_t pic_dir;
static int max_no;
static uint32_t lost_seen;
static volatile int in_card;

/* ------------------------------------------------------------ any task */

void pic_tap(int what, const uint8_t *p, int n)
{
    uint8_t t[4];

    if (capture_mode == PIC_CAP_OFF || !b)
        return;
    if (what == DSTAR_TAP_BEGIN) {
        uint32_t ms = (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;

        for (int i = 0; i < 4; i++)
            t[i] = (uint8_t)(ms >> (8 * i));
        p = t;
        n = 4;
    }
    pic_ring_put(&ring, what, p, n);
}

static void pic_ysf_frame(unsigned fn,unsigned ft,unsigned sc,int ok,const uint8_t dch[2][20]);

void pic_init(void)
{
    pic_data_reset(&data);
    if (!(b = pvPortMalloc(sizeof *b))) {
        capture_mode = PIC_CAP_OFF;
        format(st.note, sizeof st.note, "No memory for PICTURE: off");
        LOGW("%s", st.note);
        return;
    }
    memset(b, 0, sizeof *b);
    ring.buf = b->ring;
    st.capture = capture_mode;
    dstar_tap = pic_tap;
    ysf_picture_tap = pic_ysf_frame;
}

void pic_set_capture(int mode)
{
    if (mode < PIC_CAP_OFF || mode > PIC_CAP_ANY || !b)
        return;
    capture_mode = mode;
    taskENTER_CRITICAL();
    st.capture = mode;
    taskEXIT_CRITICAL();
}

void pic_ask(int job, const char *name)
{
    taskENTER_CRITICAL();
    if (job == PIC_LOOK) reread = 1;
    else asked = job;
    if (name)
        format(asked_name, sizeof asked_name, "%s", name);
    if (job == PIC_VIEW || job == PIC_UNVIEW) {
        st.view = job == PIC_VIEW ? PIC_V_BUSY : PIC_V_NONE;    /* the old pixels no longer shown */
        format(st.view_name, sizeof st.view_name, "%s", job == PIC_VIEW ? asked_name : "");
    }
    taskEXIT_CRITICAL();
}

void pic_status(struct pic_status *out)
{
    taskENTER_CRITICAL();
    *out = st;
    taskEXIT_CRITICAL();
}

int pic_list(int i, struct pic_file *out)
{
    int r = -1;

    taskENTER_CRITICAL();
    if (b && i >= 0 && i < st.n) {
        *out = b->list[i];
        r = 0;
    }
    taskEXIT_CRITICAL();
    return r;
}

const uint16_t *pic_view_pixels(void)
{
    return pixels;
}

const char *pic_view_text(void)
{
    return b ? b->text : "";
}

/* ------------------------------------------------------------ the remote task */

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

/* the GPS's date and time if it has them; @when "" if not */
static void stamp(uint16_t *date, uint16_t *time, char *when, int size)
{
    int ok = gps.time_ok && gps.year >= 2020 && gps.year < 2100;

    *date = ok ? rec_fat_date(gps.year, gps.month, gps.day) : DATE;
    *time = ok ? rec_fat_time(gps.hh, gps.mm, gps.ss) : 0;
    if (when)
        format(when, size, ok ? "%04d-%02d-%02d %02d:%02d:%02d UTC" : "", gps.year, gps.month, gps.day,
               gps.hh, gps.mm, gps.ss);
}

static void publish(void)
{
    taskENTER_CRITICAL();
    st.open = ic705_dir != 0;
    st.in_call = in_call;
    st.frames = data.frames;
    st.fast_bytes = data.fast_bytes;
    st.simple_bytes = data.simple_bytes;
    st.bad_blocks = data.bad_blocks;
    st.lost = side.lost;
    st.file_bytes = total;
    if (side.my[0])
        format(st.from, sizeof st.from, "%s%s%s", side.my, side.sfx[0] ? " /" : "", side.sfx);
    else
        st.from[0] = 0;
    taskEXIT_CRITICAL();
}

/* ---- the list */

static unsigned ys_max;
static int jpg_number(const char *s)
{
    if(strlen(s)!=12 || strcmp(s+8,".JPG"))return 0;
    int x=0;
    for(int i=2;i<8;i++) {
        if(s[i]<'0'||s[i]>'9')return 0;
        x=x*10+s[i]-'0';
    }
    return x;
}
static int key_of(const struct pic_file *f)
{
    return f->jpg ? jpg_number(f->name) : 1000000+pic_raw_number(f->name);
}

/* Bound each group independently. A large archive of DV captures must
 * never hide new YSF pictures or the phone album. SHACKBOX is scanned
 * first, so ignore subsequent occurrences of the same FAT name. */
static void each(const char *name, uint32_t size, int is_dir, void *ctx)
{
    struct names *x = ctx;
    struct pic_file f;
    int no = pic_raw_number(name), at;

    if (is_dir)
        return;
    if (no > max_no)
        max_no = no;
    f.jpg = pic_is_jpg(name);
    if(f.jpg && !strncmp(name,"YS",2)) {
        unsigned k=(unsigned)jpg_number(name);
        if(k>ys_max)ys_max=k;
    }
    if (no < 0 && !f.jpg)
        return;
    format(f.name, sizeof f.name, "%s", name);
    f.bytes = size;
    const int group = !f.jpg ? 0 : !strncmp(name,"YS",2) ? 1 : 2;
    const int limit = group == 0 ? PIC_RAW_LIST : group == 1 ? PIC_CAMERA_LIST : PIC_PHONE_LIST;
    const int start = group == 0 ? 0 : group == 1 ? PIC_RAW_LIST : PIC_RAW_LIST + PIC_CAMERA_LIST;
    int *cnt = &x->count[group];
    int key = key_of(&f);
    int end = start + *cnt;
    for (at = start; at < end; ++at) {
        if (!strcmp(x->f[at].name, f.name)) return;
        if (key_of(&x->f[at]) < key) break;
    }
    if (at >= start + limit) return;
    if (*cnt < limit) ++*cnt;
    size_t tail = (size_t)(start + *cnt - 1 - at);
    if (tail) memmove(&x->f[at+1], &x->f[at], tail * sizeof f);
    x->f[at] = f;
}

static void look(void)
{
    struct names *x = &b->x;

    x->n = 0;
    memset(x->count, 0, sizeof x->count);
    max_no = 0;
    ys_max=0;
    sdp_each(SDP_PICTURE, each, x);     /* \SHACKBOX\PICTURE, \IC-705\PICTURE: none yet is made at the first capture */
    x->n = x->count[0];
    memmove(x->f + x->n, x->f + PIC_RAW_LIST, (size_t)x->count[1] * sizeof x->f[0]);
    x->n += x->count[1];
    memmove(x->f + x->n, x->f + PIC_RAW_LIST + PIC_CAMERA_LIST, (size_t)x->count[2] * sizeof x->f[0]);
    x->n += x->count[2];
    taskENTER_CRITICAL();
    memcpy(b->list, x->f, (size_t)x->n * sizeof b->list[0]);
    st.n = x->n;
    st.list_seq++;
    st.looked = 1;
    taskEXIT_CRITICAL();
}

/* ---- capturing */

static void set_capturing(int on, const char *name)
{
    taskENTER_CRITICAL();
    st.capturing = on;
    if (name)
        format(st.name, sizeof st.name, "%s", name);
    taskEXIT_CRITICAL();
}

static void drop_block(void)
{
    if (block)
        vPortFree(block);
    block = 0;
}

/* the capture given up after a failure: its clusters and its name back */
static void abandon(const char *why, int r)
{
    fat_stream_cancel(&stream);
    drop_block();
    set_capturing(0, 0);
    if (pic_dir)
        fat_done(fat_delete(pic_dir, st.name));    /* ours: the empty file start_capture() made */
    note(r, "%s: %s", st.name, why);
    look();
}

/* @n bytes into the file: 0, or -1 and the capture abandoned */
static int append(const uint8_t *p, uint32_t n)
{
    int r;

    while (n) {
        uint32_t k = BLOCK - fill;

        if (k > n)
            k = n;
        memcpy(block + fill, p, k);
        fill += k;
        total += k;
        p += k;
        n -= k;
        if (fill == BLOCK) {
            if ((r = fat_stream_add(&stream, block, BLOCK))) {
                abandon(r == E_FULL ? "the card is full, not kept" : "not written, not kept", r);
                return -1;
            }
            fill = 0;
        }
    }
    return 0;
}

static void finish(const char *why)
{
    uint16_t date, time;
    char name[13], side_name[13];
    int r, n;

    if (!st.capturing)
        return;
    memcpy(name, st.name, sizeof name);
    if (fill && (r = fat_stream_add(&stream, block, fill))) {
        abandon(r == E_FULL ? "the card is full, not kept" : "not written, not kept", r);
        return;
    }
    fill = 0;
    stamp(&date, &time, 0, 0);
    if ((r = fat_done(fat_stream_end(&stream, pic_dir, name, date, time)))) {
        abandon("not named, not kept", r);      /* E_NOTFREED is named: kept */
        return;
    }
    format(side.file, sizeof side.file, "%s", name);
    side.frames = data.frames;
    side.fast_blocks = data.fast_blocks;
    side.fast_bytes = data.fast_bytes;
    side.simple_bytes = data.simple_bytes;
    side.bad_blocks = data.bad_blocks;
    n = pic_side_text((char *)block, (int)BLOCK, &side);       /* the block is free now */
    pic_side_name(side_name, pic_raw_number(name));
    if ((r = fat_done(fat_write(pic_dir, side_name, block, (uint32_t)n, date, time))))
        note(r, "%s: its sidecar not written", name);
    drop_block();
    set_capturing(0, 0);
    if (!r)
        note(0, "%s kept: %lu bytes of data%s%s", name, (unsigned long)(data.fast_bytes + data.simple_bytes),
             why ? ", " : "", why ? why : "");
    look();
}

static void start_capture(void)
{
    uint16_t date, time;
    char name[13];
    int r;

    tried = 1;                          /* once a call */
    if (!ic705_dir) {
        note(E_NOCARD, "Data heard, not kept: no card");
        return;
    }
    stamp(&date, &time, side.when, sizeof side.when);
    if ((r = sdp_write_dir(SDP_PICTURE, date, time, &pic_dir))) {
        char where[24];

        pic_dir = 0;
        sdp_path(SDP_PICTURE, SDP_AT_WRITE, where, sizeof where);
        note(r, "%s not made", where);
        return;
    }
    look();                             /* the highest number in either folder, as it is now */
    if (!pic_dir || max_no >= PIC_MAX_NO) {
        note(E_DIRFULL, "Data heard, not kept: no names left (RAW99999)");
        return;
    }
    if (!heap_room(BLOCK) || !(block = pvPortMalloc(BLOCK))) {
        note(E_BUSY, "Data heard, not kept: no memory for it");
        return;
    }
    pic_raw_name(name, max_no + 1);
    if ((r = fat_done(fat_write(pic_dir, name, block, 0, date, time)))) {      /* the name kept, empty */
        drop_block();
        note(r, r == E_DIRFULL ? "The PICTURE folder is full" : "%s not made", name);
        return;
    }
    stream.first = stream.last = stream.size = 0;
    fill = total = 0;
    set_capturing(1, name);
    note(0, "Keeping %s", name);
    if (append((const uint8_t *)PIC_RAW_MAGIC, PIC_MAGIC_LEN) || append(head, (uint32_t)head_n))
        return;
    for (uint32_t k = pre_n > PRE_FRAMES ? pre_n - PRE_FRAMES : 0; k < pre_n; k++)
        if (append(b->pre[k % PRE_FRAMES], FRAME_REC))
            return;
    look();
}

static void call_start(const uint8_t *r, int len)
{
    in_call = 1;
    tried = 0;
    pic_data_reset(&data);
    memset(&side, 0, sizeof side);
    if (r[1] == 4)
        side.uptime_ms = (uint32_t)r[2] | (uint32_t)r[3] << 8 | (uint32_t)r[4] << 16 | (uint32_t)r[5] << 24;
    memcpy(head, r, (size_t)len);       /* len <= PIC_REC_MAX < HEAD_MAX */
    head_n = len;
    head_h = 0;
    pre_n = 0;
}

/* the call's header, kept once (again if it changes) */
static void header(const uint8_t *r, int len)
{
    if (head_h && !memcmp(head + head_h, r, (size_t)len))
        return;                         /* resent, the same */
    if (r[2])
        pic_side_header(&side, r + 3);
    if (!head_h)
        head_h = head_n;
    if (head_h + len <= HEAD_MAX) {
        memcpy(head + head_h, r, (size_t)len);
        head_n = head_h + len;
    }
    if (st.capturing)
        append(r, (uint32_t)len);
}

static void take(const uint8_t *r, int len)
{
    int n = r[1], k;

    switch (r[0]) {
    case DSTAR_TAP_BEGIN:
        finish("a new call");
        call_start(r, len);
        break;
    case DSTAR_TAP_HEADER:
        if (in_call && n == 1 + PIC_HEADER_BYTES)
            header(r, len);
        break;
    case DSTAR_TAP_FRAME:
        if (!in_call || n != 13 || r[2] > 20)
            break;
        if (st.capturing) {
            if (append(r, (uint32_t)len))
                break;
        } else {
            memcpy(b->pre[pre_n % PRE_FRAMES], r, FRAME_REC);
            pre_n++;
        }
        k = pic_data_frame(&data, r[2], r + 3);
        if (!st.capturing && !tried && (k == PIC_D_FAST || (k == PIC_D_SIMPLE && capture_mode == PIC_CAP_ANY)))
            start_capture();
        else if (st.capturing && total >= MAX_FILE)
            finish("4 MB, the longest");
        break;
    case DSTAR_TAP_END:
        if (st.capturing && !append(r, (uint32_t)len))
            finish(0);
        in_call = 0;
        break;
    default:
        break;
    }
}

/* the records waiting, at most @max */
static void drain(int max)
{
    int len;

    while (max-- > 0 && (len = pic_ring_take(&ring, rec, sizeof rec)) > 0)
        take(rec, len);
    if (ring.lost != lost_seen) {       /* the card too slow: said where in the file */
        uint32_t d = ring.lost - lost_seen;
        uint8_t l[6] = { PIC_R_LOST, 4, (uint8_t)d, (uint8_t)(d >> 8), (uint8_t)(d >> 16), (uint8_t)(d >> 24) };

        lost_seen += d;
        side.lost += d;
        if (st.capturing)
            append(l, sizeof l);
    }
}

/* ---- the viewer */

static JDEC jd;
struct jin {
    uint32_t size, pos, spc, n_cl, sec_no;
    uint32_t *lba;
    uint8_t *sec;
    const uint8_t *memory;
    uint32_t checked;
};
struct jout {
    int w, h, ow, oh;
    uint32_t mcus;
};
static struct jout jo;

static size_t jpg_in(JDEC *d, uint8_t *buf, size_t n)
{
    struct jin *j = d->device;
    size_t done = 0;

    if (j->memory) {
        if (n > j->size - j->pos) n = j->size - j->pos;
        if (buf) memcpy(buf, j->memory + j->pos, n);
        j->pos += (uint32_t)n;
        return n;
    }
    while (done < n && j->pos < j->size) {
        uint32_t s = j->pos / 512, off = j->pos % 512, k = 512 - off, c = s / j->spc;

        if (k > n - done)
            k = (uint32_t)(n - done);
        if (k > j->size - j->pos)
            k = j->size - j->pos;
        if (buf) {
            if (s != j->sec_no) {
                if (c >= j->n_cl || sd_read(j->lba[c] + s % j->spc, 1, j->sec))
                    break;
                j->sec_no = s;
            }
            memcpy(buf + done, j->sec + off, k);
        }
        j->pos += k;
        done += k;
    }
    return done;
}

/* a decoded block (RGB888) into the pixels shown, every source pixel to
 * its nearest */
static int jpg_out(JDEC *d, void *bitmap, JRECT *rect)
{
    const uint8_t *px = bitmap;

    struct jin *j = d->device;
    if (rect->top > rect->bottom || rect->left > rect->right ||
        rect->right >= d->width || rect->bottom >= d->height) return 0;
    if (j->memory) {
        j->checked += (uint32_t)(1+rect->right-rect->left)*(uint32_t)(1+rect->bottom-rect->top);
        if (!(++jo.mcus & 255)) watchdog_feed();
        return 1;
    }
    if (!(++jo.mcus & 255))
        watchdog_feed();                /* a big picture takes a while */
    for (int y = rect->top; y <= rect->bottom; y++) {
        int dy = y * jo.oh / jo.h;

        for (int x = rect->left; x <= rect->right; x++, px += 3) {
            int dx = x * jo.ow / jo.w;

            if (dx < jo.ow && dy < jo.oh)
                pixels[dy * jo.ow + dx] = pic_565(px[2], px[1], px[0]);   /* LVGL BGR */
        }
    }
    return 1;
}

static void free_view(void)
{
    if (pixels)
        vPortFree(pixels);
    pixels = 0;
}

static void view_done(int state, int ow, int oh, int w, int h)
{
    taskENTER_CRITICAL();
    if (!asked) {                       /* not asked for another meanwhile */
        st.view = state;
        st.view_w = ow;
        st.view_h = oh;
        st.pic_w = w;
        st.pic_h = h;
    }
    st.view_seq++;
    taskEXIT_CRITICAL();
}

static void view_failed(const char *name, const char *why, int r)
{
    format(b->text, sizeof b->text, "%s: %s", name, why);
    note(r, "%s", b->text);
    view_done(PIC_V_FAILED, 0, 0, 0, 0);
}

/* a RAW capture's sidecar as text */
static void view_side(uint32_t dir, const char *name, uint32_t bin_bytes)
{
    char side_name[13];
    uint32_t cluster, size;
    int r;

    pic_side_name(side_name, pic_raw_number(name));
    if (fat_find_in(dir, side_name, 0, &cluster, &size) || !size) {      /* beside it, where it is */
        format(b->text, sizeof b->text, "%s, %lu bytes: no %s beside it", name, (unsigned long)bin_bytes, side_name);
    } else {
        if (size > PIC_TEXT)
            size = PIC_TEXT;
        if ((r = fat_load(cluster, size, (uint8_t *)b->text, PIC_TEXT)) < 0) {
            view_failed(side_name, "not read", r);
            return;
        }
        b->text[size] = 0;
        for (uint32_t i = 0, o = 0; i <= size; i++) {       /* printable, lines by \n */
            char c = b->text[i];

            if (c == '\r')
                continue;
            b->text[o++] = c && c != '\n' && (c < 0x20 || c > 0x7E) ? '?' : c;
        }
    }
    view_done(PIC_V_TEXT, 0, 0, 0, 0);
}

static void view_jpg(const char *name, uint32_t cluster, uint32_t size)
{
    static struct jin j;
    uint8_t *work;
    uint32_t need;
    int n, ow, oh, rc;

    if (size > JPG_MAX || size < 4) {
        view_failed(name, size < 4 ? "empty" : "over 1 MB", 0);
        return;
    }
    if (!heap_room(POOL + LBA_N * 4 + 512) || !(work = pvPortMalloc(POOL + LBA_N * 4 + 512))) {
        view_failed(name, "no memory to decode it", E_BUSY);
        return;
    }
    memset(&j, 0, sizeof j);
    j.size = size;
    j.lba = (uint32_t *)(void *)(work + POOL);
    j.sec = work + POOL + LBA_N * 4;
    j.sec_no = 0xFFFFFFFFu;
    n = fat_map(cluster, size, j.lba, LBA_N, &j.spc);
    need = j.spc ? (size + 512 * j.spc - 1) / (512 * j.spc) : 0;
    if (n < 0 || !j.spc || (uint32_t)n < need) {
        vPortFree(work);
        view_failed(name, "not read", n < 0 ? n : E_CHAIN);
        return;
    }
    j.n_cl = (uint32_t)n;
    rc = jd_prepare(&jd, jpg_in, work, POOL, &j);
    if (rc != JDR_OK) {
        vPortFree(work);
        view_failed(name, rc == JDR_FMT3 ? "not a baseline JPEG (progressive?)" : "not a JPEG it can read", 0);
        return;
    }
    if(jd.ncomp==1)jd.msx=jd.msy=1;
    if (jd.width > JPG_SIDE || jd.height > JPG_SIDE || pic_fit(jd.width, jd.height, PIC_VIEW_W, PIC_VIEW_H, &ow, &oh)) {
        vPortFree(work);
        view_failed(name, "over 2048 x 2048", 0);
        return;
    }
    if (!heap_room((size_t)ow * (size_t)oh * 2) || !(pixels = pvPortMalloc((size_t)ow * (size_t)oh * 2))) {
        vPortFree(work);
        view_failed(name, "no memory to show it", E_BUSY);
        return;
    }
    memset(pixels, 0, (size_t)ow * (size_t)oh * 2);
    jo.w = jd.width;
    jo.h = jd.height;
    jo.ow = ow;
    jo.oh = oh;
    jo.mcus = 0;
    rc = jd_decomp(&jd, jpg_out, 0);
    vPortFree(work);
    if (rc != JDR_OK) {
        free_view();
        view_failed(name, rc == JDR_FMT3 ? "not a baseline JPEG (progressive?)" : "broken or cut short", 0);
        return;
    }
    LOGI("%s: %d x %d shown %d x %d, %lu bytes of stack never used", name, jo.w, jo.h, ow, oh,
         (unsigned long)(uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t)));
    view_done(PIC_V_IMAGE, ow, oh, jo.w, jo.h);
}

static void view(const char *name)
{
    uint32_t dir, cluster, size;

    if (!ic705_dir) {
        view_failed(name, "no card", E_NOCARD);
        return;
    }
    if (sdp_find(SDP_PICTURE, name, &dir, &cluster, &size)) {
        view_failed(name, "not found", E_NOFILE);
        return;
    }
    if (pic_raw_number(name) > 0)
        view_side(dir, name, size);
    else if (pic_is_jpg(name))
        view_jpg(name, cluster, size);
    else
        view_failed(name, "not PICTURE's", 0);
}

/* ---- the turn */

/* YSF Data FR has one frame every 100 ms. The high-priority modem task
 * hands whole frames to the card owner. No file IO, allocation, or JPEG
 * decoding in the demodulator. Drop a partial image on queue overflow.
 * Only the receive page asks for this, and only the card task owns rx. */
enum { AIR_Q=32 };
static struct {
    struct air_frame q[AIR_Q];
    unsigned wr,rd,epoch,running,over;
    struct air_rx rx;
    uint8_t bytes[AIR_MAX] __attribute__((aligned(4)));
    TickType_t last;
} ya;
static void pic_ysf_frame(unsigned fn,unsigned ft,unsigned sc,int ok,const uint8_t dch[2][20])
{
    taskENTER_CRITICAL();
    if(st.air_on) {
        if(ya.wr-ya.rd>=AIR_Q)ya.over=1;
        else {
            struct air_frame *f=&ya.q[ya.wr++%AIR_Q];
            f->fn=fn;f->ft=ft;f->ok=!!ok;f->dgid=sc;
            memcpy(f->bytes,dch,AIR_FRAME);
        }
    }
    taskEXIT_CRITICAL();
}
void pic_ysf_enable(int on)
{
    taskENTER_CRITICAL();
    st.air_on=b && on;
    ++ya.epoch;
    ya.rd=ya.wr;
    ya.over=0;
    st.air_error=0;
    st.air_bytes=st.air_total=0;
    taskEXIT_CRITICAL();
}
/* The same decoder as the gallery. The card owner is its only user.
 * A valid packet checksum cannot certify an entropy-coded JPEG scan. */
static int air_decode(void)
{
    struct jin j = { .size = ya.rx.received, .memory = ya.bytes };
    uint8_t *work;
    if (!heap_room(POOL) || !(work = pvPortMalloc(POOL))) return E_BUSY;
    int rc = jd_prepare(&jd, jpg_in, work, POOL, &j);
    if (rc == JDR_OK) {
        if (jd.ncomp == 1) jd.msx = jd.msy = 1;
        jo.mcus = 0;
        rc = jd_decomp(&jd, jpg_out, 0);
    }
    vPortFree(work);
    return rc == JDR_OK && j.checked && j.checked == (uint32_t)jd.width * jd.height ? 0 : -1;
}
/* Never replace an existing user's file, even on a card with duplicate
 * old/new directory layouts. Read back the temporary file before renaming
 * it. Leave an uncommitted .TMP alone after a failed write or power loss. */
static int store_ysf(char *name)
{
    uint16_t date,time;
    uint32_t dir,c,n;
    char tmp[13];
    int e;
    if(!ic705_dir)return E_NOCARD;
    stamp(&date,&time,0,0);
    if((e=sdp_write_dir(SDP_PICTURE,date,time,&dir)))return e;
    look();
    unsigned trial=0;
    for(;;) {
        if(++trial>64||ys_max>=999999)return E_DIRFULL;
        ++ys_max;
        format(name,13,SDP_PIC_YSF_FMT,ys_max);
        format(tmp,sizeof tmp,SDP_PIC_YSF_TMP,ys_max);
        e=fat_find_in(dir,name,0,&c,&n);
        if(!e)continue;
        if(e!=E_NOFILE)return e;
        e=fat_find_in(dir,tmp,0,&c,&n);
        if(!e)continue;
        if(e!=E_NOFILE)return e;
        break;
    }
    unsigned size=ya.rx.received;
    uint32_t check=crc32(ya.bytes,size);
    if((e=fat_done(fat_write(dir,tmp,ya.bytes,size,date,time))))return e;
    if((e=fat_find_in(dir,tmp,0,&c,&n)))return e;
    if(n!=size||fat_load(c,n,ya.bytes,sizeof ya.bytes)||check!=crc32(ya.bytes,size))return E_UNUSABLE;
    if((e=fat_rename(dir,tmp,name)))return e;
    look();
    return 0;
}
static void poll_ysf(void)
{
    int on,reset,loss;
    taskENTER_CRITICAL();
    on=st.air_on;
    reset=ya.epoch!=ya.running;
    ya.running=ya.epoch;
    loss=ya.over;
    if(loss){ya.rd=ya.wr;ya.over=0;}
    taskEXIT_CRITICAL();
    if(reset||loss)air_init(&ya.rx,ya.bytes);
    if(!on)return;
    TickType_t now=xTaskGetTickCount();
    if((ya.rx.expect||ya.rx.fn) && (TickType_t)(now-ya.last)>pdMS_TO_TICKS(20000)) {
        loss=1;
        air_init(&ya.rx,ya.bytes);
    }
    int errors=loss,reported=0;
    char saved[13]={0};
    for(int i=0;i<8;i++) {
        struct air_frame one;
        taskENTER_CRITICAL();
        int have=st.air_on && ya.epoch==ya.running && ya.rd!=ya.wr;
        if(have)one=ya.q[ya.rd++%AIR_Q];
        taskEXIT_CRITICAL();
        if(!have)break;
        ya.last=now;
        int k=air_feed(&ya.rx,&one);
        if(k==AIR_BAD)errors++;
        if(k==AIR_COMPLETE) {
            reported=air_decode();
            if(!reported)reported=store_ysf(saved);
            if(reported)saved[0]=0;
            air_init(&ya.rx,ya.bytes);
            break;
        }
    }
    taskENTER_CRITICAL();
    if(ya.running==ya.epoch) {
        st.air_bytes=ya.rx.received;
        st.air_total=ya.rx.expect;
        st.air_bad+=errors+!!reported;
        if(reported||errors)st.air_error=reported?reported:-1;
        else if(ya.rx.expect)st.air_error=0;
        if(saved[0]) {
            st.air_good++;
            st.air_error=0;
            memcpy(st.air_name,saved,13);
        }
    }
    taskEXIT_CRITICAL();
}

void pic_poll(void)
{
    int job, reload;
    char name[13];

    if (!b)
        return;
    in_card = 1;
    taskENTER_CRITICAL();
    job = asked;
    reload = reread;
    reread = 0;
    asked = PIC_NONE;
    memcpy(name, asked_name, sizeof name);
    taskEXIT_CRITICAL();
    if (!ic705_dir && st.capturing) {
        stream.first = stream.last = stream.size = 0;  /* the card gone: nothing to give back */
        drop_block();
        set_capturing(0, 0);
        note(E_NOCARD, "The card is gone: the capture is lost");
    }
    if (capture_mode == PIC_CAP_OFF && in_call) {
        finish("capture switched off");
        in_call = 0;
        pic_ring_skip(&ring);
    }
    drain(TURN);
    poll_ysf();
    if (reload) look();
    switch (job) {
    case PIC_VIEW:
        free_view();
        view(name);
        break;
    case PIC_UNVIEW:
        free_view();
        view_done(PIC_V_NONE, 0, 0, 0, 0);
        break;
    default:
        break;
    }
    publish();
    in_card = 0;
}

void pic_flush(void)
{
    if (!b || !st.capturing || in_card)
        return;
    drain(RING_N);
    finish("switched off");
}
