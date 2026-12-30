/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  OpenX6X00 - The receiver lent to a client of the MCP server (mcp_ear.h)
 */

#include "mcp_ear.h"

#include "app_window.h"
#include "band_keep.h"
#include "cfg/cfg_api.h"
#include "cfg/scope_zoom.h"
#include "dxcc.h"
#include "mcp_ear_modes.h"
#include "mcp_radio.h"
#include "msg_box.h"
#include "qth/qth.h"
#include "radio.h"
#include "rtty.h"
#include "screen_light.h"
#include "screen_main.h"
#include "smeter.h"
#include "station.h"

#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define TICK_MS    250
#define SETTLE_MS  300      /* after a tune: what is heard is still of the frequency before */
#define ROWS_MAX   400      /* waiting for the client: more go lost, and are counted */
#define TEXT_MAX   4000

/* LVGL thread */
static struct {
    const ear_mode_t *mode;     /* NULL: tuned, no decoder */
    int               id;
    int32_t           dial;
    int               radio_mode, vfo;
    int32_t           zoom;     /* the operator's, 0 not changed */
    uint32_t          asked;    /* lv_tick of the client's last request */
    lv_timer_t       *timer;
    char              kind[16];
} ear;

static atomic_bool on;
static int         last_id, over_id;
static const char *over_why = "";       /* how session over_id ended */

/* What was heard, until the client takes it */
static pthread_mutex_t row_lock = PTHREAD_MUTEX_INITIALIZER;
static cJSON          *rows;
static int             rows_n, rows_lost;
static char            text[TEXT_MAX];
static size_t          text_n;

/* The audio thread's */
static pthread_mutex_t   feed_lock = PTHREAD_MUTEX_INITIALIZER;
static const ear_mode_t *feeding;
static atomic_bool       wanted;
static uint32_t          skip;          /* samples still of the frequency before */

/* ---- what was heard ---- */

void ear_row(cJSON *row) {
    if (!row) return;
    if (!cJSON_HasObjectItem(row, "at")) cJSON_AddNumberToObject(row, "at", time(NULL));
    pthread_mutex_lock(&row_lock);
    if (!rows) rows = cJSON_CreateArray();
    if (rows && rows_n < ROWS_MAX) {
        cJSON_AddItemToArray(rows, row);
        rows_n++;
        row = NULL;
    } else {
        rows_lost++;
    }
    pthread_mutex_unlock(&row_lock);
    cJSON_Delete(row);
}

void ear_text(const char *s) {
    pthread_mutex_lock(&row_lock);
    for (; *s && text_n < sizeof(text) - 1; s++)
        if (*s == '\n' || ((unsigned char)*s >= 0x20 && (unsigned char)*s <= 0x7E)) text[text_n++] = *s;
    pthread_mutex_unlock(&row_lock);
}

void ear_ascii(cJSON *row, const char *name, const char *s) {
    char   out[1200];
    size_t n = 0;

    for (; *s && n < sizeof(out) - 1; s++) out[n++] = (unsigned char)*s < 0x20 || (unsigned char)*s > 0x7E ? ' ' : *s;
    out[n] = 0;
    cJSON_AddStringToObject(row, name, out);
}

static double bearing(double lat1, double lon1, double lat2, double lon2) {
    double r = M_PI / 180.0, d = (lon2 - lon1) * r;
    double b = atan2(sin(d) * cos(lat2 * r), cos(lat1 * r) * sin(lat2 * r) - sin(lat1 * r) * cos(lat2 * r) * cos(d)) / r;

    return b < 0 ? b + 360.0 : b;
}

