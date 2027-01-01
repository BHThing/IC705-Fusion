/* A bounded, heap-free loader for the ten apps with their own screen.
 * Only the remote task touches the card. Only the GUI installs fallbacks.
 * A missing, old, partial or incompatible kit stays in built-in English.
 * The catalogue and glyph-order CRCs identify compatible data, not trust. */
#include "FreeRTOS.h"
#include "fat.h"
#include "kit_legacy.h"
#include "lang_card.h"
#include "lang_font.h"
#include "lib.h"
#include "remote.h"
#include "sd.h"

#define CHUNK 2u
#define BLOCKS (LANG_CARD_MAX / 512u + 1u)
static uint32_t lba[BLOCKS];
static uint8_t io[CHUNK * 512u] __attribute__((aligned(32)));
static uint32_t cached, cached_end;
static struct lfont_file pack;
static unsigned ready;   /* 0 pending, 1 English, 2 Chinese */
static unsigned applied; /* once only, frozen at first draw */

/* Find a bounded file. fat_map gives the start sector of each cluster. */
static int locate(const char *name, uint32_t limit, uint32_t *size, uint32_t *spc)
{
    uint32_t cluster;
    int count;

    if (!ic705_dir || fat_find_in(ic705_dir, name, 0, &cluster, size) || !*size || *size > limit)
        return 0;
    count = fat_map(cluster, *size, lba, BLOCKS, spc);
    return count > 0 && count <= (int)BLOCKS && *spc && *spc <= 128 &&
           (uint32_t)count * *spc >= (*size + 511u) / 512u;
}

/* Return valid bytes read from a sector-aligned position, 0 on error. */
static uint32_t chunk(uint32_t pos, uint32_t end, uint32_t spc)
{
    uint32_t sector = pos / 512u, n = spc - sector % spc;
    uint32_t more = end - pos, left = (more + 511u) / 512u;

    if (n > CHUNK)
        n = CHUNK;
    if (n > left)
        n = left;
    if (sd_read(lba[sector / spc] + sector % spc, n, io))
        return 0;
    return more < n * 512u ? more : n * 512u;
}

static int chinese_pack(void)
{
    uint32_t size, spc, sum = 0, pos = 0;

    if (!locate(LANG_CARD_NAME, LANG_CARD_MAX, &size, &spc) || (size != KIT_COMPACT_SIZE && size != KIT_FULL_SIZE))
        return 0;
    while (pos < size) {
        uint32_t n = chunk(pos, size, spc);
        if (!n)
            return 0;
        sum = crc32_more(sum, io, n);
        pos += n;
    }
    return (size == KIT_COMPACT_SIZE && sum == KIT_COMPACT_CRC) || (size == KIT_FULL_SIZE && sum == KIT_FULL_CRC);
}

/* A glyph descriptor or bitmap can straddle clusters. Stream the three
 * sorted runs (descriptors, Unicode values, pixels) with one small cache. */
static int span(uint32_t pos, uint32_t n, uint8_t *dst, uint32_t spc)
{
    if (pos > pack.size || n > pack.size - pos)
        return 0;
    while (n) {
        if (pos < cached || pos >= cached_end) {
            cached = pos & ~511u;
            cached_end = cached + chunk(cached, pack.size, spc);
            if (pos >= cached_end)
                return 0;
        }
        uint32_t take = cached_end - pos;
        if (take > n)
            take = n;
        memcpy(dst, io + (pos - cached), take);
        pos += take;
        dst += take;
        n -= take;
    }
    return 1;
}

static int selected(unsigned i)
{
    return kit_glyph_mask[i >> 3] & (1u << (i & 7u));
}

/* Repack only the chosen glyphs. The same lfont_make validation as the
 * main radio runs afterwards. No SD offsets or pointers reach LVGL. */
