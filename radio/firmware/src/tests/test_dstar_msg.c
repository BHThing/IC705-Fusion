/* D-STAR's TX message (issue #123): SET > DV My Station > TX Message,
 * saved in settings bytes 952..971, sent in the slow data of every
 * transmission and read back by our own D-STAR receiver: the mode dv_dstar
 * transmits (tx_start/tx_sample as the voc task runs it), its receiver
 * takes the air samples, and the message field it posts (call_rx_post,
 * CI_TEXT, DV_T_MSG) is the one saved. None saved (every older file): no
 * message field, as before. A hotspot key-up (dv_feed): not ours, none
 * sent. Also the cleaning (dstar_tx_msg_of). The modes are linked as on
 * the radio (Makefile, TEST_SRC_dstar_msg, as test_dv_tx_air). */
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "modes.h"
#include "dstar.h"
#include "dstar_core.h"
#include "dv_call.h"
#include "dv_feed.h"
#include "settings.h"
#include "call_rx.h"
#include "../app/dv_set.h"

#define MIC_N  (LINK_AUDIO_RATE * 2)
#define TAIL_N (LINK_AUDIO_RATE * 2)
#define AIR_N  ((MIC_N + TAIL_N) * LINK_TX_PER)
#define CI_TEXT 4                       /* drivers/callinfo.h's, as dv_call.c posts it */

static int voices;
static void play(int codec, const uint8_t *p, int n)
{
    if (codec == 2 && p && n == 9) ++voices;
}
static struct settings saved;
static int16_t air[AIR_N];
static char heard[64];                  /* the last DV_T_MSG posted */
static int heard_n;                     /* how many were posted */

void settings_get(struct settings *s)
{
    *s = saved;
}

int call_rx_post(int type, const uint8_t *p, int n)
{
    if (type == CI_TEXT && n >= 2 && p[1] == DV_T_MSG && n - 2 < (int)sizeof heard) {
        memcpy(heard, &p[2], (unsigned)(n - 2));
        heard[n - 2] = 0;
        heard_n++;
    }
    return 0;
}

/* the message saved (@m: up to 20 bytes, copied as they are) */
static void save(const char *m, int n)
{
    memset(&saved, 0, sizeof saved);
    memcpy(saved.my_call, "N0CALL", 7);
    memcpy(saved.dstar_tx_msg, m, (unsigned)n);
}

/* dv_dstar transmits and receives itself; the message heard, spaces at the end dropped */
static const char *run(void)
{
    int n = 0, i;

    heard[0] = 0;
    voices = heard_n = 0;
    dv_dstar.rx_start();
    dv_dstar.tx_start();
    uint8_t after_tx = dstar_csql_code;
    for (i = 0; i < MIC_N + TAIL_N; i++) {
        if (i == MIC_N)
            dv_dstar.tx_stop();
        if (!dv_dstar.tx_sample(0, &air[n]))
            break;
        n += LINK_TX_PER;
    }
    CHECK(i < MIC_N + TAIL_N);
    dstar_csql_code = after_tx == 99 ? 98 : after_tx;
    dv_dstar.rx_start();
    for (i = 0; i < n; i++)
        air[i] = (int16_t)((float)air[i] * (LINK_DEV_FULL / 32767.0f * LINK_DISC_PER_HZ));
    for (i = 0; i < n; i += 256)
        dv_dstar.rx_samples(&air[i], n - i < 256 ? n - i : 256);
    for (n = (int)strlen(heard); n > 0 && heard[n - 1] == ' '; n--)
        heard[n - 1] = 0;
    return heard;
}

static void cleaning(void)
{
    char out[DSTAR_TX_MSG_MAX + 1];
    char in[DSTAR_TX_MSG_MAX];

    memset(in, 0, sizeof in);
    memcpy(in, "CQ ON 2M", 8);
    dstar_tx_msg_of(in, out);
    CHECK_STR(out, "CQ ON 2M");
    memcpy(in, "ABCDEFGHIJKLMNOPQRST", 20);         /* all 20, no NUL */
    dstar_tx_msg_of(in, out);
    CHECK_STR(out, "ABCDEFGHIJKLMNOPQRST");
    memset(in, ' ', sizeof in);                     /* spaces only: none */
    dstar_tx_msg_of(in, out);
    CHECK_STR(out, "");
    memset(in, 0, sizeof in);                       /* an older file: none */
    dstar_tx_msg_of(in, out);
    CHECK_STR(out, "");
    memset(in, 0, sizeof in);
    memcpy(in, "HI\x01\x7F\xFF" "73   ", 10);       /* not printable: spaces; the end's spaces dropped */
    dstar_tx_msg_of(in, out);
    CHECK_STR(out, "HI   73");
    memset(in, 0, sizeof in);
    memcpy(in, "AB\0CD", 5);                        /* a NUL ends it */
    dstar_tx_msg_of(in, out);
    CHECK_STR(out, "AB");
    for (int b = 0; b < 256; b++) {                 /* every byte: printable out, or a space */
        memset(in, b, sizeof in);
        dstar_tx_msg_of(in, out);
        CHECK(strlen(out) <= DSTAR_TX_MSG_MAX);
        for (int k = 0; out[k]; k++)
            CHECK(out[k] >= 0x20 && out[k] < 0x7F);
    }
}

