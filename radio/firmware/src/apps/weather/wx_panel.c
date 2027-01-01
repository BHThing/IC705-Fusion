/* Weather at a glance. No blocking I/O in this file. The overview uses
 * the complete 480 x 272 surface. The original warning and units page is
 * one touch away and is restored under the kit's usual status bar. */
#include <string.h>
#include "gps.h"
#include "p2_coord.h"
#include "kit_page.h"
#include "wx_host.h"
#include "kit_radio.h"
#include "lang.h"
#include "settings.h"
#include "theme.h"
#include "p2.h"
#include "tz_clock.h"
#include "wx.h"
#include "wx_fetch.h"
#include "wx_panel.h"
#include "wx_scene.h"

#define BG 0x0B1826
#define FOG 0xB7C9DC
#define INK 0xF5FAFF
#define ICE 0x4fe0f6
#define ACCENT 0x0D3949
#define NAVY 0x4FE0F6
#define TABY 4
#define MAX_VALUES 46
#define MID (&p2_f14)
#define SMALL (&ui_font_semi_12)
#define BIG (&p2_f16)
#define LARGE (&p2_f18)
#define XL (&p2_f54)

static struct {
    lv_obj_t *root, *box, *detail, *row[MAX_VALUES], *refresh, *tab[3], *title[3], *icon[3], *line[3];
    lv_obj_t *canvas, *info, *update, *language, *lang_label, *vu_label, *metric[4];
    struct hf_fetch *fetch;
    struct wx_fetch *wx;
    int *dirty;
    int page, previous, i, shown, message, joined, have_site, english, offset, night, help;
    uint32_t now;
    struct vu_site site;
} d;

static const uint16_t conditions[] = {
    STR_RADIO_HF_NONE, STR_RADIO_HF_POOR, STR_RADIO_HF_FAIR, STR_RADIO_HF_GOOD
};

static const char *txt(unsigned id)
{
    return d.english ? lang_en(id) : tr_id(id);
}

