/* sstv_rx.c's task and picture: made when the page opens, both gone when
 * it closes (the picture once a save asked is done), the heap as it was
 * before but for the mutex made once; the audio feed let go. On a card:
 * saved to \IC-705\SSTV until \SHACKBOX\SSTV is there, then to it,
 * the numbers going on; both folders listed, a picture in either shown. */
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../app/recfile.c"

/* the decoder's area: refused at the test's asking (a NULL from the
 * heap, as when another task takes the room between heap_room() and the
 * allocation; or init refusing the area) */
#define MRX 14000u
static int fail_mrx, refuse_init;
static void *test_malloc(size_t n);
#define pvPortMalloc test_malloc
#define sstv_bmp_blank counted_blank
#include "../app/sstv_rx.c"
#undef sstv_bmp_blank
#undef pvPortMalloc

/* This test uses an in-memory FAT. The real wire and JPEG decoders are
 * exercised separately with complete fixtures and partial TCP writes. */
static const uint8_t *incoming;
static uint32_t incoming_size;
static int upload_result;
static char uploaded[13];
const uint8_t *kit_photo_take(uint32_t *n)
{
    const uint8_t *p = incoming;
    *n = incoming_size;
    incoming = 0;
    return p;
}
void kit_photo_finish(enum photo_stage result, const char *name)
{
    upload_result = result;
    format(uploaded, sizeof uploaded, "%s", name ? name : "");
}
int sstv_jpeg(const uint8_t *src, uint32_t n, uint8_t *bmp, struct sstv_source *source)
{
    if (!n || !src[0])
        return 0;
    if (source)
        source->w = source->h = 0;
    memset(bmp + SSTV_BMP_OFF, src[0], SSTV_W * SSTV_H * 2);
    return 1;
}

static void *test_malloc(size_t n)
{
    if (fail_mrx && n == MRX)
        return 0;
    return pvPortMalloc(n);
}

/* what sstv_rx.c takes from the rest of the program */
struct gps_state gps;
static int audio_users;

int kit_rx_audio(int rx, void (*take)(int16_t s))
{
    CHECK_EQ(rx, KIT_RX_MAIN);
    CHECK(!take || take == sstv_rx_sample);
    audio_users = take != 0;
    return 0;
}

static int mrx_inits, mrx_dones;
uint32_t sbx_sstv_rxw_size(uint32_t modes) { return MRX; }
int sbx_sstv_rxw_init(void *mem, uint32_t len, uint32_t modes)
{
    if (!mem)
        return -1;
    if (len < MRX || refuse_init)
        return -2;
    mrx_inits++;
    return 0;
}
void sbx_sstv_rxw_set(void *mem, void (*start)(int mode), void (*line)(int y, const uint8_t *rgb),
                      void (*end)(int lost)) {}
void sbx_sstv_rxw_reset(void *mem) {}
void sbx_sstv_rxw_push(void *mem, const int16_t *x, uint32_t n) {}
void sbx_sstv_rxw_done(void *mem) { mrx_dones += mem != 0; }
uint32_t sbx_sstv_seconds(int mode) { return 114; }

/* The real BMP reader and writer, compiled in a separate translation
 * unit (lib.h and the host's string.h use different length types). */
static int blanks;
void sstv_bmp_blank(uint8_t *file);
void counted_blank(uint8_t *file) { blanks++; sstv_bmp_blank(file); }

#define LOCK sizeof(struct host_sem)    /* the mutex: made at the first open, kept */
#define PIC  ((size_t)SSTV_BMP_BYTES)

/* opened and closed: the task, the picture and the decoder gone each time */
static void test_cycles(void)
{
    size_t used = host_heap_used;
    int blocks = host_heap_blocks;

    for (int i = 0; i < 3; i++) {
        sstv_rx_on(1);
        CHECK_EQ(host_tasks_run(3), 1);
        CHECK_EQ(host_heap_used, used + LOCK + PIC + MRX + STACK * sizeof(StackType_t) + sizeof(struct host_task));

        CHECK(mrx != 0);
        CHECK(sstv_rx_pixels() != 0);
        CHECK_EQ(audio_users, 1);
        sstv_rx_on(0);
        CHECK_EQ(host_tasks_run(3), 0);
        CHECK_EQ(host_heap_used, used + LOCK);
        CHECK_EQ(host_heap_blocks, blocks + 1);
        CHECK_EQ(audio_users, 0);
        CHECK(!pic);

        CHECK(!mrx);
        CHECK_EQ(mrx_dones, mrx_inits);
        CHECK_EQ(task, 0);
    }
    CHECK_EQ(host_heap_full, 0);
}

