/* Stand-ins for two parts of the library in the simulator, which links no
 * Rust library: the JS8 inbox (shackbox_js8.h: sbx_js8_inbox_*), always
 * empty, and the street maps behind the APRS radar (shackbox_mapfile.h),
 * no map file on the card. Their answers are the library's for that. */
#include <string.h>
#include "shackbox_js8.h"
#include "shackbox_map.h"
#include "shackbox_mapfile.h"

uint32_t sbx_js8_inbox_bytes(void) { return 16; }
int sbx_js8_inbox_init(void *mem, uint32_t len) { return !mem ? -1 : len < 16 ? -2 : 0; }
void sbx_js8_inbox_done(void *mem) { (void)mem; }
int sbx_js8_inbox_count(void *mem) { return mem ? 0 : -9; }
int sbx_js8_inbox_get(void *mem, int i, struct sbx_js8_note *out) { (void)i, (void)out; return mem ? -1 : -9; }
int sbx_js8_inbox_deliver(void *mem, int i, char *buf, uint32_t len) { (void)i, (void)buf, (void)len; return mem ? -1 : -9; }
void sbx_js8_inbox_mark(void *mem, int i) { (void)mem, (void)i; }
void sbx_js8_inbox_remove(void *mem, int i) { (void)mem, (void)i; }
void sbx_js8_inbox_clear(void *mem) { (void)mem; }
uint32_t sbx_js8_inbox_save_len(void *mem) { (void)mem; return 0; }
uint32_t sbx_js8_inbox_save(void *mem, uint8_t *buf, uint32_t len) { (void)mem, (void)buf, (void)len; return 0; }
int sbx_js8_inbox_load(void *mem, const uint8_t *buf, uint32_t len) { (void)mem, (void)buf, (void)len; return 0; }

/* nothing in the text is for the inbox */
int sbx_js8_inbox_handle(void *mem, const char *my_call, const char *text, uint32_t now_s, struct sbx_js8_action *out)
{
    (void)mem, (void)my_call, (void)text, (void)now_s, (void)out;
    return 0;
}

static int32_t centre_lat,centre_lon;
static uint32_t mpp = 60;
int sbx_map_set_view(int32_t lat_e6, int32_t lon_e6, uint32_t m_per_px, uint16_t width, uint16_t height)
{
    (void)width; (void)height;
    centre_lat = lat_e6; centre_lon = lon_e6; mpp = m_per_px;
    return 0;
}

int sbx_mapfile_open2(const struct sbx_mapsrc *src, struct sbx_mapinfo2 *info)
{
    (void)src;
    memset(info, 0, sizeof *info);
    return -1;
}

int sbx_mapfile_pick2(const struct sbx_mapinfo2 *infos, uint32_t n, int32_t lat_e6, int32_t lon_e6)
{
    (void)infos, (void)n, (void)lat_e6, (void)lon_e6;
    return -1;
}

int sbx_mapfile_draw_in(void *work, uint32_t work_len, const struct sbx_mapsrc *src, const struct sbx_mapinfo2 *info,
                        void *ctx, void (*segment)(void *ctx, uint8_t kind, int16_t x0, int16_t y0, int16_t x1, int16_t y1),
                        void (*label)(void *ctx, uint8_t kind, int16_t x, int16_t y, const uint8_t *text, uint8_t len),
                        struct sbx_mapstats *stats)
{
    (void)work, (void)work_len, (void)src, (void)info, (void)ctx, (void)segment, (void)label, (void)stats;
    return -1;
}

/* No synthetic roads or distances. For real coordinates and O7M input
 * use the simulator's shackbox-card target, linked to the host library. */
int sbx_map_get_view(int32_t *lat, int32_t *lon, uint32_t *m)
{
    if (lat) *lat = centre_lat;
    if (lon) *lon = centre_lon;
    if (m) *m = mpp;
    return 0;
}
void sbx_map_zoom_in(void) { if (mpp > 1) mpp /= 2; }
void sbx_map_zoom_out(void) { if (mpp < 32768) mpp *= 2; }
void sbx_map_pan(int16_t dx,int16_t dy) { (void)dx; (void)dy; }
int sbx_map_to_screen(int32_t lat,int32_t lon,int16_t *x,int16_t *y) { return -1; }
int sbx_map_scale_bar(uint16_t max_px,uint32_t *metres,uint16_t *px) { return -1; }
uint32_t sbx_map_distance_m(int32_t a,int32_t b,int32_t c,int32_t d) { return 0; }
uint16_t sbx_map_bearing_deg(int32_t a,int32_t b,int32_t c,int32_t d) { return 0; }
int sbx_mapfile_verify_in(void *work,uint32_t len,const struct sbx_mapsrc *src,const struct sbx_mapinfo2 *info)
{
    return -1;
}
