/* One page at a time: eight persistent thumbnails from the card task.
 * Confirmation always names the visible files. No directory, filename or
 * deletion mask can be supplied by a network message or a CAT command. */
#include <stdint.h>
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "kit_page.h"
#include "lang.h"
#include "sd_paths.h"
#include "sstv_album.h"
#include "sstv_rx.h"
#include "theme.h"

enum { GRID, PHOTO, ASK, DELETING, PROBLEM };
enum { PHONE = 1, RECEIVED, PREVIOUS, NEXT, BACK, VIEW, USE, MULTIPLE, DELETE_KEY,
       ALL_VISIBLE, NONE_VISIBLE, PREV_PHOTO, NEXT_PHOTO, CONFIRM, CANCEL, RELOAD, TILE = 32 };
enum { ARM_MS = 650, EXPIRE_MS = 15000, NOTICE_MS = 2800 };
#define SMALL (&ui_font_semi_12)
#define MID (&ui_font_semi_14)
#define LARGE (&ui_font_bold_16)
#define TITLE (&ui_font_bold_18)
#define RIM 0x25445B
#define PAPER 0x0B1925
#define COOL 0x9DEAFF
#define MUTED 0xABC3D7
#define DESTRUCT 0xFF9385

static struct {
    lv_obj_t *root;
    lv_image_dsc_t tile[SSTV_TILES], photo;
    void (*finish)(int, int, const char *);
    int active, mode, dirty, focus, multi, from, armed, zoom_after;
    int njpg, nbmp, notice, deleted;
    unsigned id, mask, pending;
    TickType_t since, notice_at;
    struct sstv_album_page p;
} a;

static int bits(unsigned mask)
{
    int n = 0;
    for (; mask; mask &= mask-1)
        n++;
    return n;
}

static int total(void)
{
    return a.p.source == SSTV_ALBUM_PHONE ? a.njpg : a.nbmp;
}

static int ready(void)
{
    return a.p.id && a.p.id == a.id && a.p.state == SSTV_A_READY;
}

static int valid(int i)
{
    return ready() && i >= 0 && i < a.p.count && (a.p.valid & (1u << i));
}

static int page_mode(int source, int pos, int zoom)
{
    struct sstv_status s;
    sstv_rx_status(&s);
    int n = source == SSTV_ALBUM_PHONE ? s.njpg : s.n;
    if (pos >= n)
        pos = n ? n-1 : 0;
    if (pos < 0)
        pos = 0;
    unsigned id = sstv_rx_album_open(source, pos - pos % SSTV_TILES);
    if (!id)
        return 0;
    a.id = id;
    a.njpg = s.njpg;
    a.nbmp = s.n;
    a.focus = pos % SSTV_TILES;
    a.mask = a.pending = 0;
    a.multi = 0;
    a.zoom_after = zoom;
    a.mode = GRID;
    a.dirty = 1;
    sstv_rx_album_status(&a.p);
    return 1;
}

static void leave(int use)
{
    int source = use ? a.p.source : 0;
    int index = use ? a.p.first+a.focus : 0;
    const char *name = use ? a.p.item[a.focus].file.name : "";
    a.active = 0;
    lv_obj_add_flag(a.root, LV_OBJ_FLAG_HIDDEN);
    a.finish(source, index, name);
}

static void failed(void)
{
    a.mode = PROBLEM;
    a.dirty = 1;
    a.armed = 0;
    a.pending = 0;
}

static void zoom(int i)
{
    if (!valid(i))
        return;
    if (!sstv_rx_album_zoom(a.id, i)) {
        failed();
        return;
    }
    a.focus = i;
    a.mode = PHOTO;
    a.dirty = 1;
    sstv_rx_album_status(&a.p);
}

static void move(int pos, int enlarge)
{
    if (pos < 0 || pos >= total() || !ready())
        return;
    if (pos < a.p.first || pos >= a.p.first+a.p.count) {
        if (!a.multi && !page_mode(a.p.source, pos, enlarge))
            failed();
        return;
    }
    a.focus = pos - a.p.first;
    a.dirty = 1;
    if (enlarge && valid(a.focus))
        zoom(a.focus);
    else
        a.mode = GRID;
}

