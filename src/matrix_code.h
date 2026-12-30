/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  The Matrix theme's own pieces (theme_shape.matrix): its boxes and buttons, a monitor's glass with a light along the
 *  top, and the rain of the screensaver (screen_saver.c, the same characters) as a faint backdrop where the radio draws
 *  signals. Every colour from the theme's roles, so a theme file on base Matrix can have it all in another colour.
 */

#pragma once

#include "lvgl/lvgl.h"
#include "theme.h"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Once, on the LVGL thread, before the theme is on (theme.c): the characters of the rain made small. Without it, or
 * with no memory for them, no rain is drawn */
void matrix_code_init(void);

/* A surface of the theme drawn at w x h into bgra (w * h pixels, 4 bytes each): what the image themes have a PNG for.
 * false: this theme draws none there (the screen's ground, the encoder marks) */
bool matrix_surface(theme_image_t img, int w, int h, uint8_t *bgra);

/* The rain: few characters and slow ones, a radio is looked at all day; in TX in the TX colour, more and faster. Each
 * place that shows it has its own (zeroed at first), drawn by one thread at a time. It moves on when it is drawn, so
 * it costs no picture of its own */
#define MATRIX_CELL_W 10
#define MATRIX_CELL_H 16
#define MATRIX_RAIN_W 800
#define MATRIX_RAIN_H 480

typedef struct {
    int      h;         /* the height it falls through, 0: none yet */
    bool     tx;
    uint32_t seed;
    struct {
        int16_t  head;      /* the row of its first character */
        uint8_t  len;       /* the characters after it */
        uint16_t period;    /* ms a row */
        uint32_t due;
        uint8_t  glyph[MATRIX_RAIN_H / MATRIX_CELL_H + 1];
    } col[MATRIX_RAIN_W / MATRIX_CELL_W];
} matrix_rain_t;

/* Where it is drawn: the pixel of column x, row y of the place is out[(x0 + x) * dx + (y0 + y) * dy], 0xAARRGGBB */
typedef struct {
    int       w, h;     /* the place, px (at most MATRIX_RAIN_W x MATRIX_RAIN_H: nothing drawn in a higher one) */
    bool      tx;
    uint32_t  ground;   /* 0xRRGGBB behind it: the characters are mixed into this, not into what is there */
    lv_area_t clip;     /* the columns and rows of the place that may be written */
    uint32_t *out;
    int       x0, y0, dx, dy;
} matrix_rain_view_t;

/* On to now, then its characters into the view: only their own pixels are written, what is between them stays */
void matrix_rain_draw(matrix_rain_t *r, const matrix_rain_view_t *v);

/* The rows y0 to y1 the rain as last drawn has characters in, in its character column c (px c * MATRIX_CELL_W on);
 * false: none */
bool matrix_rain_rows(const matrix_rain_t *r, int c, int *y0, int *y1);

/* theme_shape.backdrop: the rain behind the 3D waterfall's traces (waterfall_view.c), a rain of its own */
void matrix_backdrop(uint32_t *out, int dx, int dy, int w, int h, uint32_t ground, int16_t *lo, int16_t *hi);

#ifdef __cplusplus
}
#endif
