/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  FM and AM broadcast stations by the locator (local_stations.h).
 *
 *  The file has every transmitter, some 28000 lines: read from its start to its end in a thread of its own, a tenth
 *  of a second or more on the radio, and only those that can be heard from the locator's square are kept. The thread
 *  works on a place of its own and hands it over with scheduler_put(): the place in use is the LVGL thread's alone.
 */

#include "local_stations.h"

#include "board.h"
#include "qth/qth.h"
#include "scheduler.h"
#include "sun.h"

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <unistd.h>

#ifndef LOCAL_STATIONS_FILE     /* tools/local_stations: a file of its own */
#define LOCAL_STATIONS_FILE BOARD_SHARE "/local_stations.csv"
#endif

#define FM_TOLERANCE_HZ 50000   /* half a channel in Europe; the US has one each 200 kHz */
#define AM_TOLERANCE_HZ 2000    /* as the short-wave list's */
#define FM_MIN          40.0f   /* dBuV/m: below it nothing is heard, or something else */
#define AM_MIN          40.0f   /* 0.1 mV/m, in the noise of most places */
#define AM_STRONG       54.0f   /* 0.5 mV/m */
#define FAR_DEG         9.0f    /* of latitude, 1000 km: nothing on the ground wave from there */
#define KM_PER_DEG      111.2f
#define FM_HEIGHT_M     60.0f   /* an aerial whose height the file does not have (translators) */
#define FM_HEIGHT_MIN_M 20.0f
#define SIDE            10      /* a square of 4 characters is looked at in 10 x 10 points, 13 x 11 km apart */
#define NEAR_MAX        256     /* transmitters a lookup compares: some 60 on the fullest channel */
#define BEARINGS        12      /* the aerial's loss is known each 30 degrees */
#define SUN_UP          (-0.83) /* degrees: its upper edge on the horizon, refraction counted */

typedef struct {
    int32_t khz;
    float   x, y;               /* km east and north of the middle of the place */
    float   power;              /* dB over 1 kW */
    float   height;             /* FM: dB over 1 m */
    char    hours;              /* 'D', 'N' as local_station_t's */
    bool    directed;           /* the aerial favours some sides: */
    uint8_t loss[BEARINGS];     /* dB off the power, from north on, by east */
    char    name[sizeof(((local_station_t *)0)->name)];
} tx_t;

typedef struct {
    char    qth[9];
    double  lat, lon;
    int     points;             /* where the radio may be: x, y as the transmitters' */
    float   px[SIDE * SIDE], py[SIDE * SIDE];
    float   half_x, half_y;     /* the points' reach from the middle */
    tx_t    *tx;                /* in the file's order, by frequency */
    size_t  tx_n, tx_cap;
    local_station_t *around;    /* the one heard on each frequency */
    int     around_n;
} place_t;

static place_t  *here;          /* in use, NULL none */
static char     wanted[9];      /* its locator, or that of the one being read */
static bool     reading;
static void     (*changed_cb)(void);

/* dBuV/m at km from a transmitter, 10 m over the ground. Near it, free space; further out the wave off the ground
 * takes most of that away again, less so from a high aerial, and hills and the earth's curve some more. The constants
 * are fitted to the reach the FCC gives for its classes of stations (47 CFR 73.211: 60 dBuV/m at 28 km from 6 kW at
 * 100 m, at 92 km from 100 kW at 600 m), which this meets within 1 dB or so */
static float fm_field(const tx_t *t, float km) {
    float far = 20.0f * log10f(km);

    return t->power + fminf(106.9f - far, 74.8f + t->height - 2.0f * far - 0.13f * km);
}

/* The ground wave of a medium wave station, by day: 300 mV/m at 1 km from 1 kW, less what the ground
 * takes (Norton's approximation, ground of 5 mS/m, as much of England and of the US) and the earth's curve */
static float am_field(const tx_t *t, float km) {
    float mhz = t->khz / 1000.0f;
    float p = 0.582f * km * mhz * mhz / 5.0f;
    float ground = (2.0f + 0.3f * p) / (2.0f + p + 0.6f * p * p);

    return t->power + 109.5f + 20.0f * log10f(ground / km) - 0.09f * cbrtf(mhz) * fmaxf(km - 80.0f, 0.0f);
}

static bool is_fm(int32_t khz) {
    return khz >= 30000;
}

