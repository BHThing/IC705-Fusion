/* WEATHER.BIN: MENU > DIGITAL > WEATHER, ShackBox's page (wx_ui.c) as a card
 * app on the kit's page (apps/kit/kit_page.h, docs/APP_PLATFORM.md): the
 * weather and space weather over the kit's Wi-Fi (kit_wifi.h), kept in
 * ShackBox's \SHACKBOX\CONFIG\WEATHER.BIN. Wi-Fi and the screen only: it
 * asks nothing of the radio. */
#include "app_kit.h"
#include "cfg_file.h"
#include "kit_page.h"
#include "kit_wifi.h"
#include "hf_ref.h"
#include "lang.h"
#include "remote.h"
#include "wx_ui.h"
#include "wx_panel.h"
#include "wx_host.h"
#include "kit_launch.h"
#include "kit_guard.h"

uint16_t *wx_host_pixels(void)
{
    static uint16_t pixels[WX_PIXELS] __attribute__((aligned(4)));
    return pixels;
}

void wx_host_net(int *on,int *joined,int *checked)
{
    struct kit_net net;
    struct kit_roots roots;
    kit_net_get(&net);
    kit_roots_get(&roots);
    *on = net.on;
    *joined = net.joined;
    *checked = roots.on;
}

uint32_t wx_host_utc(void) { return kit_utc(); }
const char *wx_host_tab(void) { return kit_launch_arg("tab"); }
void wx_host_note(const char *text) { kit_note(text); }

static int cmd_weather(int argc, char **argv)
{
    (void)argv;
    if (argc)
        return CMD_USAGE;
    wx_ui_say();
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "weather", "", 0, "WEATHER: Wi-Fi and the last fetch", cmd_weather },
    { "wifi", "", 0, "Wi-Fi's state (set it in ShackBox)", kit_wifi_cmd },
};

static const struct kit_page page = {
    .title = STR_NAV_DIGI_WEATHER,
    .build = wx_ui_build,
    .update = wx_ui_update,
    .back = wx_panel_back,
    .multi = wx_panel_turn,
    .closed = wx_ui_closed,             /* a fetch under way closed */
};

static void card_ready(void)
{
    hf_card_load();
    kit_wifi_card();
}

static void card_poll(void)
{
    cfg_file_poll();
    hf_card_poll();
}

const struct app_def app_def = {
    .name = "WEATHER",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = kit_wifi_start,
    .card_ready = card_ready,
    .card_poll = card_poll,         /* WEATHER.BIN read and written */
    .leaving = kit_wifi_leave,
    .switching_off = kit_wifi_off,
    .shell = &kit_page_shell,
    .page = &page,
};
