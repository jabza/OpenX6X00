/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  The guide of the number stations and other odd ones (special_stations.h).
 */

#include "special_stations.h"

#include "board.h"
#include "broadcast_db.h"
#include "i18n.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/param.h>

#ifndef SPECIAL_STATIONS_FILE       /* tools/broadcasts: a file of its own */
#define SPECIAL_STATIONS_FILE BOARD_SHARE "/special_stations.csv"
#endif

#define DAY         1440            /* minutes */
#define NEVER       INT32_MAX
#define DATES       368             /* days a next start is looked for: a year, from yesterday on */
#define BEST_HZ     8.0e6f          /* of several frequencies the one nearest to it is shown: far by day and by night */
#define FILE_MAX    (256 * 1024)
#define COUNT(a)    (int)(sizeof(a) / sizeof((a)[0]))

typedef struct {
    const char *name, *text;        /* in the file's text */
    const char *eibi;               /* its name in the EiBi list, with a * at the end: what begins so */
    const char *which;              /* the entries of it that count, see counts() */
    const char *itu;                /* "": as its first entry has it; "-": not one country */
    uint8_t    kind, mode;
    int        line, lines;         /* its lines, once they are sorted */
} station_t;

/* A frequency at a time */
typedef struct {
    int32_t hz;
    int16_t station;
    int16_t start, minutes;         /* UTC, minutes of the day, and how long */
    uint8_t wdays;                  /* of its start, bit 0 Sunday */
    uint8_t nth;                    /* "1.Sa": the first of the month only; 0 each */
    bool    own;                    /* the file's */
    bool    irregular;              /* the hours are not known */
    bool    once;                   /* of this season alone, broadcast_db_season(): no later year's */
    int16_t from, to;               /* the season, month * 100 + day, -1 none */
    int32_t next;                   /* the start of the time that is on, or of the next; NEVER */
    const broadcast_match_t *m;
} line_t;

static struct {
    char              *file;
    station_t         *stations;
    line_t            *lines;
    broadcast_match_t *own;         /* the entries of the file's own lines */
    sp_row_t          *rows;
    int               stations_n, lines_n, lines_cap, own_n, rows_n, rows_cap;
    unsigned          loads;        /* broadcast_db_revision() it is of */
    int32_t           now;          /* the minute .next is of */
    int32_t           day0;         /* the day dates[] starts with: yesterday */
    int32_t           season_end;   /* the first day of the next season */
    int16_t           dates[DATES];         /* month * 100 + day */
} s;

/* ---- the file ---- */

static const char *const kind_words[SP_KINDS] = {"numbers", "military", "marker", "jammer", "time", "other"};
static const char *const mode_words[] = {
    [BC_MODE_AM] = "AM", [BC_MODE_USB] = "USB", [BC_MODE_LSB] = "LSB", [BC_MODE_CW] = "CW",
};

static int word_of(const char *const *words, int n, const char *w) {
    for (int i = 0; i < n; i++)
        if (!strcmp(words[i], w)) return i;
    return -1;
}

void sp_close(void) {
    free(s.file);
    free(s.stations);
    free(s.lines);
    free(s.own);
    free(s.rows);
    memset(&s, 0, sizeof(s));
}

bool sp_stale(void) {
    return !s.stations_n || s.loads != broadcast_db_revision();
}

static char *read_file(void) {
    FILE   *f = fopen(SPECIAL_STATIONS_FILE, "r");
    char   *text = f ? malloc(FILE_MAX) : NULL;
    size_t n = text ? fread(text, 1, FILE_MAX - 1, f) : 0;

    if (f) fclose(f);
    if (text) text[n] = 0;
    return text;
}

/* "kind;name;EiBi's name;mode;country;which entries;text" */
static bool parse_station(char *line, station_t *st) {
    char *col[7];
    int  kind, mode;

    for (int i = 0; i < 7; i++)
        if (!(col[i] = i < 6 ? strsep(&line, ";") : line)) return false;
    kind = word_of(kind_words, SP_KINDS, col[0]);
    mode = word_of(mode_words, COUNT(mode_words), col[3]);
    if (kind < 0 || mode < 0 || !col[1][0]) return false;
    *st = (station_t){.name = col[1], .eibi = col[2], .which = col[5], .itu = col[4], .text = col[6],
                      .kind = (uint8_t)kind, .mode = (uint8_t)mode};
    return true;
}

static bool is_named(const char *pattern, const char *name) {
    size_t n = strcspn(pattern, "*");

    return n && !strncmp(pattern, name, n) && (pattern[n] || !name[n]);
}

