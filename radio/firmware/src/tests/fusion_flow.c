/* A host IC-705: two JPEG uploads with consent, power-cycle the decoder,
 * choose a file, run the real FREQ encoder, feed equivalent 16 kHz audio
 * to the receiver task, auto-save, reopen and send the received image.
 * Real app, codec, card and task code. The only radio is this fake one. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../app/recfile.c"
#include "../app/sstv_rx.c"
#include "radio.h"
#include "modes.h"
#include "gen_tx.h"
#include "sstv_tx.h"
#include "tx_guard.h"

void sim_photo_poll(void);
struct gps_state gps;
struct radio_state radio;
struct radio_tx_state radio_tx;
volatile int radio_want_tx = -1, radio_tx_hold, radio_tx_end, radio_tx_digital;
volatile int radio_hold, radio_held, radio_want_dsp_flash;
int dsp_from_sd = 1;
static int asks;
static void (*listen_audio)(int16_t);
static uint8_t card[64 * 1024 * 1024];
static size_t card_size;

#define CHANNEL 14230000u
#define INPUT 16000
static int16_t pcm[INPUT * 412];

int kit_rx_audio(int rx, void (*take)(int16_t))
{
    CHECK_EQ(rx, KIT_RX_MAIN);
    listen_audio = take;
    return 0;
}
int remote_local(void) { return 1; }
int same_text(const char *a, const char *b) { return host_same(a,b); }
int radio_tx_audio_source(int src) { return -1; }
int radio_tx_audio_feed(const int16_t *s, int n) { return -1; }
int play_ahead_ms(void) { return 0; }

void radio_tx_ask(int seconds, int src)
{
    CHECK(seconds > 0 && seconds <= TXG_SSTV_LONG_MAX);
    CHECK_EQ(src, TXG_SRC_SSTV);
    asks++;
    radio_want_tx = seconds;
}

static void reboot(void)
{
    sstv_rx_on(0);
    CHECK_EQ(host_tasks_run(20), 0);
    CHECK(!pic && !mrx && !listen_audio);
    host_card(card, card_size);
    CHECK_EQ(fat_mount(), 0);
    uint32_t size;
    CHECK_EQ(fat_find_in(0, SDP_OLD_HOME, 1, &ic705_dir, &size), 0);
    CHECK_EQ(sdp_start(), 0);
    sstv_rx_on(1);
    CHECK_EQ(host_tasks_run(4), 1);
    CHECK(pic && mrx && listen_audio);
    sstv_rx_ask(SSTV_J_LOOK, 0);
    sstv_rx_poll();
}

static void upload(const char *path, const char *name, int write_error)
{
    struct photo_status state;
    CHECK_EQ(setenv("SSTV_SIM_JPEG", path, 1), 0);
    CHECK(kit_photo_start());
    CHECK(sstv_rx_hold());
    for (int i = 0; i < 200; i++) {
        sim_photo_poll();
        host_rtos_ticks += 10;
    }
    kit_photo_get(&state);
    CHECK_EQ(state.state, PHOTO_ASK);
    CHECK_EQ(state.bytes, 0);
    CHECK(state.total > 0);
    CHECK_EQ(asks, 0);
    kit_photo_allow();
    for (int i = 0; i < 400; i++) {
        sim_photo_poll();
        host_rtos_ticks += 10;
    }
    kit_photo_get(&state);
    CHECK_EQ(state.state, PHOTO_COMPLETE);
    CHECK_EQ(state.bytes, state.total);
    if (write_error)
        host_card_all_write_fail(1);
    sstv_rx_poll();
    host_card_all_write_fail(0);
    kit_photo_get(&state);
    CHECK_EQ(state.state, write_error ? PHOTO_CARD : PHOTO_SAVED);
    CHECK_STR(state.name, name);
    CHECK_EQ(asks, 0);
    kit_photo_cancel();
}

static void select_file(int job, const char *name, int w, int h, int invert)
{
    CHECK(sstv_rx_hold());
    sstv_rx_ask(job, name);
    CHECK(!sstv_rx_lend(0, 0));
    sstv_rx_poll();
    CHECK(st.saved && st.has && st.hold);
    CHECK_STR(st.name, name);
    uint32_t width = 0, height = 0;
    const uint8_t *p = sstv_rx_lend(&width, &height);
    CHECK(p);
    if (!p)
        exit(1);
    CHECK_EQ(width, w);
    CHECK_EQ(height, h);
    /* Each test picture has an opposite black and white half. Look at
     * independent coordinates well away from edges after the RF model. */
    const uint16_t *row = (const uint16_t *)(p + SSTV_BMP_OFF) + (h / 2) * w;
    int a = row[w / 4] >> 11, b = row[3 * w / 4] >> 11;
    CHECK(invert ? a > 24 && b < 7 : a < 7 && b > 24);
    sstv_rx_unlend();
    CHECK(!sstv_rx_lend(0, 0));         /* protected tail */
    CHECK_EQ(host_tasks_run(10), 1);
}

