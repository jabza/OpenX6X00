/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  OpenX6X00 - What the radio knows, for the MCP server (mcp_info.h)
 */

#include "mcp_info.h"

#include "bat_watch.h"
#include "board.h"
#include "bt_dev.h"
#include "cfg/digital_modes.h"
#include "clock.h"
#include "clock_sync.h"
#include "cluster/client.h"
#include "control_owner.h"
#include "digi_freqs.h"
#include "gps.h"
#include "hfdl.h"
#include "mcp_ear_modes.h"
#include "mcp_picture.h"
#include "params/params.h"
#include "qth/qth.h"
#include "radio.h"
#include "remote_server.h"
#include "scheduler.h"
#include "screen_light.h"
#include "screen_main.h"
#include "station.h"
#include "wifi.h"

#include <glib.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/resource.h>
#include <time.h>

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

#define JS8_MAX 64          /* as many as the radio keeps */

static const char busy[] = "Busy, try again";

static const char *text_in(const cJSON *req, const char *name) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(req, name);

    return cJSON_IsString(v) ? v->valuestring : "";
}

static int int_in(const cJSON *req, const char *name, int min, int max, int none) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(req, name);

    return cJSON_IsNumber(v) && v->valuedouble >= min && v->valuedouble <= max ? (int)v->valuedouble : none;
}

/* What came over the air or the network is not always UTF-8, which the client's JSON has to be: a ? for the rest */
static void add_ascii(cJSON *row, const char *name, const char *text) {
    char   s[REMOTE_JS8_TEXT];
    size_t n = 0;

    for (; *text && n < sizeof(s) - 1; text++) {
        unsigned char c = (unsigned char)*text;

        s[n++] = c < 0x20 || c > 0x7E ? '?' : (char)c;
    }
    s[n] = 0;
    cJSON_AddStringToObject(row, name, s);
}

/* {"t":cmd,"rows":[]}; the rows in *rows */
static cJSON *answer(const char *cmd, cJSON **rows) {
    cJSON *r = cJSON_CreateObject();

    if (!r) return NULL;
    cJSON_AddStringToObject(r, "t", cmd);
    if (rows && !(*rows = cJSON_AddArrayToObject(r, "rows"))) {
        cJSON_Delete(r);
        return NULL;
    }
    return r;
}

static cJSON *add_row(cJSON *rows) {
    cJSON *row = cJSON_CreateObject();

    if (row) cJSON_AddItemToArray(rows, row);
    return row;
}

static void add_freqs(cJSON *row, const uint16_t *khz) {
    cJSON *a = cJSON_AddArrayToObject(row, "khz");

    for (; a && *khz; khz++) cJSON_AddItemToArray(a, cJSON_CreateNumber(*khz));
}

static double tenth(double v) {
    return round(v * 10) / 10;
}

/* ---- lists of frequencies ---- */

static void list_hfdl(cJSON *rows) {
    const hfdl_station_t *last = NULL;

    for (int i = 0;; i++) {
        const hfdl_station_t *s = hfdl_channel(i).station;
        cJSON                *row;

        if (!s) return;
        if (s == last) continue;        /* a row a frequency there, a row a station here */
        last = s;
        if (!(row = add_row(rows))) return;
        cJSON_AddStringToObject(row, "name", s->name);
        cJSON_AddNumberToObject(row, "lat", s->lat);
        cJSON_AddNumberToObject(row, "lon", s->lon);
        add_freqs(row, s->khz);
    }
}

static void list_digital(cJSON *rows) {
    static const struct {
        cfg_digital_type_t type;
        const char        *mode;
    } kinds[] = {{CFG_DIG_TYPE_FT8, "FT8"}, {CFG_DIG_TYPE_FT4, "FT4"}, {CFG_DIG_TYPE_FT2, "FT2"},
                 {CFG_DIG_TYPE_JS8, "JS8"}, {CFG_DIG_TYPE_JS8_GHOSTNET, "JS8 GhostNet"}, {CFG_DIG_TYPE_WSPR, "WSPR"},
                 {CFG_DIG_TYPE_PSK, "PSK31"}, {CFG_DIG_TYPE_OLIVIA, "Olivia"}, {CFG_DIG_TYPE_JTTY, "JTTY"}};
    static cfg_digital_preset_t p[48];      /* the socket's thread is the only one here */
    static digi_freq_t          d[DIGI_FREQS_MAX];

    for (int k = 0; k < COUNT(kinds); k++) {
        bool own = kinds[k].type >= CFG_DIG_TYPE_PSK;       /* these have their list in the program, the user's in it */
        int  n   = own ? digi_freqs_get(kinds[k].type, d, COUNT(d)) : cfg_digital_list(kinds[k].type, p, COUNT(p));

        for (int i = 0; i < n; i++) {
            cJSON *row = add_row(rows);

            if (!row) return;
            cJSON_AddStringToObject(row, "mode", kinds[k].mode);
            add_ascii(row, "band", own ? d[i].label : p[i].label);
            cJSON_AddNumberToObject(row, "hz", own ? d[i].freq : p[i].freq);
        }
    }
}

