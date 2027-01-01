/* Baseline JFIF/Exif on an IC-705 Picture card, decoded by LVGL's TJpgDec.
 * A complete JPEG stays in memory up to the point of checked card commit.
 * The file the operator can later select is the original JPEG. */
#include <stddef.h>
#include <string.h>
#include "sstv_jpeg.h"
#include "photo_check.h"
#include "sstv_pic.h"
#include "st4001.h"
/* Use the real codec in the simulator too (tests/host has a stub JDEC). */
#include "../third_party/lvgl/src/libs/tjpgd/tjpgd.h"

#if JD_FORMAT != 0
#error "SSTV needs TJpgDec's RGB888 output"
#endif

struct photo_stream {
    const uint8_t *src;
    uint8_t *bmp;
    struct sstv_source *full;
    uint32_t pos, size, pixels;
};

static size_t read_image(JDEC *jd, uint8_t *dst, size_t count)
{
    struct photo_stream *s = jd->device;
    if (count > s->size - s->pos)
        count = s->size - s->pos;
    if (dst)
        memcpy(dst, s->src + s->pos, count);
    s->pos += (uint32_t)count;
    return count;
}

/* Place 4:3 into the 320 x 256 working picture. All 320 columns and
 * 240 rows of the source remain visible, with eight black rows each side. */
static int draw_block(JDEC *jd, void *data, JRECT *r)
{
    struct photo_stream *s = jd->device;
    const uint8_t *px = data;
    int factor = jd->width == 160 ? 2 : 1;
    int div = jd->width == 640 ? 2 : 1;
    if (r->right >= jd->width || r->bottom >= jd->height ||
        r->left > r->right || r->top > r->bottom)
        return 0;
    for (int y = r->top; y <= r->bottom; ++y) {
        int dy = 8 + y * factor / div;
        uint16_t *row = sstv_row(s->bmp, dy);
        uint16_t *native = s->full ? sstv_source_row(s->full, (unsigned)y) : 0;

        for (int x = r->left; x <= r->right; ++x, px += 3) {
            /* The LVGL fork emits B,G,R in memory for JD_FORMAT=0,
             * unlike upstream TJpgDec. Convert once, for both buffers. */
            uint16_t v = sstv_565(px[2], px[1], px[0]);
            int dx = x * factor / div;
            if (native)
                native[x] = v;
            row[dx] = v;
            if (factor == 2) {
                row[dx + 1] = v;
                row[SSTV_W + dx] = row[SSTV_W + dx + 1] = v;
            }
            s->pixels++;
        }
    }
    return 1;
}

int sstv_jpeg(const uint8_t *src, uint32_t size, uint8_t *bmp, struct sstv_source *full)
{
    static JDEC jd;
    static uint32_t workspace[2048];
    struct photo_stream s = { .src = src, .bmp = bmp, .size = size, .full = full };
    if (full)
        full->w = full->h = 0;
    if (!bmp || !photo_sane(src, size, ST4001_MAX, 0, 0))
        return 0;
    if (jd_prepare(&jd, read_image, workspace, sizeof workspace, &s) != JDR_OK)
        return 0;
    /* A non-interleaved scan always codes a single block per MCU
     * (T.81 A.2.3). Some grayscale encoders still mark Y as 2x2.
     * TJpgDec reserved space for at least 1x1 in jd_prepare. */
    if (jd.ncomp == 1)
        jd.msx = jd.msy = 1;
    if (full && !sstv_source_begin(full, jd.width, jd.height))
        return 0;
    sstv_bmp_blank(bmp);
    if (jd_decomp(&jd, draw_block, 0) != JDR_OK || s.pixels != (uint32_t)jd.width * jd.height) {
        if (full)
            full->w = full->h = 0;
        return 0;
    }
    return 1;
}
