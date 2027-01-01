/* Weather at a glance. Drawn once per scene change, in integer maths on
 * the radio. Gradients, the hills, the sunlit limb and the antenna are
 * procedural, with no third-party art or files needed on the card. */
#include <stdint.h>
#include "wx_scene.h"
#include "wx_host.h"

enum { W = 480, H = 141, SZ = 20 };
_Static_assert(H * W == WX_PIXELS,"scene extent");
static uint16_t *pixels;
static uint8_t icon[WX_ICONS][SZ * SZ] __attribute__((aligned(4)));
static lv_image_dsc_t alpha[WX_ICONS];
static int shown;

static int abs_i(int i) { return i < 0 ? -i : i; }
static int sq(int i) { return i * i; }
static int clamp(int x) { return x < 0 ? 0 : x > 256 ? 256 : x; }

static uint32_t blend(uint32_t a, uint32_t b, int k)
{
    uint32_t u = (uint32_t)clamp(k), v = 256 - u;
    return (((a & 0xFF00FF) * v + (b & 0xFF00FF) * u) >> 8 & 0xFF00FF) |
           (((a & 0x00FF00) * v + (b & 0x00FF00) * u) >> 8 & 0x00FF00);
}

static uint16_t rgb(uint32_t c)
{
    return (uint16_t)(((c >> 8) & 0xf800) | ((c >> 5) & 0x07e0) | ((c >> 3) & 31));
}

static uint32_t noise(int x, int y)
{
    uint32_t p = (uint32_t)x * 0x51232737u + (uint32_t)y * 0x78605DA9u;
    p = (p ^ (p >> 16)) * 0x45d9f3bu;
    return p ^ (p >> 16);
}

/* Sky and reflected light. The fall-off is elliptical. */
static void sky(int page, int night, int weather)
{
    int hf = page == WX_HF, vu = page == WX_VU;
    uint32_t top = hf ? 0x091930 : vu ? 0x061831 : night ? 0x05132D : 0x08203F;
    uint32_t base = hf ? 0x1C2840 : vu ? 0x17465C : night ? 0x1A385D : 0x165474;
    uint32_t glow = hf ? 0xF69655 : vu ? 0x4EAEB3 : night ? 0x5287AB : 0x78DCF0;
    int x0 = vu ? 217 : 239;
    int y0 = hf ? 103 : 77;
    for (int y = 0; y < H; y++) {
        uint32_t line = blend(top, base, 256 * y / H);
        for (int x = 0; x < W; x++) {
            int dx = x - x0, dy = y - y0;
            int r = sq(dx) + sq(dy);
            int k = sq(dx) + sq(dy) * (hf ? 2 : 3);
            int l = 215 * 5300 / (5300 + k);
            uint32_t c = blend(line, glow, l);
            if (night || hf || vu) {
                unsigned n = noise(x, y);
                if (!(n & 255) && y > 6 && y < 97)
                    c = blend(c, 0xA4E8FF, (n >> 8 & 127) * (256 - l) / 256);
            }
            if (!vu) {
                int radius = hf ? 31 : 15;
                int edge = sq(radius) - r;
                if (edge >= -radius) {
                    int light = 128 + (edge * 120) / radius;
                    uint32_t disk = hf ? 0xFFE6A5 : night ? 0xDAF6FD : 0xFFEB98;
                    if (night && !hf && sq(dx - 6) + sq(dy + 6) < 169)
                        light = 0;
                    c = blend(c, disk, light);
                }
                if (!hf && weather) {
                    /* A low bank of cloud, with a second layer in fog. */
                    int a = 84 + sq(dx - 29) / 135;
                    int b = 73 + sq(dx + 3) / 90;
                    int q = 81 + sq(dx + 36) / 132;
                    int cloud = a < b ? a : b;
                    if (cloud > q)
                        cloud = q;
                    c = blend(c, night ? 0x7294B0 : 0xADD7E6,
                              clamp(48 * (y - cloud + 1)) * clamp(16 * (104 - y)) / 330);
                    if (weather == WX_HAZE)
                        c = blend(c, 0xAED4DD, (y % 9 < 3 ? 136 : 74) - abs_i(90 - y) * 2);
                    if (weather == WX_RAIN && y > 52 && y < 112 && (3*x + y) % 61 < 3 && (y + x) % 17 < 6)
                        c = blend(c, 0xE2FCFF, 98);
                    if (weather == WX_SNOW && y > 40 && y < 111 && noise(x, y) % 91 == 0)
                        c = blend(c, 0xE2FCFF, 200);
                }
            }
            /* Shade the text at both edges without hiding the horizon. */
            if (hf || !vu)
                c = blend(c, 0x051735, (abs_i(dx) - 48) * 3 / 2);
            pixels[y * W + x] = rgb(c);
        }
    }
}