/* Whether an entry of the list counts, by the words of a station's which: "=6925" and "=*@1100" only what is on that
 * frequency or starts then, "-8456@0315" not that one, which is out of date there; "/Fr" behind it takes that weekday
 * alone away. "irr": the hours are not known, though the list has some */
static bool counts(const char *which, line_t *l) {
    static const char days[] = "SuMoTuWeThFrSa";
    bool              only = false, wanted = false;

    for (const char *p = which + strspn(which, " "); *p; p += strcspn(p, " "), p += strspn(p, " ")) {
        const char *at = p + 1;
        char       *end;
        bool       same = true;

        if (!strncmp(p, "irr", 3)) l->irregular = true;
        if (*p != '=' && *p != '-') continue;
        if (*at == '*') {
            at++;
        } else {
            same = labs(lrint(strtod(at, &end) * 1000.0) - l->hz) <= 500;
            at   = end;
        }
        if (*at == '@') {
            long hhmm = strtol(at + 1, &end, 10);

            same = same && hhmm / 100 * 60 + hhmm % 100 == l->start;
            at   = end;
        }
        if (*p == '=') {
            only = true;
            wanted |= same;
        } else if (same && *at == '/') {
            for (int d = 0; d < 7; d++)
                if (!strncmp(days + 2 * d, at + 1, 2)) l->wdays &= ~(1 << d);
            if (!l->wdays) return false;
        } else if (same) {
            return false;
        }
    }
    return wanted || !only;
}

static bool add_line(int station, const broadcast_match_t *m, uint8_t wdays, int from, int to, bool own, bool once) {
    const char *days = m->days;
    line_t     l = {.hz = m->freq_khz < 30001 ? (int32_t)lrint(m->freq_khz * 1000.0) : 0, .station = (int16_t)station,
                    .start = (int16_t)(m->start_minute % DAY), .wdays = wdays & 0x7F, .own = own, .once = once,
                    .irregular = !strcmp(days, "irr"), .from = (int16_t)from, .to = (int16_t)to, .m = m};

    if (bc_part_of(l.hz) == BC_ALL || !l.wdays) return true;       /* no weekday: a date that is over */
    l.minutes = (int16_t)((m->stop_minute - l.start + DAY - 1) % DAY + 1);
    if (days[0] >= '1' && days[0] <= '5' && days[1] == '.') l.nth = (uint8_t)(days[0] - '0');
    if (!own && !counts(s.stations[station].which, &l)) return true;
    if (s.lines_n == s.lines_cap) {
        int    cap = s.lines_cap ? s.lines_cap * 2 : 512;
        line_t *lines = realloc(s.lines, cap * sizeof(*lines));

        if (!lines) return false;
        s.lines     = lines;
        s.lines_cap = cap;
    }
    s.lines[s.lines_n++] = l;
    return true;
}

static bool in_season(int md, int from, int to) {
    if (from >= 0 && to >= 0 && from > to) return md >= from || md <= to;     /* over the new year */
    return (from < 0 || md >= from) && (to < 0 || md <= to);
}

/* The EiBi list has it by now: this frequency at about this time, on one of the days and in the season */
static bool listed(const line_t *own) {
    for (int i = 0; i < s.lines_n; i++) {
        const line_t *l = &s.lines[i];

        if (!l->own && l->station == own->station && abs(l->hz - own->hz) <= 500 &&
            (l->irregular || own->irregular || abs(l->start - own->start) < 15) && (l->wdays & own->wdays) &&
            (in_season(own->from, l->from, l->to) || in_season(l->from, own->from, own->to)))
            return true;
    }
    return false;
}

static int cmp_line(const void *a, const void *b) {
    const line_t *x = a, *y = b;

    if (x->station != y->station) return x->station - y->station;
    if (x->hz != y->hz) return x->hz < y->hz ? -1 : 1;
    return x->start != y->start ? x->start - y->start : x->from - y->from;
}

/* The file's stations, and behind each its lines with a + in front: of the EiBi list's form, for the times that one does
 * not have */
