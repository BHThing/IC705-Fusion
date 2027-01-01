/* Baseline JFIF/Exif on an IC-705 Picture card, decoded by LVGL's TJpgDec.
 * A complete JPEG stays in memory up to the point of checked card commit.
 * The file the operator can later select is the original JPEG. */
#include <stddef.h>
#include <string.h>
#include "sstv_jpeg.h"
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

static unsigned get16(const uint8_t *p)
{
    return (unsigned)p[0] * 256u + p[1];
}

/* Limit decoding to a single 8-bit baseline scan with complete marker
 * boundaries, known geometry, bounded DQT/DHT and a terminal EOI. */
static int baseline(const uint8_t *p, uint32_t n)
{
    int comps = 0;
    if (!p || n < 16 || n > ST4001_MAX || get16(p) != 0xffd8 || get16(p + n - 2) != 0xffd9)
        return 0;
    for (uint32_t i = 2; i + 4 < n - 2;) {
        if (p[i++] != 0xff)
            return 0;
        unsigned marker = p[i++], len = get16(p + i);
        const uint8_t *b = p + i + 2;
        if (len <= 2 || len > n - i - 2)
            return 0;
        i += len;
        len -= 2;
        if (marker == 0xc0) {
            if (comps || len < 9 || b[0] != 8 || (b[5] != 1 && b[5] != 3) || len != 6u + b[5] * 3u)
                return 0;
            unsigned h = get16(b + 1), w = get16(b + 3);
            if ((w != 160 && w != 320 && w != 640) || w * 3u != h * 4u)
                return 0;
            comps = b[5];
        } else if (marker == 0xda) {
            if (!comps || b[0] != comps || len != 4u + b[0] * 2u || b[len - 3] ||
                b[len - 2] != 63 || b[len - 1] || i >= n - 2)
                return 0;
            for (; i < n - 2; ++i) {
                if (p[i] != 0xff)
                    continue;
                if (++i >= n - 2 || (p[i] && (p[i] < 0xd0 || p[i] > 0xd7)))
                    return 0;
            }
            return 1;
        } else if (marker == 0xdb) {
            if (len % 65)
                return 0;
            for (unsigned j = 0; j < len; j += 65)
                if (b[j] > 3)
                    return 0;
        } else if (marker == 0xc4) {
            for (unsigned j = 0; j < len;) {
                if (len - j < 17 || (b[j] & 0xee))
                    return 0;
                int ac = b[j++] & 0x10;
                unsigned count = 0, room = 1;
                for (int k = 0; k < 16; ++k) {
                    unsigned used = b[j++];
                    room *= 2;
                    if (used >= room)
                        return 0;
                    room -= used;
                    count += used;
                }
                if (!count || count > 256 || count > len - j)
                    return 0;
                while (count--) {
                    unsigned symbol = b[j++];
                    if (ac ? (symbol & 15) > 10 : symbol > 11)
                        return 0;
                }
            }
        } else if (marker == 0xdd) {
            if (len != 2)
                return 0;
        } else if (marker != 0xfe && (marker < 0xe0 || marker > 0xef)) {
            return 0;
        }
    }
    return 0;
}

int sstv_jpeg(const uint8_t *src, uint32_t size, uint8_t *bmp, struct sstv_source *full)
{
    static JDEC jd;
    static uint32_t workspace[2048];
    struct photo_stream s = { .src = src, .bmp = bmp, .size = size, .full = full };
    if (full)
        full->w = full->h = 0;
    if (!bmp || !baseline(src, size))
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
