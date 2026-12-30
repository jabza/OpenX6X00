/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  Broadcasts: the stations to listen to, in three lists. Local: the FM and medium wave ones around the radio's locator,
 *  the strongest first (broadcasts.c). Global: the medium and short wave ones of the EiBi list from A to Z, each with
 *  its country and flag, or with Group the countries, each opening its stations; those on the air now, or all. Special:
 *  number stations and other odd ones, what is on now and what comes next, or by kind (special_stations.c). The MFK
 *  chooses, a press tunes the station, in AM, wide FM, or what it is heard in, or opens the times of one that is on
 *  several frequencies; Save keeps the one chosen as a channel of the Channels app.
 *
 *  A list can have hundreds of rows, so it is no table: a row's texts are made as it is drawn, and only those in sight.
 *
 *  Nothing here keys the radio or changes what it may transmit on (cfg_tx_refusal).
 */

#include "dialog_broadcasts.h"

#include "app_frame.h"
#include "app_window.h"
#include "broadcasts.h"
#include "buttons.h"
#include "cfg/cfg_api.h"
#include "channel_list.h"
#include "events.h"
#include "freq_strip.h"
#include "ft8/decode_list.h"
#include "keyboard.h"
#include "msg_box.h"
#include "params/params.h"
#include "qth/qth.h"
#include "radio.h"
#include "screen_main.h"
#include "special_stations.h"
#include "station.h"
#include "styles.h"
#include "theme.h"
#include "voice.h"
#include "voice_focus.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define LOCAL_MAX 512
#define ROW_W     (APP_FRAME_W - 2)
#define ROW_FONT  (&sony_22)
#define PAD       12
#define DOT_W     22            /* a dot in front of what is on the air */
#define FLAG_ROOM 26            /* a flag, 16 wide, and the space after it */
#define MODE_GAP  10            /* from a frequency to its mode */
#define RIGHT(w)  (ROW_W - 18 - (w))     /* clear of the scroll bar */
#define LONG_LIST 50            /* rows, from which on a quick turn goes faster */
#define ANY       INT32_MIN     /* mark_t's start: whichever */
#ifdef BOARD_X6200
#define HAS_FM    true
#else
#define HAS_FM    false         /* the X6100 has no FM band */
#endif

/* params.bc_list */
enum { LIST_LOCAL, LIST_GLOBAL, LIST_SPECIAL, LISTS };

/* WORLD: every station from A to Z. Grouped, COUNTRIES and then the STATIONS of one. TIMES: a station's.
 * Special's: GUIDE by time. Grouped, KINDS and then the stations of one, KIND. GUIDE_TIMES: a station's */
typedef enum { LOCAL, WORLD, COUNTRIES, GUIDE, KINDS, STATIONS, TIMES, KIND, GUIDE_TIMES } level_t;

/* A row again after the list was made again, else the one in its place */
typedef struct {
    int     row;
    int     id;
    int32_t hz;
    int     start;
} mark_t;

static void        construct_cb(lv_obj_t *parent);
static void        destruct_cb(void);
static void        list_cb(button_data_t *b);
static void        filter_cb(button_data_t *b);
static void        show_cb(button_data_t *b);
static void        group_cb(button_data_t *b);
static void        save_cb(button_data_t *b);
static const char *list_label(void);
static const char *filter_label(void);
static const char *show_label(void);
static const char *group_label(void);

static button_data_t btn_list   = {.type = BTN_TEXT_FN, .label_fn = list_label, .press = list_cb};
static button_data_t btn_filter = {.type = BTN_TEXT_FN, .label_fn = filter_label, .press = filter_cb};
static button_data_t btn_show   = {.type = BTN_TEXT_FN, .label_fn = show_label, .press = show_cb};
static button_data_t btn_group  = {.type = BTN_TEXT_FN, .label_fn = group_label, .press = group_cb};
static button_data_t btn_save   = {.type = BTN_TEXT, .label = "Save\nchannel", .press = save_cb};

static buttons_page_t page = {.items = {&btn_list, &btn_filter, &btn_show, &btn_group, &btn_save}};

static dialog_t dialog = {
    .run          = false,
    .construct_cb = construct_cb,
    .destruct_cb  = destruct_cb,
    .btn_page     = &page,
};

dialog_t *dialog_broadcasts = &dialog;

static app_frame_t         frame;
static lv_obj_t           *list, *note, *note_text, *count, *about;
static int                 row_h;
static struct {
    int freq, mode, more, hours, days, metres;          /* widths, by the font of the theme */
    int name, land;                                     /* the station and its country in WORLD: what is left */
    int when, special;                                  /* Special's time and name */
} w;
static lv_timer_t         *timer;
static ObserverDelayed    *freq_obs;    /* the row the radio is on follows the VFO */

static level_t             level;
static int                 rows_n, sel = -1;
static int                 land = -1, station = -1;     /* the country and the station open or chosen last */
static int                 place = -1;          /* the station's among all from A to Z */
static int                 special = -1;        /* Special's, open or chosen last, */
static int32_t             special_start;       /* and which of its times */
static int                 kind = -1;           /* its kind, or the kind open or chosen last */
static int                 row_up[GUIDE_TIMES + 1];     /* the row a press on a level opened, for the way back */
static int                 minute = -1;         /* the one the world's lists are of */
static int32_t             filled;              /* the one the rows are of */
static char                around[8];           /* the locator the local rows are of */
static bc_local_t          local[LOCAL_MAX];
static bool                part_time;           /* some of the local ones are not on round the clock */
static const bc_country_t *countries;
static const bc_station_t *stations;
static const bc_time_t    *times;
static const sp_row_t     *guide;
static const sp_group_t   *groups;
static const char         *station_name;        /* the one whose times are open */
static bool                world_open;          /* broadcasts.c has read the list: from the first look at Global on */

/* ---- the settings ---- */

static bc_part_t part_now(void) {
    int p = params.bc_list.x == LIST_LOCAL ? params.bc_local_part.x : params.bc_world_part.x;

    if (params.bc_list.x != LIST_LOCAL) return p == BC_MW || p == BC_SW ? (bc_part_t)p : BC_ALL;
    if (!HAS_FM) return BC_MW;
    return p == BC_FM || p == BC_MW ? (bc_part_t)p : BC_ALL;
}

static bool air_only(void) {
    return !params.bc_all.x;
}

/* The level a list opens on, and the one ESC closes the window from */
static level_t top(void) {
    if (params.bc_list.x == LIST_GLOBAL) return params.bc_group.x ? COUNTRIES : WORLD;
    if (params.bc_list.x == LIST_SPECIAL) return params.bc_kinds.x ? KINDS : GUIDE;
    return LOCAL;
}

static bool inside(void) {
    return level > KINDS;
}

static bool of_special(void) {
    return level == GUIDE || level == KINDS || level == KIND || level == GUIDE_TIMES;
}

/* Special's rows of stations and times: guide[] */
static bool of_guide(void) {
    return of_special() && level != KINDS;
}

static const char *part_name(bc_part_t p) {
    return p == BC_FM ? "FM" : p == BC_MW ? "MW" : p == BC_SW ? "SW" : "All";
}

static const char *list_label(void) {
    if (inside()) return "Back";
    return params.bc_list.x == LIST_GLOBAL ? "List:\nGlobal" : params.bc_list.x == LIST_SPECIAL ? "List:\nSpecial"
                                                                                               : "List:\nLocal";
}

static const char *filter_label(void) {
    static char s[24];

    if (params.bc_list.x == LIST_SPECIAL) return "Filter";      /* greyed: a name and no value */
    if (params.bc_list.x == LIST_LOCAL && !HAS_FM) return "MW only";
    snprintf(s, sizeof(s), _("Filter:\n%s"), _(part_name(part_now())));
    return s;
}

static const char *show_label(void) {
    if (btn_show.disabled) return "Show";
    return air_only() ? "Show:\nOn air" : "Show:\nAll";
}