static bool parse_file(void) {
    int  lines_n = 1;
    char *next = s.file;

    for (const char *p = s.file; *p; p++) lines_n += *p == '\n';
    s.stations = malloc(lines_n * sizeof(*s.stations));
    s.own      = malloc(lines_n * sizeof(*s.own));
    if (!s.stations || !s.own) return false;
    for (char *line; (line = strsep(&next, "\n")); ) {
        broadcast_match_t *m = &s.own[s.own_n];
        uint8_t           wdays;
        int               from, to;

        line[strcspn(line, "\r")] = 0;
        if (line[0] != '+') {
            if (line[0] != '#' && parse_station(line, &s.stations[s.stations_n])) s.stations_n++;
        } else if (s.stations_n && broadcast_db_parse(line + 1, m, &wdays, &from, &to)) {
            if (!add_line(s.stations_n - 1, m, wdays, from, to, true, false)) return false;
            s.own_n++;
        }
    }
    return s.stations_n > 0;
}

bool sp_open(void) {
    int kept = 0;

    sp_close();
    s.file = read_file();
    if (!s.file || !parse_file()) goto none;
    for (int k = 0; k < bc_world_count(); k++)
        for (int st = 0; st < s.stations_n; st++)
            for (int i = 0, e; is_named(s.stations[st].eibi, bc_station_name(k)) && (e = bc_station_entry(k, i)) >= 0; i++) {
                int  from, to;
                bool yearly = broadcast_db_season(e, &from, &to);

                if (!add_line(st, broadcast_db_entry(e), broadcast_db_weekdays(e), from, to, false, !yearly)) goto none;
            }
    for (int i = 0; i < s.lines_n; i++)
        if (s.lines[i].own && listed(&s.lines[i])) s.lines[i].station = -1;
    for (int i = 0; i < s.lines_n; i++)
        if (s.lines[i].station >= 0) s.lines[kept++] = s.lines[i];
    s.lines_n = kept;
    if (!kept) goto none;
    qsort(s.lines, s.lines_n, sizeof(*s.lines), cmp_line);
    for (int i = s.lines_n - 1; i >= 0; i--) {
        s.stations[s.lines[i].station].line = i;
        s.stations[s.lines[i].station].lines++;
    }
    s.now   = -1;
    s.loads = broadcast_db_revision();
    return true;
none:
    sp_close();
    return false;
}

/* ---- when ---- */

static bool starts_on(const line_t *l, int32_t day) {
    int md = s.dates[day - s.day0];

    return (l->wdays >> (day + 4) % 7 & 1) &&       /* 1970 began on a Thursday */
           (l->from >= 0 && l->to < 0 ? broadcast_begun(l->from, md) : in_season(md, l->from, l->to)) &&
           (!l->nth || (md % 100 - 1) / 7 + 1 == l->nth);
}

/* The start of the time that is on at a minute, or of the next one */
static int32_t start_after(const line_t *l, int32_t minute) {
    int32_t end = l->once ? s.season_end : s.day0 + DATES;

    for (int32_t d = MAX(minute / DAY - 1, s.day0); d < end; d++)
        if (starts_on(l, d) && d * DAY + l->start + l->minutes > minute) return d * DAY + l->start;
    return NEVER;
}

static void set_now(int32_t now) {
    if (s.now == now) return;
    if (s.now < 0 || s.day0 != now / DAY - 1) {
        s.day0 = now / DAY - 1;
        for (int i = 0; i < DATES; i++) {
            time_t    t = (time_t)(s.day0 + i) * 86400;
            struct tm utc;

            gmtime_r(&t, &utc);
            s.dates[i] = (int16_t)((utc.tm_mon + 1) * 100 + utc.tm_mday);
        }
        for (s.season_end = 1; s.season_end < DATES && broadcast_is_summer(s.dates[s.season_end]) == broadcast_is_summer(s.dates[1]); )
            s.season_end++;
        s.season_end += s.day0;
    }
    s.now = now;
    for (int i = 0; i < s.lines_n; i++) s.lines[i].next = s.lines[i].irregular ? NEVER : start_after(&s.lines[i], now);
}

/* On the air at every minute of the next 24 hours, on one frequency or by turns */
static bool round_the_clock(const station_t *st) {
    static uint8_t on[DAY];
    int            sum = 0;

    for (int i = st->line; i < st->line + st->lines; i++) sum += s.lines[i].next < s.now + DAY ? s.lines[i].minutes : 0;
    if (sum < DAY) return false;
    memset(on, 0, sizeof(on));
    for (int i = st->line; i < st->line + st->lines; i++) {
        const line_t *l = &s.lines[i];

        for (int32_t t = l->next; t < s.now + DAY; t = start_after(l, t + l->minutes)) {
            int from = MAX(t - s.now, 0), to = MIN(t - s.now + l->minutes, DAY);

            memset(on + from, 1, to - from);
        }
    }
    return !memchr(on, 0, sizeof(on));
}