static void toggle(lv_obj_t *obj, int on)
{
    if (on)
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

static const char *words(const char *text);

static void select_page(lv_event_t *e)
{
    if (d.page != WX_DETAIL)
        d.previous = d.page;
    d.page = (int)(intptr_t)lv_event_get_user_data(e);
    d.help = 0;
    d.message = 0;
    *d.dirty = 1;
}

static void details(lv_event_t *e)
{
    if (d.page == WX_LOCAL) {
        select_page(e);
        return;
    }
    d.help = !d.help;
    *d.dirty = 1;
}

const char *wx_panel_tab(void)
{
    return d.page==WX_HF ? "hf" : d.page==WX_VU ? "vu" : "local";
}

int wx_panel_back(void)
{
    if (d.help) {
        d.help = 0;
        *d.dirty = 1;
        return 1;
    }
    if (d.page != WX_DETAIL)
        return 0;
    d.page = d.previous;
    *d.dirty = 1;
    return 1;
}

void wx_panel_turn(int steps)
{
    if (!steps || d.page == WX_DETAIL || !d.dirty)
        return;
    d.help = 0;
    d.page = (d.page + (steps > 0 ? 1 : 2)) % 3;
    d.message = 0;
    *d.dirty = 1;
}

static void language(lv_event_t *e)
{
    (void)e;
    d.english = !d.english;
    *d.dirty = 1;
}

/* Re-evaluate the planner without skipping provider rate limits.
 * Only tapping on V/U can queue a request that discloses a location. */
static void refresh(lv_event_t *e)
{
    (void)e;
    int message = 0;
    if (d.help) {                      /* show consent text before any location query */
        d.help = 0;
        *d.dirty = 1;
        return;
    }
    if (!d.joined || !d.now)
        message = STR_WX_VU_LINK;
    else if (d.page == WX_VU) {
        if (!d.have_site)
            message = STR_WX_VU_POSITION;
        else if (d.fetch->pending || (hf_fetch_busy(d.fetch) && d.fetch->kind != HF_FEED))
            message = STR_WX_VU_BUSY;
        else if (!hf_request_vu(d.fetch, d.site, d.now))
            message = STR_WX_VU_PACE;
    } else if (d.page == WX_HF) {
        struct hf_ref p;
        hf_ref_get(&p);
        message = !hf_due(&p, d.now) ? STR_WX_HF_HOURLY : STR_WX_CHECKING;
    } else {
        d.wx->asked = 0;
        message = d.wx->wait_ms ? STR_WX_WITHIN_RATE : STR_WX_CHECKING;
    }
    if (message)
        wx_host_note(txt(message));
    d.message = message;
    *d.dirty = 1;
}

static lv_obj_t *button(lv_obj_t *parent, int x, int y, int w, int h, int page, lv_event_cb_t clicked)
{
    lv_obj_t *key = ui_box(parent, x, y, w, h);
    lv_obj_set_style_radius(key, h/2, 0);
    lv_obj_set_style_bg_color(key, lv_color_hex(0x235274), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(key, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_add_flag(key, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(key, clicked, LV_EVENT_CLICKED, (void *)(intptr_t)page);
    return key;
}

static lv_obj_t *label(lv_obj_t *obj, const lv_font_t *font, const char *s, int offset)
{
    lv_obj_t *l = ui_text(obj, font, INK, s);
    lv_obj_align(l, LV_ALIGN_CENTER, offset, 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

static void color(lv_obj_t *obj, uint32_t color)
{
    lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
}

static void outline(lv_obj_t *k)
{
    color(k, 0x0C3B5E);
    lv_obj_set_style_border_width(k, 1, 0);
    lv_obj_set_style_border_color(k, lv_color_hex(0x1C7894), 0);
}

void wx_panel_make(lv_obj_t *detail, int top, struct hf_fetch *fetch, struct wx_fetch *wx, int *dirty)
{
    static const int x[4] = { 6, 105, 204, 307 };
    memset(&d, 0, sizeof d);
    const char *tab = wx_host_tab();
    if (tab && !strcmp(tab,"hf"))
        d.page = WX_HF;
    else if (tab && !strcmp(tab,"vu"))
        d.page = WX_VU;
    d.previous = d.page;
    d.fetch = fetch;
    d.wx = wx;
    wx_set_translator(words);
    lv_obj_t *root = d.root = lv_obj_get_parent(detail);
    d.detail = detail;
    d.dirty = dirty;
    lv_obj_t *key = button(detail, 410, top + 155, 64, 28, WX_LOCAL, select_page);
    ui_tile_style(key, UI_TILE_NORMAL);
    label(key, MID, tr(STR_WX_SWITCH), 0);
    d.box = ui_box(root, 0, 0, 480, 272);
    color(d.box, BG);
    lv_obj_add_flag(d.box, LV_OBJ_FLAG_CLICKABLE);
    d.canvas = wx_scene_new(d.box);
    p2_box(d.box,0,0,480,45,F_TOP,0);
    p2_box(d.box,0,44,480,1,F_EDGE,0);
    lv_obj_t *tray = ui_box(d.box, x[0], TABY, x[3] - x[0], 37);
    color(tray,F_TILE);
    lv_obj_set_style_radius(tray, 8, 0);
    for (int i = 0; i < 3; i++) {
        d.tab[i] = button(d.box, x[i], TABY, x[i+1] - x[i], 37, i, select_page);
        lv_obj_set_style_radius(d.tab[i],8,0);
        d.line[i]=p2_box(d.tab[i],24,33,x[i+1]-x[i]-48,3,F_ACC,1);
        d.title[i] = label(d.tab[i], BIG, "", 12);
        d.icon[i] = wx_icon(d.tab[i], i == 2 ? 7 : 6, 7, WX_SUN + i, INK);
    }
    d.refresh = wx_icon(button(d.box, 433, 1, 45, 45, 0, refresh), 12, 12, WX_REFRESH, INK);
    d.metric[0] = wx_icon(d.box, 15, 111, WX_PIN, ICE);
    for (int i = 1; i < 4; i++)
        d.metric[i] = wx_icon(d.box, 291, 54 + 29 * (i-1), WX_WIND + i-1, INK);
    color(ui_box(d.box, 17, 235, 447, 1), 0x1E3C53);
    d.info = button(d.box, 1, 236, 418, 36, WX_DETAIL, details);
    d.update = button(d.box, 357, 194, 110, 34, 0, refresh);
    outline(d.update);
    d.vu_label = label(d.update, BIG, "", 0);
    d.language = button(d.box, 425, 239, 49, 30, lang_active() ? 0 : WX_DETAIL,
                        lang_active() ? language : select_page);
    outline(d.language);
    d.lang_label = label(d.language, MID, "", 0);
}

/* UI labels are reused between refreshes. Clip each value in its own
 * cell. The network never supplies format strings or markup. */
static void cell(lv_text_align_t align, int x, int y, int w, int h, uint32_t fg, uint32_t bg,
                 const lv_font_t *font, const char *fmt, ...)
{
    if (d.i >= MAX_VALUES)
        return;
    char line[150];
    va_list ap;
    va_start(ap, fmt);
    lv_vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    lv_obj_t *obj = d.row[d.i];
    if (!obj) {
        obj = d.row[d.i] = ui_text(d.box, font, INK, "");
        lv_label_set_long_mode(obj, LV_LABEL_LONG_CLIP);
        lv_obj_set_style_radius(obj, 4, 0);
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    }
    d.i++;
    toggle(obj, 1);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, h);
    lv_obj_set_style_text_align(obj, align, 0);
    lv_obj_set_style_pad_top(obj, h > font->line_height ? (h - font->line_height) / 2 : 0, 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(obj, bg ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_text_font(obj, font, 0);
    lv_obj_set_style_text_color(obj, lv_color_hex(fg), 0);
    if (strcmp(lv_label_get_text(obj), line))
        lv_label_set_text(obj, line);
}

#define mid(...) cell(LV_TEXT_ALIGN_CENTER, __VA_ARGS__)
#define left(...) cell(LV_TEXT_ALIGN_LEFT, __VA_ARGS__)
#define right(...) cell(LV_TEXT_ALIGN_RIGHT, __VA_ARGS__)

static void name(lv_obj_t *l, const char *s)
{
    if (strcmp(lv_label_get_text(l), s))
        lv_label_set_text(l, s);
}

static void header(const char *grid, int source, const struct saved_place *site)
{
    static const uint16_t pages[] = { STR_WX_OVERVIEW, STR_WX_HF_TAB, STR_WX_VU_TAB };
    for (int i = 0; i < 3; i++) {
        uint32_t ink = i == d.page ? NAVY : FOG;
        toggle(d.line[i],d.page==i);
        name(d.title[i], txt(pages[i]));
        lv_obj_set_style_text_color(d.title[i], lv_color_hex(ink), 0);
        wx_icon_color(d.icon[i], ink);
        if (d.page == i)
            color(d.tab[i], ACCENT);
        else
            lv_obj_set_style_bg_opa(d.tab[i], LV_OPA_TRANSP, 0);
    }
    for (int i = 0; i < 4; i++)
        toggle(d.metric[i], d.page == WX_LOCAL);
    toggle(d.update, d.page == WX_VU && !d.help);
    name(d.vu_label, txt(STR_WX_UPDATE_VU));
    name(d.lang_label, lang_active() ? d.english ? tr(STR_WX_LANGUAGE) : "EN" : "...");
    char loc[8] = "";
    if (source != SITE_NONE)
        p2_coord_grid(site->lat_e6,site->lon_e6,loc);
    for (char *p = loc; *p; ++p)
        if (*p >= 'a' && *p <= 'z')
            *p -= 32;
    mid(310, 2, 65, 21, FOG, 0, MID, "%s", *loc ? loc : d.have_site ? grid : "--");
    int zh = p2_zh() && !d.english;
    const char *origin = source==SITE_FIXED ? (zh ? "固定" : "Fixed") :
                         source==SITE_GPS ? "GPS" : d.have_site ? (zh ? "网格" : "Grid") : "--";
    mid(310,24,65,16,source==SITE_FIXED ? F_WARM : FOG,0,SMALL,"%s",origin);
    int t = d.now ? ((int)(d.now / 60 % 1440) + 1440 + d.offset/60) % 1440 : 0;
    mid(375, 3, 60, 21, INK, 0, BIG, d.now ? "%02d:%02d" : "--:--", t/60, t%60);
    mid(375, 24, 60, 16, FOG, 0, SMALL, "%s", d.offset ? txt(STR_WX_LOCAL) : "UTC");
    wx_icon_color(d.refresh, hf_fetch_busy(d.fetch) || wx_fetch_busy(d.wx) ? ICE : INK);
}

static void footer(const char *source, int warn)
{
    struct kit_rx r;
    left(17, 237, 232, 34, warn ? 0xFFC541 : FOG, 0, BIG, "%s  >", source);
    if (!kit_rx_get(KIT_RX_MAIN, &r) && r.up && r.hz) {
        right(248, 237, 104, 34, INK, 0, LARGE, "%u.%03u.%02u", (unsigned)(r.hz / 1000000u),
              (unsigned)(r.hz / 1000u % 1000u), (unsigned)(r.hz / 10u % 100u));
        mid(353, 237, 68, 34, ICE, 0, BIG, "%s", kit_mode_name(r.mode));
    } else
        right(245, 237, 165, 34, FOG, 0, BIG, "%s", txt(STR_WX_DETAIL));
}

static int width(const char *s, const lv_font_t *font)
{
    return lv_text_get_width(s, (uint32_t)strlen(s), font, 0);
}

static void main_value(const char *n, const char *unit)
{
    const lv_font_t *font = width(n, XL) <= 176 ? XL : &p2_f36;
    left(14, 52, width(n, font) + 4, 57, INK, 0, font, "%s", n);
    left(21 + width(n, font), 55, 62, 49, INK, 0, LARGE, "%s", unit);
}

static void metric(int j, const char *name, const char *value, int icon)
{
    int y = 50 + 29 * j;
    int x = icon ? 318 : 295;
    const lv_font_t *font = width(value, LARGE) > 101 ? BIG : LARGE;
    /* A three-letter bearing next to a three-digit speed can run out
     * of room in English. Fit both halves before assigning the cells. */
    int title = width(name, MID);
    if (title + width(value, font) > 457 - x)
        font = title + width(value, BIG) <= 457 - x ? BIG : MID;
    int cap = 462 - width(value, font) - x - 5;
    const lv_font_t *label = width(name, BIG) <= cap ? BIG : title <= cap ? MID : SMALL;
    left(x, y, cap > 0 ? cap : 1, 28, INK, 0, label, "%s", name);
    int w = width(value, font) + 2;
    right(462 - w, y, w, 28, INK, 0, font, "%s", value);
}
static const char *result(enum hf_status s)
{
    switch (s) {
    case HF_BAD_DATA: return txt(STR_WX_INVALID);
    case HF_NETWORK: return txt(STR_WX_UNREACHABLE);
    case HF_CERT: return txt(STR_WX_TLS_ERROR);
    case HF_RECEIVED: return txt(STR_WX_UPDATED);
    case HF_IDLE: return "";
    default: return txt(STR_WX_WORKING);
    }
}

static void solar(int period)
{
    static const char *const groups[] = { "80-40 m", "30-20 m", "17-15 m", "12-10 m" };
    static const uint32_t bg[] = { 0x112F49, 0x2A3348, 0x283D42, 0x133D50 };
    static const uint16_t names[] = { STR_WX_SOLAR_SSN, STR_WX_SOLAR_A, STR_WX_SOLAR_K };
    struct hf_ref p;
    hf_ref_get(&p);
    int fresh = hf_fresh(&p, d.now);
    int vals[] = { p.spots, p.a, p.k };
    char t[68];
    wx_scene_show(d.canvas, WX_HF, 0, 0);
    lv_snprintf(t, sizeof t, fresh ? "%u" : "--", (unsigned)p.sfi);
    main_value(t, "SFI");
    left(19, 108, 225, 28, INK, 0, BIG, "%s", txt(!d.now ? STR_WX_HF_TIME :
         fresh ? STR_WX_SOLAR_FLUX : p.updated ? STR_WX_EXPIRED : STR_WX_HF_WAIT));
    for (int j = 0; j < 3; j++) {
        lv_snprintf(t, sizeof t, fresh ? "%d" : "--", vals[j]);
        metric(j, txt(names[j]), t, 0);
    }
    left(19, 141, 50, 27, FOG, 0, BIG, "%s", txt(STR_BANDPOP_BAND));
    for (int i = 0; i < HF_GROUPS; i++) {
        int x = 70 + 99 * i;
        mid(x, 141, 91, 27, INK, 0, LARGE, "%s", groups[i]);
        for (int j = 0; j < 2; j++) {
            int v = fresh ? p.level[j][i] : HF_UNKNOWN;
            mid(x + 2, 172 + j * 31, 87, 24, hf_colour(v), bg[v], BIG,
                "%s", v ? txt(conditions[v]) : "--");
        }
    }
    for (int j = 0; j < 2; j++)
        mid(9, 172 + j * 31, 53, 24, period == j ? ICE : FOG, period == j ? 0x114460 : 0, BIG,
            "%s", txt(j ? STR_RADIO_HF_NIGHT : STR_RADIO_HF_DAY));

    const char *note = result(d.fetch->result[HF_FEED]);
    if (hf_card_state() < 0)
        note = txt(STR_WX_STORE_FAIL);
    else if (hf_card_state() == 2)
        note = txt(STR_WX_WRITING);
    else if (fresh && (!*note || d.fetch->result[HF_FEED] == HF_RECEIVED)) {
        lv_snprintf(t, sizeof t, "%s  %02u:%02uZ", txt(STR_WX_HF_CREDIT),
                    (unsigned)(p.updated / 3600u % 24u), (unsigned)(p.updated / 60u % 60u));
        footer(t, 0);
        return;
    } else if (!*note)
        note = !d.joined ? txt(STR_WX_JOIN) : txt(STR_WX_PENDING);
    lv_snprintf(t, sizeof t, "N0NBH  %s", note);
    footer(t, hf_card_state() < 0 || d.fetch->result[HF_FEED] >= HF_BAD_DATA);
}

static void nearby(void)
{
    static const char *const band[VU_COUNT] = { "50", "144", "430", "1.8", "5.3" };
    static const uint16_t titles[] = { 0, STR_WX_SPOTS, STR_WX_DX, STR_WX_LONGEST, STR_WX_GRADE, STR_WX_SOURCE };
    static const int x[7] = { 8, 68, 139, 218, 294, 379, 476 };
    struct vu_ref r;
    vu_get(&r);
    int near = d.have_site && vu_near(d.site, r.site);
    int wspr = near && vu_age_ok(&r, d.now);
    int psk = near && vu_psk_age_ok(&r, d.now);
    uint32_t last = psk && (!wspr || r.psk_observed > r.observed) ? r.psk_observed : r.observed;
    int h = near ? vu_hour(&r, d.now) : -1;
    wx_scene_show(d.canvas, WX_VU, 0, 0);

    char grad[48] = "--", age[20] = "--";
    if (h >= 0 && r.gradient[h] != VU_INVALID)
        lv_snprintf(grad, sizeof grad, "%d N/km%s", (int)r.gradient[h],
                    r.gradient[h] < -157 ? txt(STR_WX_DUCT) : "");
    if (wspr || psk)
        lv_snprintf(age, sizeof age, "%02u:%02uZ", (unsigned)(last / 3600u % 24u),
                    (unsigned)(last / 60u % 60u));
    left(12, 44, 187, 24, INK, 0, MID, "WSPR + PSK  300 km / 2 h");
    right(201, 44, 265, 24, INK, 0, MID, "Open-Meteo  %s", grad);
    for (int i = 0; i < 6; i++)
        mid(x[i], 69, x[i+1] - x[i] - 4, 20, FOG, 0x0C2C47, MID, "%s", i ? txt(titles[i]) : "MHz");
    for (int i = 0; i < VU_COUNT; i++) {
        int sample = VU_NONE, source = VU_NONE, y = 91 + i * 20;
        const struct vu_reports *b = near ? vu_best(&r, d.now, i, &sample) : 0;
        int grade = near ? vu_grade(&r, d.now, i, &source) : HF_UNKNOWN;
        mid(x[0], y, 56, 19, ICE, 0x103554, MID, "%s", band[i]);
        char count[24] = "--", pairs[32] = "--", km[16] = "--";
        if (b) {
            lv_snprintf(count, sizeof count, "%s%u", b->spots ? (sample == VU_PSK ? "P " : "W ") : "", (unsigned)b->spots);
            lv_snprintf(pairs, sizeof pairs, "%u/%u", (unsigned)b->far, (unsigned)b->pairs);
            if (b->km)
                lv_snprintf(km, sizeof km, "%u", (unsigned)b->km);
        }
        mid(x[1], y, 67, 19, INK, 0x102F4A, width(count, MID) > 65 ? SMALL : MID, "%s", count);
        mid(x[2], y, 75, 19, INK, 0x102F4A, width(pairs, MID) > 73 ? SMALL : MID, "%s", pairs);
        mid(x[3], y, 72, 19, INK, 0x102F4A, MID, "%s", km);
        mid(x[4], y, 81, 19, hf_colour(grade), 0x13384D, MID, "%s", txt(conditions[grade]));
        mid(x[5], y, 93, 19, INK, 0x102F4A, MID, "%s", source == VU_WSPR ? "WSPR" : source == VU_PSK ? "PSK" :
             source == VU_TROPO ? txt(STR_RADIO_HF_TROP) : "--");
    }
    char msg[100];
    const char *why;
    if (!d.have_site)
        why = txt(STR_WX_VU_POSITION);
    else if (d.fetch->pending || (hf_fetch_busy(d.fetch) && d.fetch->kind != HF_FEED))
        why = txt(STR_WX_VU_BUSY);
    else if (vu_card_state() == -1)
        why = txt(STR_WX_STORE_FAIL);
    else if (vu_card_state() == 2)
        why = txt(STR_WX_WRITING);
    else if (d.message == STR_WX_VU_PACE)
        why = txt(d.message);
    else if (d.fetch->result[WSPR_FEED] || d.fetch->result[METEO_FEED] || d.fetch->result[PSK_FEED]) {
        const enum hf_status *v = d.fetch->result;
        lv_snprintf(msg, sizeof msg, "WSPR %s   PSK %s   WX %s", result(v[WSPR_FEED]),
                    result(v[PSK_FEED]), result(v[METEO_FEED]));
        if (width(msg, SMALL) > 336) {
            static const char *const short_result[] = { "--", "...", "...", "...", "OK", "DATA", "NET", "TLS" };
            lv_snprintf(msg, sizeof msg, "WSPR %s   PSK %s   WX %s", short_result[v[WSPR_FEED]],
                        short_result[v[PSK_FEED]], short_result[v[METEO_FEED]]);
        }
        why = msg;
    } else if (!near || (!wspr && !psk && h < 0))
        why = txt(!d.joined || !d.now ? STR_WX_VU_LINK : STR_WX_VU_WAIT);
    else {
        lv_snprintf(msg, sizeof msg, "%s  %s", age, txt(STR_WX_VU_CACHE));
        why = msg;
    }
    left(12, 193, 340, 19, INK, 0, SMALL, "%s", why);
    left(12, 211, 340, 19, FOG, 0, SMALL, "%s", txt(STR_WX_VU_CONSENT));
    lv_snprintf(msg, sizeof msg, "WSPR + PSK   %s", txt(STR_WX_LEGEND));
    footer(msg, 0);
}
/* The same grade is also printed as text in the home-screen key.
 * Grey is always unavailable, never a negative propagation report. */
static void legend(void)
{
    static const uint16_t solar_lines[] = {
        STR_WX_HF_SCOPE, STR_WX_HF_SUN, STR_WX_HF_AGE, STR_WX_HF_SPOTS, STR_WX_HF_PATH
    };
    static const uint16_t nearby_lines[] = {
        STR_WX_VU_SCOPE, STR_WX_VU_LEGEND, STR_WX_VU_PAIRS, STR_WX_VU_METEO, STR_WX_VU_LIMIT
    };
    int hf = d.page == WX_HF;
    static const int grade[] = { HF_GOOD, HF_FAIR, HF_POOR, HF_UNKNOWN };
    const uint16_t *lines = hf ? solar_lines : nearby_lines;
    wx_scene_show(d.canvas, d.page, 0, 0);
    left(15, 47, 185, 27, INK, 0, LARGE, "%s", txt(STR_WX_LEGEND));
    right(206, 47, 258, 27, INK, 0, MID, "%s", hf ? "N0NBH" : "WSPR / PSK Reporter / Open-Meteo");
    for (int j = 0; j < 4; ++j) {
        int g = grade[j];
        mid(14 + j * 114, 78, 109, 25, g ? hf_colour(g) : 0xA7B1BE,
            0x0B2137, BIG, "%s", txt(conditions[g]));
    }
    for (int i = 0; i < 5; ++i) {
        const char *msg = txt(lines[i]);
        left(14, 108 + i * 24, 452, 24, i == 1 && !hf ? ICE : INK, i < 2 ? BG : 0,
             width(msg, MID) > 452 ? SMALL : MID, "%s", msg);
    }
    footer(txt(STR_WX_BACK), 0);
}

static const char *words(const char *text)
{
    static const struct { const char *en; uint16_t id; } index[] = {
#include "wx_conditions.inc"
        { "Sun", STR_WX_SUN }, { "Mon", STR_WX_MON }, { "Tue", STR_WX_TUE },
        { "Wed", STR_WX_WED }, { "Thu", STR_WX_THU }, { "Fri", STR_WX_FRI },
        { "Sat", STR_WX_SAT }, { "Now", STR_WX_NOW }, { "feels", STR_WX_FEELS }, { "gusts", STR_WX_GUST },
    };
    for (unsigned i = 0; i < sizeof index / sizeof index[0]; i++)
        if (!strcmp(text, index[i].en))
            return d.page == WX_DETAIL ? tr_id(index[i].id) : txt(index[i].id);
    return text;
}

const char *wx_reason(int code)
{
    static const uint16_t id[] = { STR_WX_OK, STR_WX_OFF, STR_WX_JOIN, STR_WX_VU_POSITION,
        STR_WX_UNREACHABLE, STR_WX_DONE_RATE, STR_WX_DONE_REFUSED, STR_WX_DONE_OUTSIDE,
        STR_WX_DONE_PARSE, STR_WX_EXPIRED, STR_WX_PENDING };
    return tr_id(code >= 0 && code <= SBX_WX_WHY_WAITING ? id[code] : STR_WX_PENDING);
}

const char *wx_resource(int code)
{
    static const uint16_t id[] = { STR_WX_PENDING, STR_WX_R_POINT, STR_WX_R_ALERT, STR_WX_R_FC,
        STR_WX_R_STATION, STR_WX_R_CURRENT, STR_WX_R_SCALE, STR_PROP_KP, STR_PROP_SFI,
        STR_WX_R_A, STR_WX_R_FC };
    return tr_id(code > 0 && code <= SBX_WX_RES_WORLD ? id[code] : STR_WX_PENDING);
}

static int contains(const char *text, const char *term)
{
    /* Raw English conditions are classified before translation. WMO
     * starts some of these terms with a capital, NWS also uses title case. */
    for (; *text; text++) {
        int i = 0;
        while (term[i] && (text[i] == term[i] || text[i] == term[i] - 'a' + 'A'))
            i++;
        if (!term[i])
            return 1;
    }
    return 0;
}

static int weather_sky(const char *text)
{
    if (contains(text, "snow"))
        return WX_SNOW;
    if (contains(text, "rain") || contains(text, "drizzle") ||
        contains(text, "showers") || contains(text, "thunder"))
        return WX_RAIN;
    if (contains(text, "fog"))
        return WX_HAZE;
    return contains(text, "cloud") || contains(text, "overcast") ? WX_CLOUD : WX_CLEAR;
}

static void local(void *wx, const struct sbx_wx_status *st, const char *why)
{
    struct sbx_wx_current c = {0};
    int have = st->have_current && !sbx_wx_current_in(wx, &c);
    char temp[32] = "--", wind[48] = "--", rh[40] = "--", pressure[40] = "--";
    char unit[8] = "", t[100], place[60];
    uint8_t u = sbx_wx_units_in(wx);
    wx_scene_show(d.canvas, WX_LOCAL, d.night, have ? weather_sky(c.text) : WX_CLOUD);
    if (have && c.has_temp) {
        int n = (int)c.temp_x10;
        if (n < 0)
            n = -n;
        lv_snprintf(temp, sizeof temp, "%s%d.%d", c.temp_x10 < 0 ? "-" : "", n / 10, n % 10);
        lv_snprintf(unit, sizeof unit, "°%s", sbx_wx_unit_label_in(wx, 0));
    }
    if (have && c.wind_x10 >= 0) {
        int m = (u & SBX_WX_UNIT_KMH) != 0;
        int v = m ? ((int)c.wind_x10 * 10 + 18) / 36 : (int)c.wind_x10;
        lv_snprintf(wind, sizeof wind, "%d.%d %s", v/10, v%10, m ? "m/s" : "mph");
    }
    if (have && c.rh >= 0)
        lv_snprintf(rh, sizeof rh, "%d%%", (int)c.rh);
    if (have && c.press > 0) {
        if (c.press_dec == 2)
            lv_snprintf(pressure, sizeof pressure, "%d.%02d %s", (int)c.press / 100, (int)c.press % 100,
                        sbx_wx_unit_label_in(wx, 2));
        else
            lv_snprintf(pressure, sizeof pressure, "%d %s", wx_round10(c.press), sbx_wx_unit_label_in(wx, 2));
    }
    main_value(temp, unit);
    if (st->city[0])
        lv_snprintf(place, sizeof place, "%s", st->city);
    else if (d.have_site) {
        int a = d.site.lat < 0 ? -d.site.lat : d.site.lat, b = d.site.lon < 0 ? -d.site.lon : d.site.lon;
        lv_snprintf(place, sizeof place, "%d.%d%c %d.%d%c", a / 10, a % 10, d.site.lat < 0 ? 'S' : 'N',
                    b / 10, b % 10, d.site.lon < 0 ? 'W' : 'E');
    } else
        place[0] = 0;
    const char *desc = !wx ? txt(STR_WX_NO_MEMORY) : have && c.text[0] ? words(c.text) :
                       st->reason == SBX_WX_WHY_OK ? txt(STR_WX_PENDING) : wx_reason(st->reason);
    lv_snprintf(t, sizeof t, "%s%s%s", place, place[0] ? "   " : "", desc);
    if (place[0] && width(t, MID) > 247)
        lv_snprintf(t, sizeof t, "%s %s", place, desc);
    /* Keep a long condition ahead of a redundant city label. The station
     * grid remains in the header and the detail page retains the city. */
    const char *line = width(t, SMALL) > 247 ? desc : t;
    const lv_font_t *font = width(line, BIG) <= 247 ? BIG : width(line, MID) <= 247 ? MID : SMALL;
    left(39, 107, 248, 29, INK, 0, font, "%s", line);
    lv_snprintf(t, sizeof t, "%s %s", txt(STR_WX_WIND_LABEL), c.wind_dir_name);
    metric(0, t, wind, 1);
    metric(1, txt(STR_WX_RH), rh, 1);
    metric(2, txt(STR_WX_PRESS_LABEL), pressure, 1);
    left(19, 146, 50, 26, FOG, 0, BIG, "%s", txt(STR_WX_TIME_LABEL));
    left(19, 173, 50, 26, FOG, 0, BIG, "%s", txt(STR_WX_FORE_TEMP));
    left(19, 200, 50, 26, FOG, 0, BIG, "%s", txt(STR_WX_RAIN));
    int k = 0;
    for (int i = 0; st->source == 1 && i < st->hours && k < 6; i++) {
        struct sbx_wx_hour h;
        if (sbx_wx_hour_in(wx, i, &h) || (d.now && h.time < d.now))
            continue;
        int x = 67 + k * 67;
        uint32_t z = h.time + d.offset;
        mid(x, 146, 66, 26, INK, 0, LARGE, "%02u:%02u", (unsigned)(z/3600u%24u), (unsigned)(z/60u%60u));
        mid(x, 173, 66, 26, INK, 0, LARGE, h.has_temp ? "%d°" : "--", wx_round10(h.temp_x10));
        mid(x, 200, 66, 26, ICE, 0, LARGE, h.pop >= 0 ? "%d%%" : "--", (int)h.pop);
        k++;
    }
    if (!k) {
        const char *msg = !wx ? txt(STR_WX_NO_MEMORY) : st->alerts ? txt(STR_WX_ALERT_HINT) :
                           have ? txt(STR_WX_DETAILS_HINT) : why;
        mid(72, 148, 389, 77, st->alerts ? 0xFFB660 : FOG, 0x0F2E49, width(msg, MID) > 389 ? SMALL : MID,
            "%s", msg);
    }
    int stale = !d.now || !d.joined || st->age < 0 || st->age > 10800;
    const char *s = st->alerts ? txt(STR_WX_ALERT_TITLE) :
                    d.wx->unchecked ? txt(STR_WX_UNCHECKED) : !have ? txt(STR_WX_DETAIL) :
                    stale ? txt(st->age > 10800 ? STR_WX_EXPIRED : STR_WX_CACHE_TAG) : txt(STR_WX_FOOTER);
    lv_snprintf(t, sizeof t, "%s  %s", st->source ? "Open-Meteo" : have ? "NWS" : "WX", s);
    if (have && stale && !st->alerts && !d.wx->unchecked && st->age >= 0)
        lv_snprintf(t, sizeof t, "%s  %s %u min", st->source ? "Open-Meteo" : "NWS", s,
                    (unsigned)st->age / 60u);
    footer(t, st->alerts || d.wx->unchecked || (have && st->age > 10800));
}

int wx_panel_draw(uint32_t now, void *wx, const struct sbx_wx_status *st, int joined, const char *why)
{
    char grid[7];
    struct saved_place site;
    int source=p2_place_effective(&site),fix=source != SITE_NONE;
    int offset = d.page == WX_DETAIL ? KIT_PAGE_TOP : 0;
    lv_obj_set_y(d.root, offset);
    lv_obj_set_height(d.root, 272 - offset);
    toggle(d.box, d.page != WX_DETAIL);
    toggle(d.detail, d.page == WX_DETAIL);
    if (d.page == WX_DETAIL)
        return 0;
    settings_read(offsetof(struct settings, ft8_grid), grid, sizeof grid - 1);
    grid[6] = 0;
    d.now = now;
    d.joined = joined;
    d.offset = tz_clock_known() ? tz_clock_offset_min() * 60 : 0;
    d.have_site = vu_site_of(fix, site.lat_e6, site.lon_e6, grid, &d.site);
    int period = hf_period(now, fix, site.lat_e6, site.lon_e6, grid);
    d.night = period == HF_NIGHT;
    d.i = 0;
    header(grid, source, &site);
    if (d.help)
        legend();
    else if (d.page == WX_HF)
        solar(period);
    else if (d.page == WX_VU)
        nearby();
    else
        local(wx, st, why);
    for (int i = d.i; i < d.shown; i++)
        toggle(d.row[i], 0);
    d.shown = d.i;
    return 1;
}
