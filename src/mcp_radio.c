/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  OpenX6X00 - What a client of the MCP server may ask of the radio, receive only (mcp_radio.h)
 */

#include "mcp_radio.h"

#include "band_plan.h"
#include "board.h"
#include "broadcast_db.h"
#include "broadcasts.h"
#include "cfg/cfg_api.h"
#include "cfg/scope_zoom.h"
#include "cluster/client.h"
#include "control_owner.h"
#include "cw_encoder.h"
#include "dialog_broadcasts.h"
#include "dsp.h"
#include "ft8/decode_list.h"
#include "i18n.h"
#include "local_stations.h"
#include "mcp_ear.h"
#include "msg_box.h"
#include "radio.h"
#include "remote_psd.h"
#include "remote_server.h"
#include "screen_light.h"
#include "screen_main.h"
#include "smeter.h"
#include "special_stations.h"
#include "station.h"
#include "tx_player.h"
#include "voice_net.h"
#include "wfm_filter.h"
#include "winlink.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define LINES_MAX 1500

/* radio_mode_t's and radio_agc_t's names, as the web server's MODES and AGCS */
static const char *const mode_names[] = {"LSB", "LSB-D", "USB", "USB-D", "CW", "CWR", "AM", "NFM", "SAM", "WFM"};
static const char *const agc_names[]  = {"OFF", "SLOW", "FAST", "AUTO"};

const char *mcp_radio_mode_name(int mode) {
    return mode >= 0 && mode < COUNT(mode_names) ? mode_names[mode] : NULL;
}

static int last_mode(void) {
    return radio_caps() & HW_CAP_SAM_WFM ? radio_mode_wfm : radio_mode_nfm;
}

/* ---- the receiver ---- */

/* On the air, or about to be: nothing is changed under a transmission */
bool mcp_radio_on_air(void) {
    return ctl_transmitting() || radio_get_ptt() || radio_get_modem() || tx_player_busy() || winlink_busy();
}

/* Why the dial, the mode and the filter are not a client's now, "" when they are. What transmits by itself (a beacon
 * in its pause, a repeater, an app that answers a call) keeps the frequency it was started on: a retune would move its
 * next transmission. LVGL thread */
const char *mcp_radio_held(void) {
    static char       why[96];
    const char       *app = main_screen_digital_app();
    const vnet_app_t *net = vnet_current();
    ctl_info_t        owner;

    ctl_get(&owner);
    if (mcp_radio_on_air()) return "The radio is transmitting";
    if (cw_encoder_state() != CW_ENCODER_IDLE || cw_encoder_slow()) return "A CW message or beacon is on";
    if (net) {
        vnet_status_t st;

        vnet_status(net, &st);
        if (st.link) return "The repeater is on";
    }
    if (owner.kind != CTL_NONE && owner.kind != CTL_LOCAL) {
        snprintf(why, sizeof(why), "%s has control of the radio", owner.name[0] ? owner.name : "Another program");
        for (char *c = why; *c; c++)        /* a browser's own name, in the socket's plain error line */
            if (*c == '"' || *c == '\\' || (unsigned char)*c < 0x20) *c = ' ';
        return why;
    }
    if (app) {
        snprintf(why, sizeof(why), "The %s app is open on the radio and holds the frequency", app);
        return why;
    }
    if (main_screen_freq_locked()) return "The frequency is locked on the radio";
    if (main_screen_mode_locked() || main_screen_band_locked()) return "An app on the radio holds the mode";
    return "";
}