static int transmit(int code, int alternate)
{
    const struct sstv_tx_mode *m = sstv_profile(code);
    int choice = m - sstv_tx_modes;
    int was = asks;
    radio.rx = 1;
    radio.hz = CHANNEL;
    radio.mode = RADIO_USB;
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_operator();
    tx_guard_clock(0);
    CHECK_EQ(gen_tx_unlock(GEN_TX_SSTV, 1, 1), 0);
    tx_guard_set_tot(sstv_tx_min_tot(choice, alternate));
    if (sstv_tx_long(choice)) {
        CHECK_EQ(sstv_tx_send(choice, CHANNEL, RADIO_USB, alternate), SSTV_TX_CONFIRM);
        CHECK_EQ(asks, was);
        sstv_tx_confirm(choice);
    }
    CHECK_EQ(sstv_tx_send(choice, CHANNEL, RADIO_USB, alternate), TXG_OK);
    CHECK_EQ(asks, was + 1);
    CHECK_EQ(radio_want_tx, sstv_tx_duration(choice, alternate));
    CHECK(!sstv_rx_hold());
    CHECK(lent && sstv_tx_on_air());
    radio_want_tx = -1;
    radio_tx.on = 1;
    gen_tx_poll();
    const struct dv_mode *mode = gen_tx_voc_mode();
    CHECK(mode);
    if (!mode)
        exit(1);
    mode->tx_start();
    radio_tx_hold = 1;
    gen_tx_poll();
    /* Integrate at 48 kHz, holding each frequency twice. Take every
     * third point. The real receive task separately converts 16 to 12. */
    double phase = 0;
    uint32_t at = 0;
    int16_t out[LINK_TX_PER];
    while (at < 48000u * 411 && mode->tx_sample(0, out)) {
        for (int i = 0; i < LINK_TX_PER; ++i)
            for (int k = 0; k < 2; k++) {
                phase += out[i] / (32768.0 * 12);
                phase -= (phase >= 1);
                if (at % 3 == 0)
                    pcm[at / 3] = (int16_t)lrint(21000 * sin(phase * 6.283185307179586));
                at++;
            }
    }
    CHECK(abs((int)(at / 48) - (int)m->frame_ms - (alternate && code == SSTV_AVT90_CODE ? 1820 : 0)) <= 2);
    radio_tx_hold = 0;
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, 0);
    radio_want_tx = -1;
    radio_tx.on = 0;
    gen_tx_poll();
    int result = -1;
    CHECK(sstv_tx_poll(&result));
    CHECK_EQ(result, GEN_TX_DONE);
    CHECK(!lent && !sstv_tx_on_air());
    CHECK_EQ(asks, was + 1);
    return at / 3;
}

static void decode(int n, int code, const char *name)
{
    int was = asks;
    sstv_rx_clear();
    CHECK_EQ(host_tasks_run(20), 1);
    sstv_rx_auto(1);
    for (int i = -3200; i < n + 4800; i++) {
        listen_audio((i >= 0 && i < n) ? pcm[i] : 0);
        if (i % 320 == 319)
            host_tasks_run(1);
    }
    host_tasks_run(4);
    CHECK_EQ(st.mode, code);
    CHECK_EQ(st.state, SSTV_S_DONE);
    CHECK_EQ(st.lines, sstv_profile(code)->height);
    CHECK_EQ(st.missed, 0);
    CHECK_EQ(st.lost, 0);
    CHECK(st.busy & SSTV_J_SAVE);
    sstv_rx_poll();
    CHECK(st.saved);
    CHECK_STR(st.name, name);
    CHECK_EQ(asks, was);
    printf("%s via 24 kHz FREQ -> 16 kHz kit RX -> 12 kHz VIS -> %s (%u lines)\n",
           sstv_profile(code)->name, name, (unsigned)st.lines);
}