struct edge { int x, y; };
static const struct edge far[] = {
    {0, 100}, {85, 111}, {136, 96}, {153, 100}, {182, 87}, {193, 91},
    {206, 79}, {230, 99}, {238, 95}, {252, 103}, {278, 89}, {290, 95},
    {310, 78}, {358, 101}, {419, 82}, {480, 98}
};
static const struct edge middle[] = {
    {0, 101}, {63, 117}, {141, 100}, {159, 108}, {179, 97}, {190, 100},
    {210, 89}, {235, 113}, {260, 100}, {272, 101}, {298, 93}, {319, 97},
    {362, 85}, {480, 111}
};
static const struct edge near[] = {
    {0, 111}, {71, 124}, {153, 110}, {205, 124}, {238, 129},
    {256, 124}, {302, 105}, {364, 112}, {480, 92}
};
static const struct edge forest[] = {
    {0, 118}, {91, 131}, {181, 122}, {225, 136}, {255, 133},
    {292, 125}, {320, 120}, {390, 105}, {480, 115}
};

static void ridge(const struct edge *p, uint32_t a, uint32_t b, int layer, int dark)
{
    for (int x = 0; x < W; x++) {
        if (x >= p[1].x)
            ++p;
        int dh = p[1].y - p[0].y;
        int y0 = p[0].y + dh * (x - p[0].x) / (p[1].x - p[0].x);
        int facing = (x > 239) == (dh < 0);
        uint32_t f = facing ? a : b;
        if (!layer && facing)
            f = blend(f, 0xC6E5EB, 54);
        if (layer == 3)
            y0 -= noise(x / 2, 0) % 8;
        for (int y = y0; y < H; y++) {
            uint32_t c = f;
            if (layer <= 1) {
                int flank = (x < 239 ? x - p[0].x : p[1].x - x);
                if (y - y0 > 2 + flank / 3)
                    c = b;
                if (!layer && y < 90 && y - y0 < (facing ? 6 : 2) + (int)(noise(x, 1) & 1))
                    c = blend(c, 0xC4EAF9, facing ? 138 : 42);
            }
            if (dark)
                c = blend(c, 0x03122B, 88);
            c = blend(c, 0x03132A, abs_i(x - 239) - 12);
            pixels[y * W + x] = rgb(c);
        }
    }
}

static void limb(void)
{
    for (int x = 0; x < W; x++) {
        int dx = abs_i(x - 239);
        int h = 98 + sq(dx) / 1770;
        for (int y = h - 6; y < H; y++) {
            int k = y - h;
            uint32_t c = 0x0C2038;
            if (k < 0) {
                if (k != -5 || dx > 133)
                    continue;
                c = blend(0xFFD188, 0x374460, 45 + dx * 2);
            } else {
                c = blend(0x0B213C, 0xE99162, 195 - dx - k * 5);
                c = blend(c, 0xFFEBBA, 230 - 81 * k - dx);
                if (k > 5 && k < 25 && noise(x, y) % 73 == 0)
                    c = blend(c, 0xFFDD97, 130);
                c = blend(c, 0x06172F, abs_i(x - 239) - 20);
            }
            pixels[y*W + x] = rgb(c);
        }
    }
}

/* The V/U view gets its own horizon. */
static void tower(void)
{
    for (int y = 43; y < 119; y++) {
        for (int x = 170; x < 261; x++) {
            int dx = abs_i(215 - x), dy = y - 64;
            int r = sq(dx) + sq(dy);
            uint32_t c = 0;
            if (dx > abs_i(dy)) {
                if (abs_i(r - 121) < 20) c = 0x8EDADD;
                if (abs_i(r - 361) < 31) c = 0x62B6CA;
                if (abs_i(r - 729) < 46) c = 0x4393B0;
            }
            if (dy > 0 && (abs_i(4 * dx - dy) < 4 ||
                (dx * 4 < dy && (y % 10 == 0 || (y + x) % 12 == 0 || (y - x) % 12 == 0))))
                c = 0x071F37;
            if (r <= 13)
                c = 0xFFF0CB;
            if (c)
                pixels[y*W + x] = rgb(c);
        }
    }
}

lv_obj_t *wx_scene_new(lv_obj_t *root)
{
    pixels = wx_host_pixels();
    if (!pixels)
        return 0;
    lv_obj_t *obj = lv_canvas_create(root);
    lv_canvas_set_buffer(obj, pixels, W, H, LV_COLOR_FORMAT_RGB565);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    shown = -1;
    return obj;
}