static cJSON *list(const char *cmd, const cJSON *req, const char **err) {
    const char *what = text_in(req, "list");
    cJSON      *rows, *r = answer(cmd, &rows);

    if (!r) return NULL;
    if (!strcmp(what, "digital")) list_digital(rows);
    else if (!strcmp(what, "hfdl")) list_hfdl(rows);
    else {
        cJSON_Delete(r);
        *err = "No such list";
        return NULL;
    }
    return r;
}

/* ---- what the JS8 app decoded ---- */

static cJSON *js8(const char *cmd, const cJSON *req) {
    int                 max  = int_in(req, "max", 1, JS8_MAX, JS8_MAX), n = 0;
    remote_js8_msg_t   *msgs = malloc(max * sizeof(*msgs));
    remote_js8_status_t app;
    cJSON              *rows, *r = answer(cmd, &rows);

    js8_window_status(&app);
    if (r) cJSON_AddBoolToObject(r, "open", app.open);
    if (msgs && r) n = remote_server_js8_decodes(msgs, max);
    for (int i = 0; i < n; i++) {
        const remote_js8_msg_t *m   = &msgs[i];
        cJSON                  *row = add_row(rows);
        unsigned                t   = (unsigned)m->utc;
        char                    s[16];

        if (!row) break;
        snprintf(s, sizeof(s), "%02u:%02u:%02u", t / 10000 % 100, t / 100 % 100, t % 100);
        cJSON_AddStringToObject(row, "utc", s);
        add_ascii(row, "text", m->text);
        add_ascii(row, "call", m->from);
        if (m->to[0]) add_ascii(row, "to", m->to);
        if (m->grid[0]) add_ascii(row, "locator", m->grid);
        cJSON_AddNumberToObject(row, "snr_db", m->snr);
        if (m->to_me) cJSON_AddBoolToObject(row, "calls_you", true);
        if (m->low_confidence) cJSON_AddBoolToObject(row, "doubtful", true);
        if (m->partial) cJSON_AddBoolToObject(row, "still_coming_in", true);
    }
    free(msgs);
    return r;
}

/* ---- the radio itself ---- */

typedef struct {
    bool   placed;
    double lat, lon;
    char   call[32], src[12], grid[10];
} here_t;

/* LVGL thread */
static void here_cb(void *arg) {
    here_t     *h = arg;
    const char *src;

    snprintf(h->call, sizeof(h->call), "%s", params.callsign.x);
    if (!(h->placed = station_position(&h->lat, &h->lon, &src))) return;
    snprintf(h->src, sizeof(h->src), "%s", src);
    qth_pos_to_str(h->lat, h->lon, h->grid);
    h->grid[6] = 0;
}

static void add_here(cJSON *r, const here_t *h) {
    cJSON *o;

    add_ascii(r, "callsign", h->call);
    if (!h->placed || !(o = cJSON_AddObjectToObject(r, "here"))) return;
    cJSON_AddNumberToObject(o, "lat", h->lat);
    cJSON_AddNumberToObject(o, "lon", h->lon);
    cJSON_AddStringToObject(o, "src", h->src);
    cJSON_AddStringToObject(o, "grid", h->grid);
}

typedef struct {
    here_t here;
    char   app[32], ip[16], gw[16];
    bool   dark, wifi_on, wifi_up;
} device_t;

static void device_cb(void *arg) {
    device_t     *d   = arg;
    const char   *app = main_screen_digital_app();
    wifi_status_t st  = wifi_get_status();
    char         *ip  = d->ip, *gw = d->gw;

    here_cb(&d->here);
    snprintf(d->app, sizeof(d->app), "%s", app ? app : "");
    d->dark    = backlight_is_dark();
    d->wifi_on = st != WIFI_OFF;
    d->wifi_up = st == WIFI_CONNECTED && wifi_get_ipaddr(&ip, &gw);
}