void ear_station(cJSON *row, const char *call, const char *grid) {
    const char *country = NULL, *prefix = NULL, *qth = station_qth();
    double      lat, lon, my_lat, my_lon;
    bool        there = false;

    if (call[0]) {
        ear_ascii(row, "call", call);
        if (dxcc_lookup(call, &country, &prefix) && country) {
            const char *continent = dxcc_continent(call);

            ear_ascii(row, "country", country);
            if (continent) ear_ascii(row, "continent", continent);
        }
    }
    if (strlen(grid) >= 4 && qth_grid_check(grid)) {
        ear_ascii(row, "locator", grid);
        qth_str_to_pos(grid, &lat, &lon);
        there = true;
    } else if (call[0] && dxcc_pos(call, &lat, &lon)) {
        there = true;           /* the middle of its country */
        cJSON_AddBoolToObject(row, "about", true);
    }
    if (there && strlen(qth) >= 4) {
        qth_str_to_pos(qth, &my_lat, &my_lon);
        cJSON_AddNumberToObject(row, "distance_km", round(qth_pos_dist(my_lat, my_lon, lat, lon)));
        cJSON_AddNumberToObject(row, "bearing_deg", round(bearing(my_lat, my_lon, lat, lon)));
    }
}

static void rows_forget(void) {
    pthread_mutex_lock(&row_lock);
    cJSON_Delete(rows);
    rows   = NULL;
    rows_n = rows_lost = 0;
    text_n = 0;
    pthread_mutex_unlock(&row_lock);
}

static void rows_take(cJSON *r) {
    cJSON *got;

    pthread_mutex_lock(&row_lock);
    got = rows ? rows : cJSON_CreateArray();
    text[text_n] = 0;
    if (text_n) cJSON_AddStringToObject(r, "text", text);
    if (rows_lost) cJSON_AddNumberToObject(r, "lost", rows_lost);
    rows   = NULL;
    rows_n = rows_lost = 0;
    text_n = 0;
    pthread_mutex_unlock(&row_lock);
    cJSON_AddItemToObject(r, "rows", got);
}

/* ---- the audio ---- */

bool mcp_ear_wants_audio(void) {
    return atomic_load(&wanted);
}

void mcp_ear_put_audio(size_t n, const float *x) {
    pthread_mutex_lock(&feed_lock);
    if (skip >= n) {
        skip -= n;
    } else if (feeding) {
        feeding->feed(x + skip, n - skip);
        skip = 0;
    }
    pthread_mutex_unlock(&feed_lock);
}

static void feed_set(const ear_mode_t *m) {
    pthread_mutex_lock(&feed_lock);
    feeding = m && m->feed ? m : NULL;
    skip    = SETTLE_MS * EAR_RATE / 1000;
    pthread_mutex_unlock(&feed_lock);
    atomic_store(&wanted, m && m->feed);
}

/* ---- the session ---- */

bool mcp_ear_on(void) {
    return atomic_load(&on);
}

static void decoder_close(void) {
    const ear_mode_t *m = ear.mode;

    feed_set(NULL);         /* the audio thread is out of it from here on */
    ear.mode = NULL;
    if (m && m->close) m->close();
    if (m) ear_mode_session(0);
}

/* back: the radio where the operator had it; else it was taken somewhere by hand, and stays there */
static void session_end(bool back, const char *why) {
    if (!atomic_load(&on)) return;
    decoder_close();
    lv_timer_del(ear.timer);
    ear.timer = NULL;
    if (ear.zoom && cparam_i_get(cfg_cur_mode) == ear.radio_mode) param_i_set(cfg_mode_zoom, ear.zoom);
    ear.zoom = 0;
    radio_hold_rx_filter(0, 0);
    radio_set_rx_dsp_off(false);
    atomic_store(&on, false);           /* before the memory is saved or loaded: mem_save asks for a yield */
    over_id  = ear.id;
    over_why = why;
    if (!back) band_keep_stay();
    else if (!band_keep_end()) mem_load(MEM_BACKUP_ID);
}

void mcp_ear_yield(void) {
    session_end(true, "An app was opened on the radio");
}

static bool moved(void) {
    return cparam_i_get(cfg_fg_freq) != ear.dial || cparam_i_get(cfg_cur_mode) != ear.radio_mode ||
           param_i_get(cfg_band_current_vfo) != ear.vfo;
}

