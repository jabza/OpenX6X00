/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  The Matrix theme's own pieces (matrix_code.h). Nothing here is a picture from anywhere: the characters are the
 *  screensaver's font (fonts/matrix_20.c), the rest is drawn.
 */
#include "matrix_code.h"

#include "screen_saver.h"

#include <stdlib.h>
#include <string.h>

#define CW MATRIX_CELL_W
#define CH MATRIX_CELL_H

/* The characters small, column after column (the radio's pictures are written so), from the screensaver's 16 x 24.
 * Made once and kept: another thread may be drawing with them (the 3D waterfall's) */
static const uint8_t *small;    /* glyphs * CW * CH coverages */
static int            glyphs;

void matrix_code_init(void) {
    int            n;
    const uint8_t *big = screen_saver_glyphs(&n);
    uint8_t       *s;

    if (__atomic_load_n(&small, __ATOMIC_ACQUIRE) || !big || n <= 0 || n > 255) return;
    s = malloc((size_t)n * CW * CH);
    if (!s) return;
    for (int g = 0; g < n; g++) {
        const uint8_t *src = big + g * SAVER_CELL_W * SAVER_CELL_H;

        for (int x = 0; x < CW; x++) {
            for (int y = 0; y < CH; y++) {
                /* the mean of what is under the small pixel, a little stronger: thin strokes stay strokes */
                float x0 = x * (float)SAVER_CELL_W / CW, x1 = x0 + (float)SAVER_CELL_W / CW;
                float y0 = y * (float)SAVER_CELL_H / CH, y1 = y0 + (float)SAVER_CELL_H / CH, sum = 0, area = 0;

                for (int v = (int)y0; v < SAVER_CELL_H && v < y1; v++) {
                    for (int u = (int)x0; u < SAVER_CELL_W && u < x1; u++) {
                        float a = (LV_MIN(x1, u + 1) - LV_MAX(x0, u)) * (LV_MIN(y1, v + 1) - LV_MAX(y0, v));

                        sum += a * src[v * SAVER_CELL_W + u];
                        area += a;
                    }
                }
                sum = area > 0 ? sum / area * 1.35f : 0;
                s[(g * CW + x) * CH + y] = sum > 255 ? 255 : (uint8_t)sum;
            }
        }
    }
    glyphs = n;
    __atomic_store_n(&small, s, __ATOMIC_RELEASE);
}

static uint32_t mix(uint32_t under, uint32_t over, int a) {     /* 0xRRGGBB, a 0..255 */
    uint32_t rb = ((under & 0xff00ff) * (255 - a) + (over & 0xff00ff) * a + 0x800080) >> 8 & 0xff00ff;
    uint32_t g  = ((under & 0x00ff00) * (255 - a) + (over & 0x00ff00) * a + 0x008000) >> 8 & 0x00ff00;

    return rb | g;
}

/* ---- The boxes and the buttons, drawn once ---- */

/* A monitor's glass: the fill from top to bottom, every other line of it darker (scan lines), a line around it whose
 * upper edge is lit from the left */
static void panel(uint32_t *px, int w, int h, theme_color_t top, theme_color_t bottom, theme_color_t line) {
    uint32_t a = theme_hex(top), b = theme_hex(bottom), l = theme_hex(line), glow = theme_hex(TC_saver);

    for (int y = 0; y < h; y++) {
        uint32_t c = mix(mix(a, b, h > 1 ? y * 255 / (h - 1) : 0), 0x000000, y & 1 ? 70 : 0);

        for (int x = 0; x < w; x++) {
            bool edge = !x || !y || x == w - 1 || y == h - 1;

            px[y * w + x] = edge ? l : c;
        }
    }
    for (int x = 0; x < w * 2 / 5; x++) {
        int k = 200 - 200 * x / (w * 2 / 5);

        px[x] = mix(l, glow, k);
        if (h > 24) px[w + x] = mix(px[w + x], glow, k / 5);    /* its shine under it */
    }
    for (int y = 0; y < LV_MIN(h, 14); y++) px[y * w] = mix(l, glow, 200 - 200 * y / 14);
}