int main(int argc, char **argv)
{
    if (argc < 4 || argc > 5)
        return 2;
    FILE *f = fopen(argv[1], "rb");
    if (!f || !(card_size = fread(card, 1, sizeof card, f)) || fgetc(f) != EOF)
        return 2;
    fclose(f);
    host_card(card, card_size);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, SDP_OLD_HOME, DATE, 0, &ic705_dir), 0);
    reboot();
    upload(argv[2], "PH000001.JPG", 0);
    upload(argv[3], "PH000002.JPG", 0);
    upload(argv[3], "", 1);
    reboot();
    CHECK_EQ(st.njpg, 2);
    CHECK_EQ(st.n, 0);
    select_file(SSTV_J_PHOTO, "PH000002.JPG", 640, 480, 1);
    select_file(SSTV_J_PHOTO, "PH000001.JPG", 320, 240, 0);
    decode(transmit(19, 0), 19, "SSTV0001.BMP");
    select_file(SSTV_J_PHOTO, "PH000002.JPG", 640, 480, 1);
    decode(transmit(24, 0), 24, "SSTV0002.BMP");
    reboot();
    CHECK_EQ(st.njpg, 2);
    CHECK_EQ(st.n, 2);
    select_file(SSTV_J_VIEW, "SSTV0002.BMP", 800, 616, 1);
    select_file(SSTV_J_VIEW, "SSTV0001.BMP", 320, 240, 0);
    decode(transmit(6, 0), 6, "SSTV0003.BMP");
    reboot();
    CHECK_EQ(st.njpg, 2);
    CHECK_EQ(st.n, 3);
    select_file(SSTV_J_VIEW, "SSTV0003.BMP", 320, 240, 0);
    CHECK_EQ(asks, 3);                   /* three explicit requests only */
    if (argc == 5 && !strcmp(argv[4], "all")) {
        int count = 3;
        for (int i = 0; i < SSTV_TX_MODES; ++i) {
            const struct sstv_tx_mode *m = sstv_tx_modes + i;
            if (m->code == 6 || m->code == 19 || m->code == 24)
                continue;
            char name[13];
            int inv = i % 2;
            if (inv)
                select_file(SSTV_J_PHOTO, "PH000002.JPG", 640, 480, 1);
            else
                select_file(SSTV_J_PHOTO, "PH000001.JPG", 320, 240, 0);
            sstv_name(name, ++count);
            decode(transmit(m->code, 0), m->code, name);
            int w = m->width == 160 ? 320 : m->width;
            int h = m->height <= 128 ? m->height * 2 : m->height;
            select_file(SSTV_J_VIEW, name, w, h, inv);
            CHECK_EQ(asks, count);
        }
        /* Same AVT raster and countdown, with two more VIS words. */
        CHECK_EQ(asks, 28);
        select_file(SSTV_J_PHOTO, "PH000001.JPG", 320, 240, 0);
        decode(transmit(SSTV_AVT90_CODE, 1), SSTV_AVT90_CODE, "SSTV0029.BMP");
        reboot();
        CHECK_EQ(asks, 29);
        CHECK_EQ(st.n, 29);
        select_file(SSTV_J_VIEW, "SSTV0029.BMP", 256, 240, 0);
        select_file(SSTV_J_PHOTO, "PH000001.JPG", 320, 240, 0);
        decode(transmit(SSTV_R12_CODE, 1), SSTV_R12_CODE, "SSTV0030.BMP");
        reboot();
        CHECK_EQ(asks, 30);
        CHECK_EQ(st.n, 30);
        select_file(SSTV_J_VIEW, "SSTV0030.BMP", 320, 240, 0);
        CHECK_EQ(st.njpg, 2);
    }
    sstv_rx_on(0);
    CHECK_EQ(host_tasks_run(20), 0);
    CHECK_EQ(host_heap_full, 0);
    if (host_failed)
        return check_done("fusion_flow");
    f = fopen(argv[1], "wb");
    if (!f || fwrite(card, 1, card_size, f) != card_size || fclose(f))
        return 2;
    return check_done("fusion_flow");
}