static const char *group_label(void) {
    if (params.bc_list.x == LIST_LOCAL) return "Group";
    if (params.bc_list.x == LIST_SPECIAL) return params.bc_kinds.x ? "View:\nGrouped" : "View:\nScheduled";
    return params.bc_group.x ? "Group:\nCountry" : "Group:\nOff";
}

static void show_buttons(void) {
    int l = params.bc_list.x;

    btn_filter.disabled = l == LIST_SPECIAL || (l == LIST_LOCAL && !HAS_FM);
    btn_show.disabled   = l == LIST_SPECIAL || (l == LIST_LOCAL && !part_time);     /* they are on all day */
    btn_group.disabled  = l == LIST_LOCAL;
    btn_save.disabled   = sel < 0 || level == COUNTRIES || level == KINDS;      /* no station chosen */
    buttons_refresh(&btn_list);
    buttons_refresh(&btn_filter);
    buttons_refresh(&btn_show);
    buttons_refresh(&btn_group);
    buttons_refresh(&btn_save);
}

/* ---- the rows ---- */

static bool of_stations(void) {
    return level == WORLD || level == STATIONS;
}

/* The frequency a press on a row tunes, 0 when it opens the row, or a heading */
static int32_t row_hz(int r) {
    switch (level) {
        case LOCAL:    return local[r].hz;
        case WORLD:
        case STATIONS: return stations[r].freqs == 1 ? stations[r].first.hz : 0;
        case TIMES:    return times[r].hz;
        case GUIDE:    return guide[r].freqs == 1 ? guide[r].hz : 0;
        case KIND:     return guide[r].lines == 1 ? guide[r].hz : 0;
        case GUIDE_TIMES: return guide[r].hz;
        default:       return 0;
    }
}

static bool is_heading(int r) {
    return level == LOCAL ? !local[r].hz : of_guide() && guide[r].station < 0;
}

/* The frequency in the row, of several the one it shows; 0 a country */
static int32_t shown_hz(int r) {
    return of_stations() ? stations[r].first.hz : of_guide() ? guide[r].hz : row_hz(r);
}

/* The radio is on it; a station: on one of its frequencies on the air now, or at the row's time */
static bool is_current(int r) {
    int32_t hz = cparam_i_get(cfg_fg_freq);

    if (of_guide()) return sp_row_has(&guide[r], hz);
    if (level == LOCAL && local[r].covered) return false;
    return (row_hz(r) && row_hz(r) == hz) || (of_stations() && bc_station_on(stations[r].id, hz));
}

static mark_t mark_of(int r) {
    mark_t m = {.row = r, .id = -1};

    if (r < 0 || r >= rows_n) return m;
    m.hz = row_hz(r);
    if (level == COUNTRIES) m.id = countries[r].id;
    if (of_stations()) m = (mark_t){.row = r, .id = stations[r].id};
    if (level == TIMES) m.start = times[r].start;
    if (level == LOCAL) m.id = local[r].covered;                    /* two on one frequency */
    if (level == KINDS) m.id = groups[r].kind;
    if (level == GUIDE || level == KIND) m = (mark_t){.row = r, .id = guide[r].station};
    if (level == GUIDE || level == GUIDE_TIMES) m.start = guide[r].start;
    return m;
}

static bool is_mark(int r, const mark_t *m) {
    mark_t o = mark_of(r);

    return !is_heading(r) && o.id == m->id && o.hz == m->hz && (o.start == m->start || m->start == ANY);
}

static int text_w(const char *s) {
    return lv_txt_get_width(s, strlen(s), ROW_FONT, 0, LV_TEXT_FLAG_NONE);
}

/* "88.1 MHz", "9410 kHz" */
static const char *freq_text(int32_t hz, char *s, size_t size) {
    if (hz >= 30000000) snprintf(s, size, hz % 100000 ? "%.2f MHz" : "%.1f MHz", hz / 1e6);
    else snprintf(s, size, "%g kHz", hz / 1e3);
    return s;
}

/* As the radio's mode tag has them */
static const char *const mode_names[] = {
    [BC_MODE_AM] = "AM", [BC_MODE_USB] = "USB", [BC_MODE_LSB] = "LSB", [BC_MODE_CW] = "CW", [BC_MODE_WFM] = "WFM",
};

static bc_mode_t row_mode(int r) {
    if (of_guide()) return sp_mode(guide[r].station);
    if (level == LOCAL) return bc_part_of(local[r].hz) == BC_FM ? BC_MODE_WFM : BC_MODE_AM;
    return bc_time_mode(of_stations() ? &stations[r].first : &times[r]);
}

static const char *row_name(int r) {
    if (level == GUIDE_TIMES && sp_line_name(&guide[r])[0]) return sp_line_name(&guide[r]);
    if (level == GUIDE || level == KIND) return sp_name(guide[r].station);
    if (level == KINDS) return sp_kind_name(groups[r].kind);
    return level == LOCAL ? local[r].name : of_stations() ? stations[r].name : station_name;
}

static bool is_digital(int r) {
    return level != LOCAL && level != COUNTRIES && !of_special() && bc_is_digital(row_name(r));
}

/* The mode's column: what a press on the row tunes in, or DRM, which the radio does not decode */
static const char *mode_text(int r) {
    return is_digital(r) ? "DRM" : mode_names[row_mode(r)];
}

/* "9410 kHz AM", "1557 kHz DRM: noise here" */
static const char *tuning_text(int r, char *s, size_t size) {
    char f[24];

    freq_text(shown_hz(r), f, sizeof(f));
    if (is_digital(r)) snprintf(s, size, _("%s DRM: noise here"), f);
    else snprintf(s, size, "%s %s", f, mode_names[row_mode(r)]);
    return s;
}

/* "9410 kHz AM - Mo-Fr 14:00-15:00 (+2 times) - Hindi, English - South Asia - from Oman" */
static void time_text(int r, const bc_time_t *t, int more, char *s, size_t size) {
    char   f[80], days[32], lng[64], area[64], from[64];
    size_t n;

    bc_time_days(t, days, sizeof(days));
    bc_time_languages(t, lng, sizeof(lng));
    bc_time_target(t, area, sizeof(area));
    bc_time_from(t, from, sizeof(from));
    n = snprintf(s, size, "%s - %s%s%02i:%02i-%02i:%02i", tuning_text(r, f, sizeof(f)), days, days[0] ? " " : "",
                 t->start / 60, t->start % 60, t->stop / 60, t->stop % 60);
    if (more && n < size) n += snprintf(s + n, size - n, _(more == 1 ? " (+%i time)" : " (+%i times)"), more);
    if (lng[0] && n < size) n += snprintf(s + n, size - n, " - %s", lng);
    if (area[0] && n < size) n += snprintf(s + n, size - n, " - %s", area);
    if (from[0] && n < size) snprintf(s + n, size - n, _(" - from %s"), from);
}

/* "13375 kHz USB - Tu Fr 15:00-15:10 - Russia" */
static void guide_text(int r, char *s, size_t size) {
    const sp_row_t *g = &guide[r];
    const char     *country = sp_country(g->station);
    char            f[80], hours[64];
    size_t          n = 0;

    sp_hours_text(g, hours, sizeof(hours));
    if (!hours[0]) snprintf(hours, sizeof(hours), "%s", g->when == SP_NO_TIMES ? _("no fixed times") : _("all day"));
    if (level != GUIDE_TIMES && text_w(row_name(r)) > w.special) n = snprintf(s, size, "%.99s - ", row_name(r));
    n += snprintf(s + n, size - n, "%s - %s%s%s", tuning_text(r, f, sizeof(f)), hours, country[0] ? " - " : "", country);
    if (!row_hz(r) && n < size)
        snprintf(s + n, size - n, "%s", level == GUIDE ? _(" - press: its frequencies") : _(" - press: all its times"));
}