/* ---- the rows ---- */

static bool add_row(sp_row_t r) {
    if (s.rows_n == s.rows_cap) {
        int      cap = s.rows_cap ? s.rows_cap * 2 : 256;
        sp_row_t *rows = realloc(s.rows, cap * sizeof(*rows));

        if (!rows) return false;
        s.rows     = rows;
        s.rows_cap = cap;
    }
    s.rows[s.rows_n++] = r;
    return true;
}

static bool is_in(const line_t *l, const sp_row_t *r) {
    if (r->when == SP_NO_TIMES || l->irregular) return r->when == SP_NO_TIMES && l->irregular;
    if (r->when == SP_ALL_DAY) return l->next <= s.now;
    return l->start == r->start % DAY && starts_on(l, r->start / DAY);
}

static float off_best(int32_t hz) {
    return hz < BEST_HZ ? BEST_HZ / hz : hz / BEST_HZ;
}

/* A station's row at a time: its frequencies then */
static void add_time(int station, sp_when_t when, int32_t start) {
    const station_t *st = &s.stations[station];
    sp_row_t        r = {.station = (int16_t)station, .when = when, .start = start, .lines = (uint16_t)st->lines};
    int32_t         last = 0;

    for (int i = st->line; i < st->line + st->lines; i++) {         /* by frequency */
        const line_t *l = &s.lines[i];

        if (!is_in(l, &r) || (when == SP_ON && start + l->minutes <= s.now)) continue;
        r.freqs += l->hz != last;
        last = l->hz;
        if (r.hz && off_best(l->hz) >= off_best(r.hz)) continue;
        r.hz   = l->hz;
        r.line = (uint16_t)i;
        r.stop = when == SP_ON || when == SP_NEXT ? start + l->minutes : 0;
    }
    if (r.hz) add_row(r);
}

/* The station's next start, or that of the time that is on; NEVER: none in a year, or none is known */
static int32_t first_start(const station_t *st) {
    int32_t first = NEVER;

    for (int i = st->line; i < st->line + st->lines; i++) first = MIN(first, s.lines[i].next);
    return first;
}

static int kind_of(const sp_row_t *r) {
    return r->station < 0 ? r->head : s.stations[r->station].kind;
}

/* Those with an end by it, the ones to come by their start, the others in the file's order */
static int cmp_time(const sp_row_t *x, const sp_row_t *y) {
    if (x->when == SP_ON && x->stop != y->stop) return x->stop - y->stop;
    if (x->start != y->start) return x->start < y->start ? -1 : 1;
    return x->station != y->station ? x->station - y->station : x->line - y->line;
}

static int cmp_guide(const void *a, const void *b) {
    const sp_row_t *x = a, *y = b;

    if (x->when != y->when) return x->when - y->when;
    if (x->station < 0 || y->station < 0) return y->station < 0 ? 1 : -1;       /* the heading */
    return cmp_time(x, y);
}

/* All day is on the air now too */
static int cmp_now(const sp_row_t *x, const sp_row_t *y) {
    static const uint8_t order[SP_WHENS] = {[SP_ON] = 0, [SP_ALL_DAY] = 1, [SP_NEXT] = 2, [SP_NO_TIMES] = 3};

    return x->when != y->when ? order[x->when] - order[y->when] : cmp_time(x, y);
}

static int cmp_kinds(const void *a, const void *b) {
    const sp_row_t *x = a, *y = b;

    if (kind_of(x) != kind_of(y)) return kind_of(x) - kind_of(y);
    if (x->station < 0 || y->station < 0) return y->station < 0 ? 1 : -1;
    return cmp_now(x, y);
}

static int cmp_times(const void *a, const void *b) {
    return cmp_now(a, b);
}

static int sorted(int (*cmp)(const void *, const void *), const sp_row_t **rows) {
    if (s.rows_n) qsort(s.rows, s.rows_n, sizeof(*s.rows), cmp);
    *rows = s.rows;
    return s.rows_n;
}