cJSON *mcp_radio_state(void) {
    cJSON      *r    = cJSON_CreateObject();
    int32_t     mode = cparam_i_get(cfg_cur_mode), agc = cparam_i_get(cfg_cur_agc);
    const char *app  = main_screen_digital_app();
    bool        on_a = param_i_get(cfg_band_current_vfo) == RADIO_VFO_A;
    cJSON      *spans, *vfos;

    if (!r) return NULL;
    cJSON_AddStringToObject(r, "t", "rx");
    cJSON_AddNumberToObject(r, "hz", cparam_i_get(cfg_fg_freq));
    cJSON_AddStringToObject(r, "mode", mode >= 0 && mode < COUNT(mode_names) ? mode_names[mode] : "");
    cJSON_AddNumberToObject(r, "modes", last_mode() + 1);
    cJSON_AddNumberToObject(r, "region", band_plan_region());
    cJSON_AddNumberToObject(r, "flo", cparam_i_get(cfg_cur_filter_low));
    cJSON_AddNumberToObject(r, "fhi", cparam_i_get(cfg_cur_filter_high));
    cJSON_AddNumberToObject(r, "tone", param_i_get(cfg_key_tone));
    cJSON_AddStringToObject(r, "agc", agc >= 0 && agc < COUNT(agc_names) ? agc_names[agc] : "");
    cJSON_AddBoolToObject(r, "pre", cparam_i_get(cfg_cur_pre));
    cJSON_AddBoolToObject(r, "att", cparam_i_get(cfg_cur_att));
    cJSON_AddBoolToObject(r, "nb", param_i_get(cfg_nb));
    cJSON_AddBoolToObject(r, "nr", param_i_get(cfg_nr));
    cJSON_AddNumberToObject(r, "sql", param_i_get(cfg_squelch));
    cJSON_AddNumberToObject(r, "rfg", param_i_get(cfg_rfgain));
    cJSON_AddNumberToObject(r, "vol", param_i_get(cfg_volume));
    cJSON_AddNumberToObject(r, "volmax", BOARD_VOL_MAX);
    cJSON_AddNumberToObject(r, "step", param_i_get(cfg_mode_freq_step));
    cJSON_AddNumberToObject(r, "span", zoom_span_hz(param_i_get(cfg_mode_zoom)));
    spans = cJSON_AddArrayToObject(r, "spans");
    for (int32_t z = ZOOM_WIDEST;; z = zoom_step(z, 1)) {
        cJSON_AddItemToArray(spans, cJSON_CreateNumber(zoom_span_hz(z)));
        if (z == 8) break;
    }
    cJSON_AddStringToObject(r, "vfo", on_a ? "A" : "B");
    vfos = cJSON_AddObjectToObject(r, "vfos");
    for (int i = 0; i < 2; i++) {
        cJSON      *v    = cJSON_AddObjectToObject(vfos, i ? "B" : "A");
        const char *name = mcp_radio_mode_name(param_i_get(i ? cfg_band_vfob_mode : cfg_band_vfoa_mode));

        cJSON_AddNumberToObject(v, "hz", cparam_i_get(on_a == !i ? cfg_fg_freq : cfg_bg_freq));
        cJSON_AddStringToObject(v, "mode", name ? name : "");
    }
    cJSON_AddBoolToObject(r, "split", param_i_get(cfg_band_split));
    cJSON_AddNumberToObject(r, "bat", radio_get_battery());
    cJSON_AddNumberToObject(r, "db", round(meter_get_db() * 10.0) / 10.0);
    cJSON_AddBoolToObject(r, "tx", mcp_radio_on_air());
    cJSON_AddStringToObject(r, "app", app ? app : "");
    cJSON_AddStringToObject(r, "qth", station_qth());
    cJSON_AddStringToObject(r, "held", mcp_radio_held());
    return r;
}

static int louder(const void *a, const void *b) {
    float x = *(const float *)a, y = *(const float *)b;

    return x > y ? 1 : x < y ? -1 : 0;
}

/* The band's own noise: under the middle of the bins, since signals only add to them. mcp_common.py's noise_of() */
static float noise_of(const float *db, int n) {
    static float real[RPSD_MAX_BINS];
    int          m = 0;

    for (int i = 0; i < n; i++)
        if (isfinite(db[i])) real[m++] = db[i];
    qsort(real, m, sizeof(real[0]), louder);
    return m ? real[m / 3] : -999.0f;
}

