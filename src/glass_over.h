/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  OpenX6X00 - A pixel over what the frame has there, for boxes copied into it (text_panel.cpp). On the X6200 and the
 *  X6100 the waterfall is a picture of its own under the frame, which is see-through there and has only what lies on
 *  it: the passband at a fifth, say. lv_color_mix() alone made that whole: the box dark over no waterfall, and the
 *  passband a solid bar of red. A host test: tools/cw_box.
 */

#pragma once

#include "lvgl/lvgl.h"

static inline lv_color_t glass_over(lv_color_t top, lv_color_t under, lv_opa_t opa) {
    lv_color_t c;
    lv_opa_t   a;

    lv_color_mix_with_alpha(under, under.ch.alpha, top, opa, &c, &a);
    c.ch.alpha = a;
    return c;
}