/* What a directed aerial takes off towards a point so far east and north of it, between the two bearings beside it. With
 * the full power on every side 18 % of the names at 90 UK towns were those of transmitters that send the other way */
static float aerial_loss(const tx_t *t, float east, float north) {
    float   at = atan2f(east, north) / (float)M_PI * (BEARINGS / 2) + BEARINGS;     /* over 0 */
    int     i = at;
    float   part = at - i;

    return t->loss[i % BEARINGS] * (1.0f - part) + t->loss[(i + 1) % BEARINGS] * part;
}

static float field_at(const tx_t *t, float x, float y) {
    float km = fmaxf(hypotf(t->x - x, t->y - y), 1.0f);
    float db = is_fm(t->khz) ? fm_field(t, km) : am_field(t, km);

    return t->directed ? db - aerial_loss(t, x - t->x, y - t->y) : db;
}

static double lat_of(const place_t *p, const tx_t *t) {
    return p->lat + t->y / KM_PER_DEG;
}

static double lon_of(const place_t *p, const tx_t *t) {
    return p->lon + t->x / (KM_PER_DEG * cos((lat_of(p, t) + p->lat) * M_PI / 360.0));
}

/* Sunrise to sunset is the day of a US licence, to a quarter of an hour (47 CFR 73.1720) */
static bool is_on(char hours, double lat, double lon, time_t utc) {
    double  slat, slon;

    if (!hours) return true;
    sun_subsolar(utc, &slat, &slon);
    return (sun_elevation(slat, slon, lat, lon) > SUN_UP) == (hours == 'D');
}

bool local_station_on(const local_station_t *s, time_t utc) {
    return is_on(s->hours, s->lat, s->lon, utc);
}

static float field_min(int32_t khz) {
    return is_fm(khz) ? FM_MIN : AM_MIN;
}

/* "kHz;latitude;longitude;kW;height in m;name", the height may be empty, and with a directed aerial ";" and a letter for
 * each of its BEARINGS, 2 dB from one to the next, or on medium wave "D" or "N" for its hours. False: another line, or
 * too far to be heard anywhere in the place */
static bool parse_line(char *line, const place_t *p, tx_t *t) {
    char    *col[6], *aerial;
    float   lat, lon, kw, m, x, y;

    line[strcspn(line, "\r\n")] = 0;
    for (int i = 0; i < 6; i++) {
        col[i] = line;
        if (i < 5) {
            line = strchr(line, ';');
            if (!line) return false;
            *line++ = 0;
        }
    }
    lat = strtof(col[1], NULL);
    if (!(fabsf(lat - (float)p->lat) < FAR_DEG)) return false;      /* most of the file */
    t->khz = atoi(col[0]);
    lon = strtof(col[2], NULL);
    kw = strtof(col[3], NULL);
    m = col[4][0] ? strtof(col[4], NULL) : FM_HEIGHT_M;
    aerial = strchr(col[5], ';');
    if (aerial) *aerial++ = 0;
    if (t->khz <= 0 || t->khz > 1000000 || !(kw > 0.0f) || !isfinite(lon) || !col[5][0]) return false;

    t->x = remainderf(lon - (float)p->lon, 360.0f) * KM_PER_DEG * cosf((lat + (float)p->lat) * (float)M_PI / 360.0f);
    t->y = (lat - (float)p->lat) * KM_PER_DEG;
    t->power = 10.0f * log10f(kw);
    t->height = 20.0f * log10f(fmaxf(m, FM_HEIGHT_MIN_M));
    snprintf(t->name, sizeof(t->name), "%s", col[5]);
    t->hours = aerial && (!strcmp(aerial, "D") || !strcmp(aerial, "N")) ? aerial[0] : 0;

    /* At the point of the place nearest to it, and in a square whatever its aerial does there: it may favour the rest */
    t->directed = false;
    x = fmaxf(-p->half_x, fminf(t->x, p->half_x));
    y = fmaxf(-p->half_y, fminf(t->y, p->half_y));
    if (field_at(t, x, y) < field_min(t->khz)) return false;
    if (!aerial || strlen(aerial) != BEARINGS || strspn(aerial, "ABCDEFGHIJKLMNOPQRSTUVWXYZ") != BEARINGS) return true;
    t->directed = true;
    for (int i = 0; i < BEARINGS; i++) t->loss[i] = 2 * (aerial[i] - 'A');
    return p->points > 1 || field_at(t, x, y) >= field_min(t->khz);
}