/* closed with a save asked: the picture and the task wait for the card */
static void test_save(void)
{
    size_t used = host_heap_used;

    sstv_rx_on(1);
    CHECK_EQ(host_tasks_run(2), 1);
    sstv_rx_ask(SSTV_J_SAVE, 0);
    sstv_rx_on(0);
    CHECK_EQ(host_tasks_run(3), 1);
    CHECK(pic != 0);
    CHECK_EQ(audio_users, 0);
    sstv_rx_poll();                     /* the card's job (no card here: said so) */
    CHECK_EQ(host_tasks_run(2), 0);
    CHECK(!pic);
    CHECK_EQ(host_heap_used, used);
}

/* closed and opened again before the task saw it: the same task goes on;
 * closed before it ever ran: it ends at once */
static void test_quick(void)
{
    size_t used = host_heap_used;
    int made;

    sstv_rx_on(1);
    CHECK_EQ(host_tasks_run(2), 1);
    made = host_tasks_made;
    sstv_rx_on(0);
    sstv_rx_on(1);
    CHECK_EQ(host_tasks_run(2), 1);
    CHECK_EQ(host_tasks_made, made);
    CHECK_EQ(audio_users, 1);
    sstv_rx_on(0);
    CHECK_EQ(host_tasks_run(2), 0);
    sstv_rx_on(1);
    sstv_rx_on(0);
    CHECK_EQ(host_tasks_run(2), 0);
    CHECK_EQ(host_heap_used, used);
    CHECK_EQ(audio_users, 0);
}

/* the heap filled until @left bytes are free: the block that does it */
static void *fill_to(size_t left)
{
    return pvPortMalloc(xPortGetFreeHeapSize() - left);
}

/* not the room for the task and its picture: refused and said so (no_mem),
 * nothing taken; the task made but then not the room for the picture: the
 * same, the malloc-failed hook never reached; with the room: both */
static void test_no_room(void)
{
    struct sstv_status s;
    size_t used = host_heap_used;
    int made = host_tasks_made;
    void *f = fill_to(HEAP_TASK(STACK) + PIC + MRX + HEAP_MARGIN - 1);

    sstv_rx_on(1);
    CHECK_EQ(host_tasks_made, made);
    sstv_rx_status(&s);
    CHECK(s.no_mem);
    CHECK_EQ(host_tasks_run(2), 0);
    sstv_rx_on(0);
    vPortFree(f);
    sstv_rx_on(1);                      /* the task made; then the heap taken */
    CHECK_EQ(host_tasks_made, made + 1);
    f = fill_to(PIC + MRX + HEAP_MARGIN - 1);   /* just short of room for the decoder */
    CHECK_EQ(host_tasks_run(2), 1);
    sstv_rx_status(&s);
    CHECK(s.no_mem);
    CHECK(!pic);

    CHECK(!mrx);
    CHECK(!sstv_rx_pixels());
    sstv_rx_on(0);
    CHECK_EQ(host_tasks_run(2), 0);
    vPortFree(f);
    CHECK_EQ(host_heap_full, 0);
    CHECK_EQ(host_heap_used, used);
    sstv_rx_on(1);
    CHECK_EQ(host_tasks_run(2), 1);
    sstv_rx_status(&s);
    CHECK(!s.no_mem);
    CHECK(pic != 0);
    sstv_rx_on(0);
    CHECK_EQ(host_tasks_run(2), 0);
    CHECK_EQ(host_heap_used, used);
}

/* heap_room() said yes but the decoder's area came back NULL, or
 * its init refused it: the picture is given back too,
 * nothing is fed to a NULL area, and the page says there is no room (the
 * on-screen HEAP_NO_ROOM); the next open with the room works */
static void test_mrx_refused(void)
{
    struct sstv_status s;
    size_t used = host_heap_used;
    int16_t x[4] = { 0 };

    for (int how = 0; how < 2; how++) {
        fail_mrx = how == 0;
        refuse_init = how == 1;
        sstv_rx_on(1);
        CHECK_EQ(host_tasks_run(2), 1);
        sstv_rx_status(&s);
        CHECK(s.no_mem);
        CHECK(!pic);

        CHECK(!mrx);
        CHECK(!sstv_rx_pixels());
        push(x, 4);                     /* no memory: nothing fed */
        CHECK_EQ(host_heap_used, used + STACK * sizeof(StackType_t) + sizeof(struct host_task));
        sstv_rx_on(0);
        CHECK_EQ(host_tasks_run(2), 0);
        CHECK_EQ(host_heap_used, used);
    }
    fail_mrx = refuse_init = 0;
    sstv_rx_on(1);
    CHECK_EQ(host_tasks_run(2), 1);
    sstv_rx_status(&s);
    CHECK(!s.no_mem);
    CHECK(pic != 0);
    CHECK(mrx != 0);
    sstv_rx_on(0);
    CHECK_EQ(host_tasks_run(2), 0);
    CHECK_EQ(host_heap_used, used);
    CHECK_EQ(host_heap_full, 0);
}