void sstv_album_turn(int steps)
{
    if (!a.active || !steps || !ready() || (a.mode != PHOTO && a.mode != GRID))
        return;
    if (steps > SSTV_LIST)
        steps = SSTV_LIST;
    if (steps < -SSTV_LIST)
        steps = -SSTV_LIST;
    int pos = a.p.first + a.focus + steps;
    move(pos < 0 ? 0 : pos >= total() ? total()-1 : pos, a.mode == PHOTO);
}

void sstv_album_back(void)
{
    if (!a.active || a.mode == DELETING)
        return;
    if (a.mode == ASK) {
        a.mode = a.from;
        a.armed = 0;
        a.pending = 0;
    } else if (a.mode == PHOTO) {
        a.mode = GRID;
    } else if (a.mode == GRID && a.multi) {
        a.mask = 0;
        a.multi = 0;
    } else {
        leave(0);
        return;
    }
    a.zoom_after = 0;
    a.dirty = 1;
}

static void act(lv_event_t *event)
{
    int code = (int)(intptr_t)lv_event_get_user_data(event);
    if (!a.active || a.mode == DELETING || a.dirty)
        return;
    if (code == CANCEL || code == BACK) {
        sstv_album_back();
        return;
    }
    if (a.mode == PROBLEM) {
        if (code == RELOAD && !page_mode(a.p.source, a.p.first+a.focus, 0))
            leave(0);
        return;
    }
    if (!ready())
        return;
    if (a.mode == ASK) {
        TickType_t elapsed = xTaskGetTickCount() - a.since;
        if (code != CONFIRM || !a.armed || elapsed < pdMS_TO_TICKS(ARM_MS) ||
            elapsed >= pdMS_TO_TICKS(EXPIRE_MS))
            return;
        a.armed = 0;
        if (!sstv_rx_album_delete(a.id, a.pending)) {
            failed();
            return;
        }
        a.mode = DELETING;
        sstv_rx_album_status(&a.p);
        a.dirty = 1;
        return;
    }
    int pos = a.p.first + a.focus;
    a.notice = 0;
    if (code == USE && !a.multi && valid(a.focus)) {
        leave(1);
        return;
    }
    if (code == DELETE_KEY) {
        unsigned mask = a.multi ? a.mask : 1u << a.focus;
        if (mask && !(mask & ~a.p.valid)) {
            a.from = a.mode;
            a.mode = ASK;
            a.pending = mask;
            a.armed = 0;
            a.since = xTaskGetTickCount();
        }
    } else if (a.mode == PHOTO) {
        if (code == PREV_PHOTO || code == NEXT_PHOTO)
            move(pos + (code == PREV_PHOTO ? -1 : 1), 1);
    } else if (code >= TILE && code < TILE + a.p.count) {
        int i = code-TILE;
        if (a.multi) {
            if (valid(i))
                a.mask ^= 1u << i;
        } else if (a.focus == i)
            zoom(i);
        a.focus = i;
    } else if (a.multi) {
        if (code == ALL_VISIBLE || code == NONE_VISIBLE)
            a.mask = code == ALL_VISIBLE ? a.p.valid : 0;
    } else if (code == MULTIPLE) {
        a.multi = 1;
        a.mask = 0;
    } else if (code == PHONE || code == RECEIVED) {
        if (!page_mode(code == PHONE ? SSTV_ALBUM_PHONE : SSTV_ALBUM_RX, 0, 0))
            failed();
    } else if (code == PREVIOUS || code == NEXT) {
        move(a.p.first + (code == PREVIOUS ? -SSTV_TILES : SSTV_TILES), 0);
    } else if (code == VIEW) {
        zoom(a.focus);
    }
    a.dirty = 1;
}

static void tap(lv_obj_t *obj, int id)
{
    if (id) {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(obj, ui_c(UI_PRESSED), LV_STATE_PRESSED);
        lv_obj_add_event_cb(obj, act, LV_EVENT_CLICKED, (void *)(intptr_t)id);
    }
}