int sp_guide(int32_t now, const sp_row_t **rows) {
    unsigned parts = 0;

    set_now(now);
    s.rows_n = 0;
    for (int k = 0; k < s.stations_n; k++) {
        const station_t *st = &s.stations[k];
        int32_t         first = st->lines ? first_start(st) : NEVER;
        int             at = s.rows_n;

        if (first == NEVER) {
            if (st->lines) add_time(k, SP_NO_TIMES, 0);
            continue;
        }
        if (round_the_clock(st)) {
            add_time(k, SP_ALL_DAY, 0);
            continue;
        }
        for (int i = st->line; i < st->line + st->lines; i++) {
            const line_t *l = &s.lines[i];

            for (int32_t t = l->next; t < now + DAY || t == first; t = start_after(l, t + l->minutes)) {
                bool have = false;

                if (t == NEVER) break;
                for (int r = at; r < s.rows_n && !have; r++) have = s.rows[r].start == t;
                if (!have) add_time(k, t <= now ? SP_ON : SP_NEXT, t);
            }
        }
    }
    for (int r = 0; r < s.rows_n; r++) parts |= 1u << s.rows[r].when;
    for (int w = 0; w < SP_WHENS; w++)
        if (parts >> w & 1) add_row((sp_row_t){.station = -1, .when = (uint8_t)w, .head = (uint8_t)w});
    return sorted(cmp_guide, rows);
}

/* A row for each station of a kind (-1: of any), by what it does at the minute of set_now() */
static void kind_rows(int kind) {
    s.rows_n = 0;
    for (int k = 0; k < s.stations_n; k++) {
        const station_t *st = &s.stations[k];
        int32_t         first = st->lines ? first_start(st) : NEVER;

        if (!st->lines || (kind >= 0 && st->kind != kind)) continue;
        if (first == NEVER) add_time(k, SP_NO_TIMES, 0);
        else if (round_the_clock(st)) add_time(k, SP_ALL_DAY, 0);
        else add_time(k, first <= s.now ? SP_ON : SP_NEXT, first);
    }
}

int sp_kinds(int32_t now, int kind, const sp_row_t **rows) {
    unsigned kinds = 0;

    set_now(now);
    kind_rows(kind);
    for (int r = 0; r < s.rows_n && kind < 0; r++) kinds |= 1u << kind_of(&s.rows[r]);
    for (int w = 0; w < SP_KINDS; w++)
        if (kinds >> w & 1) add_row((sp_row_t){.station = -1, .head = (uint8_t)w});
    return sorted(cmp_kinds, rows);
}

int sp_groups(int32_t now, const sp_group_t **groups) {
    static sp_group_t list[SP_KINDS];
    sp_group_t        all[SP_KINDS] = {0};
    int               n = 0;

    set_now(now);
    kind_rows(-1);
    for (int r = 0; r < s.rows_n; r++) {
        sp_group_t *g = &all[kind_of(&s.rows[r])];

        g->stations++;
        g->on += s.rows[r].when == SP_ON || s.rows[r].when == SP_ALL_DAY;
    }
    s.rows_n = 0;
    for (int k = 0; k < SP_KINDS; k++) {
        if (!all[k].stations) continue;
        all[k].kind = (uint8_t)k;
        list[n++]   = all[k];
    }
    *groups = list;
    return n;
}

int sp_times(int station, int32_t now, const sp_row_t **rows) {
    set_now(now);
    s.rows_n = 0;
    if (station < 0 || station >= s.stations_n) return sorted(cmp_times, rows);
    for (int i = s.stations[station].line; i < s.stations[station].line + s.stations[station].lines; i++) {
        const line_t *l = &s.lines[i];
        bool         have = false, always = l->minutes == DAY && l->wdays == 0x7F && !l->nth && l->from < 0 && l->to < 0;
        sp_row_t     r = {.station = (int16_t)station, .hz = l->hz, .freqs = 1, .lines = 1, .line = (uint16_t)i};

        if (!l->irregular && l->next == NEVER) continue;
        r.when = l->irregular ? SP_NO_TIMES : always ? SP_ALL_DAY : l->next <= now ? SP_ON : SP_NEXT;
        if (r.when == SP_ON || r.when == SP_NEXT) {
            r.start = l->next;
            r.stop  = l->next + l->minutes;
        }
        for (int k = 0; k < s.rows_n && !have; k++)
            have = s.rows[k].hz == r.hz && s.rows[k].start == r.start && s.rows[k].when == r.when;
        if (!have) add_row(r);
    }
    return sorted(cmp_times, rows);
}

/* ---- the texts ---- */

const char *sp_guide_head(const sp_row_t *r) {
    /* "Next " with a space: without one it is a button's "go on" in the languages */
    static const char *const heads[SP_WHENS] = {N_("On now"), N_("Next "), N_("All day"), N_("No fixed times")};

    return _(heads[r->head]);
}

