/* SSTV.BIN: slow-scan TV pictures received, kept on the card and sent,
 * ShackBox's page (app/sstv_ui.c) as a card app on the kit's page
 * (apps/kit/kit_page.h, docs/APP_PLATFORM.md). AUTO SAVE is ShackBox's
 * setting, as it was; the pictures go to the card's SSTV folder.
 *
 * Transmit is as it was in ShackBox and nowhere else: one picture a press
 * of SEND (app/sstv_tx.c) on the shared path (app/gen_tx.h), asked of
 * tx_guard, with additional consent and TOT for long frames. kit_tx.c sends its
 * tones. */
#include "app_kit.h"
#include "dig_cfg.h"
#include "gen_tx.h"
#include "kit_page.h"
#include "kit_tx.h"
#include "kit_wifi.h"
#include "kit_photo.h"
#include "lang.h"
#include "log.h"
#include "remote.h"
#include "sstv_rx.h"
#include "sstv_tx.h"
#include "sstv_ui.h"

#undef LOG_TAG
#define LOG_TAG "sstvapp"

static int cmd_sstv(int argc, char **argv)
{
    static const char *const state[] = { "waiting", "receiving", "a picture", "lost it", "a file shown" };
    struct sstv_status s;
    struct kit_tx_stats t;

    (void)argv;
    if (argc)
        return CMD_USAGE;
    sstv_rx_status(&s);
    kit_tx_stats(&t);
    say("SSTV: %s%s%s, line %d of %d, level -%d.%d dB; AUTO SAVE %s\n", s.no_mem ? "no room; " : "",
        s.state >= 0 && s.state <= SSTV_S_FILE ? state[s.state] : "?", s.saved ? " (saved)" : "", s.line, s.rows,
        s.level10 / 10, s.level10 % 10, sstv_rx_auto_on() ? "on" : "off");
    say("  %d pictures on the card; %s%slost %lu audio samples; %lu bytes of the decoder's stack never used\n", s.n,
        s.note, s.note[0] ? "; " : "", (unsigned long)s.lost, (unsigned long)s.stack_free);
    say("  transmit signal: %lu samples sent, %lu lost, %lu bytes of its stack never used\n", (unsigned long)t.out,
        (unsigned long)t.lost, (unsigned long)t.stack_free);
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "wifi", "", 0, "Wi-Fi status", kit_wifi_cmd },
    { "sstv", "", 0, "SSTV: the decoder's state and the pictures kept", cmd_sstv },
    { "gen_tx", "[unlock|lock MODE]", 0, "the shared transmit path: its modes' bench locks (unlock: USB only, not saved)", gen_tx_cmd },
};

static void start(void)
{
    kit_wifi_start();
    if (kit_tx_start())
        LOGE("no room for the transmit signal's task");
}

static void card_poll(void)
{
#ifdef SIM
    sim_photo_poll();
#endif
    sstv_rx_poll();
}

static void leave(void)
{
    sstv_tx_stop();
    kit_photo_cancel();
    kit_wifi_leave();
}

static int card_busy(void)
{
    struct sstv_status s;

    sstv_rx_status(&s);
    struct photo_status inbox;
    kit_photo_get(&inbox);
    return s.busy || inbox.state == PHOTO_STORE;                      /* a picture still on its way to the card */
}

static const struct kit_page page = {
    .title = STR_MENU_SSTV,
    .build = sstv_ui_build,
    .update = sstv_ui_update,
    .closed = sstv_ui_closed,
    .multi = sstv_ui_dial,              /* albums, mode shortcut and modal scrolling */
    .back = sstv_ui_back,               /* close the active modal first */
};

const struct app_def app_def = {
    .name = "SSTV",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = start,
    .radio_poll = kit_tx_poll,
    .card_ready = kit_wifi_card,
    .card_poll = card_poll,
    .card_busy = card_busy,
    .leaving = leave,
    .switching_off = kit_wifi_off,
    .keep_tune = 1,
    .shell = &kit_page_shell,
    .page = &page,
};