cJSON *mcp_radio_spectrum(const cJSON *req, const char **err) {
    const cJSON *from = cJSON_GetObjectItemCaseSensitive(req, "from"), *to = cJSON_GetObjectItemCaseSensitive(req, "to");
    static float db[RPSD_MAX_BINS];
    static int   tenths[RPSD_MAX_BINS];
    dsp_raw_t    ri;
    cJSON       *r;

    if (!dsp_raw_snapshot(db, RPSD_MAX_BINS, &ri)) {
        *err = "No spectrum yet";
        return NULL;
    }
    if (ri.center_hz == 0)      /* the base sent none: the one set, as the Panel's psd (remote_server.c) */
        ri.center_hz = cparam_i_get(cfg_fg_freq) - param_i_get(cfg_band_if_shift) + cparam_i_get(cfg_mode_lo_offset);
    for (int i = 0; i < ri.n; i++) tenths[i] = isfinite(db[i]) ? (int)lroundf(db[i] * 10.0f) : -9999;
    if (!(r = cJSON_CreateObject())) return NULL;
    cJSON_AddStringToObject(r, "t", "rx_spectrum");
    cJSON_AddNumberToObject(r, "centre", ri.center_hz);
    cJSON_AddNumberToObject(r, "span", ri.span_hz);
    cJSON_AddNumberToObject(r, "seq", ri.seq);
    cJSON_AddBoolToObject(r, "dbm", ri.kind == RPSD_KIND_BASE_DBM);
    cJSON_AddBoolToObject(r, "settling", ri.flags & RPSD_SETTLING);
    if (cJSON_IsNumber(from) && cJSON_IsNumber(to)) {       /* a part of it, for who asks all day */
        double width = (double)ri.span_hz / ri.n, low = ri.center_hz - ri.span_hz / 2.0;
        int    a = LV_CLAMP(0, (int)((from->valuedouble - low) / width), ri.n - 1);
        int    b = LV_CLAMP(a + 1, (int)((to->valuedouble - low) / width) + 1, ri.n);

        cJSON_AddNumberToObject(r, "low", round(low + a * width));
        cJSON_AddNumberToObject(r, "width", width);
        cJSON_AddNumberToObject(r, "noise", round(noise_of(db, ri.n) * 10.0));
        cJSON_AddItemToObject(r, "tenths", cJSON_CreateIntArray(tenths + a, b - a));
    } else {
        cJSON_AddItemToObject(r, "tenths", cJSON_CreateIntArray(tenths, ri.n));
    }
    return r;
}

/* ---- the settings ---- */

static int name_of(const cJSON *v, const char *const *names, int n) {
    for (int i = 0; cJSON_IsString(v) && i < n; i++)
        if (!strcasecmp(v->valuestring, names[i])) return i;
    return -1;
}

/* A whole number from min to max */
static bool whole(const cJSON *v, int32_t min, int32_t max, int32_t *out) {
    if (!cJSON_IsNumber(v) || v->valuedouble < min || v->valuedouble > max || v->valuedouble != floor(v->valuedouble))
        return false;
    *out = (int32_t)v->valuedouble;
    return true;
}

static int32_t zoom_of_span(int32_t hz) {
    for (int32_t z = ZOOM_WIDEST;; z = zoom_step(z, 1)) {
        if (zoom_span_hz(z) == hz) return z;
        if (z == 8) return 0;
    }
}

/* The edges for mode as their settings take them, the outer one first (as remote_server.c's P_FILTER) */
static void set_filter(int32_t lo, int32_t hi) {
    if (hi > cparam_i_get(cfg_cur_filter_high)) {
        cparam_i_set(cfg_cur_filter_high, hi);
        cparam_i_set(cfg_cur_filter_low, lo);
    } else {
        cparam_i_set(cfg_cur_filter_low, lo);
        cparam_i_set(cfg_cur_filter_high, hi);
    }
}

/* ---- VFO B, borrowed by a client's tune ----
 * The radio goes back to the VFO the operator was on, and B to what it was, when the client is done or gone; B as well
 * when the operator's A/B key takes the radio to A. Tuned by hand meanwhile, it is the operator's as it is. */

static cfg_vfos_t b_was;
static bool       b_lent, b_from_a, b_done;
static int32_t    b_hz, b_mode;     /* what the client left on it */

static bool on_vfo_a(void) {
    return param_i_get(cfg_band_current_vfo) == RADIO_VFO_A;
}

/* AGC, ATT and PRE are one each for both VFOs and every band: what the client changed for its own work goes back too,
 * unless the operator has changed it since */
static struct {
    ComputedParamInt **p;
    int32_t            was, left;
    bool               changed;
} lent[] = {{&cfg_cur_agc}, {&cfg_cur_att}, {&cfg_cur_pre}};