static void add_battery(cJSON *r) {
    float   ext, bat;
    uint8_t pct;
    bool    charging;
    cJSON  *o = cJSON_AddObjectToObject(r, "battery");

    clock_power_get(&ext, &bat, &pct, &charging);
    if (!o) return;
    if (bat * 10 < BAT_NONE) {
        cJSON_AddBoolToObject(o, "fitted", false);
    } else {
        cJSON_AddNumberToObject(o, "percent", pct);
        cJSON_AddNumberToObject(o, "volts", tenth(bat));
        cJSON_AddBoolToObject(o, "charging", charging);
    }
    cJSON_AddBoolToObject(o, "external_power", radio_external_power());
    if (ext > 1) cJSON_AddNumberToObject(o, "external_volts", tenth(ext));
}

static void add_gps(cJSON *r) {
    static const char *const from[] = {[GPS_FIX_NONE] = "", [GPS_FIX_GPSD] = "USB", [GPS_FIX_NETWORK] = "network",
                                       [GPS_FIX_BLUETOOTH] = "Bluetooth"};
    gps_reading_t g;
    int           age = 0;
    gps_source_t  src = gps_reading(&g, &age);
    cJSON        *o   = cJSON_AddObjectToObject(r, "gps");

    if (!o) return;
    cJSON_AddBoolToObject(o, "fix", src != GPS_FIX_NONE && age < GPS_FRESH_S);
    if (src == GPS_FIX_NONE) return;
    cJSON_AddStringToObject(o, "receiver", from[src]);
    cJSON_AddNumberToObject(o, "seconds_ago", age);
    if (g.used >= 0) cJSON_AddNumberToObject(o, "satellites", g.used);
}

static void add_clock(cJSON *r) {
    int        ms;
    clock_by_t by = clock_sync_keeper(&ms);
    char       name[64];
    time_t     when;
    double     step;
    cJSON     *o = cJSON_AddObjectToObject(r, "clock");

    if (!o) return;
    cJSON_AddStringToObject(o, "kept_by", by == CLOCK_BY_NONE ? "" : clock_sync_by_name(by));
    if (clock_sync_last(&by, name, sizeof(name), &when, &step)) {
        cJSON_AddStringToObject(o, "last_set_by", clock_sync_by_name(by));
        cJSON_AddNumberToObject(o, "last_set", (double)when);
    }
}

static void add_bluetooth(cJSON *r) {
    bt_adapter_t a;
    bt_dev_t     d;
    cJSON       *o = cJSON_AddObjectToObject(r, "bluetooth"), *rows;

    bt_dev_adapter(&a);
    if (!o) return;
    cJSON_AddBoolToObject(o, "on", a.present && a.powered);
    rows = cJSON_AddArrayToObject(o, "devices");
    for (int i = 0; rows && i < bt_dev_count(); i++) {
        cJSON *row;

        if (!bt_dev_get(i, &d) || !d.paired || !(row = add_row(rows))) continue;
        add_ascii(row, "name", d.name);
        cJSON_AddBoolToObject(row, "connected", d.connected);
        cJSON_AddStringToObject(row, "kind", d.audio ? "audio" : d.input ? "keyboard or buttons" : d.phone ? "phone" :
                                             d.serial ? "serial port" : "");
    }
}

static cJSON *device(const char *cmd, const char **err) {
    device_t d = {0};
    cJSON   *r;

    if (!scheduler_call(device_cb, &d)) {
        *err = busy;
        return NULL;
    }
    if (!(r = answer(cmd, NULL))) return NULL;
    add_here(r, &d.here);
    cJSON_AddStringToObject(r, "app", d.app);
    cJSON_AddBoolToObject(r, "screen_dark", d.dark);
    cJSON_AddBoolToObject(r, "tx", ctl_transmitting());
    add_ascii(r, "base", radio_base_ver_str());
    cJSON_AddBoolToObject(r, "wifi_on", d.wifi_on);
    if (d.wifi_up) cJSON_AddStringToObject(r, "wifi_address", d.ip);
    cJSON_AddBoolToObject(r, "cluster", cluster_config_enabled());
    add_battery(r);
    add_gps(r);
    add_clock(r);
    add_bluetooth(r);
    return r;
}

/* ---- a picture ---- */

/* One at a time, on a thread of its own: a weather chart takes seconds to read, and this thread answers the web pages
 * too. The request is asked again until it is ready; the picture is given once */
static struct {
    pthread_mutex_t lock;
    enum { PIC_NONE, PIC_WORK, PIC_READY, PIC_FAILED } state;
    char          kind[16], name[200], path[256];
    int           part;
    mcp_picture_t pic;
} job = {.lock = PTHREAD_MUTEX_INITIALIZER};