/* A light inside the edge, n px deep: the button that is on */
static void inner_glow(uint32_t *px, int w, int h, int n, uint32_t c, int strength) {
    for (int y = 1; y < h - 1; y++) {
        for (int x = 1; x < w - 1; x++) {
            int d = LV_MIN(LV_MIN(x, w - 1 - x), LV_MIN(y, h - 1 - y));

            if (d <= n) px[y * w + x] = mix(px[y * w + x], c, strength * (n + 1 - d) / n);
        }
    }
}

bool matrix_surface(theme_image_t img, int w, int h, uint8_t *bgra) {
    uint32_t *px = (uint32_t *)bgra;

    switch (img) {
        case TI_bar:
            panel(px, w, h, TC_bar, TC_bar_grad, TC_bar_border);
            break;
        case TI_strip:
            panel(px, w, h, TC_strip, TC_strip_grad, TC_strip_border);
            break;
        case TI_dialog:
            panel(px, w, h, TC_dialog, TC_dialog_grad, TC_dialog_border);
            break;
        case TI_btn:
            panel(px, w, h, TC_btn, TC_btn_grad, TC_btn_border);
            break;
        case TI_btn_active:
            panel(px, w, h, TC_btn_active, TC_btn_active_grad, TC_btn_active_border);
            inner_glow(px, w, h, 6, theme_hex(TC_saver), 90);
            for (int x = 0; x < w; x++) px[x] = theme_hex(TC_btn_active_border);
            for (int y = 0; y < h; y++) px[y * w] = theme_hex(TC_btn_active_border);
            break;
        case TI_btn_page:
            panel(px, w, h, TC_btn_page, TC_btn_page, TC_btn_active_border);
            break;
        case TI_btn_off:
            for (int i = 0; i < w * h; i++) {
                int x = i % w, y = i / w;

                px[i] = theme_hex(!x || !y || x == w - 1 || y == h - 1 ? TC_btn_off_border : TC_btn_grad);
            }
            break;
        default:
            return false;
    }
    for (int i = 0; i < w * h; i++) px[i] |= 0xff000000u;
    return true;
}

/* ---- The rain ---- */

#define COLS (MATRIX_RAIN_W / CW)
#define ROWS (MATRIX_RAIN_H / CH + 1)

static uint32_t rnd(matrix_rain_t *r, uint32_t n) {
    uint32_t s = r->seed ? r->seed : 0x1D872B41u;

    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    r->seed = s;
    return s % n;
}

/* RX: about one column in five has a drop, a short one, a row of it every 0.15 to 0.4 s. TX: more of them, longer and
 * faster */
static void drop_new(matrix_rain_t *r, int c, uint32_t now, int rows, bool first) {
    int gap = rows * (r->tx ? 1 : 7), len = r->tx ? 4 + (int)rnd(r, rows) : 3 + (int)rnd(r, rows / 2 + 1);

    r->col[c].len    = (uint8_t)len;
    r->col[c].head   = (int16_t)(first ? (int)rnd(r, gap + rows + len) - gap : -(int)rnd(r, gap));
    r->col[c].period = (uint16_t)(r->tx ? 90 + rnd(r, 190) : 150 + rnd(r, 250));
    r->col[c].due    = now + rnd(r, r->col[c].period);
    for (int i = 0; i < ROWS && first; i++) r->col[c].glyph[i] = (uint8_t)rnd(r, glyphs);
}

static void fall(matrix_rain_t *r, int h, bool tx) {
    uint32_t now = lv_tick_get();
    int      rows = LV_MIN(h / CH + 1, ROWS);
    bool     all = h != r->h || tx != r->tx;    /* another place, or PTT: the other rain at once */

    r->h  = h;
    r->tx = tx;
    for (int c = 0; c < COLS; c++) {
        if (all) drop_new(r, c, now, rows, true);
        if ((int32_t)(now - r->col[c].due) > 2000) r->col[c].due = now;     /* not drawn for a while: on from here */
        for (; (int32_t)(now - r->col[c].due) >= 0; r->col[c].due += r->col[c].period) {
            r->col[c].head++;
            if (r->col[c].head >= 0 && r->col[c].head < rows) r->col[c].glyph[r->col[c].head] = (uint8_t)rnd(r, glyphs);
            if (!rnd(r, 4)) r->col[c].glyph[rnd(r, rows)] = (uint8_t)rnd(r, glyphs);
        }
        if (r->col[c].head - r->col[c].len >= rows) drop_new(r, c, now, rows, false);
    }
}