static void lent_set(ComputedParamInt **p, int32_t v, bool lend) {
    for (int i = 0; i < COUNT(lent); i++) {
        if (lent[i].p != p) continue;
        if (lend && !lent[i].changed) lent[i].was = cparam_i_get(*p);
        lent[i].changed = lend;
        lent[i].left    = v;
    }
    cparam_i_set(*p, v);
}

static void lent_back(void) {
    for (int i = 0; i < COUNT(lent); i++) {
        if (lent[i].changed && cparam_i_get(*lent[i].p) == lent[i].left) cparam_i_set(*lent[i].p, lent[i].was);
        lent[i].changed = false;
    }
}

static void b_borrow(void) {
    b_done = false;
    if (b_lent) return;
    b_lent   = true;
    for (int i = 0; i < COUNT(lent); i++) lent[i].changed = false;
    b_from_a = on_vfo_a();
    if (b_from_a) cfg_vfos_get(&b_was);
    else cfg_vfos_used_get(&b_was);
}

/* Once it may: not under a transmission, an app or a listening job */
static void b_back(void) {
    b_lent = false;
    lent_back();
    if (!on_vfo_a() && !b_from_a) {
        main_screen_set_freq((uint64_t)b_was.freq);
        cparam_i_set(cfg_cur_mode, b_was.mode);
        return;
    }
    if (!on_vfo_a()) radio_toggle_vfo();
    param_i_set(cfg_band_vfob_freq, b_was.freq);
    param_i_set(cfg_band_vfob_mode, b_was.mode);
    b_was.vfo = RADIO_VFO_A;
    cfg_vfos_put(&b_was);       /* and its own band */
}

void mcp_radio_tick(void) {
    if (!b_lent || mcp_ear_on()) return;
    if (cparam_i_get(on_vfo_a() ? cfg_bg_freq : cfg_fg_freq) != b_hz || param_i_get(cfg_band_vfob_mode) != b_mode) {
        b_lent = false;     /* the operator's now */
        lent_back();
    } else if ((b_done || on_vfo_a()) && !mcp_radio_held()[0])
        b_back();
}

void mcp_radio_done(void) {
    b_done = true;
    mcp_radio_tick();
}

static const char *text_in(const cJSON *req, const char *name) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(req, name);

    return cJSON_IsString(v) ? v->valuestring : "";
}

