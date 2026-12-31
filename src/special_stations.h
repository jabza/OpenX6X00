/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  The Broadcasts app's list of number stations and other odd ones (dialog_broadcasts.c), without a screen: a guide of
 *  what is on now and what comes next, or the stations by their kind. /usr/share/x6100/special_stations.csv says which
 *  they are, what each is called and what is heard there; their times are those of the EiBi list (broadcasts.h), so its
 *  update in Settings counts here too, and for what that one does not have the file's own. tools/broadcasts tests it.
 *
 *  LVGL thread, all of it.
 */

#pragma once

#include "broadcasts.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The kinds, in the order of the file's words */
typedef enum { SP_NUMBERS, SP_MILITARY, SP_MARKERS, SP_JAMMERS, SP_TIME, SP_OTHER, SP_KINDS } sp_kind_t;

/* On now, with an end; later; round the clock, on whatever frequency; no hours known. The guide's parts, in order */
typedef enum { SP_ON, SP_NEXT, SP_ALL_DAY, SP_NO_TIMES, SP_WHENS } sp_when_t;

typedef struct {
    int16_t   station;          /* -1: a heading, of the guide's part or of the kind in head */
    uint8_t   when;             /* sp_when_t */
    uint8_t   head;
    int32_t   start, stop;      /* minutes since 1970, UTC; 0 without */
    int32_t   hz;               /* one of its frequencies at that time */
    uint16_t  freqs;            /* how many it has then */
    uint16_t  lines;            /* how many times and frequencies in all */
    uint16_t  line;             /* that of hz, for the functions below */
} sp_row_t;

/* A kind that has stations: how many, and how many of them are on the air now (round the clock counts) */
typedef struct {
    uint8_t   kind;             /* sp_kind_t */
    uint16_t  stations, on;
} sp_group_t;

/* Reads the file and finds its stations in the world's list, which has to be open (without one: the file's own times
 * alone). False: no file, or nothing in it */
bool sp_open(void);
void sp_close(void);
/* Not open, or the world's list was read again since: sp_open() first, the rows and texts are gone */
bool sp_stale(void);

/* The rows at a time (minutes since 1970, UTC), *rows good until the next of these four or sp_close():
 * the guide, a row for each start in the next 24 hours, or the next one of a station that has none then; the stations
 * of a kind, one row each, what is on first and the next to come before the others (kind -1: of every kind, each under
 * its heading); the times of one, in the same order */
int sp_guide(int32_t now, const sp_row_t **rows);
int sp_kinds(int32_t now, int kind, const sp_row_t **rows);
int sp_times(int station, int32_t now, const sp_row_t **rows);
/* The kinds that have stations, in their order: the list one of them is opened from. Ends the rows above; *groups good
 * until the next call */
int sp_groups(int32_t now, const sp_group_t **groups);

/* A heading's text and a kind's name, in the GUI's language */
const char *sp_guide_head(const sp_row_t *r);
const char *sp_kind_name(int kind);

/* A station: what it is called, what one hears there, its mode, its country and flag (-1 none) */
const char *sp_name(int station);
const char *sp_text(int station);
bc_mode_t sp_mode(int station);
int sp_kind_of(int station);
const char *sp_country(int station);
int sp_flag(int station);
/* A name of the world's list is this station's */
bool sp_is_named(int station, const char *name);

/* A row's time: "until 15:00", "14:50 in 12 min", "tomorrow 07:20", "Sat 13:30", "3 Mar 17:00", "all day" */
void sp_when_text(const sp_row_t *r, int32_t now, char *out, size_t size);
/* Its hours and days, "Tu Fr 11:00-11:10"; "" all day and every day */
void sp_hours_text(const sp_row_t *r, char *out, size_t size);
/* A row of sp_times() of a station that is several in the list: "Channel Marker D"; else "" */
const char *sp_line_name(const sp_row_t *r);
/* A frequency is one of the row's */
bool sp_row_has(const sp_row_t *r, int32_t hz);

#ifdef __cplusplus
}
#endif
