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

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char    name[40];   /* "Classic FM"; in the US the call and the city, "WKIV Westerly" */
    int32_t khz;        /* the transmitter's own frequency */
    float   field;      /* dBuV/m, estimated where it is the one heard; local_stations_around(): over the whole place */
    bool    strong;     /* 0.5 mV/m or more, a US medium wave station's service area by day: before the short-wave list */
} local_station_t;

/* The radio is here: the locator in use (station_qth()), 4 characters at least, else no station has a name. Cheap when
 * it is the same as before. A new one's stations are read in the background, the old ones stay until then; changed()
 * runs once they are in, or gone; NULL: the one given before stays */
void local_stations_set_place(const char *qth, void (*changed)(void));

/* The station most likely heard on a frequency: within 50 kHz on FM, 2 kHz below 30 MHz, the nearest channel first.
 * With a locator of 4 characters, a square of some 130 x 110 km, the one that is the strongest over the most of it.
 * False: none that can be heard here */
bool local_stations_find(int32_t freq_hz, local_station_t *out);

/* All of them, for a list (broadcasts.c): the one local_stations_find() names on each frequency, by frequency. How many,
 * -1 while the locator's are being read. *list is good until the caller returns to LVGL's loop */
int local_stations_around(const local_station_t **list);

#ifdef __cplusplus
}
#endif
