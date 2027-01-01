/* Positions are readers of the saved site and live GPS only. Opt-in
 * fallback for FT8/FT4 and satellite never changes the GPS or settings. */
#ifndef APP_P2_COORD_H
#define APP_P2_COORD_H
#include "settings.h"

enum { PLACE_CAPTURE = 1, PLACE_MANUAL = 2, PLACE_FIXED = 0x5a, PLACE_SIGNATURE = 0x7051 };
enum { SITE_NONE, SITE_GPS, SITE_FIXED, SITE_SAVED, SITE_GRID };
enum { COORD_CHARS = 11 };             /* 180.000000 and NUL */

int p2_coord_parse(const char *digits, int longitude, int negative, int32_t *value);
void p2_coord_text(int32_t value, char out[COORD_CHARS]); /* unsigned magnitude */
int p2_coord_valid(int32_t lat,int32_t lon);
void p2_coord_grid(int32_t lat,int32_t lon,char grid[7]);
int p2_place_valid(const struct saved_place *p);
int p2_place_choose(const struct saved_place *saved, const struct saved_place *live,
                    struct saved_place *out);
int p2_place_live(struct saved_place *out);
int p2_place_saved(struct saved_place *out);
int p2_place_effective(struct saved_place *out);
/* Fixed if selected, otherwise fresh live position, then a saved point
 * (captured or entered). Only FT8/FT4 and satellite subscribe to this. */
int p2_operating_choose(const struct saved_place *saved,const struct saved_place *live,
                        struct saved_place *out);
int p2_place_operating(struct saved_place *out);
#endif