const char *sp_kind_name(int kind) {
    static const char *const names[SP_KINDS] = {
        N_("Number stations"), N_("Military"), N_("Markers and beacons"), N_("Jammers"), N_("Time signals"), N_("Other"),
    };

    return kind >= 0 && kind < SP_KINDS ? _(names[kind]) : "";
}

const char *sp_name(int station) {
    return s.stations[station].name;
}

const char *sp_text(int station) {
    return s.stations[station].text[0] ? _(s.stations[station].text) : "";
}

bc_mode_t sp_mode(int station) {
    return s.stations[station].mode;
}

int sp_kind_of(int station) {
    return station >= 0 && station < s.stations_n ? s.stations[station].kind : -1;
}

static const char *itu_of(int station) {
    const station_t *st = &s.stations[station];

    return st->itu[0] ? st->itu : s.lines[st->line].m->itu;
}

const char *sp_country(int station) {
    return strcmp(itu_of(station), "-") ? bc_country_name(itu_of(station)) : "";
}

int sp_flag(int station) {
    return bc_itu_flag(itu_of(station));
}

bool sp_is_named(int station, const char *name) {
    return is_named(s.stations[station].eibi, name);
}

void sp_when_text(const sp_row_t *r, int32_t now, char *out, size_t size) {
    static const char *const days[] = {N_("Sun"), N_("Mon"), N_("Tue"), N_("Wed"), N_("Thu"), N_("Fri"), N_("Sat")};
    static const char *const months[] = {
        N_("Jan"), N_("Feb"), N_("Mar"), N_("Apr"), N_("May"), N_("Jun"),
        N_("Jul"), N_("Aug"), N_("Sep"), N_("Oct"), N_("Nov"), N_("Dec"),
    };
    int32_t ahead = r->start / DAY - now / DAY;
    int     hour = r->start % DAY / 60, min = r->start % 60;

    if (r->when == SP_ON) {
        int stop = (r->stop + DAY - 1) % DAY + 1;       /* midnight is 24:00 */

        snprintf(out, size, _("until %02i:%02i"), stop / 60, stop % 60);
    } else if (r->when != SP_NEXT) {
        snprintf(out, size, "%s", r->when == SP_ALL_DAY ? _("all day") : _("no fixed times"));
    } else if (r->start - now < 60) {
        snprintf(out, size, _("%02i:%02i in %i min"), hour, min, r->start - now);
    } else if (!ahead) {
        snprintf(out, size, "%02i:%02i", hour, min);
    } else if (ahead < 7) {
        snprintf(out, size, "%s %02i:%02i", ahead == 1 ? _("tomorrow") : _(days[(r->start / DAY + 4) % 7]), hour, min);
    } else {
        int md = s.dates[r->start / DAY - s.day0];

        snprintf(out, size, "%i %s %02i:%02i", md % 100, _(months[md / 100 - 1]), hour, min);
    }
}

void sp_hours_text(const sp_row_t *r, char *out, size_t size) {
    const line_t *l = &s.lines[r->line];
    int          stop = l->start + l->minutes;
    char         days[32];

    out[0] = 0;
    if (l->irregular || (l->minutes == DAY && l->wdays == 0x7F && !l->nth)) return;
    bc_days_text(l->wdays, days, sizeof(days));
    if (stop > DAY) stop -= DAY;
    if (l->nth) snprintf(out, size, "%i. ", l->nth);
    size_t n = strlen(out);
    snprintf(out + n, size - n, "%s%s%02i:%02i-%02i:%02i", days, days[0] ? " " : "", l->start / 60, l->start % 60, stop / 60,
             stop % 60);
}

const char *sp_line_name(const sp_row_t *r) {
    const line_t    *l = &s.lines[r->line];
    const station_t *st = &s.stations[l->station];
    bool            several = false;

    for (int i = st->line; i < st->line + st->lines; i++) {
        const line_t *o = &s.lines[i];

        if (l->own || o->own || !strcmp(o->m->station, l->m->station)) continue;
        if (o->hz == l->hz && o->start == l->start) return "";      /* and another one there with it */
        several = true;
    }
    return several ? l->m->station : "";
}

bool sp_row_has(const sp_row_t *r, int32_t hz) {
    const station_t *st;

    if (r->station < 0 || !hz) return false;
    if (r->freqs == 1) return r->hz == hz;
    st = &s.stations[r->station];
    for (int i = st->line; i < st->line + st->lines; i++)
        if (s.lines[i].hz == hz && is_in(&s.lines[i], r)) return true;
    return false;
}