static void tick(lv_timer_t *t) {
    (void)t;
    if (radio_get_state() != RADIO_RX || mcp_radio_on_air()) session_end(false, "The radio was used to transmit");
    else if (moved()) session_end(false, "The dial or the mode was changed on the radio");
    else if (lv_tick_elaps(ear.asked) > EAR_LEASE_MS) session_end(true, "Nobody asked for what it heard");
    else if (ear.mode && ear.mode->tick) ear.mode->tick();
}

/* An app has the receiver: its window listens, or puts the radio back when it closes */
static bool app_listens(void) {
    return dialog_need_audio() || dialog_restores_radio() || rtty_get_state() != RTTY_OFF;
}

static int number(const cJSON *req, const char *name, int low, int high, int otherwise) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(req, name);

    return cJSON_IsNumber(v) && v->valuedouble >= low && v->valuedouble <= high ? (int)v->valuedouble : otherwise;
}

static int mode_named(const char *name) {
    for (int i = 0; name && i <= radio_mode_wfm; i++)
        if (mcp_radio_mode_name(i) && !strcasecmp(name, mcp_radio_mode_name(i))) return i;
    return -1;
}

static cJSON *answer(void) {
    cJSON *r = cJSON_CreateObject();

    if (!r) return NULL;
    cJSON_AddStringToObject(r, "t", "ear");
    cJSON_AddNumberToObject(r, "id", ear.id);
    cJSON_AddBoolToObject(r, "on", atomic_load(&on));
    if (atomic_load(&on)) {
        cJSON_AddNumberToObject(r, "dial", ear.dial);
        cJSON_AddStringToObject(r, "mode", mcp_radio_mode_name(ear.radio_mode));
        cJSON_AddStringToObject(r, "kind", ear.kind);
        cJSON_AddNumberToObject(r, "db", round(meter_get_db() * 10.0) / 10.0);
        if (ear.mode && ear.mode->state) ear.mode->state(r);
    }
    return r;
}

