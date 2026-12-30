/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  OpenX6X00 - host test of the X6200's second MFK ring on a control of a window (src/ring_set.c). The real ring_set.c
 *  on the PC build's LVGL and its real widgets, as Settings makes them.
 *
 *  Up to v0.3.17.5 that ring did nothing in a window: its key went to the control under the cursor, which knew no such
 *  key. A value was changed with the other ring only, after a press of the knob on the control.
 *
 *  The cases:
 *  - a switch: clockwise on, the other way off, its handler called once for each change and not for a click that
 *    changes nothing (on, and turned clockwise again);
 *  - a slider: a step a click, stopped at both ends without a call; one with two knobs (the backlight's): the knob a
 *    press has chosen, the right one at first, neither past the other;
 *  - a number box: the step of its digit, stopped at both ends of its range without a call;
 *  - a dropdown: the next and the previous choice, stopped at the first and the last, the handler given the new
 *    choice; its list open (the knob pressed first): the bar moves, nothing is chosen until the press;
 *  - a disabled control, a button, a label and no control at all: not taken, the click is the caller's.
 */

#include "lvgl/lvgl.h"
#include "ring_set.h"

#include <stdio.h>
#include <string.h>

static int fails, checks;

static void check(bool ok, const char *what) {
    checks++;
    if (!ok) {
        fails++;
        printf("FAIL %s\n", what);
    }
}

/* LVGL's clock: still, nothing here waits. With both defined here the library's lv_hal_tick.o is not linked */
uint32_t lv_tick_get(void) {
    return 1000;
}

uint32_t lv_tick_elaps(uint32_t prev_tick) {
    return 1000 - prev_tick;
}

static void flush(lv_disp_drv_t *d, const lv_area_t *a, lv_color_t *px) {
    (void)a; (void)px;
    lv_disp_flush_ready(d);
}

static void display(void) {
    static lv_disp_draw_buf_t draw_buf;
    static lv_disp_drv_t      drv;
    static lv_color_t         px[800 * 40];

    lv_init();
    lv_disp_draw_buf_init(&draw_buf, px, NULL, 800 * 40);
    lv_disp_drv_init(&drv);
    drv.hor_res  = 800;
    drv.ver_res  = 480;
    drv.flush_cb = flush;
    drv.draw_buf = &draw_buf;
    lv_disp_drv_register(&drv);
}

static int      calls;      /* VALUE_CHANGED handlers run */
static uint32_t given;      /* what the dropdown's was given */

static void changed_cb(lv_event_t *e) {
    calls++;
    if (lv_event_get_param(e)) given = *(uint32_t *)lv_event_get_param(e);
}

/* The clicks one after the other: true when every one was taken */
static bool turn(lv_obj_t *obj, int dir, int n) {
    bool all = true;

    while (n-- > 0) all = ring_set(obj, dir) && all;
    return all;
}

int main(void) {
    display();

    lv_obj_t *scr = lv_scr_act();

    /* a switch */
    lv_obj_t *sw = lv_switch_create(scr);

    lv_obj_add_event_cb(sw, changed_cb, LV_EVENT_VALUE_CHANGED, NULL);
    calls = 0;
    check(ring_set(sw, 1) && lv_obj_has_state(sw, LV_STATE_CHECKED) && calls == 1, "switch: clockwise turns it on");
    check(ring_set(sw, 1) && lv_obj_has_state(sw, LV_STATE_CHECKED) && calls == 1, "on already: taken, nothing called");
    check(ring_set(sw, -1) && !lv_obj_has_state(sw, LV_STATE_CHECKED) && calls == 2, "the other way turns it off");
    check(ring_set(sw, -1) && !lv_obj_has_state(sw, LV_STATE_CHECKED) && calls == 2, "off already: nothing called");
    check(turn(sw, 1, 1) && turn(sw, -1, 1) && turn(sw, 1, 1) && lv_obj_has_state(sw, LV_STATE_CHECKED) && calls == 5,
          "on, off, on: three calls");

    /* a slider, 0 to 10, on 9 */
    lv_obj_t *sl = lv_slider_create(scr);

    lv_slider_set_range(sl, 0, 10);
    lv_slider_set_value(sl, 9, LV_ANIM_OFF);
    lv_obj_add_event_cb(sl, changed_cb, LV_EVENT_VALUE_CHANGED, NULL);
    calls = 0;
    check(ring_set(sl, 1) && lv_slider_get_value(sl) == 10 && calls == 1, "slider: a step up");
    check(turn(sl, 1, 3) && lv_slider_get_value(sl) == 10 && calls == 1, "at its top: stays, nothing called");
    check(turn(sl, -1, 4) && lv_slider_get_value(sl) == 6 && calls == 5, "four clicks down: four steps, four calls");
    check(turn(sl, -1, 20) && lv_slider_get_value(sl) == 0 && calls == 11, "to its bottom and no further");

    /* a slider with two knobs, as the backlight's: 2 and 6 of 0 to 9 */
    lv_obj_t *rs = lv_slider_create(scr);

    lv_slider_set_mode(rs, LV_SLIDER_MODE_RANGE);
    lv_slider_set_range(rs, 0, 9);
    lv_slider_set_value(rs, 6, LV_ANIM_OFF);
    lv_slider_set_left_value(rs, 2, LV_ANIM_OFF);
    lv_obj_add_event_cb(rs, changed_cb, LV_EVENT_VALUE_CHANGED, NULL);
    calls = 0;
    check(turn(rs, 1, 2) && lv_slider_get_value(rs) == 8 && lv_slider_get_left_value(rs) == 2 && calls == 2,
          "two knobs: the right one first");
    check(turn(rs, -1, 9) && lv_slider_get_value(rs) == 2 && lv_slider_get_left_value(rs) == 2 && calls == 8,
          "down to the left knob and not past it");
    ((lv_slider_t *)rs)->left_knob_focus = 1;       /* what a press of the knob on it does */
    check(turn(rs, -1, 1) && lv_slider_get_left_value(rs) == 1 && lv_slider_get_value(rs) == 2 && calls == 9,
          "the left knob chosen: that one");
    check(turn(rs, 1, 5) && lv_slider_get_left_value(rs) == 2 && lv_slider_get_value(rs) == 2 && calls == 10,
          "up to the right knob and not past it");

    /* a number box as Settings' (row_spin()): 0 to 120, three digits, on 118 */
    lv_obj_t *sb = lv_spinbox_create(scr);

    lv_spinbox_set_value(sb, 118);
    lv_spinbox_set_range(sb, 0, 120);
    lv_spinbox_set_digit_format(sb, 3, 0);
    lv_spinbox_set_digit_step_direction(sb, LV_DIR_LEFT);
    lv_obj_add_event_cb(sb, changed_cb, LV_EVENT_VALUE_CHANGED, NULL);
    calls = 0;
    check(ring_set(sb, 1) && lv_spinbox_get_value(sb) == 119 && calls == 1, "number: one up");
    check(turn(sb, 1, 5) && lv_spinbox_get_value(sb) == 120 && calls == 2, "to the top of its range, then no call");
    check(turn(sb, -1, 2) && lv_spinbox_get_value(sb) == 118 && calls == 4, "two down");
    lv_spinbox_set_value(sb, 1);
    calls = 0;
    check(turn(sb, -1, 4) && lv_spinbox_get_value(sb) == 0 && calls == 1, "to the bottom of its range, then no call");

    /* a dropdown of three, on the first */
    lv_obj_t *dd = lv_dropdown_create(scr);

    lv_dropdown_set_options(dd, " 1 px \n 3 px \n 5 px ");
    lv_dropdown_set_selected(dd, 0);
    lv_obj_add_event_cb(dd, changed_cb, LV_EVENT_VALUE_CHANGED, NULL);
    calls = 0, given = 99;
    check(ring_set(dd, -1) && lv_dropdown_get_selected(dd) == 0 && calls == 0, "dropdown at its first: stays");
    check(ring_set(dd, 1) && lv_dropdown_get_selected(dd) == 1 && calls == 1 && given == 1 && !lv_dropdown_is_open(dd),
          "a click: the next choice, the handler given it, the list not opened");
    check(turn(dd, 1, 3) && lv_dropdown_get_selected(dd) == 2 && calls == 2 && given == 2, "the last, and no further");
    check(turn(dd, -1, 1) && lv_dropdown_get_selected(dd) == 1 && calls == 3 && given == 1, "and back one");
    lv_dropdown_open(dd);
    check(ring_set(dd, 1) && lv_dropdown_is_open(dd) && lv_dropdown_get_selected(dd) == 2 && calls == 3,
          "its list open: the bar moves, nothing chosen yet");
    lv_dropdown_close(dd);

    /* not the ring's */
    lv_obj_t *btn = lv_btn_create(scr), *label = lv_label_create(scr), *off = lv_switch_create(scr);

    lv_obj_add_event_cb(off, changed_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_state(off, LV_STATE_DISABLED);
    calls = 0;
    check(!ring_set(off, 1) && !lv_obj_has_state(off, LV_STATE_CHECKED) && calls == 0, "a disabled switch: left alone");
    check(!ring_set(btn, 1) && !ring_set(label, -1) && !ring_set(scr, 1) && !ring_set(NULL, 1),
          "a button, a label, the screen, nothing: not taken");
    check(!ring_set(sw, 0), "no turn: not taken");
    /* what keeps the digital apps' TX power off the ring (knob_device.c) */
    check(ring_sets(sw) && ring_sets(sl) && ring_sets(sb) && ring_sets(dd), "the four kinds are the ring's");
    check(!ring_sets(off) && !ring_sets(btn) && !ring_sets(label) && !ring_sets(scr) && !ring_sets(NULL),
          "a disabled one, a button, a label, the screen, nothing: not");

    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