/* "17 of 304 stations": where the row is, right in the line under the list */
static void show_count(void) {
    int  pos = 0, total = 0;
    bool times = level == TIMES || level == GUIDE_TIMES;

    for (int r = 0; r < rows_n; r++) {
        if (is_heading(r)) continue;
        total++;
        if (r <= sel) pos++;
    }
    if (!total) lv_label_set_text(count, "");
    else if (total == 1 && !times) lv_label_set_text(count, "");            /* it is there to see */
    else lv_label_set_text_fmt(count, level == COUNTRIES ? "%i of %i countries"
                                      : times || level == GUIDE || level == KINDS ? "%i of %i" : "%i of %i stations",
                               pos, total);
}

static void show_status(void) {
    char s[300], f[80];

    if (sel < 0 || is_heading(sel)) {
        lv_label_set_text(frame.status, "");
    } else if (level == LOCAL) {
        static const char *const strengths[] = {N_("weak"), N_("fair"), N_("good"), N_("strong")};
        const bc_local_t        *l = &local[sel];
        int                      n;

        n = snprintf(s, sizeof(s), "%s - %s - %s", l->name, tuning_text(sel, f, sizeof(f)),
                     _(strengths[bc_strength(l->hz, l->field) - 1]));
        if (l->hours) n += snprintf(s + n, sizeof(s) - n, " - %s", l->hours == 'D' ? _("by day only") : _("by night only"));
        if (!l->on_air) snprintf(s + n, sizeof(s) - n, ", %s", _("off the air now"));
        (lv_label_set_text)(frame.status, s);
    } else if (level == KINDS) {
        lv_label_set_text_fmt(frame.status, "%i stations - press: open", groups[sel].stations);
    } else if (of_special()) {
        guide_text(sel, s, sizeof(s));
        (lv_label_set_text)(frame.status, s);
    } else if (level == COUNTRIES) {
        int n = 0;

        for (int r = 0; r < rows_n; r++) n += countries[r].stations;
        lv_label_set_text_fmt(frame.status, air_only() ? "%i stations on the air now - press: open"
                                                       : "%i stations - press: open", n);
    } else if (of_stations()) {
        const bc_station_t *st = &stations[sel];
        int                 n = 0;

        if (text_w(st->name) > w.name) n = snprintf(s, sizeof(s), "%s - ", st->name);      /* cut in its row */
        if (!row_hz(sel) && is_digital(sel)) n += snprintf(s + n, sizeof(s) - n, "%s", _("DRM: noise here - "));
        if (row_hz(sel)) time_text(sel, &st->first, st->times - 1, s + n, sizeof(s) - n);
        else snprintf(s + n, sizeof(s) - n, air_only() ? _("On the air on %i frequencies now - press: open")
                                                       : _("%i frequencies - press: open"), st->freqs);
        (lv_label_set_text)(frame.status, s);
    } else {
        time_text(sel, &times[sel], 0, s, sizeof(s));
        (lv_label_set_text)(frame.status, s);
    }
    (lv_label_set_text)(about, of_guide() && sel >= 0 ? sp_text(guide[sel].station) : "");
    show_count();
}

static void show_head(void) {
    time_t    now = time(NULL);
    struct tm utc;

    if (level == LOCAL) {
        lv_label_set_text_fmt(frame.head_left, "BROADCASTS   #%06x %s#", theme_hex(TC_accent), _("Local"));
        lv_label_set_text(frame.head_right, around);
        return;
    }
    lv_label_set_text_fmt(frame.head_left, "BROADCASTS   #%06x %s#", theme_hex(TC_accent),
                          level == STATIONS ? bc_country(land) : level == KIND ? sp_kind_name(kind)
                          : inside() ? station_name : of_special() ? _("Special") : _("Global"));
    gmtime_r(&now, &utc);
    lv_label_set_text_fmt(frame.head_right, "%02i:%02i UTC", utc.tm_hour, utc.tm_min);
}