static void *picture_thread(void *arg) {
    (void)arg;
    mcp_picture_t pic;
    bool          ok;

    pthread_setname_np(pthread_self(), "mcp-picture");
    setpriority(PRIO_PROCESS, 0, 10);       /* Linux: this thread only. Behind the GUI and the decoders */
    ok = mcp_picture_make(job.path, !strncmp(job.kind, "wefax", 5), job.part, &pic);
    pthread_mutex_lock(&job.lock);
    job.pic   = pic;
    job.state = ok ? PIC_READY : PIC_FAILED;
    pthread_mutex_unlock(&job.lock);
    return NULL;
}

/* The folder of a kind of the web Gallery's (apps.py, GALLERY_DIRS), NULL for any but received pictures: a screenshot
 * may show a key or a password */
static const char *picture_folder(const char *kind) {
    static const char *const kinds[][2] = {{"sstv", "/sstv"}, {"wefax", "/wefax"}};

    for (int i = 0; i < COUNT(kinds); i++)
        if (!strcmp(kind, kinds[i][0])) return kinds[i][1];
    return NULL;
}

static cJSON *picture(const char *cmd, const cJSON *req, const char **err) {
    const char *kind = text_in(req, "kind"), *name = text_in(req, "name"), *folder = picture_folder(kind);
    size_t      len  = strlen(name);
    int         part = int_in(req, "part", 0, MCP_PARTS - 1, MCP_PART_ALL);
    cJSON      *r    = NULL;

    if (!folder || len < 5 || len >= sizeof(job.name) || name[0] == '.' || strchr(name, '/') ||
        strcasecmp(name + len - 4, ".png")) {
        *err = "No such picture";
        return NULL;
    }
    pthread_mutex_lock(&job.lock);
    if (job.state != PIC_NONE && (strcmp(kind, job.kind) || strcmp(name, job.name) || part != job.part)) {
        if (job.state == PIC_WORK) {
            *err = "Another picture is being read, try again";
            goto done;
        }
        free(job.pic.jpeg);     /* one nobody came back for */
        job.pic.jpeg = NULL;
        job.state    = PIC_NONE;
    }
    if (job.state == PIC_NONE) {
        pthread_t t;

        snprintf(job.kind, sizeof(job.kind), "%s", kind);
        snprintf(job.name, sizeof(job.name), "%s", name);
        snprintf(job.path, sizeof(job.path), "%s%s/%s", BOARD_DATA, folder, name);
        job.part = part;
        if (pthread_create(&t, NULL, picture_thread, NULL)) {
            *err = "No memory";
            goto done;
        }
        pthread_detach(t);
        job.state = PIC_WORK;
    }
    if (job.state == PIC_FAILED) {
        job.state = PIC_NONE;
        *err      = "The picture cannot be read";
        goto done;
    }
    if (!(r = answer(cmd, NULL))) goto done;
    cJSON_AddBoolToObject(r, "ready", job.state == PIC_READY);
    if (job.state == PIC_READY) {
        gchar *text = g_base64_encode(job.pic.jpeg, job.pic.size);

        cJSON_AddNumberToObject(r, "w", job.pic.w);
        cJSON_AddNumberToObject(r, "h", job.pic.h);
        cJSON_AddNumberToObject(r, "full_w", job.pic.full_w);
        cJSON_AddNumberToObject(r, "full_h", job.pic.full_h);
        cJSON_AddStringToObject(r, "jpeg", text);
        g_free(text);
        free(job.pic.jpeg);
        job.pic.jpeg = NULL;
        job.state    = PIC_NONE;
    }
done:
    pthread_mutex_unlock(&job.lock);
    return r;
}

/* Whose a callsign is, read in a text by the client */
static cJSON *station(const cJSON *req) {
    const cJSON *call = cJSON_GetObjectItemCaseSensitive(req, "call");
    cJSON       *r    = cJSON_CreateObject();

    if (!r) return NULL;
    cJSON_AddStringToObject(r, "t", "rx_info_station");
    ear_station(r, cJSON_IsString(call) && strlen(call->valuestring) < 16 ? call->valuestring : "", "");
    return r;
}

cJSON *mcp_info_answer(const char *cmd, const cJSON *req, const char **err) {
    if (!strcmp(cmd, "rx_info_list")) return list(cmd, req, err);
    if (!strcmp(cmd, "rx_info_js8")) return js8(cmd, req);
    if (!strcmp(cmd, "rx_info_device")) return device(cmd, err);
    if (!strcmp(cmd, "rx_info_station")) return station(req);
    if (!strcmp(cmd, "rx_info_picture")) return picture(cmd, req, err);
    return NULL;
}