/* measured on the radio (2026-12-16): with the BBS and HOME opened once
 * (both go on running by design), 340592 bytes of the heap were in use;
 * SSTV still opens on top of that, its picture, all */
#define BACKGROUND_USED 340592u

static void test_after_background(void)
{
    struct sstv_status s;
    size_t used = host_heap_used;
    void *f = pvPortMalloc(BACKGROUND_USED - used);

    CHECK(f != 0);
    sstv_rx_on(1);
    CHECK_EQ(host_tasks_run(2), 1);
    sstv_rx_status(&s);
    CHECK(!s.no_mem);
    CHECK(pic != 0);

    sstv_rx_on(0);
    CHECK_EQ(host_tasks_run(2), 0);
    vPortFree(f);
    CHECK_EQ(host_heap_full, 0);
    CHECK_EQ(host_heap_used, used);
}

static void make_card(void);

/* lent to SSTV send (sstv_tx.c): nothing written, CLEAR and VIEW wait,
 * the picture kept past the page's close until given back and 100 ms on;
 * none to lend with nothing in it, a picture coming in, or lent already */
static void test_lend(void)
{
    struct sstv_status s;
    size_t used = host_heap_used;
    const uint8_t *p;
    uint8_t rgb[SSTV_W * 3] = { 0 };
    int b;

    sstv_rx_on(1);
    CHECK_EQ(host_tasks_run(2), 1);
    CHECK(sstv_rx_lend(0,0) == 0);         /* nothing in it yet */
    taskENTER_CRITICAL();
    st.has = 1;
    st.state = SSTV_S_RX;               /* one coming in */
    taskEXIT_CRITICAL();
    CHECK(sstv_rx_lend(0,0) == 0);
    taskENTER_CRITICAL();
    st.state = SSTV_S_DONE;
    taskEXIT_CRITICAL();
    sstv_rx_ask(SSTV_J_VIEW, "SSTV0001.BMP");    /* the card about to read one in */
    CHECK(sstv_rx_lend(0,0) == 0);
    sstv_rx_poll();                     /* (no card: said so) */
    p = sstv_rx_lend(0,0);
    CHECK(p != 0 && p == sstv_rx_pixels());
    CHECK(sstv_rx_lend(0,0) == 0);         /* once */
    /* a line coming: not kept, counted */
    wire_profile = sstv_profile(1);
    st.state = SSTV_S_RX;
    on_codec_line(3, rgb);
    st.state = SSTV_S_DONE;
    sstv_rx_status(&s);
    CHECK_EQ(s.missed, 1);
    /* CLEAR: waits */
    b = blanks;
    sstv_rx_clear();
    CHECK_EQ(host_tasks_run(3), 1);
    CHECK_EQ(blanks, b);
    /* VIEW: refused, said so */
    make_card();
    sstv_rx_ask(SSTV_J_VIEW, "SSTV0001.BMP");
    sstv_rx_poll();
    sstv_rx_status(&s);
    CHECK_STR(s.note, "Sending the picture: VIEW after it");
    /* the page closed while sending: the picture stays */
    sstv_rx_on(0);
    CHECK_EQ(host_tasks_run(5), 1);
    CHECK(pic != 0);
    sstv_rx_unlend();
    CHECK_EQ(host_tasks_run(1), 1);     /* not at once: the voc task may finish a line */
    CHECK(pic != 0);
    CHECK_EQ(host_tasks_run(20), 0);    /* then it goes */
    CHECK(!pic);
    CHECK_EQ(host_heap_used, used);
    sstv_rx_unlend();                   /* again: nothing */
    /* lent, given back, and open: CLEAR done then */
    sstv_rx_on(1);
    CHECK_EQ(host_tasks_run(2), 1);
    taskENTER_CRITICAL();
    st.has = 1;
    st.state = SSTV_S_DONE;
    taskEXIT_CRITICAL();
    CHECK(sstv_rx_lend(0,0) != 0);
    b = blanks;
    sstv_rx_clear();
    CHECK_EQ(host_tasks_run(3), 1);
    CHECK_EQ(blanks, b);
    sstv_rx_unlend();
    CHECK_EQ(host_tasks_run(20), 1);
    CHECK(blanks > b);
    sstv_rx_on(0);
    CHECK_EQ(host_tasks_run(20), 0);
    CHECK(!pic);
    ic705_dir = 0;
}

