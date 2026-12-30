/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  The FM and AM broadcast stations around the radio, by its locator: the names the short-wave list (broadcast_db.h)
 *  does not have. The transmitters come from /usr/share/x6100/local_stations.csv, for now the UK's and the US's
 *  (tools/local_stations makes it, and says where they are from). No country is set anywhere: the place decides, and
 *  near a border both sides count.
 *
 *  LVGL thread, all of it.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char    name[40];   /* "Classic FM"; in the US the call and the city, "WKIV Westerly" */
    int32_t khz;        /* the transmitter's own frequency */
    float   field;      /* dBuV/m, estimated where it is the one heard; local_stations_around(): over the whole place */
    bool    strong;     /* 0.5 mV/m or more, a US medium wave station's service area by day: before the short-wave list */
    char    hours;      /* 0 round the clock, 'D' licensed for the day only, 'N' for the night only (US medium wave) */
    float   lat, lon;   /* the transmitter's, degrees */
} local_station_t;

/* On the air at utc: all but the 'D' and 'N' ones, those by the sun at the transmitter. The lists know no other hours */
bool local_station_on(const local_station_t *s, time_t utc);

/* The radio is here: the locator in use (station_qth()), 4 characters at least, else no station has a name. Cheap when
 * it is the same as before. A new one's stations are read in the background, the old ones stay until then; changed()
 * runs once they are in, or gone; NULL: the one given before stays */
void local_stations_set_place(const char *qth, void (*changed)(void));

/* The station most likely heard on a frequency: within 50 kHz on FM, 2 kHz below 30 MHz, the nearest channel first.
 * With a locator of 4 characters, a square of some 130 x 110 km, the one that is the strongest over the most of it.
 * One that is off now only when there is no other, and never strong. False: none that can be heard here */
bool local_stations_find(int32_t freq_hz, local_station_t *out);

/* All of them, for a list (broadcasts.c), by frequency: the one heard on each and, where that one is not on round the
 * clock, right behind it the one heard while it is off. How many, -1 while the locator's are being read. *list is good
 * until the caller returns to LVGL's loop */
int local_stations_around(const local_station_t **list);

#ifdef __cplusplus
}
#endif