const char *mcp_radio_set(const cJSON *req) {
    static const struct {
        const char *name;
        ParamInt  **p;
        int32_t     min, max;
    } levels[] = {
        {"sql", &cfg_squelch, 0, BOARD_SQL_MAX}, {"rfg", &cfg_rfgain, 0, BOARD_RFG_MAX},
        {"vol", &cfg_volume, 0, BOARD_VOL_MAX},  {"step", &cfg_mode_freq_step, 1, CFG_FREQ_STEP_MAX},
    };
    static const struct {
        const char *name;
        ParamInt  **p;
    } params[] = {{"nb", &cfg_nb}, {"nr", &cfg_nr}};
    static const struct {
        const char        *name;
        ComputedParamInt **p;
    } switches[] = {{"pre", &cfg_cur_pre}, {"att", &cfg_cur_att}};

    const cJSON *hz = cJSON_GetObjectItemCaseSensitive(req, "hz"), *mode = cJSON_GetObjectItemCaseSensitive(req, "mode"),
                *filter = cJSON_GetObjectItemCaseSensitive(req, "filter"),
                *agc = cJSON_GetObjectItemCaseSensitive(req, "agc"), *span = cJSON_GetObjectItemCaseSensitive(req, "span"),
                *who = cJSON_GetObjectItemCaseSensitive(req, "who"), *vfo = cJSON_GetObjectItemCaseSensitive(req, "vfo");
    bool         other = vfo && strcmp(cJSON_IsString(vfo) ? vfo->valuestring : "",
                                       on_vfo_a() ? "A" : "B");
    bool         copy  = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(req, "vfo_copy"));
    bool         stay  = other && cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(req, "stay"));
    int32_t      f = 0, m = cparam_i_get(cfg_cur_mode), a = -1, z = 0, lo = 0, hi = 0, level[COUNT(levels)] = {0};

    /* All of it looked at first: a request refused changes nothing */
    if (vfo && strcmp(text_in(req, "vfo"), "A") && strcmp(text_in(req, "vfo"), "B")) return "The VFO: A or B";
    if (hz && (!whole(hz, 1, INT32_MAX, &f) || !cfg_is_valid_hw_freq(f)))
        return "The radio does not receive on that frequency now";
    if (mode && (m = name_of(mode, mode_names, last_mode() + 1)) < 0) return "The radio has no such mode";
    if (agc && (a = name_of(agc, agc_names, COUNT(agc_names))) < 0) return "The AGC: OFF, SLOW, FAST or AUTO";
    if (filter) {
        int32_t max = m == radio_mode_wfm ? WFM_BW_MAX / 2 : 6000;

        if (cJSON_GetArraySize(filter) != 2 || !whole(cJSON_GetArrayItem(filter, 0), 0, max, &lo) ||
            !whole(cJSON_GetArrayItem(filter, 1), 1, max, &hi) || lo >= hi)
            return "The filter: its low and its high edge in Hz, 0 to 6000, the low one first";
    }
    if (span && (!whole(span, 1, INT32_MAX, &f) || !(z = zoom_of_span(f)))) return "The radio has no such span";
    if (hz) f = (int32_t)hz->valuedouble;
    for (int i = 0; i < COUNT(levels); i++) {
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(req, levels[i].name);

        if (v && !whole(v, levels[i].min, levels[i].max, &level[i])) return "A level is out of its range";
    }
    for (int i = 0; i < COUNT(params); i++) {
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(req, params[i].name);

        if (v && !cJSON_IsBool(v)) return "A switch is true or false";
    }
    for (int i = 0; i < COUNT(switches); i++) {
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(req, switches[i].name);

        if (v && !cJSON_IsBool(v)) return "A switch is true or false";
    }
    if (mcp_radio_on_air()) return "The radio is transmitting";
    if ((hz || mode || filter || span || other || copy) && mcp_ear_on()) return "A listening job has the receiver: stop it first";
    if ((hz || mode || filter || other || copy) && mcp_radio_held()[0]) return mcp_radio_held();

    backlight_tick();

    bool borrow = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(req, "borrow"));

    if (borrow) {
        b_borrow();
    } else if (copy || (vfo && !strcmp(vfo->valuestring, "B"))) {
        b_lent = false;                     /* set up for the operator, to stay */
    }
    if (other) radio_toggle_vfo();          /* as the A/B key: what follows is this VFO's */
    if (hz) main_screen_set_freq((uint64_t)f);
    if (mode) cparam_i_set(cfg_cur_mode, m);
    if (filter) set_filter(lo, hi);

    bool lend = b_lent && (borrow || !vfo);     /* a VFO named: for the operator, to stay */

    if (agc) lent_set(&cfg_cur_agc, a, lend);
    for (int i = 0; i < COUNT(switches); i++) {
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(req, switches[i].name);

        if (v) lent_set(switches[i].p, cJSON_IsTrue(v), lend);
    }
    for (int i = 0; i < COUNT(params); i++) {
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(req, params[i].name);

        if (v) param_i_set(*params[i].p, cJSON_IsTrue(v));
    }
    for (int i = 0; i < COUNT(levels); i++)
        if (cJSON_GetObjectItemCaseSensitive(req, levels[i].name)) param_i_set(*levels[i].p, level[i]);
    if (span) param_i_set(cfg_mode_zoom, z);
    if (copy) cfg_band_vfo_copy();
    if (hz || mode || other || copy) {
        f = cparam_i_get(cfg_fg_freq);
        m = cparam_i_get(cfg_cur_mode);
        msg_update_text_fmt("%.20s: VFO %s %d.%03d.%d %s", cJSON_IsString(who) ? who->valuestring : "MCP",
                            copy ? "A=B" : on_vfo_a() ? "A" : "B",
                            (int)(f / 1000000), (int)(f / 1000 % 1000), (int)(f % 1000 / 100),
                            m >= 0 && m < COUNT(mode_names) ? mode_names[m] : "");
        if (!on_vfo_a()) {
            b_hz   = f;
            b_mode = m;
        }
        if (stay) radio_toggle_vfo();       /* the other one was set, this one is listened to */
    } else {
        msg_update_text_fmt("%.20s: receiver settings", cJSON_IsString(who) ? who->valuestring : "MCP");
    }
    return NULL;
}