static void text(lv_obj_t *box, const lv_font_t *font, uint32_t colour,
                 int x, int y, int w, int h, const char *s)
{
    lv_obj_t *label = ui_text(box, font, colour, s);
    lv_obj_set_pos(label, x, y);
    lv_obj_set_size(label, w, h);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_pad_top(label, h > font->line_height ? (h-font->line_height)/2 : 0, 0);
    lv_label_set_long_mode(label, LV_LABEL_LONG_CLIP);
    lv_obj_remove_flag(label, LV_OBJ_FLAG_CLICKABLE);
}

static void key(int id, int x, int y, int w, int h, uint32_t colour, const char *s)
{
    lv_obj_t *b = ui_box(a.root, x, y, w, h);
    int danger = colour == DESTRUCT;
    int primary = colour == UI_CYAN;
    uint32_t edge = !id ? UI_EDGE_DIM : danger ? 0x904339 : primary ? UI_CYAN : RIM;
    uint32_t fill = !id ? 0x101D2A : danger ? 0x381C22 : primary ? 0x0A3E50 : 0x132C40;
    ui_panel_style(b, 5, fill, fill, edge);
    tap(b, id);
    text(b, MID, id ? colour : UI_DIM, 0, 0, w-2, h-2, s);
}

static void photo(lv_image_dsc_t *d, const void *buf, int w, int h)
{
    memset(d, 0, sizeof *d);
    d->header.magic = LV_IMAGE_HEADER_MAGIC;
    d->header.cf = LV_COLOR_FORMAT_RGB565;
    d->header.w = w;
    d->header.h = h;
    d->header.stride = w*2;
    d->data_size = w*h*2;
    d->data = buf;
}