#define LEVELS 8            /* of a character: 1 at the end of a drop .. 7 its first */
#define SHADES 16           /* of a character's edge */

void matrix_rain_draw(matrix_rain_t *r, const matrix_rain_view_t *v) {
    const uint8_t *sm = __atomic_load_n(&small, __ATOMIC_ACQUIRE);
    uint32_t       tab[LEVELS][SHADES], rain = theme_hex(v->tx ? TC_tx : TC_saver);
    lv_area_t      c = v->clip;

    if (!sm || v->w <= 0 || v->h <= 0 || v->h > MATRIX_RAIN_H) return;
    fall(r, v->h, v->tx);
    for (int l = 1; l < LEVELS; l++) {
        for (int a = 1; a < SHADES; a++) {
            tab[l][a] = 0xff000000u | mix(v->ground, rain, a * 255 / (SHADES - 1) * l * (v->tx ? 13 : 9) / 255);
        }
    }
    c.x1 = LV_MAX(c.x1, 0);
    c.y1 = LV_MAX(c.y1, 0);
    c.x2 = LV_MIN(c.x2, LV_MIN(v->w, MATRIX_RAIN_W) - 1);
    c.y2 = LV_MIN(c.y2, v->h - 1);
    for (int col = c.x1 / CW; col * CW <= c.x2; col++) {
        int head = r->col[col].head, len = r->col[col].len;

        for (int row = LV_MAX(c.y1 / CH, head - len + 1); row <= LV_MIN(c.y2 / CH, head); row++) {
            int            b = head - row, l = b ? 1 + (LEVELS - 3) * (len - b) / len : LEVELS - 1;
            const uint8_t *g = sm + r->col[col].glyph[row] * CW * CH;

            for (int x = LV_MAX(col * CW, c.x1); x <= LV_MIN(col * CW + CW - 1, c.x2); x++) {
                int       ya = LV_MAX(row * CH, c.y1), yb = LV_MIN(row * CH + CH - 1, c.y2);
                uint32_t *o = v->out + (v->x0 + x) * v->dx + (v->y0 + ya) * v->dy;

                for (int y = ya; y <= yb; y++, o += v->dy) {
                    int a = g[(x - col * CW) * CH + y - row * CH] >> 4;

                    if (a) *o = tab[l][a];
                }
            }
        }
    }
}

bool matrix_rain_rows(const matrix_rain_t *r, int c, int *y0, int *y1) {
    if (c < 0 || c >= COLS || r->h <= 0) return false;
    *y0 = LV_MAX((r->col[c].head - r->col[c].len + 1) * CH, 0);
    *y1 = LV_MIN(r->col[c].head * CH + CH - 1, r->h - 1);
    return *y0 <= *y1;
}

void matrix_backdrop(uint32_t *out, int dx, int dy, int w, int h, uint32_t ground, int16_t *lo, int16_t *hi) {
    static matrix_rain_t rain;      /* of the one thread that draws the 3D picture */
    matrix_rain_view_t   v = {.w = w, .h = h, .ground = ground, .clip = {0, 0, w - 1, h - 1}, .out = out, .dx = dx, .dy = dy};
    int                  y0, y1;

    if (w <= 0 || h <= 0 || h > MATRIX_RAIN_H || !__atomic_load_n(&small, __ATOMIC_ACQUIRE)) return;
    matrix_rain_draw(&rain, &v);
    for (int c = 0; c < COLS && c * CW < w; c++) {
        if (!matrix_rain_rows(&rain, c, &y0, &y1)) continue;
        for (int x = c * CW; x < LV_MIN(c * CW + CW, w); x++) {
            if (y0 < lo[x]) lo[x] = (int16_t)y0;
            if (y1 > hi[x]) hi[x] = (int16_t)y1;
        }
    }
}
