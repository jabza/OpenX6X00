/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  Xiegu X6100 LVGL GUI - the X6200's second MFK ring on a control of a window
 */

#include "ring_set.h"

bool ring_sets(const lv_obj_t *obj) {
    return obj && !lv_obj_has_state(obj, LV_STATE_DISABLED) &&
           (lv_obj_check_type(obj, &lv_switch_class) || lv_obj_check_type(obj, &lv_slider_class) ||
            lv_obj_check_type(obj, &lv_spinbox_class) || lv_obj_check_type(obj, &lv_dropdown_class));
}

bool ring_set(lv_obj_t *obj, int dir) {
    if (!dir || !ring_sets(obj)) return false;

    bool up = dir > 0;

    if (lv_obj_check_type(obj, &lv_switch_class)) {
        if (lv_obj_has_state(obj, LV_STATE_CHECKED) != up) {
            if (up) {
                lv_obj_add_state(obj, LV_STATE_CHECKED);
            } else {
                lv_obj_clear_state(obj, LV_STATE_CHECKED);
            }
            lv_event_send(obj, LV_EVENT_VALUE_CHANGED, NULL);
        }
        return true;
    }
    if (lv_obj_check_type(obj, &lv_slider_class)) {
        /* A slider with two knobs (the backlight's): the one a press of the MFK has chosen, the right one at first, as
         * LVGL's own keys */
        bool    left = lv_slider_get_mode(obj) == LV_SLIDER_MODE_RANGE && ((lv_slider_t *)obj)->left_knob_focus;
        int32_t was = left ? lv_slider_get_left_value(obj) : lv_slider_get_value(obj), now;

        if (left) {
            lv_slider_set_left_value(obj, was + (up ? 1 : -1), LV_ANIM_OFF);    /* kept in its range there, and */
            now = lv_slider_get_left_value(obj);                                /* on its side of the other knob */
        } else {
            lv_slider_set_value(obj, was + (up ? 1 : -1), LV_ANIM_OFF);
            now = lv_slider_get_value(obj);
        }
        if (now != was) lv_event_send(obj, LV_EVENT_VALUE_CHANGED, NULL);
        return true;
    }
    if (lv_obj_check_type(obj, &lv_spinbox_class)) {
        int32_t was = lv_spinbox_get_value(obj);

        /* By the step of the digit its cursor is on; the text it writes sends VALUE_CHANGED, and LVGL writes it again
         * when nothing changed too (at an end of the range): not then */
        if (up ? was < ((lv_spinbox_t *)obj)->range_max : was > ((lv_spinbox_t *)obj)->range_min) {
            if (up) {
                lv_spinbox_increment(obj);
            } else {
                lv_spinbox_decrement(obj);
            }
        }
        return true;
    }
    if (lv_obj_check_type(obj, &lv_dropdown_class)) {
        if (lv_dropdown_is_open(obj)) {     /* pressed first: the list's bar, chosen by the next press as always */
            uint32_t key = up ? LV_KEY_DOWN : LV_KEY_UP;

            lv_event_send(obj, LV_EVENT_KEY, &key);
            return true;
        }

        uint16_t n = lv_dropdown_get_option_cnt(obj), sel = lv_dropdown_get_selected(obj);

        if (up ? sel + 1 < n : sel > 0) {
            uint32_t id = up ? sel + 1 : sel - 1;       /* uint32_t in the event, as LVGL's own */

            lv_dropdown_set_selected(obj, id);
            lv_event_send(obj, LV_EVENT_VALUE_CHANGED, &id);
        }
        return true;
    }
    return false;
}
