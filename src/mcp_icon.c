/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  OpenX6X00 - The MCP tag of the frequency strip, and the line under it (mcp_icon.h)
 */

#include "mcp_icon.h"

#include "backlight.h"
#include "cfg/cfg_api.h"
#include "cluster_column.h"
#include "mcp_ear.h"
#include "mcp_radio.h"
#include "mcp_socket.h"
#include "msg.h"
#include "styles.h"

#include <stdio.h>
#include <string.h>

#define LINE_W   380        /* at most: right of the VFO line */
#define POPUP_MS 8000

static lv_obj_t *tag, *gap, *line;
static char      said[128], doing[128];
static void (*laid_out)(void);
static bool     client, made;       /* made: new widgets, not laid out yet */
static lv_timer_t *ticking;
static uint32_t asked;

/* Text as it came, without control characters, "#" twice for a label that takes colours, whole characters only */
static void copy(char *to, size_t size, const char *from, bool colours) {
    size_t n = 0;

    while (*from) {
        size_t len = 1;

        while ((from[len] & 0xc0) == 0x80) len++;
        if (n + len + 1 >= size) break;
        if ((unsigned char)*from >= ' ' && *from != 0x7f) {
            memcpy(to + n, from, len);
            n += len;
            if (colours && *from == '#') to[n++] = '#';
        }
        from += len;
    }
    to[n] = '\0';
}

/* In the corner under the strip, over the spectrum; without one, under the scale and the band plan */
static void line_show(void) {
    const char      *text  = said[0] ? said : doing;
    lv_coord_t       right = 6, y = FREQ_STRIP_Y + FREQ_STRIP_H + METER_ROW_H + 3;
    const lv_font_t *font;
    lv_area_t        column;
    lv_point_t       size;

    if (!text[0]) {
        lv_obj_add_flag(line, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (theme_shape.deck) y += 22;                      /* the scale's edges are there */
    else if (!param_i_get(cfg_spectrum_show)) y += 36 + 18;
    if (cluster_column_area(&column) && column.y1 < y + 24) right += lv_area_get_width(&column);
    font = lv_obj_get_style_text_font(line, 0);
    lv_txt_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_EXPAND);
    lv_obj_set_size(line, LV_MIN(size.x + 14, LINE_W), font->line_height + 4);
    lv_obj_align(line, LV_ALIGN_TOP_RIGHT, -right, y);
    if (strcmp(lv_label_get_text(line), text)) lv_label_set_text(line, text);
    lv_obj_clear_flag(line, LV_OBJ_FLAG_HIDDEN);
}

bool mcp_icon_lit(void) {
    return client || mcp_ear_on();
}

static void hide(lv_obj_t *o, bool on) {
    if (on) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static void show(void) {
    static bool lit, space;
    bool        now = mcp_icon_lit(), on = now || mcp_socket_on(), box = on && (now || param_i_get(cfg_rx_only));

    if (!tag) return;
    line_show();
    if (!made && now == lit && box == space && on == !lv_obj_has_flag(tag, LV_OBJ_FLAG_HIDDEN)) return;
    made  = false;
    lit   = now;
    space = box;
    lv_obj_set_style_text_color(tag, lit ? TC(bg) : TC(text_mute), 0);      /* filled, as the RX tag */
    lv_obj_set_style_bg_opa(tag, lit ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    hide(tag, !on);
    hide(gap, !space);      /* the row's own space once more beside a filled box, as after the RX tag */
    laid_out();
}

static void tick(lv_timer_t *t) {
    (void)t;
    if (client && lv_tick_elaps(asked) > MCP_ICON_MS) mcp_icon_client(false);
    mcp_radio_tick();
    show();
}

void mcp_icon_init(lv_obj_t *screen, lv_obj_t *label, void (*fit)(void)) {
    tag      = label;
    laid_out = fit;
    made     = true;
    lv_obj_set_style_bg_color(tag, TC(ok), 0);
    gap = lv_obj_create(lv_obj_get_parent(tag));
    lv_obj_remove_style_all(gap);
    lv_obj_set_size(gap, 0, 0);

    line = lv_label_create(screen);
    lv_label_set_long_mode(line, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(line, &sony_18, 0);
    lv_obj_set_style_text_color(line, TC(text_dim), 0);
    lv_obj_set_style_bg_color(line, TC(bg), 0);
    lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(line, 3, 0);
    lv_obj_set_style_pad_hor(line, 6, 0);
    lv_obj_set_style_pad_ver(line, 2, 0);
    lv_label_set_text(line, "");
    if (!ticking) ticking = lv_timer_create(tick, 1000, NULL);
    show();
}

void mcp_icon_client(bool on) {
    client = on;
    asked  = lv_tick_get();
    if (!on) {
        mcp_radio_done();
        said[0] = '\0';
    }
    show();
}

void mcp_icon_doing(const char *text) {
    copy(doing, sizeof(doing), text, false);
    if (line) line_show();
}

const char *mcp_icon_say(const cJSON *req) {
    const cJSON    *text = cJSON_GetObjectItemCaseSensitive(req, "text"), *who = cJSON_GetObjectItemCaseSensitive(req, "who");
    static uint32_t popped;
    static bool     once;
    char            message[128], from[24];

    if (!cJSON_IsString(text)) return "Bad request";
    if (!cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(req, "popup"))) {
        copy(said, sizeof(said), text->valuestring, false);
        show();
        return NULL;
    }
    if (once && lv_tick_elaps(popped) < POPUP_MS) return "The last message is still on the screen: wait some seconds";
    once   = true;
    popped = lv_tick_get();
    copy(from, sizeof(from), cJSON_IsString(who) ? who->valuestring : "MCP", true);
    copy(message, sizeof(message) - sizeof(from) - 2, text->valuestring, true);
    if (!message[0]) return "The message has no text";
    backlight_tick();           /* a dark screen lights up */
    msg_schedule_text_ms(POPUP_MS, "%s: %s", from, message);
    return NULL;
}