static uint8_t image[16 << 20];

/* a FAT16 card with \IC-705, as card_open leaves it */
static void make_card(void)
{
    FILE *fp;

    if (system("rm -f sstv.img; mkfs.vfat -C -F 16 sstv.img 16384 >/dev/null") || !(fp = fopen("sstv.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, SDP_OLD_HOME, DATE, 0, &ic705_dir), 0);
}

/* @name in folder @a (in the root) and @b, 1 if there */
static int there(const char *a, const char *b, const char *name)
{
    uint32_t d, c, s;

    return !fat_find_in(0, a, 1, &d, &s) && !fat_find_in(d, b, 1, &d, &s) && !fat_find_in(d, name, 0, &c, &s);
}

static void save_one(void)
{
    taskENTER_CRITICAL();
    st.has = 1;                         /* a picture heard */
    st.saved = 0;
    taskEXIT_CRITICAL();
    sstv_rx_ask(SSTV_J_SAVE, 0);
    sstv_rx_poll();
}

static void test_folders(void)
{
    struct sstv_status s;
    struct sstv_file f;

    make_card();
    sstv_rx_on(1);
    CHECK_EQ(host_tasks_run(2), 1);
    /* no \SHACKBOX (an older card, or its folder not made): \IC-705\SSTV, made, as before */
    save_one();
    CHECK(there(SDP_OLD_HOME, SSTV_DIR, "SSTV0001.BMP"));
    /* the start makes \SHACKBOX\SSTV: the next one goes there, its number after the old */
    CHECK_EQ(sdp_start(), 0);
    save_one();
    sstv_rx_status(&s);
    CHECK_STR(s.note, "Saved SSTV0002.BMP");
    CHECK(there(SDP_NEW_HOME, SDP_D_SSTV, "SSTV0002.BMP"));
    CHECK(!there(SDP_OLD_HOME, SSTV_DIR, "SSTV0002.BMP"));
    CHECK(there(SDP_OLD_HOME, SSTV_DIR, "SSTV0001.BMP"));    /* the old one left where it is */
    /* both listed, the newest first */
    sstv_rx_ask(SSTV_J_LOOK, 0);
    sstv_rx_poll();
    sstv_rx_status(&s);
    CHECK_EQ(s.n, 2);
    CHECK_EQ(sstv_rx_list(0, &f), 0);
    CHECK_STR(f.name, "SSTV0002.BMP");
    CHECK_EQ(sstv_rx_list(1, &f), 0);
    CHECK_STR(f.name, "SSTV0001.BMP");
    /* the old one is found and decoded by the production BMP reader */
    sstv_rx_ask(SSTV_J_VIEW, "SSTV0001.BMP");
    sstv_rx_poll();
    sstv_rx_status(&s);
    CHECK_STR(s.note, "SSTV0001.BMP, 320 x 256");
    sstv_rx_ask(SSTV_J_VIEW, "SSTV0009.BMP");
    sstv_rx_poll();
    sstv_rx_status(&s);
    CHECK_STR(s.note, "SSTV0009.BMP not found");
    sstv_rx_on(0);
    CHECK_EQ(host_tasks_run(3), 0);
    CHECK(!pic);
    ic705_dir = 0;
}

static void offer(const uint8_t *p, unsigned n, enum photo_stage want_state)
{
    incoming = p;
    incoming_size = n;
    upload_result = -1;
    sstv_rx_poll();
    CHECK_EQ(upload_result,want_state);
    CHECK(!incoming);
}

static void test_album(void)
{
    struct sstv_status s;
    struct sstv_file f;
    size_t before = host_heap_used;
    static const uint8_t a[] = {51,34,10,9,83}, b[] = {119,23,1,76};
    static const uint8_t bad[] = {0,0,3};
    make_card();
    CHECK_EQ(sdp_start(),0);
    sstv_rx_on(1);
    CHECK_EQ(host_tasks_run(3),1);
    sstv_rx_ask(SSTV_J_LOOK,0);
    sstv_rx_poll();
    CHECK(sstv_rx_hold());
    CHECK(!sstv_rx_lend(0,0));
    offer(a,sizeof a,PHOTO_SAVED);
    CHECK_STR(uploaded,"PH000001.JPG");
    offer(b,sizeof b,PHOTO_SAVED);
    CHECK_STR(uploaded,"PH000002.JPG");
    CHECK(there(SDP_OLD_HOME,PIC_DIR,"PH000001.JPG"));
    CHECK(there(SDP_OLD_HOME,PIC_DIR,"PH000002.JPG"));
    CHECK(!sstv_rx_lend(0,0));           /* a transfer alone never selects for TX */
    offer(bad,sizeof bad,PHOTO_JPEG);
    CHECK(!there(SDP_OLD_HOME,PIC_DIR,"PH000003.JPG"));
    CHECK_EQ(sstv_rx_photo(0,&f),0);
    CHECK_STR(f.name,"PH000002.JPG");
    CHECK_EQ(f.bytes,sizeof b);
    CHECK_EQ(sstv_rx_photo(1,&f),0);
    CHECK_STR(f.name,"PH000001.JPG");
    CHECK_EQ(sstv_rx_photo(-1,&f),-1);
    CHECK_EQ(sstv_rx_photo(2,&f),-1);
    CHECK_EQ(sstv_rx_list(0,&f),-1);
    sstv_rx_ask(SSTV_J_PHOTO,"PH000002.JPG");
    sstv_rx_ask(SSTV_J_PHOTO,"PH000001.JPG");
    sstv_rx_poll();
    sstv_rx_status(&s);
    CHECK(s.hold && s.saved && s.has);
    CHECK_STR(s.name,"PH000001.JPG");
    CHECK_EQ(sstv_rx_pixels()[SSTV_BMP_OFF],a[0]);
    on_codec_start(1);                    /* decoder is paused in the album */
    CHECK_EQ(st.state,SSTV_S_FILE);
    sstv_rx_ask(SSTV_J_PHOTO,"PH000008.JPG");
    CHECK(!sstv_rx_lend(0,0));
    sstv_rx_poll();
    CHECK(!sstv_rx_lend(0,0));           /* never reuse the previous preview */
    sstv_rx_ask(SSTV_J_PHOTO,"PH000002.JPG");
    sstv_rx_poll();
    uint32_t w, h;
    const uint8_t *p = sstv_rx_lend(&w,&h);
    CHECK(p && p[SSTV_BMP_OFF] == b[0]);
    CHECK_EQ(w,SSTV_W);
    CHECK_EQ(h,SSTV_H);
    offer(a,sizeof a,PHOTO_CARD);
    CHECK(!sstv_rx_hold());
    CHECK(p && p[SSTV_BMP_OFF] == b[0]);
    sstv_rx_unlend();
    CHECK_EQ(host_tasks_run(20),1);
    sstv_rx_clear();
    CHECK_EQ(host_tasks_run(3),1);
    CHECK(!st.hold);
    offer(a,sizeof a,PHOTO_CARD);
    sstv_rx_auto(1);
    /* The preview discards more than half of a PD290's pixels. Its saved
     * raster and the later TX loan must preserve the very last pixel. */
    const int codes[] = {24,19,1,25};
    const int width[] = {800,320,320,640};
    const int high[] = {616,240,256,496};
    for (int k = 0; k < 4; k++) {
        const struct sstv_tx_mode *m = sstv_profile(codes[k]);
        on_codec_start(codes[k]);
        CHECK(!sstv_rx_hold());
        CHECK_EQ(st.rows,m->height);
        CHECK_STR(sstv_rx_mode_name(st.mode),m->name);
        uint8_t *rgb = malloc(3u*m->width);
        CHECK(rgb);
        if (!rgb)
            exit(1);
        for (int y = 0; y < m->height; y++) {
            for (int x = 0; x < m->width; x++) {
                rgb[3*x] = (uint8_t)x;
                rgb[3*x+1] = (uint8_t)y;
                rgb[3*x+2] = (uint8_t)(32*k);
            }
            on_codec_line(y,rgb);
        }
        free(rgb);
        on_codec_end(0);
        CHECK_EQ(st.lines,m->height);
        CHECK_EQ(st.missed,0);
        CHECK(st.busy & SSTV_J_SAVE);
        sstv_rx_poll();
        CHECK(st.saved);
        CHECK_EQ(st.n,k+1);
        CHECK_EQ(sstv_rx_list(0,&f),0);
        CHECK_EQ(f.bytes,SSTV_BMP_OFF+width[k]*high[k]*2);
    }
    sstv_rx_on(0);
    CHECK_EQ(host_tasks_run(3),0);
    CHECK_EQ(host_heap_used,before);
    sstv_rx_on(1);
    CHECK_EQ(host_tasks_run(3),1);
    sstv_rx_ask(SSTV_J_LOOK,0);
    sstv_rx_poll();
    CHECK(sstv_rx_hold());
    CHECK_EQ(st.n,4);
    CHECK_EQ(st.njpg,2);
    for (int k = 0; k < 4; k++) {
        const struct sstv_tx_mode *m = sstv_profile(codes[k]);
        CHECK_EQ(sstv_rx_list(3-k,&f),0);
        sstv_rx_ask(SSTV_J_VIEW,f.name);
        CHECK(!sstv_rx_lend(0,0));
        sstv_rx_poll();
        CHECK(st.saved && st.has && st.hold);
        CHECK_STR(st.name,f.name);
        p = sstv_rx_lend(&w,&h);
        CHECK(p);
        CHECK_EQ(w,width[k]);
        CHECK_EQ(h,high[k]);
        if (p && w && h)
            CHECK_EQ(((const uint16_t *)(const void *)(p+SSTV_BMP_OFF))[w*h-1],
                     sstv_565((m->width-1)&255,(m->height-1)&255,32*k));
        sstv_rx_unlend();
        CHECK_EQ(host_tasks_run(20),1);
    }
    sstv_rx_ask(SSTV_J_PHOTO,"PH000002.JPG");
    sstv_rx_poll();
    p = sstv_rx_lend(&w,&h);
    CHECK(p && p[SSTV_BMP_OFF] == b[0]);
    CHECK_EQ(w,320);
    sstv_rx_unlend();
    CHECK_EQ(host_tasks_run(20),1);
    uint32_t dir;
    CHECK(sstv_rx_hold());
    CHECK_EQ(sdp_old_dir(SDP_PICTURE, &dir), 0);
    int rc = 0;
    for (int i = 0; i < 2048 && !rc; ++i) {
        char other[13];
        format(other, sizeof other, "TMP%05d.TXT", i);
        rc = fat_write(dir, other, a, sizeof a, DATE, 0);
    }
    CHECK_EQ(rc, E_DIRFULL);
    offer(b, sizeof b, PHOTO_SAVED);
    CHECK(there(SDP_NEW_HOME, SDP_D_PICTURE, "PH000003.JPG"));
    CHECK_EQ(sstv_rx_photo(0, &f), 0);
    CHECK_STR(f.name, "PH000003.JPG");
    sstv_rx_ask(SSTV_J_PHOTO, f.name);
    sstv_rx_poll();
    CHECK(st.saved && st.has && st.hold);
    CHECK_STR(st.name, "PH000003.JPG");
    CHECK_EQ(sdp_new_dir(SDP_PICTURE,&dir),0);
    CHECK_EQ(fat_done(fat_write(dir,"PH999999.JPG",a,sizeof a,DATE,0)),0);
    offer(b,sizeof b,PHOTO_CARD);
    CHECK(!there(SDP_OLD_HOME,PIC_DIR,"PH000003.JPG"));
    CHECK(there(SDP_OLD_HOME,PIC_DIR,"PH000001.JPG"));
    sstv_rx_on(0);
    CHECK_EQ(host_tasks_run(20),0);
    CHECK_EQ(host_heap_used,before);
    ic705_dir = 0;
}

static struct sstv_album_page gallery_wait(int state)
{
    struct sstv_album_page page;
    for (int i = 0; i < 32 && st.busy; ++i) {
        CHECK(!sstv_rx_lend(0,0));
        sstv_rx_poll();
    }
    CHECK(!st.busy);
    sstv_rx_album_status(&page);
    CHECK_EQ(page.state, state);
    return page;
}

static void test_gallery(void)
{
    size_t before = host_heap_used;
    static const uint8_t jpg[] = {121,5,11,45}, other[] = {18,31,42,12}, bad[] = {0,2,4,6};
    uint32_t old, newer, dir, c, size;
    char name[13];
    make_card();
    CHECK_EQ(sdp_start(),0);
    sstv_rx_on(1);
    CHECK_EQ(host_tasks_run(4),1);
    CHECK_EQ(fat_mkdir_n(ic705_dir,PIC_DIR,20,DATE,0,&old),0);
    CHECK_EQ(sdp_new_dir(SDP_PICTURE,&newer),0);
    for (int i = 1; i <= 10; ++i) {
        format(name,sizeof name,"PH%06d.JPG",i);
        CHECK_EQ(fat_write(old,name,jpg,sizeof jpg,DATE,0),0);
    }
    CHECK_EQ(fat_write(newer,"PH000010.JPG",other,sizeof other,DATE,0),0);
    CHECK_EQ(fat_write(newer,"OTHER.TXT",jpg,sizeof jpg,DATE,0),0);
    CHECK_EQ(fat_write(newer,"BROKEN.JPG",bad,sizeof bad,DATE,0),0);
    sstv_rx_ask(SSTV_J_LOOK,0);
    sstv_rx_poll();
    CHECK_EQ(st.njpg,11);
    CHECK(!sstv_rx_album_open(SSTV_ALBUM_PHONE,0));  /* hold required */
    CHECK(sstv_rx_hold());
    CHECK(!sstv_rx_album_open(0,0));
    CHECK(!sstv_rx_album_open(SSTV_ALBUM_PHONE,-8));
    CHECK(!sstv_rx_album_open(SSTV_ALBUM_PHONE,1));
    CHECK(!sstv_rx_album_open(SSTV_ALBUM_PHONE,16));
    CHECK(!sstv_rx_album_open(SSTV_ALBUM_PHONE,SSTV_LIST));
    unsigned id = sstv_rx_album_open(SSTV_ALBUM_PHONE,0);
    CHECK(id);
    CHECK(!sstv_rx_album_delete(id,1));
    CHECK(!sstv_rx_album_open(SSTV_ALBUM_PHONE,0));
    struct sstv_album_page p = gallery_wait(SSTV_A_READY);
    CHECK_EQ(p.count,8);
    CHECK_EQ(p.ready,8);
    CHECK_EQ(p.valid,255);
    CHECK_EQ(p.id,id);
    CHECK_STR(p.item[0].file.name,"PH000010.JPG");
    CHECK(!p.item[0].icom && p.item[1].icom);
    CHECK(!sstv_rx_album_thumb(-1) && !sstv_rx_album_thumb(8));
    CHECK_EQ(sstv_rx_album_thumb(0)[0],18*257);
    CHECK_EQ(sstv_rx_album_thumb(7)[80*64-1],121*257);
    CHECK(!sstv_rx_album_delete(id,0));
    CHECK(!sstv_rx_album_delete(id,256));
    CHECK(!sstv_rx_album_zoom(id,-1));
    CHECK(!sstv_rx_album_zoom(id,8));
    CHECK(sstv_rx_album_zoom(id,1));
    p = gallery_wait(SSTV_A_READY);
    CHECK_EQ(p.zoom,1);
    CHECK_EQ(sstv_rx_album_pixels()[0],121);
    sstv_rx_ask(SSTV_J_ALBUM,"OTHER.TXT");
    CHECK(!st.busy);                    /* no generic erase job */
    CHECK(!sstv_rx_lend(0,0));
    unsigned nextpage = sstv_rx_album_open(SSTV_ALBUM_PHONE,8);
    CHECK(nextpage && nextpage != id);
    p = gallery_wait(SSTV_A_READY);
    CHECK_EQ(p.count,3);
    CHECK_EQ(p.valid,3);
    CHECK_STR(p.item[2].file.name,"BROKEN.JPG");
    CHECK(!sstv_rx_album_delete(id,1));
    CHECK(!sstv_rx_album_delete(nextpage,5));  /* undecodable + valid */
    CHECK(!sstv_rx_album_zoom(nextpage,2));

    /* A same-size edit at the same cluster and time in the last selected
     * file must stop the batch before removing the first file. */
    CHECK_EQ(fat_find_in(old,"PH000001.JPG",0,&c,&size),0);
    image[cluster_lba(c)*512u+2] ^= 1;
    CHECK(sstv_rx_album_delete(nextpage,3));
    p = gallery_wait(SSTV_A_ERROR);
    CHECK_EQ(p.error,E_VERIFY);
    CHECK_EQ(p.removed,0);
    CHECK(there(SDP_OLD_HOME,PIC_DIR,"PH000001.JPG"));
    CHECK(there(SDP_OLD_HOME,PIC_DIR,"PH000002.JPG"));
    CHECK(!sstv_rx_album_delete(nextpage,3));
    id = sstv_rx_album_open(SSTV_ALBUM_PHONE,0);
    p = gallery_wait(SSTV_A_READY);
    CHECK(sstv_rx_album_delete(id,5));
    CHECK(!sstv_rx_album_delete(id,4));
    p = gallery_wait(SSTV_A_DONE);
    CHECK_EQ(p.removed,5);
    CHECK_EQ(st.njpg,10);
    CHECK_EQ(fat_find_in(newer,"PH000010.JPG",0,&c,&size),E_NOFILE);
    CHECK(there(SDP_OLD_HOME,PIC_DIR,"PH000010.JPG"));  /* its namesake stays */
    CHECK(there(SDP_OLD_HOME,PIC_DIR,"PH000009.JPG"));
    CHECK(!there(SDP_OLD_HOME,PIC_DIR,"PH000008.JPG"));
    CHECK_EQ(fat_find_in(newer,"OTHER.TXT",0,&c,&size),0);
    CHECK_EQ(fat_find_in(newer,"BROKEN.JPG",0,&c,&size),0);
    CHECK(!sstv_rx_album_delete(id,5)); /* cannot replay an old confirmation */
    id = sstv_rx_album_open(SSTV_ALBUM_PHONE,0);
    p = gallery_wait(SSTV_A_READY);
    CHECK(p.item[0].icom);
    CHECK_EQ(sstv_rx_album_thumb(0)[0],121*257);
    /* Stop at the second write failure and return the actual subset. */
    CHECK(sstv_rx_album_delete(id,7));
    host_card_fail_write(cluster_lba(old),2);
    p = gallery_wait(SSTV_A_ERROR);
    CHECK(host_card_failed());
    CHECK_EQ(p.removed,1);
    CHECK(!there(SDP_OLD_HOME,PIC_DIR,"PH000010.JPG"));
    CHECK(there(SDP_OLD_HOME,PIC_DIR,"PH000009.JPG"));
    CHECK(there(SDP_OLD_HOME,PIC_DIR,"PH000007.JPG"));
    CHECK(!sstv_rx_album_delete(id,7));

    CHECK_EQ(sdp_new_dir(SDP_SSTV,&dir),0);
    sstv_bmp_blank(preview);
    memset(preview+SSTV_BMP_OFF,0x33,SSTV_W*SSTV_H*2);
    CHECK_EQ(fat_write(dir,"SSTV0012.BMP",preview,SSTV_BMP_BYTES,DATE,0),0);
    sstv_rx_ask(SSTV_J_LOOK,0);
    sstv_rx_poll();
    id = sstv_rx_album_open(SSTV_ALBUM_RX,0);
    CHECK(id);
    p = gallery_wait(SSTV_A_READY);
    CHECK_EQ(p.valid,1);
    CHECK_EQ(p.count,1);
    CHECK_EQ(sstv_rx_album_thumb(0)[1],0x3333);
    CHECK(sstv_rx_album_zoom(id,0));
    p = gallery_wait(SSTV_A_READY);
    CHECK_EQ(p.zoom,0);
    CHECK(!sstv_rx_lend(0,0));
    CHECK(sstv_rx_album_delete(id,1));
    p = gallery_wait(SSTV_A_DONE);
    CHECK_EQ(p.removed,1);
    CHECK_EQ(st.n,0);
    CHECK_EQ(fat_find_in(dir,"SSTV0012.BMP",0,&c,&size),E_NOFILE);
    id = sstv_rx_album_open(SSTV_ALBUM_RX,0);
    p = gallery_wait(SSTV_A_READY);
    CHECK_EQ(p.count,0);
    CHECK(!sstv_rx_album_delete(id,1));
    id = sstv_rx_album_open(SSTV_ALBUM_PHONE,0);
    gallery_wait(SSTV_A_READY);
    CHECK(sstv_rx_album_delete(id,1));
    sstv_rx_clear();                     /* closing invalidates queued work */
    p = gallery_wait(SSTV_A_ERROR);
    CHECK_EQ(p.removed,0);
    CHECK(there(SDP_OLD_HOME,PIC_DIR,"PH000009.JPG"));
    CHECK_EQ(host_tasks_run(3),1);
    CHECK(!st.hold);
    sstv_rx_on(0);
    CHECK_EQ(host_tasks_run(20),0);
    CHECK_EQ(host_heap_used,before);
    ic705_dir = 0;
}

int main(void)
{
    test_cycles();
    test_save();
    test_quick();
    test_no_room();
    test_mrx_refused();
    test_after_background();
    test_folders();
    test_lend();
    test_album();
    test_gallery();
    return check_done("sstv_rx");
}