static void on_air(void)
{
    save("SHACKBOX TEST 73", 16);
    CHECK_STR(run(), "SHACKBOX TEST 73");
    CHECK(heard_n >= 1);
    save("ABCDEFGHIJKLMNOPQRST", 20);               /* the whole 20 */
    CHECK_STR(run(), "ABCDEFGHIJKLMNOPQRST");
    save("", 0);                                    /* none saved: no message, as before */
    run();
    CHECK_EQ(heard_n, 0);
    save("SECOND", 6);                              /* each transmission takes it at its start */
    CHECK_STR(run(), "SECOND");
}

static int silence(int codec, uint8_t *f)
{
    (void)codec;
    (void)f;
    return 0;                           /* none: the mode sends its silence frame */
}

static void hotspot(void)
{
    static const struct dv_feed feed = { silence, "K1ABC", "", "", "", "", 0, 0, 0, 0 };

    save("OUR OWN TEXT", 12);
    dv_feed = &feed;
    run();
    dv_feed = 0;
    CHECK_EQ(heard_n, 0);               /* the network caller's transmission: not our text */
    CHECK_STR(run(), "OUR OWN TEXT");   /* ours again after */
}

static void code_squelch(void)
{
    uint8_t h[DSTAR_HEADER_BYTES] = {0}, b[6], no[3], tx[3];
    for (int c = 0; c < 100; c++) {
        const uint8_t pn[3] = {0x70, 0x4f, 0x93};
        for (int i = 0; i < 2; i++) {
            dstar_tx_slow_csql(h, "", i+1, c, tx);
            for (int j = 0; j < 3; j++) b[3*i+j] = tx[j] ^ pn[j];
        }
        CHECK_EQ(b[0],0xc2);
        CHECK_EQ(b[1],(c/10)*16 + c%10);
        CHECK_EQ(b[2],b[1]);
        CHECK_EQ(b[3],0x66);
        CHECK_EQ(dstar_csql_of(b),c);
        b[2] ^= 1;
        CHECK_EQ(dstar_csql_of(b),-1);
    }
    b[1]=b[2]=0x0a;
    CHECK_EQ(dstar_csql_of(b),-1);
    b[1]=b[2]=0xa1;
    CHECK_EQ(dstar_csql_of(b),-1);
    for (int i=0;i<42;i++) {
        dstar_tx_slow_data(h,"CQ",i,no);
        dstar_tx_slow_csql(h,"CQ",i,-1,tx);
        CHECK_EQ(memcmp(no,tx,3),0);
        dstar_tx_slow_csql(h,"CQ",i,100,tx);
        CHECK_EQ(memcmp(no,tx,3),0);
        if (i%21>=3) {
            dstar_tx_slow_data(h,"CQ",i-2,no);
            dstar_tx_slow_csql(h,"CQ",i,47,tx);
            CHECK_EQ(memcmp(no,tx,3),0);
        }
    }
    save("DIGITAL SQL",11);
    dv_voice=play;
    dv_set_apply(DV_DSQL_CODE,"N0CALL");
    dstar_csql_code=0;
    CHECK_STR(run(),"DIGITAL SQL");
    CHECK_EQ(voices,0);                         /* no code at all */
    saved.dv_dsql=DV_DSQL_CODE;
    uint32_t headers=dv_rx_seen.headers;
    CHECK_STR(run(),"DIGITAL SQL");
    CHECK(voices>65);
    CHECK(dv_rx_seen.headers>=headers+2);        /* resent header also fits */
    dstar_csql_code=73;
    CHECK_STR(run(),"DIGITAL SQL");
    CHECK(voices>65);
    dstar_csql_code=99;
    CHECK_STR(run(),"DIGITAL SQL");
    CHECK_EQ(voices,0);                          /* RX = 98 */
    dstar_monitor=1;
    saved.dv_dsql=DV_DSQL_OFF;
    CHECK_STR(run(),"DIGITAL SQL");
    CHECK(voices>65);
    dstar_monitor=0;
    CHECK_STR(run(),"DIGITAL SQL");
    CHECK_EQ(voices,0);                          /* no state from prior calls */
    dv_set_apply(DV_DSQL_CALLSIGN,"N0CALL");
    CHECK_STR(run(),"DIGITAL SQL");
    CHECK_EQ(voices,0);                          /* CQ suppressed, text still heard */
    dv_set_apply(DV_DSQL_OFF,"");
    dv_voice=0;
}

int main(void)
{
    cleaning();
    on_air();
    hotspot();
    code_squelch();
    return check_done("test_dstar_msg");
}
