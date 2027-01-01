/* Two short records shared by WEATHER.BIN, PROP.BIN and the band display.
 * A write is complete only after reading back the exact sealed record.
 * Only the card task accesses FAT. No references to UI-owned storage. */
#include "FreeRTOS.h"
#include "task.h"
#include "fat.h"
#include "lib.h"
#include "sd_paths.h"
#include "timeset.h"
#include "vu_ref.h"

enum { HF, VU, RECORDS };
union record { struct hf_ref hf; struct vu_ref vu; };
static union record current[RECORDS];
static const char *const files[RECORDS] = { HF_FILE, VU_FILE };
static const uint8_t sizes[RECORDS] = { sizeof(struct hf_ref), sizeof(struct vu_ref) };
static int ready, state[RECORDS];
static uint32_t sector[128];            /* fat_load can read a whole sector */

static int read_ref(int i, uint32_t dir, union record *out)
{
    uint32_t c, n;
    if (fat_find_in(dir, files[i], 0, &c, &n) ||
        (n != sizes[i] && !(i == VU && n == 140)) ||
        fat_load(c, n, (uint8_t *)sector, sizeof sector))
        return 0;
    if (i == VU && n == 140)
        return vu_upgrade(&out->vu, sector);
    memcpy(out, sector, n);
    return i == HF ? hf_valid(&out->hf) : vu_valid(&out->vu);
}

void hf_card_load(void)
{
    uint32_t dir;
    int missing = sdp_new_dir(SDP_CONFIG, &dir);
    for (int i = 0; i < RECORDS; i++) {
        union record p = {0};
        if (missing || !read_ref(i, dir, &p))
            memset(&p, 0, sizeof p);
        taskENTER_CRITICAL();
        current[i] = p;
        state[i] = 0;
        ready = i == RECORDS - 1;
        taskEXIT_CRITICAL();
    }
}

static int get(int i, void *out)
{
    int loaded;
    taskENTER_CRITICAL();
    memcpy(out, &current[i], sizes[i]);
    loaded = ready;
    taskEXIT_CRITICAL();
    return loaded;
}

int hf_ref_get(struct hf_ref *out) { return get(HF, out); }
int vu_get(struct vu_ref *out) { return get(VU, out); }

static void publish(int i, const void *p)
{
    taskENTER_CRITICAL();
    memcpy(&current[i], p, sizes[i]);
    state[i] = 2;
    taskEXIT_CRITICAL();
}

void hf_publish(const struct hf_ref *p)
{
    if (hf_valid(p))
        publish(HF, p);
}

void vu_publish(const struct vu_ref *p)
{
    if (vu_valid(p))
        publish(VU, p);
}

static int status(int i)
{
    int v;
    taskENTER_CRITICAL();
    v = state[i];
    taskEXIT_CRITICAL();
    return v;
}

int hf_card_state(void) { return status(HF); }
int vu_card_state(void) { return status(VU); }

void hf_card_poll(void)
{
    union record p, check;
    struct timeset_tm t;
    uint32_t dir;
    for (int i = 0; i < RECORDS; i++) {
        if (status(i) != 2 || !get(i, &p))
            continue;
        uint32_t utc = i == HF ? p.hf.asked :
            (p.vu.asked[0] > p.vu.asked[1] ? p.vu.asked[0] : p.vu.asked[1]);
        if (i == VU && p.vu.psk_asked > utc)
            utc = p.vu.psk_asked;
        timeset_civil(utc, &t);
        uint16_t date = (uint16_t)(((t.year - 1980) << 9) | (t.month << 5) | t.day);
        uint16_t time = (uint16_t)((t.hh << 11) | (t.mm << 5) | (t.ss >> 1));
        int ok = utc && !sdp_new_dir(SDP_CONFIG, &dir) &&
                 !fat_done(fat_write(dir, files[i], (const uint8_t *)&p, sizes[i], date, time)) &&
                 read_ref(i, dir, &check) && !memcmp(&p, &check, sizes[i]);
        taskENTER_CRITICAL();
        if (!memcmp(&current[i], &p, sizes[i]))
            state[i] = ok ? 1 : -1;
        taskEXIT_CRITICAL();
    }
}
