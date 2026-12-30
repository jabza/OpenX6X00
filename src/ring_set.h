/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  Xiegu X6100 LVGL GUI - the X6200's second MFK ring on a control of a window
 */

#pragma once

#include "lvgl/lvgl.h"

#include <stdbool.h>

/* One click of the ring that steps the MFK's control on the main screen (the inner ring, the outer one with MFK rings:
 * Swapped), with obj under the cursor. A control that holds a value takes the click at once, with no press of the knob
 * first: a switch goes on (dir > 0, clockwise) or off, a slider and a number box go a step up or down, a dropdown goes
 * to its next or its previous choice and stops at its ends. Its VALUE_CHANGED handlers run as for a change made the
 * usual way, and only when the value did change. An open dropdown list moves its bar, as the other ring does there.
 * false: obj holds no such value (a button, a list, a text field, the main screen), is disabled or is NULL: the click
 * is the caller's to use */
bool ring_set(lv_obj_t *obj, int dir);

/* Whether obj is a control that takes the ring's clicks (above) */
bool ring_sets(const lv_obj_t *obj);