/* The list's place with some words in it instead: never an empty window. NULL: the list */
static void show_note(const char *s) {
    if (s) {
        lv_label_set_text(note_text, s);
        lv_obj_clear_flag(note, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(list, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(note, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(list, LV_OBJ_FLAG_HIDDEN);
    }
}

/* What is on the air this minute. False: no list */
static bool world_ready(void) {
    const char *qth = station_qth();
    double      lat = 0, lon = 0;
    time_t      now = time(NULL);
    struct tm   utc;

    if (!world_open || bc_world_stale()) {
        world_open = bc_world_open();
        minute     = -1;
    }
    if (!world_open) return false;
    if (strlen(qth) >= 4) qth_str_to_pos(qth, &lat, &lon);
    bc_world_place(strlen(qth) >= 4, lat, lon);
    if (minute != now / 60) {
        gmtime_r(&now, &utc);
        bc_world_minute(&utc);
        minute = now / 60;
    }
    return true;
}

/* The special stations, with the times the world's list has for them. False: their file is not there, or broken */
static bool special_ready(void) {
    world_ready();
    return !sp_stale() || sp_open();
}

static void fill_local(void) {
    const local_station_t *there;
    const char            *qth = station_qth();
    int                    n;
    char                   s[240];

    local_stations_set_place(qth, NULL);        /* the frequency strip asks for it too, in the themes that have one */
    n = local_stations_around(&there);
    if (n < 0 && rows_n && around[0]) return;   /* a new square, on the road: the old rows until its own are in */
    if (n < 0) {
        around[0] = 0;                          /* tick_cb() looks again */
        rows_n = 0;
        show_note("Reading the stations around you...");
        return;
    }
    snprintf(around, sizeof(around), "%s", qth);
    part_time = false;
    for (int i = 0; i < n && !part_time; i++)
        part_time = there[i].hours && (part_now() == BC_ALL || part_now() == bc_part_of(there[i].khz * 1000));
    rows_n = bc_local_rows(there, n, part_now(), time(NULL), air_only(), local, LOCAL_MAX);
    if (rows_n) {
        show_note(NULL);
    } else if (strlen(qth) < 4) {
        show_note("The stations around you need your locator (QTH):\nSettings > General > STATION > QTH locator, or a GPS "
                  "fix.\n\nGlobal has the stations of the world.");
    } else if (!n) {
        snprintf(s, sizeof(s), _("No local stations known around %s.\nThe radio knows those of the United Kingdom and the "
                                 "United States for now.\n\nGlobal has the stations of the world."), qth);
        show_note(s);
    } else if (part_time && air_only()) {
        show_note("Nothing on the air here now.\nShow: All has every time of the day.");
    } else {
        snprintf(s, sizeof(s), _("No %s station near enough to %s to be heard."), part_name(part_now()), qth);
        show_note(s);
    }
}

static void fill_world(void) {
    bool ready = world_ready();

    rows_n = 0;
    if (ready && level == COUNTRIES) rows_n = bc_world_countries(part_now(), air_only(), &countries);
    if (ready && of_stations())
        rows_n = bc_world_stations(level == WORLD ? BC_WORLD : land, part_now(), air_only(), &stations);
    if (ready && level == TIMES) {
        rows_n = bc_world_times(station, part_now(), air_only(), &times);
        int most = text_w("Mo We Fr") + PAD;

        w.days = 0;     /* as wide as they are: most are on every day */
        for (int r = 0; r < rows_n && w.days < most; r++) {
            char days[32];
            int  wide;

            bc_time_days(&times[r], days, sizeof(days));
            wide = days[0] ? text_w(days) + PAD : 0;
            if (wide > w.days) w.days = LV_MIN(wide, most);
        }
    }
    rows_n = LV_MIN(rows_n, 32000 / row_h);     /* LVGL's coordinates are 16 bits */
    show_note(rows_n ? NULL
              : !ready ? "No list of stations.\nSettings > Info > Broadcast list gets it."
              : air_only() ? "Nothing on the air here now.\nShow: All has every time of the day."
                           : "Nothing here in this part of the dial.");
}

/* A row's time in Special */
static const char *when_text(int r, char *s, size_t size) {
    if (level == KIND && guide[r].when == SP_ON) snprintf(s, size, "%s", _("on now"));
    else sp_when_text(&guide[r], filled, s, size);
    return s;
}

static void fill_special(void) {
    rows_n = !special_ready() ? 0 : level == GUIDE ? sp_guide(filled, &guide)
             : level == KINDS ? sp_groups(filled, &groups) : level == KIND ? sp_kinds(filled, kind, &guide)
             : sp_times(special, filled, &guide);
    rows_n = LV_MIN(rows_n, 32000 / row_h);
    w.when = 0;     /* as wide as they are; the name has the rest */
    for (int r = 0; r < rows_n && of_guide(); r++) {
        char s[48];

        if (!is_heading(r)) w.when = LV_MAX(w.when, text_w(when_text(r, s, sizeof(s))) + PAD);
    }
    w.special = RIGHT(16) - PAD - DOT_W - w.when - PAD - w.freq - MODE_GAP - w.mode - 6 - w.more - 2 * PAD;
    show_note(rows_n ? NULL : "The file of the special stations is missing or broken.\nThe next update of the firmware "
                              "brings it again.\n\nGlobal has the stations of the world.");
}

/* The rows in sight, whole ones */
static int in_sight(void) {
    return lv_obj_get_content_height(list) / row_h;
}

/* The selected row in the middle of the list, a whole row at its top */
static void show_sel(void) {
    int first;

    lv_obj_update_layout(list);     /* its height, and how far its rows scroll now */
    first = LV_MAX(0, LV_MIN(sel - in_sight() / 2, rows_n - in_sight()));
    lv_obj_scroll_to_y(list, first * row_h, LV_ANIM_OFF);
    lv_obj_invalidate(list);
    if (sel >= 0 && of_stations()) {
        station = stations[sel].id;
        place   = stations[sel].place;
        land    = stations[sel].country;
    } else if (sel >= 0 && level == COUNTRIES) {
        land = countries[sel].id;
    } else if (sel >= 0 && (level == GUIDE || level == KIND)) {
        special       = guide[sel].station;
        special_start = guide[sel].start;
        kind          = sp_kind_of(special);
    } else if (sel >= 0 && level == KINDS) {
        kind = groups[sel].kind;
    }
    show_status();
}

static void layout(void);

/* The row for one that is no longer there: from A to Z the next, else the one at its place */
static int instead(const mark_t *was) {
    for (int r = 0; r < rows_n && level == LOCAL; r++)      /* another one on its frequency */
        if (was->hz && local[r].hz == was->hz) return r;
    if (level != WORLD && level != COUNTRIES) return LV_CLAMP(0, was->row, rows_n - 1);
    for (int r = 0; r < rows_n; r++)
        if (level == WORLD ? stations[r].place >= place : countries[r].id >= was->id) return r;
    return rows_n - 1;
}

/* The list again, on the row it was on. A list opened (its row -1): on the row the radio is on before the one it was
 * left on */
static void fill(mark_t was) {
    int on = -1;

    filled = (int32_t)(time(NULL) / 60);
    layout();
    if (level == LOCAL) fill_local();
    else if (of_special()) fill_special();
    else fill_world();

    sel = -1;
    for (int r = 0; r < rows_n; r++) {
        if (sel < 0 && is_mark(r, &was)) sel = r;
        if (on < 0 && is_current(r)) on = r;
    }
    if (was.row < 0 && on >= 0 && (sel < 0 || !is_current(sel))) sel = on;
    if (sel < 0 && rows_n) sel = instead(&was);
    if (sel >= 0 && is_heading(sel)) sel++;

    show_head();
    show_buttons();
    show_sel();
}

static const mark_t NEW = {.row = -1, .id = -2};

/* Another choice of rows: where the one chosen is, or at the top */
static void fill_from_top(void) {
    mark_t was = mark_of(sel);

    was.row = 0;
    fill(was);
}

/* The list's place on the window and its rows: Special's stations have a second line under it, what one hears there */
static void layout(void) {
    bool two  = of_guide();
    int  line = lv_font_get_line_height(&sony_20) + 2;
    int  y    = DIALOG_H - (two ? 2 * line + 2 : APP_FRAME_STATUS_H + 4);
    int  h    = two ? y - 6 - APP_FRAME_BODY_Y : APP_FRAME_BODY_H;

    row_h = lv_font_get_line_height(ROW_FONT) + (!two ? 8 : theme_shape.vision ? 4 : 6);
    row_h = (h - 2) / ((h - 2) / row_h);        /* no row cut in two at the bottom */
    lv_obj_set_height(list, h);
    lv_obj_set_height(note, h);
    lv_obj_set_y(frame.status, y);
    lv_obj_set_y(count, y);
    lv_obj_set_y(about, y + line);
}

/* The top of a list, on what was chosen there last: opened (row -1), another view (0), or the way back. The guide opens
 * at its top, with what is on now */
static void open_top(int row) {
    mark_t to = {.row = row, .id = station};

    level = top();
    if (level == LOCAL) to = NEW;
    if (level == COUNTRIES) to.id = land;
    if (level == KINDS) to.id = kind;
    if (level == GUIDE) {
        to.id    = special;
        to.start = row > 0 ? special_start : ANY;
    }
    if (level == GUIDE && row < 0) to = (mark_t){.row = 0, .id = -2};
    fill(to);
}

/* ---- spoken ---- */

/* "CNR 1 Voice of China, China, on the air, 6030 kilohertz, Mandarin, 3 of 40" */
static void say_sel(const char *first) {
    char s[300], what[200] = "", f[24], lng[64];
    int  pos = 0, total = 0;

    if (sel < 0) {
        if (first) voice_say_clean(first, false);
        else if (!rows_n) voice_say_clean(lv_label_get_text(note_text), false);
        return;
    }
    for (int r = 0; r < rows_n; r++) {
        if (is_heading(r)) continue;
        total++;
        if (r <= sel) pos++;
    }
    if (level == LOCAL) {
        int32_t hz = local[sel].hz;

        if (hz >= 30000000) snprintf(what, sizeof(what), "%s, %g megahertz", local[sel].name, hz / 1e6);
        else snprintf(what, sizeof(what), "%s, %g kilohertz", local[sel].name, hz / 1e3);
    } else if (level == COUNTRIES) {
        snprintf(what, sizeof(what), "%s, %i stations", countries[sel].name, countries[sel].stations);
    } else if (level == KINDS) {
        snprintf(what, sizeof(what), "%s, %i stations", row_name(sel), groups[sel].stations);
    } else if (of_special()) {
        char when[48];

        snprintf(what, sizeof(what), "%s, %s, %g kilohertz", level == GUIDE_TIMES ? "" : row_name(sel),
                 when_text(sel, when, sizeof(when)), guide[sel].hz / 1e3);
    } else {
        const bc_time_t *t = level == TIMES ? &times[sel] : &stations[sel].first;
        const char      *on = t->on_air ? "on the air, " : "", *from = level == WORLD ? bc_country(land) : "";
        size_t           n = level == TIMES ? 0 : snprintf(what, sizeof(what), "%.99s%s%s, ", stations[sel].name,
                                                           from[0] ? ", " : "", from);

        bc_time_languages(t, lng, sizeof(lng));
        snprintf(f, sizeof(f), "%g kilohertz", t->hz / 1e3);
        if (level == TIMES)
            snprintf(what, sizeof(what), "%s%s, %02i:%02i to %02i:%02i, %s", on, f, t->start / 60, t->start % 60,
                     t->stop / 60, t->stop % 60, lng);
        else if (!row_hz(sel))
            snprintf(what + n, sizeof(what) - n, "%s%i frequencies", on, stations[sel].freqs);
        else
            snprintf(what + n, sizeof(what) - n, "%s%s, %s", on, f, lng);
    }
    snprintf(s, sizeof(s), "%s%s%s, %i of %i", first ? first : "", first ? ". " : "", what, pos, total);
    voice_say_clean(s, first == NULL);
}

/* ---- an amateur band's own dial ---- */

/* Some broadcasters are inside an amateur band (7.2-7.3 and 3.9-4 MHz in the Americas and Asia). A tune there is kept
 * as that band's frequency and mode, as any other, and the band's key would bring the broadcast back in AM for the next
 * contact. So the dial the band had goes back once the radio leaves the band, unless it was tuned on from here. Not
 * while the other VFO is in use, nor while an app is open that puts the radio back on the station when it closes */
static cfg_band_dial_t  home;
static bool             home_kept;
static int32_t          home_hz;                /* the station's */
static int32_t          home_vfo;               /* the one tuned */
static ObserverDelayed *home_obs;               /* stays: the band is mostly left with this window closed */

/* The band is still on the station, for the VFO tuned */
static bool home_on_station(void) {
    cfg_band_dial_t now;

    return cfg_band_dial_get(home_hz, &now) && now.band_id == home.band_id &&
           abs(now.val[1 + (home_vfo != RADIO_VFO_A)] - home_hz) <= 5000;
}

static void home_back(void) {
    if (!home_kept || cfg_band_current() == home.band_id || param_i_get(cfg_band_current_vfo) != home_vfo ||
        dialog_restores_radio() || main_screen_digital_app())
        return;
    home_kept = false;
    if (home_on_station()) cfg_band_dial_put(&home);
}

static void home_cb(Subject *subj, void *user_data) {
    (void)subj;
    (void)user_data;
    home_back();
}

/* ---- the actions ---- */

static const int32_t radio_modes[] = {
    [BC_MODE_AM] = radio_mode_am, [BC_MODE_USB] = radio_mode_usb, [BC_MODE_LSB] = radio_mode_lsb,
    [BC_MODE_CW] = radio_mode_cw, [BC_MODE_WFM] = radio_mode_wfm,
};

static void tune(int r) {
    int32_t         hz = row_hz(r);
    bc_mode_t       mode = row_mode(r);
    const char      *name = row_name(r);
    char            f[80];
    cfg_band_dial_t next;
    int32_t         band = hz < 30000000 ? cfg_band_of(hz) : -1;
    bool            keep;

    if (radio_get_state() != RADIO_RX) {
        msg_update_text_fmt("Broadcasts: not while transmitting");
        return;
    }
    if (home_kept && home.band_id == band && !home_on_station()) home_kept = false;     /* tuned on since: its own now */
    keep = band >= 0 && !(home_kept && home.band_id == band) && cfg_band_dial_get(hz, &next);

    /* The frequency first, as the Channels app: a tune into another band loads that band's mode, which the station's
     * then replaces. SAM is AM too */
    main_screen_set_freq(hz);
    if (cparam_i_get(cfg_cur_mode) != radio_modes[mode] &&
        !(mode == BC_MODE_AM && cparam_i_get(cfg_cur_mode) == radio_mode_sam))
        cparam_i_set(cfg_cur_mode, radio_modes[mode]);

    home_back();
    if (keep) {
        if (home_kept) cfg_band_dial_put(&home);        /* the other VFO's: one is kept */
        home      = next;
        home_kept = true;
        if (!home_obs) home_obs = subject_subscribe_delayed((Subject *)cfg_fg_freq, home_cb, NULL);
    }
    if (home_kept && home.band_id == band) {
        home_hz  = hz;
        home_vfo = param_i_get(cfg_band_current_vfo);
    }

    freq_strip_set_label(name, hz);
    msg_update_text_fmt("%s\n%s", name, tuning_text(r, f, sizeof(f)));
    lv_obj_invalidate(list);
}

/* The broadcast list was read again under the rows (its update in Settings, on after that window was closed): they are
 * made again first */
static bool rows_gone(void) {
    if (level == LOCAL || !(bc_world_stale() || (of_special() && rows_n && sp_stale()))) return false;
    level = top();
    fill(NEW);
    return true;
}

/* The rows a detent goes: one, and in a list of hundreds more while the knob turns fast (or a key is held) */
static int stride(int dir) {
    static uint32_t at[8];          /* the last detents */
    static int      n, was;
    uint32_t        now = lv_tick_get();
    int             quick = 0;

    if (dir != was) memset(at, 0, sizeof(at));
    was         = dir;
    at[n++ & 7] = now;
    for (int i = 0; i < 8; i++) quick += at[i] && now - at[i] < 250;
    return rows_n < LONG_LIST || quick < 5 ? 1 : quick < 8 ? 3 : 10;
}

static void step(int dir) {
    int first, last, r = sel;

    if (rows_gone() || !rows_n) return;
    /* A finger scrolled the row away: on from what is in sight */
    first = (lv_obj_get_scroll_y(list) + row_h - 1) / row_h;
    last  = first + in_sight() - 1;
    if (r < first || r > last) r = dir > 0 ? first - 1 : last + 1;

    r += dir * stride(dir);
    r = LV_CLAMP(0, r, rows_n - 1);
    if (is_heading(r)) r += r ? dir : 1;
    sel = r;
    show_sel();
    say_sel(NULL);
}

static void press(int r) {
    mark_t to = NEW;

    if (rows_gone() || r < 0 || r >= rows_n || is_heading(r)) return;
    if (row_hz(r)) {
        tune(r);
        return;
    }
    row_up[level] = r;
    if (level == KINDS) {
        kind  = groups[r].kind;
        level = KIND;
        fill((mark_t){.row = -1, .id = special});
        say_sel(sp_kind_name(kind));
        return;
    }
    if (of_special()) {
        to           = (mark_t){.row = -1, .id = -1, .hz = guide[r].hz, .start = guide[r].start};
        station_name = sp_name(guide[r].station);
        level        = GUIDE_TIMES;
        fill(to);
        say_sel(station_name);
        return;
    }
    if (level == COUNTRIES) {
        level = STATIONS;
        to.id = station;
    } else {
        station_name = stations[r].name;
        level        = TIMES;
        to           = (mark_t){.row = -1, .id = -1, .hz = stations[r].first.hz, .start = stations[r].first.start};
    }
    fill(to);
    say_sel(level == STATIONS ? bc_country(land) : station_name);
}

/* A level up, else the window closes */
static void back(void) {
    if (!inside()) {
        dialog_destruct();
        return;
    }
    if (rows_gone()) return;
    if (level == TIMES && params.bc_group.x) {
        level = STATIONS;
        fill((mark_t){.row = row_up[STATIONS], .id = station});
    } else if (level == GUIDE_TIMES && params.bc_kinds.x) {
        level = KIND;
        fill((mark_t){.row = row_up[KIND], .id = special});
    } else {
        open_top(row_up[top()]);
    }
    say_sel(NULL);
}

static void list_cb(button_data_t *b) {
    (void)b;
    if (inside()) {
        back();
        return;
    }
    params_uint8_set(&params.bc_list, (params.bc_list.x + 1) % LISTS);
    rows_n = 0;
    open_top(-1);
    say_sel(level == LOCAL ? "Local" : of_special() ? "Special" : "Global");
}

static void filter_cb(button_data_t *b) {
    (void)b;
    bc_part_t      p = part_now();
    params_uint8_t *var = params.bc_list.x == LIST_LOCAL ? &params.bc_local_part : &params.bc_world_part;
    bc_part_t      first = params.bc_list.x == LIST_LOCAL ? BC_FM : BC_MW;

    if (rows_gone()) return;
    params_uint8_set(var, (uint8_t)(p == BC_ALL ? first : p == first ? first + 1 : BC_ALL));
    fill_from_top();
    say_sel(part_name(part_now()));
}

static void show_cb(button_data_t *b) {
    (void)b;
    if (rows_gone()) return;
    params_bool_set(&params.bc_all, !params.bc_all.x);
    fill_from_top();
    say_sel(air_only() ? "On air" : "All");
}

/* The other view, on the station chosen in this one, or on its country */
static void group_cb(button_data_t *b) {
    (void)b;
    if (rows_gone()) return;
    if (of_special()) {
        params_bool_set(&params.bc_kinds, !params.bc_kinds.x);
        open_top(0);
        say_sel(params.bc_kinds.x ? "Grouped" : "Scheduled");
        return;
    }
    params_bool_set(&params.bc_group, !params.bc_group.x);
    open_top(0);
    say_sel(params.bc_group.x ? "By country" : "All stations");
}

static void save_cb(button_data_t *b) {
    (void)b;
    char name[CHANNEL_NAME_MAX], f[80], on[24];
    bool saved;

    if (rows_gone() || sel < 0 || !shown_hz(sel)) return;
    snprintf(name, sizeof(name), "%.*s", (int)sizeof(name) - 1, row_name(sel));
    /* The radio is on the station chosen: what it is on now, which of its frequencies, SAM. Else the row's, untuned */
    if (is_current(sel) || (of_stations() && bc_station_has(stations[sel].id, cparam_i_get(cfg_fg_freq)))) {
        saved = channels_add_named(name);
        freq_text(cparam_i_get(cfg_fg_freq), f, sizeof(f));
        snprintf(on, sizeof(on), " %s", channels_mode_name(cparam_i_get(cfg_cur_mode)));
    } else {
        saved = channels_add_station(name, shown_hz(sel), radio_modes[row_mode(sel)]);
        freq_text(shown_hz(sel), f, sizeof(f));
        snprintf(on, sizeof(on), " %s", mode_names[row_mode(sel)]);
    }
    if (saved) msg_update_text_fmt("Saved channel %s\n%s%s", name, f, on);
    else msg_update_text_fmt("Channel not saved");
}

static void key_cb(lv_event_t *e) {
    switch (*((uint32_t *)lv_event_get_param(e))) {
        case LV_KEY_UP:
        case LV_KEY_LEFT:
            step(-1);
            break;
        case LV_KEY_DOWN:
        case LV_KEY_RIGHT:
            step(1);
            break;
        case LV_KEY_ENTER:
            press(sel);
            break;
        case LV_KEY_ESC:
            back();
            break;
        case KEY_VOL_LEFT_EDIT:
        case KEY_VOL_LEFT_SELECT:
            radio_change_vol(-1);
            break;
        case KEY_VOL_RIGHT_EDIT:
        case KEY_VOL_RIGHT_SELECT:
            radio_change_vol(1);
            break;
        default:
            break;
    }
}

/* MFK press: the encoder sends a click, not ENTER */
static void click_cb(lv_event_t *e) {
    (void)e;
    lv_indev_t *indev = lv_indev_get_act();

    if (indev && lv_indev_get_type(indev) == LV_INDEV_TYPE_ENCODER) press(sel);
}

/* A tap on a row opens or tunes it */
static void tap_cb(lv_event_t *e) {
    (void)e;
    lv_point_t p;
    lv_area_t  a;
    int        r;

    if (rows_gone()) return;
    lv_indev_get_point(lv_indev_get_act(), &p);
    lv_obj_get_content_coords(list, &a);
    r = (p.y - a.y1 + lv_obj_get_scroll_y(list)) / row_h;
    if (p.y < a.y1 || r >= rows_n || is_heading(r)) return;
    sel = r;
    show_sel();
    press(sel);
}

/* ---- the drawing ---- */

typedef struct {
    lv_draw_ctx_t      *ctx;
    lv_draw_label_dsc_t text;
    lv_area_t           row;
} pen_t;

/* One line of a row, from x on and w wide, cut with dots; not lv_draw_label()'s translation, a station keeps its name */
static void put(pen_t *pen, int x, int w, bool right, lv_color_t color, const char *s) {
    lv_draw_label_dsc_t *d = &pen->text;
    int                  len = strlen(s), lh = lv_font_get_line_height(d->font);
    lv_area_t            a;
    char                 cut[100];

    if (lv_txt_get_width(s, len, d->font, d->letter_space, LV_TEXT_FLAG_NONE) > w) {
        if (len > (int)sizeof(cut) - 4) len = sizeof(cut) - 4;
        memcpy(cut, s, len);
        do {
            while (len && ((unsigned char)cut[len - 1] & 0xC0) == 0x80) len--;      /* a whole character off */
            if (len) len--;
            strcpy(cut + len, "...");
        } while (len && lv_txt_get_width(cut, len + 3, d->font, d->letter_space, LV_TEXT_FLAG_NONE) > w);
        s = cut;
    }
    a.x1     = pen->row.x1 + x;
    a.x2     = a.x1 + w - 1;
    a.y1     = pen->row.y1 + (row_h - lh) / 2;
    a.y2     = a.y1 + lh - 1;
    d->color = color;
    d->align = right ? LV_TEXT_ALIGN_RIGHT : LV_TEXT_ALIGN_LEFT;
    (lv_draw_label)(pen->ctx, d, &a, s, NULL);
}

static void block(pen_t *pen, int x, int y, int w, int h, int radius, lv_color_t color) {
    lv_draw_rect_dsc_t d;
    lv_area_t          a = {.x1 = pen->row.x1 + x, .y1 = pen->row.y1 + y};

    a.x2 = a.x1 + w - 1;
    a.y2 = a.y1 + h - 1;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = color;
    d.radius   = radius;
    lv_draw_rect(pen->ctx, &d, &a);
}

/* Green on the air, grey not. On a chosen row whose colour swallows them, and in 1bit, which has no grey: in the
 * text's colour, filled or a ring */
static void dot(pen_t *pen, int r, bool on) {
    int        y = (row_h - 10) / 2;
    lv_color_t paper = r == sel ? TC(sel_bg) : TC(near_bg), color = on ? TC(ok) : lv_color_hex(0x808080);
    bool       plain = theme_shape.mono;

    if (r == sel && LV_ABS(lv_color_brightness(color) - lv_color_brightness(paper)) < 40) plain = true;
    if (plain) color = r == sel ? TC(sel_text) : TC(text);
    block(pen, PAD, y, 10, 10, 5, color);
    if (plain && !on) block(pen, PAD + 2, y + 2, 6, 6, 3, paper);
}

/* Four bars, as the WiFi's: of the ones not reached only their foot */
static void bars(pen_t *pen, int x, int n, lv_color_t on, lv_color_t off) {
    for (int i = 0; i < 4; i++) {
        int h = i < n ? 5 + 4 * i : 3;

        block(pen, x + i * 9, row_h - 9 - h, 6, h, 0, i < n ? on : off);
    }
}

/* Flag k of flags.h, as the FT8 list's; nothing for none, its place stays */
static void flag(pen_t *pen, int x, int k) {
    const lv_img_dsc_t *img = table_view_flag(k);
    lv_draw_img_dsc_t   d;
    lv_area_t           a;

    if (!img) return;
    lv_draw_img_dsc_init(&d);
    a.x1 = pen->row.x1 + x;
    a.x2 = a.x1 + img->header.w - 1;
    a.y1 = pen->row.y1 + (row_h - img->header.h) / 2;
    a.y2 = a.y1 + img->header.h - 1;
    lv_draw_img(pen->ctx, &d, &a, img);
}

/* "14:00-15:00" */
static const char *hours_text(const bc_time_t *t, char *s, size_t size) {
    snprintf(s, size, "%02i:%02i-%02i:%02i", t->start / 60, t->start % 60, t->stop / 60, t->stop % 60);
    return s;
}

static void draw_row(pen_t *pen, int r) {
    lv_color_t main = r == sel ? TC(sel_text) : TC(text), more = r == sel ? TC(sel_text) : TC(text_dim);
    lv_color_t value = r == sel ? TC(sel_text) : TC(accent);
    char       s[96], f[24];

    switch (level) {
        case LOCAL: {
            int xm = RIGHT(33) - 2 * PAD - w.mode, xf = xm - MODE_GAP - w.freq;

            dot(pen, r, local[r].on_air);
            put(pen, PAD + DOT_W, xf - 2 * PAD - DOT_W, false, main, local[r].name);
            put(pen, xf, w.freq, true, value, freq_text(local[r].hz, f, sizeof(f)));
            put(pen, xm, w.mode, false, more, mode_text(r));
            bars(pen, RIGHT(33), bc_strength(local[r].hz, local[r].field), r == sel ? TC(sel_text) : TC(ok), TC(off));
            break;
        }

        case WORLD: {
            const bc_station_t *st = &stations[r];
            int                 x = PAD + DOT_W;

            dot(pen, r, st->on_air);
            put(pen, x, w.name, false, main, st->name);
            x += w.name + PAD;
            put(pen, x, w.freq, true, value, freq_text(st->first.hz, f, sizeof(f)));
            x += w.freq + MODE_GAP;
            put(pen, x, w.mode, false, more, mode_text(r));
            x += w.mode + 6;
            if (st->freqs > 1) {
                snprintf(s, sizeof(s), "+%i", st->freqs - 1);
                put(pen, x, w.more, false, more, s);
            }
            x += w.more + PAD;
            flag(pen, x, bc_country_flag(st->country));
            put(pen, x + FLAG_ROOM, w.land, false, more, bc_country(st->country));
            break;
        }

        case KINDS:
            dot(pen, r, groups[r].on);
            put(pen, PAD + DOT_W, RIGHT(430) - DOT_W, false, main, sp_kind_name(groups[r].kind));
            if (groups[r].on) {
                snprintf(s, sizeof(s), _("%i on the air"), groups[r].on);
                put(pen, RIGHT(420), 200, true, more, s);
            }
            snprintf(s, sizeof(s), _(groups[r].stations == 1 ? "%i station" : "%i stations"), groups[r].stations);
            put(pen, RIGHT(200), 200, true, value, s);
            break;

        case GUIDE:
        case KIND: {
            const sp_row_t *g = &guide[r];
            bool            on = g->when == SP_ON || g->when == SP_ALL_DAY;
            int             x = PAD + DOT_W;

            dot(pen, r, on);
            put(pen, x, w.when, false, value, when_text(r, s, sizeof(s)));
            x += w.when + PAD;
            put(pen, x, w.special, false, main, sp_name(g->station));
            x += w.special + PAD;
            put(pen, x, w.freq, true, value, freq_text(g->hz, f, sizeof(f)));
            x += w.freq + MODE_GAP;
            put(pen, x, w.mode, false, more, mode_text(r));
            x += w.mode + 6;
            if (g->freqs > 1) {
                snprintf(s, sizeof(s), "+%i", g->freqs - 1);
                put(pen, x, w.more, false, more, s);
            }
            flag(pen, RIGHT(16), sp_flag(g->station));
            break;
        }

        case GUIDE_TIMES: {
            const sp_row_t *g = &guide[r];
            int             x = PAD + DOT_W;

            dot(pen, r, g->when == SP_ON || g->when == SP_ALL_DAY);
            put(pen, x, w.when, false, main, when_text(r, s, sizeof(s)));
            x += w.when + PAD;
            put(pen, x, w.freq, true, value, freq_text(g->hz, f, sizeof(f)));
            x += w.freq + MODE_GAP;
            put(pen, x, w.mode, false, more, mode_text(r));
            x += w.mode + 16;
            sp_hours_text(g, s, sizeof(s));
            put(pen, x, s[0] ? text_w(s) + 1 : 0, false, more, s);
            if (s[0]) x += text_w(s) + 2 * PAD;
            put(pen, x, RIGHT(0) - x, false, main, sp_line_name(g));
            break;
        }

        case COUNTRIES:
            flag(pen, PAD, countries[r].flag);
            put(pen, PAD + FLAG_ROOM, RIGHT(210) - FLAG_ROOM, false, main, countries[r].name);
            snprintf(s, sizeof(s), _(countries[r].stations == 1 ? "%i station" : "%i stations"), countries[r].stations);
            put(pen, RIGHT(200), 200, true, value, s);
            break;

        case STATIONS: {
            const bc_station_t *st = &stations[r];
            int                 x = PAD + DOT_W;

            dot(pen, r, st->on_air);
            put(pen, x, w.name, false, main, st->name);
            x += w.name + PAD;
            put(pen, x, w.freq, true, value, freq_text(st->first.hz, f, sizeof(f)));
            x += w.freq + MODE_GAP;
            put(pen, x, w.mode, false, more, mode_text(r));
            x += w.mode + 16;
            if (st->freqs == 1) {
                bc_time_languages(&st->first, s, sizeof(s));
                put(pen, x, RIGHT(w.hours + PAD) - x, false, more, s);
                put(pen, RIGHT(w.hours), w.hours, true, more, hours_text(&st->first, f, sizeof(f)));
            } else {
                if (st->on_air && air_only()) snprintf(s, sizeof(s), _("%i on the air"), st->on_air);
                else if (st->on_air) snprintf(s, sizeof(s), _("%i on the air, %i in all"), st->on_air, st->times);
                else snprintf(s, sizeof(s), _("%i times"), st->times);
                put(pen, x, RIGHT(0) - x, true, more, s);
            }
            break;
        }

        case TIMES: {
            const bc_time_t *t = &times[r];
            int              m = bc_metres(t->hz), n, x = PAD + DOT_W;

            dot(pen, r, t->on_air);
            put(pen, x, w.freq, true, value, freq_text(t->hz, f, sizeof(f)));
            x += w.freq + MODE_GAP;
            put(pen, x, w.mode, false, more, mode_text(r));
            x += w.mode + 16;
            put(pen, x, w.hours, false, main, hours_text(t, f, sizeof(f)));
            x += w.hours + PAD;
            bc_time_days(t, s, sizeof(s));
            put(pen, x, w.days, false, more, s);
            x += w.days;
            bc_time_languages(t, s, sizeof(s));
            n = strlen(s);
            if (n && n < (int)sizeof(s) - 3) {
                bc_time_target(t, s + n + 3, sizeof(s) - n - 3);
                if (s[n + 3]) memcpy(s + n, " - ", 3);
            } else if (!n) {
                bc_time_target(t, s, sizeof(s));
            }
            put(pen, x, RIGHT(w.metres + FLAG_ROOM + PAD) - x, false, main, s);
            flag(pen, RIGHT(w.metres + FLAG_ROOM), bc_time_flag(t));    /* where it is sent from */
            if (m) snprintf(s, sizeof(s), "%i m", m);
            else snprintf(s, sizeof(s), "%s", bc_part_of(t->hz) == BC_MW ? "MW" : "");
            put(pen, RIGHT(w.metres), w.metres, true, more, s);
            break;
        }
    }
}

static void draw_cb(lv_event_t *e) {
    const lv_area_t *was;
    lv_area_t        body, clip;
    pen_t            pen = {.ctx = lv_event_get_draw_ctx(e)};
    int              top, last;

    /* The timer makes the rows again */
    if ((level != LOCAL && bc_world_stale()) || (of_special() && sp_stale())) return;
    lv_obj_get_content_coords(list, &body);
    if (!_lv_area_intersect(&clip, &body, pen.ctx->clip_area)) return;
    was                = pen.ctx->clip_area;
    pen.ctx->clip_area = &clip;
    lv_draw_label_dsc_init(&pen.text);
    lv_obj_init_draw_label_dsc(list, LV_PART_MAIN, &pen.text);

    top  = body.y1 - lv_obj_get_scroll_y(list);
    last = LV_MIN(rows_n - 1, (clip.y2 - top) / row_h);
    /* Nothing of a row that does not fit, but while a finger scrolls */
    if ((body.y1 - top) % row_h == 0) last = LV_MIN(last, (body.y1 - top) / row_h + in_sight() - 1);
    for (int r = LV_MAX(0, (clip.y1 - top) / row_h); r <= last; r++) {
        lv_draw_rect_dsc_t d;

        pen.row = (lv_area_t){body.x1, top + r * row_h, body.x2, top + (r + 1) * row_h - 1};
        if (is_heading(r)) {
            put(&pen, PAD, RIGHT(PAD), false, TC(text_head), level == LOCAL ? local[r].name
                                               : level == GUIDE ? sp_guide_head(&guide[r]) : sp_kind_name(guide[r].head));
            continue;
        }
        if (r == sel) {
            lv_draw_rect_dsc_init(&d);
            d.bg_color     = TC(sel_bg);
            d.border_color = TC(sel_border);
            d.border_width = 2;
            lv_draw_rect(pen.ctx, &d, &pen.row);
        } else if (is_current(r)) {
            block(&pen, 0, 0, lv_area_get_width(&pen.row), row_h, 0, TC(near_bg));
            if (theme_shape.mono) block(&pen, 0, 0, 4, row_h, 0, TC(text));     /* near_bg is the paper there: a bar */
        }
        draw_row(&pen, r);
    }
    pen.ctx->clip_area = was;
}

/* The list's height, for LVGL's scrolling: at its end too a whole row is at the top */
static void size_cb(lv_event_t *e) {
    lv_point_t *p = lv_event_get_param(e);
    int         h = lv_obj_get_content_height(list);

    if (rows_n * row_h > h) p->y = LV_MAX(p->y, rows_n * row_h + h % row_h);
}

/* ---- the window ---- */

static void freq_changed(Subject *subj, void *user_data) {
    (void)subj;
    (void)user_data;
    if (list) lv_obj_invalidate(list);
}

/* The rows again, the one chosen where it is on the screen though some before it are gone: a finger may have scrolled
 * the list away from it, too */
static void refresh(mark_t to) {
    int y = lv_obj_get_scroll_y(list), was = sel;

    fill(to);
    if (sel < 0 || was < 0) return;
    y = LV_CLAMP(0, y + (sel - was) * row_h, LV_MAX(0, rows_n - in_sight()) * row_h);
    lv_obj_scroll_to_y(list, y, LV_ANIM_OFF);
}

static mark_t lent;     /* the row chosen before the lists were read again for another reader: it goes by them */

bool dialog_broadcasts_lists_open(void) {
    if (dialog.run && list) lent = mark_of(sel);
    return special_ready();
}

void dialog_broadcasts_lists_done(void) {
    if (dialog.run && list) {
        refresh(lent);
        return;
    }
    bc_world_close();
    sp_close();
    world_open = false;
}

/* A station starts or stops with the minute; the locator changes on the road, and its stations take a moment to read */
static void tick_cb(lv_timer_t *t) {
    (void)t;
    if (level == LOCAL) {
        const char *qth = station_qth();

        if (strncmp(around, qth, sizeof(around) - 1) || time(NULL) / 60 != filled) refresh(mark_of(sel));
        else local_stations_set_place(qth, NULL);
    } else if (!rows_gone() && (time(NULL) / 60 != filled || !rows_n)) {
        refresh(mark_of(sel));
    }
}

/* The columns, by the theme's font: a big one leaves less to the names, which end in dots then */
static void columns(void) {
    int left;

    w.freq   = text_w("17720.5 kHz");
    w.mode   = text_w("DRM");
    for (size_t i = 0; i < sizeof(mode_names) / sizeof(mode_names[0]); i++) w.mode = LV_MAX(w.mode, text_w(mode_names[i]));
    w.more   = text_w("+188");
    w.hours  = text_w("00:00-00:00");
    w.metres = text_w("120 m");
    left     = RIGHT(0) - PAD - DOT_W - w.freq - MODE_GAP - w.mode - 6 - w.more - FLAG_ROOM - 2 * PAD;
    w.name   = LV_MIN(left * 3 / 5, text_w("XSQ Guangzhou Meteo Fax") + 10);
    w.land   = left - w.name;
}

static void construct_cb(lv_obj_t *parent) {
    int wide;

    dialog.obj = dialog_init(parent);
    app_frame_create(&frame, dialog.obj);
    lv_obj_set_width(frame.head_left, 610);     /* a long station's name; the time beside it is short */
    count = lv_label_create(dialog.obj);
    lv_obj_set_style_text_font(count, &sony_20, 0);
    lv_obj_set_style_text_color(count, lv_color_hex(APP_FRAME_DIM), 0);
    lv_obj_set_style_text_align(count, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_long_mode(count, LV_LABEL_LONG_CLIP);
    wide = lv_txt_get_width("888 of 888 stations", 19, &sony_20, 0, LV_TEXT_FLAG_NONE);
    lv_obj_set_width(count, wide);
    lv_obj_set_pos(count, DIALOG_W - 18 - wide, DIALOG_H - APP_FRAME_STATUS_H - 4);
    lv_obj_set_width(frame.status, DIALOG_W - 2 * 18 - wide - 14);
    about = lv_label_create(dialog.obj);
    lv_obj_set_style_text_font(about, &sony_20, 0);
    lv_obj_set_style_text_color(about, TC(text), 0);
    lv_label_set_long_mode(about, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_x(about, 18);
    lv_obj_set_width(about, DIALOG_W - 2 * 18);

    list = lv_obj_create(dialog.obj);
    app_frame_body(list);
    lv_obj_set_style_pad_all(list, 0, 0);
    lv_obj_set_style_text_font(list, ROW_FONT, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    columns();
    lv_obj_add_event_cb(list, size_cb, LV_EVENT_GET_SELF_SIZE, NULL);
    lv_obj_add_event_cb(list, draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(list, tap_cb, LV_EVENT_CLICKED, NULL);

    note = lv_obj_create(dialog.obj);
    app_frame_body(note);
    lv_obj_clear_flag(note, LV_OBJ_FLAG_SCROLLABLE);
    note_text = lv_label_create(note);
    lv_obj_set_width(note_text, APP_FRAME_W - 60);
    lv_obj_set_style_text_align(note_text, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(note_text, &sony_22, 0);
    lv_obj_set_style_text_color(note_text, TC(text), 0);
    lv_obj_center(note_text);

    /* The window takes the MFK */
    lv_group_add_obj(keyboard_group, dialog.obj);
    lv_obj_add_event_cb(dialog.obj, key_cb, LV_EVENT_KEY, NULL);
    lv_obj_add_event_cb(dialog.obj, click_cb, LV_EVENT_CLICKED, NULL);
    voice_focus_quiet(dialog.obj);      /* say_sel() speaks the rows */
    lv_group_focus_obj(dialog.obj);
    lv_group_set_editing(keyboard_group, true);

    rows_n = 0;
    open_top(-1);
    say_sel("Broadcasts. Small knob: the stations, press: tune or open. F1 list or back, F2 filter, F3 on air or all, "
            "F4 by country, or by time or kind, F5 save");
    freq_obs = subject_subscribe_delayed((Subject *)cfg_fg_freq, freq_changed, NULL);
    timer    = lv_timer_create(tick_cb, 1000, NULL);
}

static void destruct_cb(void) {
    if (freq_obs) param_unsubscribe((Observer *)freq_obs);
    freq_obs = NULL;
    lv_timer_del(timer);
    lv_group_remove_obj(dialog.obj);
    bc_world_close();
    sp_close();
    list       = NULL;
    world_open = false;
    rows_n     = 0;
    sel        = -1;
}
