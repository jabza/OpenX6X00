// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Xiegu X6100 LVGL GUI - broadcast stations from the EiBi CSV (broadcast_db.c)
//
// Copyright (c) 2026 Giovanni Ricciardi IU1WXY, own code of the IU1WXY firmware

#ifndef X6100_BROADCAST_DB_H
#define X6100_BROADCAST_DB_H

#include <stdbool.h>     /* broadcast_db_init() */
#include <stddef.h>      /* size_t */
#include <stdint.h>      /* int32_t */
#include <time.h>        /* struct tm */

#define BROADCAST_MAX_MATCHES   16      /* the most a lookup returns */

/* One schedule line; the text fields as the CSV has them, cut to these sizes */
struct broadcast_match {
    double  freq_khz;                   /* as the CSV has it, may have decimals */
    int     start_minute, stop_minute;  /* UTC, minutes of the day; 1440 is midnight at the end */
    char    station[202];               /* plain ASCII */
    char    language[50];               /* Lng column */
    char    target[63];                 /* Target column, the area served */
    char    days[60];                   /* EiBi's Days column, empty: every day */
    char    itu[50];                    /* ITU column, the broadcaster's own country */
    char    remarks[136];               /* Remarks column, "/OMA-a": the transmitter is in another one, Oman here */
};
typedef struct broadcast_match broadcast_match_t;

/* Load /mnt/broadcast.csv, copied there from /usr/share/x6100 when missing. False without
 * stations */
bool broadcast_db_init(void);           /* at startup and after a timetable update */

/* The APP list walks the frequency index once per UTC minute. The returned records belong
 * to the database until the next init, which changes the revision even on a failed reload. */
uint32_t broadcast_db_revision(void);
size_t broadcast_db_count(void);
const broadcast_match_t *broadcast_db_on_air_at(size_t index, const struct tm *utc);

/* The stations on air now (UTC day, time and season) within tolerance_hz of freq_hz, at most max */
size_t broadcast_db_find_matches(int32_t freq_hz, int tolerance_hz, broadcast_match_t *out, size_t max);

/* The whole list, for one that browses it (broadcasts.c), of broadcast_db_count() entries: the i-th as the file has
 * them, its weekdays (bit 0 Sunday .. bit 6 Saturday), and whether it is on air at utc. An entry is good until the
 * next broadcast_db_init(), the update of the list in Settings: broadcast_db_revision() tells */
const broadcast_match_t *broadcast_db_entry(size_t i);
uint8_t broadcast_db_weekdays(size_t i);
/* The first days of the broadcasters' seasons, which change with the clocks in Europe: about the last Sundays of March
 * and October */
#define BROADCAST_SUMMER 328
#define BROADCAST_WINTER 1028
static inline bool broadcast_is_summer(int md) {
    return md >= BROADCAST_SUMMER && md < BROADCAST_WINTER;
}
/* A start without an end: it began then and goes on, over the new year too. Only in that date's own season, before it,
 * it is still to come. Both month * 100 + day */
static inline bool broadcast_begun(int from, int md) {
    int f = from >= BROADCAST_WINTER ? from - 1300 : from, m = md >= BROADCAST_WINTER ? md - 1300 : md;

    return broadcast_is_summer(from) != broadcast_is_summer(md) || m >= f;
}
struct tm;
bool broadcast_db_on_air(size_t i, const struct tm *utc);
/* The i-th's season, month * 100 + day, each end -1 without one: a start after the stop goes over the new year. False:
 * of the season the list was made for alone, not every year's */
bool broadcast_db_season(size_t i, int *from, int *to);

/* A line of the list's form in another file (special_stations.c), which it takes apart. False: broken */
bool broadcast_db_parse(char *line, broadcast_match_t *m, uint8_t *weekdays, int *from, int *to);

#endif /* X6100_BROADCAST_DB_H */
