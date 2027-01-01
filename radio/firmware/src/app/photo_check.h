/* Strict single-scan photo checks shared by the WIT and YSF receivers.
 * The caller still decodes every MCU before committing a file. */
#ifndef APP_PHOTO_CHECK_H
#define APP_PHOTO_CHECK_H
#include <stdint.h>

static unsigned photo_be16(const uint8_t *p)
{
    return (unsigned)p[0] * 256u + p[1];
}

/* Limit decoding to a single 8-bit baseline scan with complete marker
 * boundaries, known geometry, bounded DQT/DHT and a terminal EOI. */
static int photo_sane(const uint8_t *p, uint32_t n, unsigned max, unsigned *pw, unsigned *ph)
{
    int comps = 0;
    unsigned width = 0, height = 0;
    if (!p || n < 16 || n > max || photo_be16(p) != 0xffd8 || photo_be16(p + n - 2) != 0xffd9)
        return 0;
    for (uint32_t i = 2; i + 4 < n - 2;) {
        if (p[i++] != 0xff)
            return 0;
        unsigned marker = p[i++], len = photo_be16(p + i);
        const uint8_t *b = p + i + 2;
        if (len <= 2 || len > n - i - 2)
            return 0;
        i += len;
        len -= 2;
        if (marker == 0xc0) {
            if (comps || len < 9 || b[0] != 8 || (b[5] != 1 && b[5] != 3) || len != 6u + b[5] * 3u)
                return 0;
            unsigned h = photo_be16(b + 1), w = photo_be16(b + 3);
            if ((w != 160 && w != 320 && w != 640) || w * 3u != h * 4u)
                return 0;
            width = w;
            height = h;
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
            if (pw) *pw = width;
            if (ph) *ph = height;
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

#endif