/* ---- the lists ---- */

static int most(const cJSON *req, int max) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(req, "max");

    return cJSON_IsNumber(v) && v->valuedouble >= 1 && v->valuedouble < max ? (int)v->valuedouble : max;
}

/* What came over the air or the network is not always UTF-8, which the client's JSON has to be: a ? for the rest */
static void add_ascii(cJSON *row, const char *name, const char *text) {
    char   s[256];
    size_t n = 0;

    for (; *text && n < sizeof(s) - 1; text++) s[n++] = (unsigned char)*text < 0x20 || (unsigned char)*text > 0x7E ? '?' : *text;
    s[n] = 0;
    cJSON_AddStringToObject(row, name, s);
}

static bool found(const char *search, const char *text) {
    return !search[0] || strcasestr(text, search);
}

static const char *mode_text(bc_mode_t mode) {
    static const char *const names[] = {[BC_MODE_AM] = "AM", [BC_MODE_USB] = "USB", [BC_MODE_LSB] = "LSB",
                                        [BC_MODE_CW] = "CW", [BC_MODE_WFM] = "WFM"};

    return mode >= 0 && (int)mode < COUNT(names) ? names[mode] : "AM";
}

static void add_clock(cJSON *row, const char *name, int minute) {
    char s[8];

    snprintf(s, sizeof(s), "%02d:%02d", minute / 60 % 100, minute % 60);
    cJSON_AddStringToObject(row, name, s);
}

static const char *local_rows(cJSON *rows, bc_part_t part, bool on, const char *search, int max, int *total) {
    static bc_local_t      local[512];
    const local_station_t *around;
    const char            *qth = station_qth();
    int                    n;

    if (strlen(qth) < 4) return "The radio has no locator: Settings > General > STATION > QTH locator";
    local_stations_set_place(qth, NULL);
    if ((n = local_stations_around(&around)) < 0) return "Reading the stations around the radio: ask again in a second";
    n = bc_local_rows(around, n, part, time(NULL), on, local, COUNT(local));
    for (int i = 0; i < n; i++) {
        cJSON *row;

        if (!local[i].hz || !found(search, local[i].name)) continue;
        if (!(radio_caps() & HW_CAP_SAM_WFM) && bc_part_of(local[i].hz) == BC_FM) continue;     /* no FM band there */
        if ((*total)++ >= max || !(row = cJSON_CreateObject())) continue;
        cJSON_AddItemToArray(rows, row);
        cJSON_AddNumberToObject(row, "hz", local[i].hz);
        cJSON_AddStringToObject(row, "name", local[i].name);
        cJSON_AddStringToObject(row, "mode", bc_part_of(local[i].hz) == BC_FM ? "WFM" : "AM");
        cJSON_AddNumberToObject(row, "strength", bc_strength(local[i].hz, local[i].field));
        cJSON_AddBoolToObject(row, "on", local[i].on_air && !local[i].covered);
    }
    return NULL;
}

/* The lines from *next on, at most LINES_MAX in one go: the screen waits meanwhile. *next: where to go on, 0 at the end */
static const char *global_rows(cJSON *rows, bc_part_t part, bool on, const char *search, int max, int *total, int *next) {
    size_t    n   = broadcast_db_count(), i = *next;
    time_t    now = time(NULL);
    struct tm utc;

    if (!n) return "No list of stations: Settings > Info > Broadcast list gets it";
    gmtime_r(&now, &utc);
    *next = i + LINES_MAX < n ? (int)i + LINES_MAX : 0;
    if (*next) n = *next;
    i18n_english(true);         /* the client reads and searches in English, whatever the screen is in */
    for (; i < n; i++) {
        const broadcast_match_t *m  = broadcast_db_entry(i);
        int32_t                  hz = (int32_t)lrint(m->freq_khz * 1000.0);
        bool                     is_on;
        char                     lang[96], target[64], days[32];
        const char              *country;
        cJSON                   *row;

        if (bc_part_of(hz) == BC_ALL || (part != BC_ALL && bc_part_of(hz) != part) || bc_is_digital(m->station)) continue;
        is_on = broadcast_db_on_air(i, &utc);
        if (on && !is_on) continue;
        bc_line_texts(m, lang, sizeof(lang), target, sizeof(target));
        country = bc_line_country(m);
        if (!found(search, m->station) && !found(search, lang) && !found(search, target) && !found(search, country)) continue;
        if ((*total)++ >= max || !(row = cJSON_CreateObject())) continue;
        cJSON_AddItemToArray(rows, row);
        bc_days_text(broadcast_db_weekdays(i), days, sizeof(days));
        cJSON_AddNumberToObject(row, "hz", hz);
        add_ascii(row, "name", m->station);
        cJSON_AddStringToObject(row, "mode", mode_text(bc_line_mode(m)));
        cJSON_AddBoolToObject(row, "on", is_on);
        add_clock(row, "start", m->start_minute);
        add_clock(row, "stop", m->stop_minute);
        cJSON_AddStringToObject(row, "days", days);
        cJSON_AddStringToObject(row, "language", lang);
        cJSON_AddStringToObject(row, "target", target);
        cJSON_AddStringToObject(row, "country", country);
        if (bc_metres(hz)) cJSON_AddNumberToObject(row, "metres", bc_metres(hz));
    }
    i18n_english(false);
    return NULL;
}

