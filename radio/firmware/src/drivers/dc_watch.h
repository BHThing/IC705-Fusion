/* One supervised, opt-in DC charging session after the radio rails drop.
 * Only the main application links this. See docs/FUSION-P2.zh.md. */
#ifndef DC_WATCH_H
#define DC_WATCH_H
#include <stdint.h>

enum {
    DC_WAIT_MS=120000u, DC_SESSION_MS=1800000u,
    DC_MIN_MV=11730, DC_MAX_MV=15870,    /* IC-705: 13.8 V +/- 15% */
    DC_PACK_MIN=6912, DC_PACK_STOP=8064, /* stop short of CV. No low-pack recovery */
    DC_LIMIT_MV=8128, DC_CURRENT_MA=64, DC_INPUT_MA=500
};

enum dc_end {
    DC_RUNNING=0, DC_CANCEL, DC_NO_INPUT, DC_NOT_DC, DC_NO_PACK,
    DC_HIGH_PACK, DC_TIMEOUT, DC_LOST, DC_BAD_CHIP, DC_IO, DC_FAULT,
    DC_NOT_CHARGING, DC_BAD_LIMIT, DC_TIMING
};

struct dc_watch {
    uint32_t started, last, powered;
    unsigned identified, charging, present, good, idle, measured;
    int ended;
};

/* The SD UI cannot enable this on its own. Only a physical long POWER
 * press over the confirmed screen requests it. No setting is persisted. */
void dc_request_once(void);
int dc_requested(void);
void dc_watch_run(void);
int dc_watch_begin(struct dc_watch *s, uint32_t ms);
int dc_watch_step(struct dc_watch *s, uint32_t ms, int power_pressed);
#endif
