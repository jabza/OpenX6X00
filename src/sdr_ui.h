/* SPDX-License-Identifier: LGPL-2.1-or-later */
#pragma once
#include "lvgl/lvgl.h"

void sdr_ui_init(lv_obj_t *screen);
void sdr_ui_choose(void);      /* the receiver list opened: the radio or a web SDR */
bool sdr_ui_open(void);
bool sdr_ui_turn(int diff);
bool sdr_ui_key(uint32_t key);
