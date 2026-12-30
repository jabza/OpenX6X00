/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  Xiegu X6100 LVGL GUI - the quick save of a channel (the key action "Save channel", FST held unless changed)
 */

#pragma once

#include "app_window.h"

/* The name's editor, while it is open */
extern dialog_t *dialog_channel_save;

/* What the radio is on now as a new channel at the end of the Channels list, once its name is confirmed: the on-screen
 * keyboard opens with suggest in it (NULL or "": empty), the check mark saves (an empty name: "CHANNEL n"), the keyboard
 * icon or ESC saves nothing. The settings are the ones of this call, wherever the dial goes while the name is typed.
 * Nothing opens, with a message, when the list is full or already has a channel with exactly these settings */
void channel_save_start(lv_obj_t *parent, const char *suggest);
