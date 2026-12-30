/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  OpenX6X00 - When the CW decoder's box is over the waterfall (text_panel.cpp): only while it has something to read.
 *  It goes as the dial turns and comes back once the dial rests and a few characters were decoded there, not one that
 *  noise made; and it goes again when nothing more comes. What is decoded while the dial turns is no station's: left
 *  out. Times are lv_tick_get()'s. A host test: tools/cw_box.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define CW_BOX_REST_MS  800     /* the dial rests: no step for this long */
#define CW_BOX_CHARS    3       /* characters that bring the box ... */
#define CW_BOX_GAP_MS   5000    /* ... each within this of the one before */
#define CW_BOX_QUIET_MS 20000   /* and nothing for this long takes it away: longer than between two overs */

typedef struct {
    bool     moving, live;      /* the dial turns; there is something to read */
    uint8_t  heard;             /* characters so far, live at CW_BOX_CHARS */
    uint32_t moved_at, heard_at;
} cw_box_t;

static inline void cw_box_tuned(cw_box_t *b, uint32_t now) {
    b->moving   = true;
    b->live     = false;
    b->heard    = 0;
    b->moved_at = now;
}

/* As time goes by; false: nothing more happens until the dial or the decoder does something */
static inline bool cw_box_tick(cw_box_t *b, uint32_t now) {
    if (b->moving && now - b->moved_at >= CW_BOX_REST_MS) b->moving = false;
    if (b->live && now - b->heard_at >= CW_BOX_QUIET_MS) {
        b->live  = false;
        b->heard = 0;
    }
    return b->moving || b->live;
}

/* Decoded text; false: it is to be left out */
static inline bool cw_box_text(cw_box_t *b, const char *text, uint32_t now) {
    cw_box_tick(b, now);
    if (b->moving) return false;
    for (; *text; text++) {
        if (*text == ' ' || *text == '\n') continue;
        if (!b->live && b->heard && now - b->heard_at >= CW_BOX_GAP_MS) b->heard = 0;
        b->heard_at = now;
        if (b->heard < CW_BOX_CHARS) b->heard++;
        if (b->heard >= CW_BOX_CHARS) b->live = true;
    }
    return true;
}