static int subset(struct lfont_face fc, uint32_t spc)
{
    char why[32];
    uint32_t header = fc.mem - fc.len, count = kit_glyph_count;
    uint32_t head = count * 8u, pixel = head + ((count * 2u + 3u) & ~3u);
    uint32_t cp = fc.at + fc.glyphs * 8u, bits = fc.at + fc.len - fc.bitmap;
    uint32_t put = 0, sum = 0, used = 0;
    uint8_t *raw;

    if (!count || count > fc.glyphs || header > kit_face_bytes || pixel > kit_face_bytes - header)
        return 0;
    raw = lfont_glyph_data(kit_face);
    for (unsigned i = 0; i < fc.glyphs; i++)
        if (selected(i)) {
            if (put >= head || !span(fc.at + 8u * i, 8, raw + put, spc))
                return 0;
            put += 8;
        }
    if (put != head)
        return 0;
    for (unsigned i = 0; i < fc.glyphs; i++) {
        uint8_t code[2];
        if (!span(cp + 2u * i, 2, code, spc))
            return 0;
        sum = crc32_more(sum, code, 2);
        if (selected(i)) {
            raw[put++] = code[0];
            raw[put++] = code[1];
        }
    }
    if (sum != KIT_GLYPH_CRC)
        return 0;
    uint32_t room = kit_face_bytes - header - pixel;
    for (unsigned i = 0; i < count; i++) {
        uint8_t *e = raw + i * 8u;
        uint32_t at = e[0] | (uint32_t)e[1] << 8 | (uint32_t)(e[2] & 15u) << 16;
        uint32_t bytes = ((uint32_t)e[4] * e[5] * fc.bpp + 7u) / 8u;
        if (e[4] > 28 || e[5] > 28 || at > fc.bitmap || bytes > fc.bitmap - at || bytes > room - used ||
            !span(bits + at, bytes, raw + pixel + used, spc))
            return 0;
        e[0] = (uint8_t)used;
        e[1] = (uint8_t)(used >> 8);
        e[2] = (uint8_t)((e[2] & 0xF0u) | (used >> 16));
        used += bytes;
    }
    fc.glyphs = (uint16_t)count;
    fc.bitmap = used;
    fc.len = pixel + used;
    fc.mem = header + fc.len;
    return !lfont_make(&fc, kit_face, why, sizeof why);
}

static int read_face(void)
{
    char why[32];
    uint32_t size, spc;

    if (!locate(LANG_FONT_NAME, LANG_CARD_MAX, &size, &spc) || size < 16 || sd_read(lba[0], 1, io) ||
        lfont_head(&pack, io, size < 512 ? size : 512, size, why, sizeof why))
        return 0;
    cached = cached_end = 0;
    for (int i = 0; i < pack.faces; i++)
        if (pack.face[i].px == 14 && pack.face[i].bpp == 2 && pack.face[i].glyphs == KIT_GLYPHS)
            return subset(pack.face[i], spc);
    return 0;
}

void kit_legacy_read(uint8_t saved)
{
    if (__atomic_load_n(&ready, __ATOMIC_ACQUIRE))
        return;
    unsigned ok = saved == LANG_SAVED_CARD && chinese_pack() && read_face();
    __atomic_store_n(&ready, ok ? 2u : 1u, __ATOMIC_RELEASE);
}

int kit_legacy_ready(void)
{
    return __atomic_load_n(&ready, __ATOMIC_ACQUIRE) != 0;
}

/* lfont_make: the first member of its memory block is the LVGL font. */
static const lv_font_t *fallback(void)
{
    return (const lv_font_t *)(const void *)kit_face;
}

extern void kit_legacy_station(const lv_font_t *) __attribute__((weak));

void kit_legacy_apply(void)
{
    if (__atomic_load_n(&applied, __ATOMIC_ACQUIRE))
        return;
    unsigned enabled = __atomic_load_n(&ready, __ATOMIC_ACQUIRE) == 2u;
    if (enabled && kit_legacy_station)
        kit_legacy_station(fallback());
    __atomic_store_n(&applied, enabled ? 2u : 1u, __ATOMIC_RELEASE);
}

int kit_zh(void)
{
    return __atomic_load_n(&applied, __ATOMIC_ACQUIRE) == 2u;
}

/* LVGL's Montserrat faces live in read-only memory. Wrap each requested
 * size, preserving ASCII metrics and the existing Latin glyphs. */
static const lv_font_t *wrap(lv_font_t *copy, const lv_font_t *original)
{
    if (!kit_zh())
        return original;
    if (!copy->fallback) {
        *copy = *original;
        copy->fallback = fallback();
    }
    return copy;
}

const lv_font_t *kit_font_14(void)
{
    static lv_font_t f;
    return wrap(&f, &lv_font_montserrat_14);
}

const lv_font_t *kit_font_20(void)
{
    static lv_font_t f;
    return wrap(&f, &lv_font_montserrat_20);
}