static const char *special_rows(cJSON *rows, bool on, const char *search, int max, int *total) {
    const sp_row_t *r;
    int32_t         now = (int32_t)(time(NULL) / 60);
    int             n;

    if (!dialog_broadcasts_lists_open()) {
        dialog_broadcasts_lists_done();
        return "The file of the special stations is missing or broken";
    }
    n = sp_guide(now, &r);
    i18n_english(true);
    for (int i = 0; i < n; i++) {
        char   when[48], hours[64];
        cJSON *row;

        if (r[i].station < 0 || (on && r[i].when != SP_ON && r[i].when != SP_ALL_DAY)) continue;
        if (!found(search, sp_name(r[i].station)) && !found(search, sp_text(r[i].station)) &&
            !found(search, sp_kind_name(sp_kind_of(r[i].station))) && !found(search, sp_country(r[i].station)))
            continue;
        if ((*total)++ >= max || !(row = cJSON_CreateObject())) continue;
        cJSON_AddItemToArray(rows, row);
        sp_when_text(&r[i], now, when, sizeof(when));
        sp_hours_text(&r[i], hours, sizeof(hours));
        cJSON_AddNumberToObject(row, "hz", r[i].hz);
        cJSON_AddStringToObject(row, "name", sp_name(r[i].station));
        cJSON_AddStringToObject(row, "mode", mode_text(sp_mode(r[i].station)));
        cJSON_AddBoolToObject(row, "on", r[i].when == SP_ON || r[i].when == SP_ALL_DAY);
        cJSON_AddStringToObject(row, "kind", sp_kind_name(sp_kind_of(r[i].station)));
        cJSON_AddStringToObject(row, "about", sp_text(r[i].station));
        cJSON_AddStringToObject(row, "when", when);
        cJSON_AddStringToObject(row, "hours_utc", hours);
        cJSON_AddStringToObject(row, "country", sp_country(r[i].station));
        cJSON_AddNumberToObject(row, "frequencies", r[i].freqs);
    }
    i18n_english(false);        /* before an open window fills its rows again */
    dialog_broadcasts_lists_done();
    return NULL;
}

cJSON *mcp_radio_broadcasts(const cJSON *req, const char **err) {
    static const char *const parts[] = {[BC_ALL] = "all", [BC_FM] = "fm", [BC_MW] = "mw", [BC_SW] = "sw"};
    const cJSON *p      = cJSON_GetObjectItemCaseSensitive(req, "part");
    const char  *list   = text_in(req, "list"), *search = text_in(req, "search");
    bool         on     = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(req, "on_air"));
    int          part   = p ? name_of(p, parts, COUNT(parts)) : BC_ALL, max = most(req, 200), total = 0;
    int32_t      next   = 0;
    cJSON       *r, *rows;

    whole(cJSON_GetObjectItemCaseSensitive(req, "next"), 0, INT32_MAX, &next);

    if (part < 0) {
        *err = "The part of the dial: all, fm, mw or sw";
        return NULL;
    }
    if (!(r = cJSON_CreateObject()) || !(rows = cJSON_AddArrayToObject(r, "rows"))) goto none;
    if (!strcmp(list, "local")) *err = local_rows(rows, part, on, search, max, &total);
    else if (!strcmp(list, "global")) *err = global_rows(rows, part, on, search, max, &total, &next);
    else if (!strcmp(list, "special")) *err = special_rows(rows, on, search, max, &total);
    else *err = "The list: local, global or special";
    if (*err) goto none;
    if (next) cJSON_AddNumberToObject(r, "next", next);
    cJSON_AddStringToObject(r, "t", "rx_broadcasts");
    cJSON_AddNumberToObject(r, "total", total);
    return r;