void wx_scene_show(lv_obj_t *canvas, int page, int night, int weather)
{
    int state = page * 16 + (page == WX_LOCAL ? night * 8 + weather : 0);
    if (!canvas || state == shown)
        return;
    shown = state;
    if (page != WX_LOCAL)
        night = weather = 0;
    sky(page, night, weather);
    if (page == WX_HF)
        limb();
    else {
        ridge(far, 0x387494, 0x235376, 0, night);
        ridge(middle, 0x275674, 0x174260, 1, night);
        if (page == WX_VU)
            tower();
        ridge(near, 0x102F4A, 0x0C2745, 2, night);
        ridge(forest, 0x071B30, 0x071C32, 3, night);
    }
    lv_obj_invalidate(canvas);
}

/* Monochrome pictograms sampled at 4x4. Coordinates in quarters of a
 * pixel, centred on the icon. Used as LVGL alpha masks. */
static int ring(int d2, int r)
{
    return d2 >= sq(r - 3) && d2 < sq(r + 3);
}

static int glyph(int id, int x, int y)
{
    int a = abs_i(x), b = abs_i(y), r = sq(a) + sq(b);
    switch (id) {
    case WX_SUN:
        return ring(r, 18) || (r >= 625 && r < 1400 && (a <= 3 || b <= 3 || abs_i(a-b) <= 4));
    case WX_BEACON:
        return (a < 6 && y > -13 && y < -2) || sq(a) + sq(y + 9) < 52 ||
               (a > abs_i(y + 8) && (ring(a*a + sq(y + 8), 18) || ring(a*a + sq(y + 8), 31))) ||
               (y > -5 && y < 33 && (abs_i(a * 2 - y) < 6 || (y > 17 && y <= 22 && a < 11)));
    case WX_CREST:
        return (a > b && (ring(r, 14) || ring(r, 26))) || r < 30 ||
               (y > 2 && y < 33 && a <= 3) || (y > 27 && y < 33 && a < 17);
    case WX_REFRESH:
        return (ring(r, 29) && (x < 0 || y > 5 || y < -9)) ||
               (x >= 4 && x < 30 && y < -9 && y >= -14) ||
               (y < -10 && y > -36 && x > 23 && x <= 29);
    case WX_PIN:
        return (ring(a*a + sq(y + 10), 22) && y < 0) || a*a + sq(y + 10) < 47 ||
               (y >= 0 && y <= 35 && abs_i(5 * a + 3 * y - 100) < 17);
    case WX_WIND:
        return (x >= -34 && x < 4 && abs_i(y+11) < 3) ||
               (x >= -25 && x < 22 && abs_i(y-3) < 3) ||
               (x >= -30 && x < 4 && abs_i(y-17) < 3) ||
               ((x >= 3 || y < -17) && ring(sq(x-3) + sq(y+21), 10)) ||
               ((x >= 22 || y < -3) && ring(sq(x-22) + sq(y+7), 10)) ||
               ((x >= 4 || y > 22) && ring(sq(x-4) + sq(y-25), 8));
    case WX_HUMID:
        return (y >= -1 && ring(a*a + sq(y-10), 22)) ||
               (y < -1 && y >= -35 && abs_i(5*a - 3*y - 102) < 16) ||
               (x < -3 && y > 11 && ring(a*a + sq(y-10), 12));
    case WX_PRESSURE:
        return ring(r, 30) || (r > 340 && r < 515 && y < 5 && (a <= 3 || b <= 3 || abs_i(x-y) <= 4)) ||
               (x >= -2 && x < 17 && abs_i(x+y) < 5) || r < 36;
    default:
        return 0;
    }
}

void wx_icon_color(lv_obj_t *obj, uint32_t color)
{
    lv_obj_set_style_image_recolor(obj, lv_color_hex(color), 0);
    lv_obj_set_style_image_recolor_opa(obj, LV_OPA_COVER, 0);
}

lv_obj_t *wx_icon(lv_obj_t *parent, int x, int y, int id, uint32_t color)
{
    lv_image_dsc_t *d = &alpha[id];
    if (!d->data) {
        for (int j = 0; j < SZ * SZ; j++) {
            int n = 0;
            for (int k = 0; k < 16; k++)
                n += glyph(id, (j%SZ - 10)*4 + k%4, (j/SZ - 10)*4 + k/4);
            icon[id][j] = (uint8_t)((255*n + 8)/16);
        }
        d->header.magic = LV_IMAGE_HEADER_MAGIC;
        d->header.cf = LV_COLOR_FORMAT_A8;
        d->header.w = d->header.h = d->header.stride = SZ;
        d->data_size = sizeof icon[id];
        d->data = icon[id];
    }
    lv_obj_t *obj = lv_image_create(parent);
    lv_image_set_src(obj, d);
    lv_obj_set_pos(obj, x, y);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    wx_icon_color(obj, color);
    return obj;
}
