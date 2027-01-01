/* MAP.BIN's map state and rendering (map_render.c): the offline street map
 * from the card (crates/mapfile) drawn through the window (crates/aprs
 * map geometry) into the app's own RGB565 frame buffer, with the heard
 * stations (STATIONS.CSV, world_st.h) as dots, the operator's own place as
 * a cross, and the scale bar; and the distance and bearing from our place
 * to the station in focus (or the map centre).
 *
 * One task touches the window and the card (the remote task, the card's
 * owner): map_render_scan_files, map_render_poll and the intent setters
 * run there. The GUI task only reads the frame buffer and the readout
 * (map_render_fb, map_render_read) and posts intents (the pan, the zoom,
 * the recentre, the focus), which the poll applies. Receive only: nothing
 * here keys the radio or touches transmit.
 *
 * No heap (an app has none of ShackBox's): the frame buffer and the work
 * area are the app's own static memory. A missing, empty or damaged map
 * file is a plain message in the readout, never a crash or an empty page. */
#ifndef MAP_RENDER_H
#define MAP_RENDER_H

#include <stdint.h>
#include "world_st.h"

#define MAP_W 384                       /* the map canvas, pixels */
#define MAP_H 240
#define MAP_FILES 8                     /* \SHACKBOX\MAPS\*.O7M opened at once */
#define MAP_WORK 8192                   /* mapfile's lent read-ahead (>= 1280) */
#define MAP_READ_CAP 80                 /* the readout texts' room */

/* the readout the GUI shows (copied out under a critical section) */
#define MAP_SPOTS 14
struct map_spot { int16_t x,y; char call[WST_CALL],tag[6];uint8_t focused; };
struct map_read {
    int32_t lat,lon;
    uint8_t follow,count;
    struct map_spot spots[MAP_SPOTS];
    uint32_t gen;                       /* moves on with every render */
    char status[MAP_READ_CAP];          /* "No map on the card", "RI.O7M", "map damaged" ... */
    char scale[24];                     /* the scale bar's length, "5 km" */
    int16_t scale_px;                   /* its length in pixels (0: none) */
    char focus[64];                     /* "W1ABC  12.3 km  045 NE", or "" */
    char credit[48];                    /* "(c) OpenStreetMap contributors" */
    int zoom_pct;                       /* a rough zoom readout: m per pixel */
    uint8_t have_me;                    /* our own place is known */
    uint8_t has_map;                    /* a street map covers the centre */
};

/* main()/start: clear the state and the frame buffer */
void map_render_init(void);
/* SD owner only. Supply MAP_W * MAP_H pixels, or NULL to detach after
 * the GUI has destroyed the canvas and the last poll has returned. */
void map_render_attach(uint16_t *pixels);
void map_render_full(uint16_t *pixels,int w,int h);
void map_render_restore(int32_t lat,int32_t lon,unsigned mpp,int follow,const char *focus);
void map_render_pick(const char *call);
/* the remote task: our own place (from the GPS, or the grid), or none */
void map_render_set_me(int have, int32_t lat_e6, int32_t lon_e6);
/* the remote task: the station list the app loaded from STATIONS.CSV
 * (kept by the app; read here, not copied) */
void map_render_set_stations(const struct wst_list *list);
/* the remote task: open \SHACKBOX\MAPS\*.O7M (header and index only);
 * the count opened. Verifies a file new since the last scan in the
 * background (map_render_poll does one file a pass). */
int map_render_scan_files(void);
/* the remote task, every pass: apply the GUI's intents to the window,
 * render if anything changed, verify one not-yet-checked file, and refill
 * the readout. @now_s: seconds, for fading the stations. */
void map_render_poll(uint32_t now_s);
/* Integrated UI: verify only the tiles actually used for a frame. An EXIT
 * can stop a lengthy card read at a sector boundary. No LVGL on this task. */
void map_render_visible(uint32_t now_s);
void map_render_cancel(void);

/* any task: the GUI's intents (applied by the next poll) */
void map_render_pan(int dx, int dy);    /* drag the map by pixels */
void map_render_zoom(int dir);          /* +1 in (closer), -1 out */
void map_render_recentre(void);         /* back to our own place */
void map_render_focus(int delta);       /* step the station in focus */

/* the GUI task: the frame buffer (MAP_W x MAP_H RGB565) and the readout */
const uint16_t *map_render_fb(void);
uint32_t map_render_gen(void);
void map_render_read(struct map_read *out);

/* for the console ("map"): a one-line state */
int map_render_file_count(void);

#endif