static int by_khz(const void *a, const void *b) {
    const tx_t *x = a, *y = b;

    return (x->khz > y->khz) - (x->khz < y->khz);
}

static void place_read(place_t *p) {
    FILE    *f = fopen(LOCAL_STATIONS_FILE, "r");
    char    line[256];
    tx_t    t;
    bool    sorted = true;

    if (!f) return;
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || !parse_line(line, p, &t)) continue;
        if (p->tx_n == p->tx_cap) {
            size_t  cap = p->tx_cap ? p->tx_cap * 2 : 256;
            tx_t    *tx = realloc(p->tx, cap * sizeof(*tx));

            if (!tx) break;     /* those read so far */
            p->tx = tx;
            p->tx_cap = cap;
        }
        sorted = sorted && (!p->tx_n || p->tx[p->tx_n - 1].khz <= t.khz);
        p->tx[p->tx_n++] = t;
    }
    fclose(f);
    if (!sorted) qsort(p->tx, p->tx_n, sizeof(*p->tx), by_khz);
}

static void place_free(place_t *p) {
    if (p) {
        free(p->tx);
        free(p->around);
    }
    free(p);
}

/* The locator's middle, and the points of a square of 4 characters; 6 or 8 (GPS) are a few km, one point */
static place_t *place_new(const char *qth) {
    place_t *p = calloc(1, sizeof(*p));

    if (!p) return NULL;
    snprintf(p->qth, sizeof(p->qth), "%s", qth);
    qth_str_to_pos(p->qth, &p->lat, &p->lon);
    p->points = 1;
    if (strlen(qth) < 6) {
        float   w = 2.0f * KM_PER_DEG * cosf((float)p->lat * (float)M_PI / 180.0f), h = KM_PER_DEG;

        p->points = SIDE * SIDE;
        p->half_x = w / 2.0f;
        p->half_y = h / 2.0f;
        for (int i = 0; i < p->points; i++) {
            p->px[i] = ((i % SIDE + 0.5f) / SIDE - 0.5f) * w;
            p->py[i] = ((i / SIDE + 0.5f) / SIDE - 0.5f) * h;
        }
    }
    return p;
}

static void read_start(void);
static void list_around(place_t *p);

/* The LVGL thread takes over what the reader made */
static void place_arrived(void *arg) {
    place_t *p = *(place_t **)arg;

    reading = false;
    if (strcmp(p->qth, wanted)) {       /* the locator changed meanwhile */
        place_free(p);
        read_start();
        return;
    }
    place_free(here);
    here = p;
    if (changed_cb) changed_cb();
}

static void *reader(void *arg) {
    place_t *p = arg;

    setpriority(PRIO_PROCESS, 0, 10);       /* Linux: this thread only. Behind the GUI and the decoders */
    place_read(p);
    list_around(p);
    while (!scheduler_put(place_arrived, &p, sizeof(p))) usleep(100000);    /* the queue is full */
    return NULL;
}

static void read_start(void) {
    place_t     *p;
    pthread_t   t;

    if (reading || !wanted[0]) return;
    p = place_new(wanted);
    reading = p && pthread_create(&t, NULL, reader, p) == 0;
    if (reading) {
        pthread_detach(t);
    } else {
        place_free(p);
        wanted[0] = 0;      /* the next call tries again */
    }
}

void local_stations_set_place(const char *qth, void (*changed)(void)) {
    if (strlen(qth) < 4 || strlen(qth) >= sizeof(wanted) || !qth_grid_check(qth)) qth = "";
    if (changed) changed_cb = changed;
    if (!strcmp(qth, wanted)) return;
    strcpy(wanted, qth);
    if (wanted[0]) {
        read_start();
    } else if (here) {
        place_free(here);
        here = NULL;
        if (changed_cb) changed_cb();
    }
}

/* The station heard at the most of the points among n transmitters on about one frequency, -1 none; at two or more
 * transmitters of the same name it is one station */
static int most_heard(const place_t *p, const tx_t *const *tx, int n, float *field) {
    int     won[NEAR_MAX] = {0}, best = -1;
    float   sum[NEAR_MAX] = {0};

    for (int k = 0; k < p->points; k++) {
        float   top = field_min(tx[0]->khz);
        int     at = -1;

        for (int i = 0; i < n; i++) {
            float db = field_at(tx[i], p->px[k], p->py[k]);

            if (db >= top) {
                top = db;
                at = i;
            }
        }
        if (at < 0) continue;
        for (int i = 0; i < at; i++)
            if (!strcmp(tx[i]->name, tx[at]->name)) at = i;
        won[at]++;
        sum[at] += top;
    }
    for (int i = 0; i < n; i++)
        if (won[i] && (best < 0 || won[i] > won[best] || (won[i] == won[best] && sum[i] > sum[best]))) best = i;
    if (best >= 0) *field = sum[best] / won[best];
    return best;
}

