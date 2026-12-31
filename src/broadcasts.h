/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  The lists of the Broadcasts app (dialog_broadcasts.c), without a screen: the FM and medium wave stations around the
 *  radio (local_stations.h), strongest first, and the world's stations of the EiBi list (broadcast_db.h), all by name
 *  or those of a country, and the times of one. tools/broadcasts tests them.
 *
 *  LVGL thread, all of it.
 */

#pragma once

#include "broadcast_db.h"
#include "local_stations.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The parts of the dial the app has: nothing below 525 kHz is in any list */
typedef enum { BC_ALL, BC_FM, BC_MW, BC_SW } bc_part_t;

typedef enum { BC_MODE_AM, BC_MODE_USB, BC_MODE_LSB, BC_MODE_CW, BC_MODE_WFM } bc_mode_t;

/* BC_FM, BC_MW, BC_SW, or BC_ALL for a frequency no list has */
bc_part_t bc_part_of(int32_t hz);

/* ---- around the radio ---- */

typedef struct {
    char    name[40];       /* the station; the part's heading when hz is 0 */
    int32_t hz;
    float   field;          /* dBuV/m */
    char    hours;          /* 'D', 'N': on by day or by night only, else 0 (local_station_t) */
    bool    on_air;
    bool    covered;        /* off, and another one is heard on its frequency now */
} bc_local_t;

/* local_stations_around()'s n stations as the rows of the list at utc, at most max: FM then MW, each under its heading
 * when part is BC_ALL and both are there; the strongest first. A name on several transmitters is there with the
 * strongest and those not much weaker. on_air: only those on the air, else also the ones off now */
int bc_local_rows(const local_station_t *around, int n, bc_part_t part, time_t utc, bool on_air, bc_local_t *rows,
                  int max);

/* 1 weak .. 4 strong, for the bars */
int bc_strength(int32_t hz, float field);

/* ---- the world ---- */

typedef struct {
    uint16_t    id;             /* the country, for bc_world_stations() */
    uint16_t    stations;
    int16_t     flag;           /* of flags.h, -1 none */
    const char  *name;
} bc_country_t;

typedef struct {
    int32_t     hz;
    int16_t     start, stop;    /* UTC, minutes of the day */
    uint8_t     wdays;          /* bit 0 Sunday .. bit 6 Saturday */
    bool        on_air;
    uint16_t    n;              /* list entries in it: two languages or areas at one time, hours in a row */
    uint32_t    at;             /* the first of them, for the functions below */
} bc_time_t;

typedef struct {
    uint16_t    id;
    uint16_t    place;          /* among all the world's from A to Z */
    uint16_t    country;        /* the broadcaster's own, wherever its transmitters are */
    uint16_t    times;          /* its frequencies and times */
    uint16_t    freqs;          /* its frequencies */
    uint16_t    on_air;         /* the times on the air now */
    bc_time_t   first;          /* the one on the air now for the area nearest to bc_world_place(), else the lowest */
    const char  *name;
} bc_station_t;

#define BC_WORLD (-1)           /* every country, for bc_world_stations() */

/* Reads the list once through: at the app's start. False: no list, or no memory */
bool bc_world_open(void);
void bc_world_close(void);
/* The list was read again (its update in Settings): nothing of the rows is good, open again */
bool bc_world_stale(void);

/* What is on the air at utc: before the lists, and as the minute changes */
void bc_world_minute(const struct tm *utc);
/* Where the radio is, degrees; known false: nowhere. For bc_station_t's first */
void bc_world_place(bool known, float lat, float lon);

/* All the world's stations, 0 to bc_world_count() - 1: a name, and its lines in the list for broadcast_db_entry(), the
 * i-th; -1 past the last */
int bc_world_count(void);
const char *bc_station_name(int station);
int32_t bc_station_entry(int station, int i);

/* The rows, *rows good until the next of these three calls or bc_world_close(). on_air: only what is on the air now.
 * Countries by name; the stations of all the world by name, those of one country and the times with those on the
 * air first, then by name and by frequency */
int bc_world_countries(bc_part_t part, bool on_air, const bc_country_t **rows);
int bc_world_stations(int country, bc_part_t part, bool on_air, const bc_station_t **rows);
int bc_world_times(int station, bc_part_t part, bool on_air, const bc_time_t **rows);

/* The station has something on the air now on this frequency */
bool bc_station_on(int station, int32_t hz);
/* It is one of its frequencies, on the air now or not */
bool bc_station_has(int station, int32_t hz);

/* A country by its number, and its flag's number in flags.h, -1 none */
const char *bc_country(int country);
int bc_country_flag(int country);

/* The texts of a time, in the GUI's language: "Hindi, English"; "South Asia" or a country; "Mo-Fr", a
 * date as the list has it, "" every day; the country of the transmitter when that is not the station's own, "Oman" */
void bc_time_languages(const bc_time_t *t, char *out, size_t size);
void bc_time_target(const bc_time_t *t, char *out, size_t size);
void bc_time_days(const bc_time_t *t, char *out, size_t size);
void bc_time_from(const bc_time_t *t, char *out, size_t size);
/* The flag of the country it is sent from */
int bc_time_flag(const bc_time_t *t);
const char *bc_time_station(const bc_time_t *t);
/* What a listener takes for it: AM, CW and USB where the list says so or the station is a utility one */
bc_mode_t bc_time_mode(const bc_time_t *t);

/* The same of one line of the list (broadcast_db_entry), whether the lists above are open or not: its languages and
 * target, its mode, and the country it is sent from */
void bc_line_texts(const broadcast_match_t *m, char *languages, size_t lsize, char *target, size_t tsize);
bc_mode_t bc_line_mode(const broadcast_match_t *m);
const char *bc_line_country(const broadcast_match_t *m);

/* The metre band of a short wave broadcast, 49 for 5900-6200 kHz; 0 none */
int bc_metres(int32_t hz);

/* EiBi's codes in words; the code itself when it is not one of ours. The country in the GUI's language, and its flag's
 * number in flags.h, -1 none */
const char *bc_country_name(const char *itu);
int bc_itu_flag(const char *itu);
/* "Mo-Fr" of the bits of weekdays, "" for every day and for none */
void bc_days_text(uint8_t wdays, char *out, size_t size);
/* Sent as digital radio (DRM), which the radio does not decode: the list has it in the name */
bool bc_is_digital(const char *name);

#ifdef __cplusplus
}
#endif