none:
    cJSON_Delete(r);
    return NULL;
}

cJSON *mcp_radio_spots(const cJSON *req) {
    static cluster_spot_t spots[CLUSTER_MAX_SPOTS];
    static uint32_t       gen;
    static int            n;
    const char           *search = text_in(req, "search");
    time_t                now    = time(NULL);
    struct tm             utc;
    int                   got    = cluster_client_snapshot(spots, CLUSTER_MAX_SPOTS, &gen), max = most(req, 100), total = 0;
    cJSON                *r      = cJSON_CreateObject(), *rows = r ? cJSON_AddArrayToObject(r, "rows") : NULL;

    if (!rows) {
        cJSON_Delete(r);
        return NULL;
    }
    if (got >= 0) n = got;      /* else the same as before */
    gmtime_r(&now, &utc);
    for (int i = n - 1; i >= 0; i--) {
        const cluster_spot_t *s    = &spots[i];
        const char           *band = cluster_band_name(cluster_band_of(s->freq_hz));
        cJSON                *row;

        if (!found(search, s->dx) && !found(search, s->comment) && !found(search, band)) continue;
        if (total++ >= max || !(row = cJSON_CreateObject())) continue;
        cJSON_AddItemToArray(rows, row);
        cJSON_AddNumberToObject(row, "hz", s->freq_hz);
        add_ascii(row, "call", s->dx);
        cJSON_AddStringToObject(row, "band", band);
        cJSON_AddNumberToObject(row, "minutes_ago", cluster_age_min(s->utc_min, (uint16_t)(utc.tm_hour * 60 + utc.tm_min)));
        add_ascii(row, "spotter", s->spotter);
        add_ascii(row, "comment", s->comment);
    }
    cJSON_AddStringToObject(r, "t", "rx_spots");
    cJSON_AddNumberToObject(r, "total", total);
    cJSON_AddBoolToObject(r, "cluster", cluster_config_enabled());
    return r;
}

cJSON *mcp_radio_ft8(const cJSON *req) {
    const char  *app = main_screen_digital_app();
    int          max = most(req, 200), n = 0;
    cell_data_t *cells = malloc(max * sizeof(*cells));
    cJSON       *r     = cJSON_CreateObject(), *rows = r ? cJSON_AddArrayToObject(r, "rows") : NULL;

    if (cells && rows) n = remote_server_ft8_decodes(cells, max);
    for (int i = 0; i < n; i++) {
        const cell_data_t *c = &cells[i];
        cJSON             *row = cJSON_CreateObject();
        struct tm          utc;
        char               s[24];

        if (!row) break;
        cJSON_AddItemToArray(rows, row);
        gmtime_r(&c->slot_start, &utc);
        strftime(s, sizeof(s), "%H:%M:%S", &utc);
        if (c->slot_start) cJSON_AddStringToObject(row, "utc", s);
        add_ascii(row, "text", c->text);
        add_ascii(row, "call", c->meta.call_de);
        if (c->meta.grid[0]) add_ascii(row, "locator", c->meta.grid);
        cJSON_AddNumberToObject(row, "snr_db", c->meta.local_snr);
        if (c->dist > 0) cJSON_AddNumberToObject(row, "distance_km", c->dist);
        if (c->country[0]) cJSON_AddStringToObject(row, "country", c->country);
        if (c->cell_type == CELL_RX_TO_ME) cJSON_AddBoolToObject(row, "calls_you", true);
    }
    free(cells);
    if (!rows) {
        cJSON_Delete(r);
        return NULL;
    }
    cJSON_AddStringToObject(r, "t", "rx_ft8");
    cJSON_AddStringToObject(r, "app", app ? app : "");
    return r;
}