static void show_image(lv_obj_t *parent, lv_image_dsc_t *d, int x, int y, int scale)
{
    lv_image_cache_drop(d);
    lv_obj_t *img = lv_image_create(parent);
    lv_image_set_src(img, d);
    lv_image_set_inner_align(img, LV_IMAGE_ALIGN_TOP_LEFT);
    lv_image_set_pivot(img, 0, 0);
    lv_image_set_scale(img, scale);
    lv_image_set_antialias(img, false);
    lv_obj_set_pos(img, x, y);
    lv_obj_set_size(img, d->header.w*scale/256, d->header.h*scale/256);
    lv_obj_remove_flag(img, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
}

static void location(char *out, unsigned n, int i)
{
    lv_snprintf(out, n, "%s/%s", a.p.item[i].icom ? SDP_OLD_HOME : SDP_NEW_HOME,
                a.p.source == SSTV_ALBUM_PHONE ? SDP_D_PICTURE : SDP_D_SSTV);
}

static void grid(void)
{
    char s[80];
    int nav = !a.multi && ready();
    int phone = a.p.source == SSTV_ALBUM_PHONE;
    lv_snprintf(s, sizeof s, tr(STR_SSTV_GAL_PHONE), a.njpg);
    key(nav || phone ? PHONE : 0, 6, 3, 98, 32, phone ? UI_CYAN : MUTED, s);
    lv_snprintf(s, sizeof s, tr(STR_SSTV_GAL_RX), a.nbmp);
    key(nav || !phone ? RECEIVED : 0, 108, 3, 98, 32, !phone ? UI_CYAN : MUTED, s);
    key(nav && a.p.first ? PREVIOUS : 0, 215, 3, 46, 32, UI_FG, "<");
    lv_snprintf(s, sizeof s, "%d/%d", total() ? a.p.first/SSTV_TILES+1 : 0,
                (total()+SSTV_TILES-1)/SSTV_TILES);
    text(a.root, MID, UI_FG, 262, 3, 62, 32, s);
    key(nav && a.p.first+SSTV_TILES < total() ? NEXT : 0, 325, 3, 46, 32, UI_FG, ">");
    key(BACK, 383, 3, 91, 32, COOL, tr(STR_SSTV_GAL_BACK));

    if (!a.p.count)
        text(a.root, LARGE, MUTED, 8, 92, 464, 46, tr(STR_SSTV_GAL_EMPTY));
    for (int i = 0; i < a.p.count; ++i) {
        int picked = a.multi && (a.mask & (1u << i));
        int cur = i == a.focus;
        uint32_t edge = picked ? UI_GREEN : cur ? UI_CYAN : RIM;
        uint32_t fg = picked ? UI_GREEN : cur ? COOL : UI_FG;
        uint32_t bg = picked ? 0x0C392E : cur ? 0x073C50 : PAPER;
        lv_obj_t *b = ui_box(a.root, 6+118*(i%4), 38+83*(i/4), 114, 81);
        ui_panel_style(b, 4, bg, bg, edge);
        tap(b, TILE+i);
        if (i < a.p.ready && (a.p.valid & (1u << i)))
            show_image(b, &a.tile[i], 16, 0, 256);
        else
            text(b, SMALL, i < a.p.ready ? UI_AMBER : UI_DIM, 2, 0, 108, 61,
                 tr_id(i < a.p.ready ? STR_SSTV_GAL_BAD : STR_SSTV_GAL_LOADING));
        if (a.multi || cur) {
            lv_obj_t *flag = ui_box(b, 1, 2, 20, 19);
            ui_panel_style(flag, 4, bg, bg, edge);
            lv_snprintf(s, sizeof s, "%d", i+1);
            text(flag, SMALL, fg, 0, 0, 18, 17, a.multi ? picked ? "X" : "" : s);
        }
        text(b, SMALL, fg, 0, 63, 112, 16, a.p.item[i].file.name);
    }
    uint32_t fg = MUTED;
    if (!ready()) {
        lv_snprintf(s, sizeof s, tr(STR_SSTV_GAL_READING), a.p.ready, a.p.count);
    } else if (a.notice) {
        fg = a.notice == STR_SSTV_GAL_DELETED ? UI_GREEN : UI_AMBER;
        lv_snprintf(s, sizeof s, tr_id(a.notice), a.deleted);
    } else if (a.multi) {
        lv_snprintf(s, sizeof s, tr(STR_SSTV_GAL_COUNT), bits(a.mask));
    } else if (valid(a.focus)) {
        lv_snprintf(s, sizeof s, "%d/%d  %u KB", a.p.first+a.focus+1, total(),
                    (unsigned)((a.p.item[a.focus].file.bytes+1023u)/1024u));
    } else {
        lv_snprintf(s, sizeof s, "%s", a.p.count ? tr(STR_SSTV_GAL_BAD) : "--");
    }
    text(a.root, SMALL, fg, 3, 206, 117, 39, s);
    if (!a.multi) {
        int ok = valid(a.focus);
        key(ok ? VIEW : 0, 122, 207, 79, 38, UI_FG, tr(STR_SSTV_GAL_VIEW));
        key(ok ? USE : 0, 205, 207, 79, 38, UI_CYAN, tr(STR_SSTV_GAL_USE));
        key(ready() && a.p.valid ? MULTIPLE : 0, 288, 207, 85, 38, COOL, tr(STR_SSTV_GAL_GROUP));
        key(ok ? DELETE_KEY : 0, 379, 207, 95, 38, DESTRUCT, tr(STR_SSTV_GAL_DELETE));
    } else {
        key(ALL_VISIBLE, 122, 207, 79, 38, UI_FG, tr(STR_SSTV_GAL_PAGE));
        key(NONE_VISIBLE, 205, 207, 79, 38, UI_FG, tr(STR_SSTV_GAL_NONE));
        key(CANCEL, 288, 207, 85, 38, COOL, tr(STR_SSTV_PHONE_CANCEL));
        lv_snprintf(s, sizeof s, tr(STR_SSTV_GAL_REMOVE), bits(a.mask));
        key(a.mask ? DELETE_KEY : 0, 379, 207, 95, 38, DESTRUCT, s);
    }
}

static void enlarged(void)
{
    char s[64];
    int ok = valid(a.focus) && a.p.zoom == a.focus;
    int pos = a.p.first + a.focus;
    if (ok)
        show_image(a.root, &a.photo, 4, 4, 240);   /* 300 by 240 */
    else
        text(a.root, LARGE, MUTED, 4, 99, 300, 45, tr(STR_SSTV_GAL_LOADING));
    lv_snprintf(s, sizeof s, tr_id(a.p.source == SSTV_ALBUM_PHONE ?
                STR_SSTV_ALBUM_JPEG : STR_SSTV_ALBUM_BMP), pos+1, total());
    text(a.root, MID, COOL, 308, 4, 168, 24, s);
    text(a.root, LARGE, UI_FG, 307, 30, 170, 24, a.p.item[a.focus].file.name);
    location(s, sizeof s, a.focus);
    text(a.root, SMALL, MUTED, 307, 54, 170, 18, s);
    lv_snprintf(s, sizeof s, "%u KB", (unsigned)((a.p.item[a.focus].file.bytes+1023u)/1024u));
    text(a.root, SMALL, MUTED, 307, 72, 170, 18, s);
    key(ok && pos ? PREV_PHOTO : 0, 311, 94, 78, 33, UI_FG, "<");
    key(ok && pos+1 < total() ? NEXT_PHOTO : 0, 395, 94, 78, 33, UI_FG, ">");
    key(ok ? USE : 0, 311, 132, 162, 34, UI_CYAN, tr(STR_SSTV_GAL_USE));
    key(ok ? DELETE_KEY : 0, 311, 171, 162, 34, DESTRUCT, tr(STR_SSTV_GAL_DELETE));
    key(BACK, 311, 210, 162, 34, COOL, tr(STR_SSTV_GAL_RETURN));
}

static void confirm(void)
{
    char s[100];
    int n = bits(a.pending);
    lv_snprintf(s, sizeof s, tr(STR_SSTV_GAL_PROMPT), n);
    text(a.root, TITLE, DESTRUCT, 4, 2, 472, 27, s);
    text(a.root, MID, UI_FG, 4, 30, 472, 22, tr(STR_SSTV_GAL_WARNING));
    int k = 0;
    for (int i = 0; i < a.p.count; ++i) {
        if (!(a.pending & (1u << i)))
            continue;
        int x = n <= 4 ? 113 : 7 + (k%2)*236;
        int y = n <= 4 ? 56+(4-n)*18+k*36 : 56+(k/2)*36;
        if (n == 1) {
            show_image(a.root, &a.tile[i], 68, 61, 512);
            text(a.root, LARGE, UI_FG, 233, 85, 202, 25, a.p.item[i].file.name);
            location(s, sizeof s, i);
            text(a.root, MID, MUTED, 233, 112, 202, 22, s);
            lv_snprintf(s, sizeof s, "%u KB", (unsigned)((a.p.item[i].file.bytes+1023u)/1024u));
            text(a.root, MID, MUTED, 233, 136, 202, 22, s);
        } else {
            show_image(a.root, &a.tile[i], x+8, y+1, 128);
            text(a.root, MID, UI_FG, x+48, y, 179, 20, a.p.item[i].file.name);
            location(s, sizeof s, i);
            text(a.root, SMALL, MUTED, x+48, y+20, 179, 16, s);
        }
        ++k;
    }
    /* DELETE was on the right. A second touch there cancels, even once
     * the left-hand confirmation has armed. */
    key(a.armed ? CONFIRM : 0, 15, 204, 218, 40, DESTRUCT, tr(STR_SSTV_GAL_CONFIRM));
    key(CANCEL, 247, 204, 218, 40, UI_CYAN, tr(STR_SSTV_PHONE_CANCEL));
}

static void progress(void)
{
    char s[96];
    if (a.mode == PROBLEM) {
        lv_snprintf(s, sizeof s, tr(STR_SSTV_GAL_ERROR), bits(a.p.removed));
        text(a.root, TITLE, DESTRUCT, 5, 48, 470, 43, s);
        text(a.root, MID, UI_FG, 4, 100, 472, 51, tr(STR_SSTV_GAL_CHANGED));
        key(RELOAD, 23, 194, 210, 45, COOL, tr(STR_SSTV_GAL_REOPEN));
        key(BACK, 247, 194, 210, 45, UI_CYAN, tr(STR_SSTV_GAL_BACK));
    } else {
        lv_snprintf(s, sizeof s, tr_id(a.p.state == SSTV_A_CHECK ?
                    STR_SSTV_GAL_CHECK : STR_SSTV_GAL_PROGRESS), bits(a.p.removed), bits(a.pending));
        text(a.root, TITLE, UI_AMBER, 2, 95, 476, 53, s);
    }
}

static void notice(int id)
{
    a.notice = id;
    a.notice_at = xTaskGetTickCount();
    a.dirty = 1;
}

void sstv_album_update(void)
{
    if (!a.active)
        return;
    TickType_t now = xTaskGetTickCount();
    struct sstv_album_page p;
    sstv_rx_album_status(&p);
    if (p.id != a.id) {
        if (a.mode != PROBLEM)
            failed();
    } else if (p.state != a.p.state || p.ready != a.p.ready || p.removed != a.p.removed || a.dirty) {
        a.p = p;
        a.dirty = 1;
        if (p.state == SSTV_A_ERROR)
            failed();
        else if (p.state == SSTV_A_DONE && a.mode == DELETING) {
            a.deleted = bits(p.removed);
            if (!page_mode(p.source, p.first + a.focus, 0))
                failed();
            else
                notice(STR_SSTV_GAL_DELETED);
        } else if (ready() && a.zoom_after) {
            a.zoom_after = 0;
            zoom(a.focus);
        }
    }
    if (a.mode == ASK) {
        TickType_t elapsed = now - a.since;
        if (elapsed >= pdMS_TO_TICKS(EXPIRE_MS)) {
            sstv_album_back();
            notice(STR_SSTV_GAL_EXPIRED);
        } else if (!a.armed && elapsed >= pdMS_TO_TICKS(ARM_MS)) {
            a.armed = 1;
            a.dirty = 1;
        }
    }
    if (a.notice && xTaskGetTickCount()-a.notice_at >= pdMS_TO_TICKS(NOTICE_MS)) {
        a.notice = 0;
        a.dirty = 1;
    }
    if (!a.dirty)
        return;
    /* Only the page shown occupies LVGL heap. No object is destroyed in
     * an input callback or while its own event is still being handled. */
    lv_obj_clean(a.root);
    if (a.mode == GRID)
        grid();
    else if (a.mode == PHOTO)
        enlarged();
    else if (a.mode == ASK)
        confirm();
    else
        progress();
    a.dirty = 0;
}

void sstv_album_build(lv_obj_t *parent, void (*finish)(int, int, const char *))
{
    memset(&a, 0, sizeof a);
    a.root = ui_box(parent, 0, 0, LV_HOR_RES, LV_VER_RES-KIT_PAGE_TOP);
    lv_obj_add_flag(a.root, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_opa(a.root, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(a.root, ui_c(0x06121F), 0);
    a.finish = finish;
    for (int i = 0; i < SSTV_TILES; ++i)
        photo(&a.tile[i], sstv_rx_album_thumb(i), SSTV_TILE_W, SSTV_TILE_H);
    photo(&a.photo, sstv_rx_album_pixels(), SSTV_W, SSTV_H);
}

int sstv_album_show(int source, int index)
{
    if (a.active || !a.root || !page_mode(source, index, 0))
        return 0;
    a.active = 1;
    a.notice = 0;
    lv_obj_remove_flag(a.root, LV_OBJ_FLAG_HIDDEN);
    sstv_album_update();
    return 1;
}

int sstv_album_active(void)
{
    return a.active;
}

void sstv_album_close(void)
{
    a.active = 0;
    a.root = 0;
    for (int i = 0; i < SSTV_TILES; ++i)
        lv_image_cache_drop(&a.tile[i]);
    lv_image_cache_drop(&a.photo);
}