static void fill_out(const place_t *p, const tx_t *t, local_station_t *out) {
    snprintf(out->name, sizeof(out->name), "%s", t->name);
    out->khz = t->khz;
    out->strong = is_fm(t->khz) || out->field >= AM_STRONG;
    out->hours = t->hours;
    out->lat = lat_of(p, t);
    out->lon = lon_of(p, t);
}

/* In the reader's thread: 100 points times every transmitter around a city is too long for the GUI's */
static void list_around(place_t *p) {
    int khz_n = 0;

    for (size_t i = 0; i < p->tx_n; i++) khz_n += !i || p->tx[i].khz != p->tx[i - 1].khz;
    if (khz_n) p->around = malloc(2 * khz_n * sizeof(*p->around));
    if (!p->around) return;
    for (size_t at = 0, end; at < p->tx_n; at = end) {
        const tx_t  *tx[NEAR_MAX];
        int         n = 0, all;

        for (end = at; end < p->tx_n && p->tx[end].khz == p->tx[at].khz; end++)
            if (n < NEAR_MAX) tx[n++] = &p->tx[end];
        do {
            local_station_t *s = &p->around[p->around_n];
            int             i = most_heard(p, tx, n, &s->field);

            if (i < 0) break;
            fill_out(p, tx[i], s);
            /* Over the whole place: a small transmitter is strong where it is heard, near it, and unheard in the rest */
            s->field = 0.0f;
            for (int k = 0; k < p->points; k++) {
                float   top = field_at(tx[i], p->px[k], p->py[k]);

                for (int j = i + 1; j < n; j++)     /* the same station, tx[i] is the first of its name */
                    if (!strcmp(tx[j]->name, tx[i]->name)) top = fmaxf(top, field_at(tx[j], p->px[k], p->py[k]));
                s->field += top / p->points;
            }
            p->around_n++;
            if (!s->hours) break;
            all = n;            /* once more without those that are not on round the clock */
            n = 0;
            for (int k = 0; k < all; k++)
                if (!tx[k]->hours) tx[n++] = tx[k];
        } while (n);
    }
}

int local_stations_around(const local_station_t **list) {
    if (wanted[0] && (!here || strcmp(here->qth, wanted))) return -1;
    *list = here ? here->around : NULL;
    return here ? here->around_n : 0;
}

bool local_stations_find(int32_t freq_hz, local_station_t *out) {
    int     tolerance = is_fm(freq_hz / 1000) ? FM_TOLERANCE_HZ : AM_TOLERANCE_HZ;
    time_t  now = time(NULL);
    size_t  end = here ? here->tx_n : 0, lo = 0, hi = end;

    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;

        if (here->tx[mid].khz * 1000 < freq_hz - tolerance) lo = mid + 1;
        else hi = mid;
    }

    /* The nearest channel, then the next one out if nothing is heard there */
    for (int from = 0, near; ; from = near + 1) {
        const tx_t  *tx[NEAR_MAX];
        int         n = 0, on = 0, i;

        near = tolerance + 1;
        for (size_t k = lo; k < end && here->tx[k].khz * 1000 <= freq_hz + tolerance; k++) {
            int off = abs(here->tx[k].khz * 1000 - freq_hz);

            if (off < from || off > near) continue;
            if (off < near) n = 0;
            near = off;
            if (n < NEAR_MAX) tx[n++] = &here->tx[k];
        }
        if (!n) return false;
        for (int k = 0; k < n; k++) {       /* those on the air now first */
            const tx_t *t = tx[k];

            if (!is_on(t->hours, lat_of(here, t), lon_of(here, t), now)) continue;
            tx[k] = tx[on];
            tx[on++] = t;
        }
        i = on ? most_heard(here, tx, on, &out->field) : -1;
        if (i < 0) i = on < n ? most_heard(here, tx, n, &out->field) : -1;
        if (i < 0) continue;
        fill_out(here, tx[i], out);
        if (i >= on) out->strong = false;
        return true;
    }
}