static cJSON *start(const cJSON *req, const char **err) {
    const cJSON      *kind = cJSON_GetObjectItemCaseSensitive(req, "kind"), *who = cJSON_GetObjectItemCaseSensitive(req, "who");
    const cJSON      *named = cJSON_GetObjectItemCaseSensitive(req, "mode");
    const char       *name = cJSON_IsString(kind) ? kind->valuestring : "";
    bool              look = !strcmp(name, "look"), again = atomic_load(&on);
    const ear_mode_t *m    = look ? NULL : ear_mode_find(name);
    ear_want_t        w    = {
        .hz        = number(req, "hz", 1, INT32_MAX, 0),
        .rate      = number(req, "rate", 1000, 30000, 4545),
        .shift     = number(req, "shift", 20, 1000, 170),
        .reverse   = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(req, "reverse")),
        .tones     = number(req, "tones", 2, 256, 8),
        .width     = number(req, "width", 125, 2000, 250),
        .contestia = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(req, "contestia")),
        .seconds   = number(req, "seconds", 1, 30, 5),
        .again     = again,
    };
    int     radio_mode, span = number(req, "span", 1, INT32_MAX, 0), low = m ? m->low : 0, high = m ? m->high : 0;
    int32_t dial, zoom = 0;

    if (!look && !m) {
        *err = "The radio has no such decoder";
        return NULL;
    }
    radio_mode = m && m->mode != EAR_MODE_ASKED ? m->mode : mode_named(cJSON_IsString(named) ? named->valuestring : NULL);
    if (radio_mode < 0) radio_mode = cparam_i_get(cfg_cur_mode);
    dial = w.hz - (m ? ear_mode_centre(m) : 0);
    if (!w.hz || !cfg_is_valid_hw_freq(dial)) {
        *err = "The radio does not receive on that frequency";
        return NULL;
    }
    if (radio_mode == radio_mode_wfm && !(radio_caps() & HW_CAP_SAM_WFM)) {
        *err = "The radio has no such mode";
        return NULL;
    }
    if (again && number(req, "id", 1, INT32_MAX, 0) != ear.id) {
        *err = "The receiver is lent to another listening job";
        return NULL;
    }
    if (mcp_radio_on_air()) {
        *err = "The radio is transmitting";
        return NULL;
    }
    if (!again) {
        if (mcp_radio_held()[0]) {
            *err = mcp_radio_held();
            return NULL;
        }
        if (app_listens()) {
            *err = "An app on the radio is using the receiver: it has to be closed there first";
            return NULL;
        }
        mem_save(MEM_BACKUP_ID);
        band_keep_begin();
        ear.id    = ++last_id;
        ear.zoom  = 0;
        ear.timer = lv_timer_create(tick, TICK_MS, NULL);
    } else {
        decoder_close();
    }
    rows_forget();
    atomic_store(&on, true);
    snprintf(ear.kind, sizeof(ear.kind), "%s", name);

    /* The filter first: the radio takes it with the mode */
    if (low < 0) {
        high = param_i_get(cfg_key_tone) - low;
        low  = LV_MAX(50, param_i_get(cfg_key_tone) + low);
    }
    radio_hold_rx_filter(low, high);
    radio_set_rx_dsp_off(high > 0);
    main_screen_set_freq((uint64_t)dial);
    cparam_i_set(cfg_cur_mode, radio_mode);
    ear.dial       = cparam_i_get(cfg_fg_freq);
    ear.radio_mode = cparam_i_get(cfg_cur_mode);
    ear.vfo        = param_i_get(cfg_band_current_vfo);
    ear.asked      = lv_tick_get();
    if (ear.dial != dial || ear.radio_mode != radio_mode) {
        session_end(true, "It could not be tuned");
        *err = "The radio could not be tuned there";
        return NULL;
    }
    for (int32_t z = ZOOM_WIDEST; span; z = zoom_step(z, 1)) {
        if (zoom_span_hz(z) == span) zoom = z;
        if (z == 8) break;
    }
    if (zoom && zoom != param_i_get(cfg_mode_zoom)) {
        if (!ear.zoom) ear.zoom = param_i_get(cfg_mode_zoom);
        param_i_set(cfg_mode_zoom, zoom);
    }
    ear_mode_session(dial);
    if (m) {
        if (m->open && !m->open(&w, err)) {
            session_end(true, "The decoder did not start");
            if (!*err) *err = "The decoder did not start";
            return NULL;
        }
        ear.mode = m;
        feed_set(m);
    }
    if (!again || !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(req, "quiet")))
        msg_update_text_fmt("%.20s: %s %d.%03d.%d", cJSON_IsString(who) ? who->valuestring : "Claude",
                            look ? "looking at" : "listening on", (int)(w.hz / 1000000), (int)(w.hz / 1000 % 1000),
                            (int)(w.hz % 1000 / 100));
    return answer();
}

cJSON *mcp_ear_request(const cJSON *req, const char **err) {
    const cJSON *what = cJSON_GetObjectItemCaseSensitive(req, "do");
    int          id   = number(req, "id", 1, INT32_MAX, 0);
    cJSON       *r;

    if (!cJSON_IsString(what)) {
        *err = "Bad request";
        return NULL;
    }
    if (!strcmp(what->valuestring, "start")) return start(req, err);
    if (id != ear.id || !id) {
        *err = "That listening job is over";
        return NULL;
    }
    ear.asked = lv_tick_get();
    if (!strcmp(what->valuestring, "hit")) {        /* what was waited for, on the screen */
        const cJSON *words = cJSON_GetObjectItemCaseSensitive(req, "text");

        backlight_notice();
        msg_schedule_long_text_fmt("%.60s", cJSON_IsString(words) ? words->valuestring : "Heard");
        return answer();
    }
    if (!strcmp(what->valuestring, "stop")) {
        decoder_close();        /* what it still has comes with the answer */
        session_end(true, "Finished");
    } else if (strcmp(what->valuestring, "read")) {
        *err = "Bad request";
        return NULL;
    }
    if (!(r = answer())) return NULL;
    rows_take(r);
    if (!atomic_load(&on)) cJSON_AddStringToObject(r, "why", over_id == id ? over_why : "");
    return r;
}
