/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* See the Makefile */
#include "cw_box.h"
#include "glass_over.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static int bad, done;

static void check(const char *what, bool ok) {
    done++;
    if (!ok) bad++;
    printf("%s %s\n", ok ? "PASS" : "FAIL", what);
}

/* The clock starts just before it wraps: every case crosses it */
static uint32_t t;

static cw_box_t fresh(void) {
    t = UINT32_MAX - 1500;
    return (cw_box_t){0};
}

static void box_cases(void) {
    cw_box_t b = fresh();

    check("nothing decoded: no box", !b.live && !cw_box_tick(&b, t));
    cw_box_text(&b, " \n ", t);
    check("spaces alone: no box", !b.live);
    cw_box_text(&b, "E", t += 300);
    cw_box_text(&b, "T", t += 300);
    check("two characters: not yet", !b.live);
    cw_box_text(&b, " ", t += 300);
    cw_box_text(&b, "E", t += 300);
    check("three: the box", b.live);
    check("... a clock runs for it", cw_box_tick(&b, t));

    cw_box_tuned(&b, t += 1000);
    check("a step of the dial: gone at once", !b.live && b.moving);
    check("what is decoded meanwhile is left out", !cw_box_text(&b, "CQCQ", t += 700) && !b.live);
    cw_box_tuned(&b, t += 100);
    check("the next step starts the rest again", !cw_box_text(&b, "CQ", t += 700));
    check("the dial rests: text counts", cw_box_text(&b, "CQ", t += 100) && !b.live);
    cw_box_text(&b, "D", t += 200);
    check("... and brings the box", b.live);

    check("the station listens for 15 s: it stays", cw_box_tick(&b, t += 15000) && b.live);
    cw_box_text(&b, "K", t);
    cw_box_tick(&b, t += 19999);
    check("... 20 s from its last character", b.live);
    check("nothing more: gone, and the clock stops", !cw_box_tick(&b, t += 1) && !b.live);
    cw_box_text(&b, "E", t += 100);
    check("one character after that is not enough", !b.live);

    b = fresh();
    for (int i = 0; i < 20; i++) cw_box_text(&b, "E", t += 6000);
    check("noise, a character now and then: never", !b.live);

    b = fresh();
    for (int i = 0; i < 3; i++) cw_box_text(&b, "S", t += 2500);
    check("slow Morse, 5 words a minute: the box", b.live);
}

/* LVGL's own arithmetic loses a little: within 4 of 255 */
static bool near(int a, double b) {
    return fabs(a - b) <= 4;
}

static bool over_right(lv_color_t top, lv_color_t under, lv_opa_t opa) {
    lv_color_t c  = glass_over(top, under, opa);
    double     at = opa / 255., au = under.ch.alpha / 255. * (1 - at), a = at + au;

    return near(c.ch.alpha, a * 255) && near(c.ch.red, (top.ch.red * at + under.ch.red * au) / a)
        && near(c.ch.green, (top.ch.green * at + under.ch.green * au) / a)
        && near(c.ch.blue, (top.ch.blue * at + under.ch.blue * au) / a);
}

static void glass_cases(void) {
    lv_color_t glass = {.full = 0xff041008}, hole = {.full = 0}, band = {.full = 0x33ff3e2c}, solid = {.full = 0xff20a040};
    bool       ok = true;

    check("over the waterfall alone: as see-through as asked", glass_over(glass, hole, LV_OPA_40).ch.alpha == LV_OPA_40);
    lv_color_t c = glass_over(glass, band, LV_OPA_40);
    printf("     the passband at a fifth under it: %02x %02x %02x at %d of 255\n", c.ch.red, c.ch.green, c.ch.blue, c.ch.alpha);
    check("over the passband: still see-through, no bar of red", c.ch.alpha < 140);
    c = glass_over(glass, solid, LV_OPA_40);
    check("over a solid frame (the PC's, the bars'): solid", c.ch.alpha == 255 && c.full == lv_color_mix(glass, solid, LV_OPA_40).full);
    for (int opa = 10; opa <= 250; opa += 10) {
        ok = ok && over_right(glass, band, opa) && over_right(glass, solid, opa);
    }
    check("the arithmetic of one picture over another, at every step of the fade", ok);
}

int main(void) {
    box_cases();
    glass_cases();
    printf("%d checks, %d failed\n", done, bad);
    return bad != 0;
}
