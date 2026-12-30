/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  Xiegu X6100 LVGL GUI - the quick save of a channel (the key action "Save channel", FST held unless changed)
 */

#include "channel_save.h"

#include "channel_list.h"
#include "gui_events.h"
#include "radio.h"
#include "screen_main.h"
#include "text_popup.h"

#include <stdio.h>
#include <string.h>

static void open_cb(lv_obj_t *parent);
static void close_cb(void);
static void text_key_cb(lv_event_t *e);

static dialog_t dialog = { .construct_cb = open_cb, .destruct_cb = close_cb, .key_cb = text_key_cb };

dialog_t *dialog_channel_save = &dialog;

static channel_t pending;       /* the radio at the press, its name the one offered */

static bool leave(void) {
    dialog_destruct();          /* the editor goes with it */
    channel_overlay_show("Channel not saved");
    return true;
}

static bool save(void) {
    char        text[CHANNEL_NAME_MAX + 16];
    const char *typed = textarea_window_get();
    size_t      n;

    while (*typed == ' ') typed++;
    snprintf(pending.name, sizeof(pending.name), "%s", typed);
    for (n = strlen(pending.name); n > 0 && pending.name[n - 1] == ' '; n--) pending.name[n - 1] = '\0';

    /* From the file, as every save from outside the Channels window: the web page may have written it since */
    bool ok = channels_load() && channels_add(&pending);

    dialog_destruct();
    if (ok) {
        snprintf(text, sizeof(text), pending.name[0] ? "Saved channel %s" : "Saved %s",
                 channels_display_name(channels_count() - 1));
    }
    channel_overlay_show(ok ? text : "Channel save error");
    return true;
}

/* With a keyboard on USB: ENTER saves, ESC leaves, VOL keeps the volume */
static void text_key_cb(lv_event_t *e) {
    uint32_t key = *(uint32_t *)lv_event_get_param(e);

    if (key == LV_KEY_ENTER)
        save();
    else if (key == LV_KEY_ESC)
        leave();
    else if (key == KEY_VOL_LEFT_EDIT || key == KEY_VOL_LEFT_SELECT)
        radio_change_vol(-1);
    else if (key == KEY_VOL_RIGHT_EDIT || key == KEY_VOL_RIGHT_SELECT)
        radio_change_vol(1);
}

static void open_cb(lv_obj_t *parent) {
    lv_obj_t *text;

    dialog.obj = textarea_window_open_w_label(save, leave, "Save as: ");
    text = textarea_window_text();
    lv_textarea_set_max_length(text, CHANNEL_NAME_MAX - 1);
    lv_textarea_set_placeholder_text(text, "Channel name");
    textarea_window_set(pending.name);
    lv_obj_add_event_cb(text, text_key_cb, LV_EVENT_KEY, NULL);
}

static void close_cb(void) {
    textarea_window_close();
    dialog.obj = NULL;
}

void channel_save_start(lv_obj_t *parent, const char *suggest) {
    char        text[CHANNEL_NAME_MAX + 20];
    const char *is;

    if (!channels_load()) {
        channel_overlay_show("Unable to load channels");
    } else if ((is = channels_current_name())) {
        snprintf(text, sizeof(text), "Already saved: %s", is);
        channel_overlay_show(text);
    } else if (channels_count() >= CHANNELS_MAX) {
        channel_overlay_show("Channels full");
    } else {
        channels_read_current(&pending);
        snprintf(pending.name, sizeof(pending.name), "%s", suggest ? suggest : "");
        dialog_construct(&dialog, parent);
    }
}
