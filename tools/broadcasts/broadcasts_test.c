/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  Host test of the Broadcasts app's lists (src/broadcasts.c, src/special_stations.c), with the real broadcast_db.c,
 *  local_stations.c and countries.c; the GUI's language, its queue, the time and the band plan are stand-ins. The cases:
 *  - the parts of the dial: nothing below 525 kHz or above 30 MHz but FM;
 *  - the stations around: strongest first, FM and MW apart with their headings, MW alone (the X6100), a name's weaker
 *    transmitters, none; on the shipped list the same names as the frequency strip's, no locator, one far away, and
 *    while a locator is being read; one that is on by day only and the one heard on its frequency by night;
 *  - the world on a list of its own: on the air over midnight and by the weekday, a time with two languages one row,
 *    hours in a row one too, countries in the order of the GUI's language, counts, stations and times on the air
 *    first, the modes, the days; no list, and one read again meanwhile;
 *  - all the world's stations from A to Z: the same name in two countries, how many frequencies, of those on the air the
 *    one for the area nearest to the place, the country a relay stands in, the flags;
 *  - the world on the shipped list at eight instants of a week: what is on the air against a plain scan, in both views,
 *    no country empty, every country and area with a name, every country with a flag but the three that are none, 95 %
 *    of the lines with a language's name.
 *  - the special stations: the guide over midnight, a week and a season's end, a station round the clock on two
 *    frequencies by turns, one without hours, several frequencies and a repeat, the first Saturday of a month, lines of
 *    one season; by kind; a station's times; which of the list's lines count, the file's own ones, a list without a
 *    station, no list, and no file or a broken one; the shipped file with the shipped list.
 *  `broadcasts_test bench`: the times only.
 */

#include "broadcasts.h"

#include "broadcast_db.h"
#include "cfg/parameter_api.h"
#include "flags.h"
#include "scheduler.h"
#include "special_stations.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define LIST    "broadcast.csv"
#define SPECIAL SPECIAL_STATIONS_FILE

static int cases, bad;

#define CHECK(ok, ...) do { cases++; if (!(ok)) { bad++; printf("FAIL %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)

/* ---- stand-ins ---- */

static const char *lang = "";

const char *i18n_code(void) {
    return lang;
}

const char *i18n_tr(const char *s) {
    return !strcmp(lang, "de") && !strcmp(s, "Alaska") ? "\xC3\x84laska" : s;      /* an accented name of our own */
}

void band_plan_follow(void) {
}

ParamText *cfg_country;

size_t param_t_get(const ParamText *p, char *out, size_t size) {
    (void)p;
    if (size) out[0] = 0;
    return 0;
}

void param_t_set(ParamText *p, const char *v) {
    (void)p;
    (void)v;
}

const char *dxcc_lookup(const char *call) {
    (void)call;
    return NULL;
}

static scheduler_fn_t volatile put_fn;
static void                   *put_arg;

bool scheduler_put(scheduler_fn_t fn, void *arg, size_t size) {
    if (put_fn) return false;
    put_arg = malloc(size);
    memcpy(put_arg, arg, size);
    __sync_synchronize();
    put_fn = fn;
    return true;
}

static time_t clock_now;

time_t time(time_t *t) {
    if (t) *t = clock_now;
    return clock_now;
}

/* The GUI's loop until the locator's stations are in */
static const local_station_t *around_of(const char *qth, int *n) {
    const local_station_t *list = NULL;

    local_stations_set_place(qth, NULL);
    while ((*n = local_stations_around(&list)) < 0) {
        if (!put_fn) {
            usleep(500);
            continue;
        }
        put_fn(put_arg);
        free(put_arg);
        put_fn = NULL;
    }
    return list;
}

/* ---- helpers ---- */

static bool own_list(const char *lines) {
    FILE *f = fopen(LIST, "w");

    fprintf(f, "kHz;Time(UTC);Days;ITU;Station;Lng;Target;Remarks;P;Start;Stop\n%s", lines);
    fclose(f);
    return broadcast_db_init();
}

/* 1 February 2026 was a Sunday: day 1 is a Sunday, 2 a Monday */
static struct tm at(int day, int hour, int min) {
    struct tm utc = {.tm_year = 126, .tm_mon = 1, .tm_mday = day, .tm_hour = hour, .tm_min = min, .tm_wday = (day - 1) % 7};

    return utc;
}

static char text[16000];

static void add(const char *fmt, ...) {
    size_t  n = strlen(text);
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(text + n, sizeof(text) - n, fmt, ap);
    va_end(ap);
}

/* The rows in one text: "name:count;" */
static const char *countries(bc_part_t part, bool air) {
    const bc_country_t *c;
    int                 n = bc_world_countries(part, air, &c);

    text[0] = 0;
    for (int i = 0; i < n; i++) add("%s:%d;", c[i].name, c[i].stations);
    return text;
}

static int country(const char *name) {
    const bc_country_t *c;
    int                 n = bc_world_countries(BC_ALL, false, &c);

    for (int i = 0; i < n; i++)
        if (!strcmp(c[i].name, name)) return c[i].id;
    return -1;
}

/* "name:times/on the air;" */
static const char *stations(const char *land, bc_part_t part, bool air) {
    const bc_station_t *s;
    int                 n = bc_world_stations(country(land), part, air, &s);

    text[0] = 0;
    for (int i = 0; i < n; i++) add("%s:%d/%d;", s[i].name, s[i].times, s[i].on_air);
    return text;
}

static int station(const char *land, const char *name) {
    const bc_station_t *s;
    int                 n = bc_world_stations(country(land), BC_ALL, false, &s);

    for (int i = 0; i < n; i++)
        if (!strcmp(s[i].name, name)) return s[i].id;
    return -1;
}

/* "kHz start-stop days languages>area mode;", on the air with a * */
static const char *times(const char *land, const char *name, bc_part_t part, bool air) {
    static const char *const modes[] = {"AM", "USB", "LSB", "CW", "WFM"};
    const bc_time_t         *t;
    int                      n = bc_world_times(station(land, name), part, air, &t);

    text[0] = 0;
    for (int i = 0; i < n; i++) {
        char lng[80], area[80], days[40];

        bc_time_languages(&t[i], lng, sizeof(lng));
        bc_time_target(&t[i], area, sizeof(area));
        bc_time_days(&t[i], days, sizeof(days));
        add("%s%g %d-%d %s %s>%s %s;", t[i].on_air ? "*" : "", t[i].hz / 1e3, t[i].start,
                t[i].stop, days, lng, area, modes[bc_time_mode(&t[i])]);
    }
    return text;
}

#define SAME(got, want) do { const char *g_ = (got); CHECK(!strcmp(g_, want), "\"%s\", not \"%s\"", g_, want); } while (0)

/* "name, country:times/on the air/frequencies kHz;", all the world's */
static const char *world(bc_part_t part, bool air) {
    const bc_station_t *s;
    int                 n = bc_world_stations(BC_WORLD, part, air, &s);

    text[0] = 0;
    for (int i = 0; i < n; i++)
        add("%s, %s:%d/%d/%d %g;", s[i].name, bc_country(s[i].country), s[i].times, s[i].on_air, s[i].freqs,
            s[i].first.hz / 1e3);
    return text;
}

static const char *flag(int k) {
    return k < 0 ? "-" : flag_iso[k];
}

/* ---- the cases ---- */

static void test_parts(void) {
    static const struct {
        int32_t   hz;
        bc_part_t part;
    } want[] = {
        {198000, BC_ALL},     {279000, BC_ALL},    {524999, BC_ALL},   {525000, BC_MW},   {1548000, BC_MW},
        {1705000, BC_MW},     {1705001, BC_SW},    {9410000, BC_SW},   {30000000, BC_SW}, {30000001, BC_ALL},
        {87499999, BC_ALL},   {87500000, BC_FM},   {108000000, BC_FM}, {118000000, BC_ALL},
    };

    for (size_t i = 0; i < sizeof(want) / sizeof(want[0]); i++)
        CHECK(bc_part_of(want[i].hz) == want[i].part, "%d Hz: part %d", want[i].hz, bc_part_of(want[i].hz));
}

/* Minutes since 1970 of a time, UTC */
static int32_t minute(int year, int mon, int day, int hour, int min) {
    struct tm utc = {.tm_year = year - 1900, .tm_mon = mon - 1, .tm_mday = day, .tm_hour = hour, .tm_min = min};

    return (int32_t)(timegm(&utc) / 60);
}

/* "FM;name kHz;..", one off the air with a -, and with a * when another is heard there */
static const char *local_at(const local_station_t *a, int n, bc_part_t part, int32_t at, bool air) {
    static bc_local_t rows[600];
    int               rows_n = bc_local_rows(a, n, part, (time_t)at * 60, air, rows, 600);

    text[0] = 0;
    for (int i = 0; i < rows_n; i++)
        if (rows[i].hz) add("%s%s%s %d;", rows[i].on_air ? "" : "-", rows[i].covered ? "*" : "", rows[i].name, rows[i].hz / 1000);
        else add("[%s];", rows[i].name);
    return text;
}

static const char *local(const local_station_t *a, int n, bc_part_t part) {
    return local_at(a, n, part, minute(2026, 12, 30, 17, 0), true);
}

static void test_local(void) {
    static const local_station_t a[] = {
        {"Long", 198, 100, true, 0, 0, 0}, {"Mid A", 909, 60, true, 0, 0, 0}, {"Mid B", 1548, 90, true, 0, 0, 0},
        {"Radio 2", 88100, 70, true, 0, 0, 0}, {"Radio 2", 89100, 55, true, 0, 0, 0}, {"Radio 2", 90000, 49, true, 0, 0, 0},
        {"Small", 96000, 41, true, 0, 0, 0}, {"Loud", 97400, 95, true, 0, 0, 0}, {"Radio 2", 1300, 20, false, 0, 0, 0},
    };
    /* Boston: its day is 12:13 to 21:20 UTC on 30 December */
    static const local_station_t hours[] = {
        {"All", 680, 80, true, 0, 42.4f, -71},   {"Day", 830, 90, true, 'D', 42.4f, -71}, {"Small", 830, 60, false, 0, 42.4f, -71},
        {"Alone", 900, 70, true, 'D', 42.4f, -71}, {"Night", 1000, 65, true, 'N', 42.4f, -71},
    };
    int32_t noon = minute(2026, 12, 30, 17, 0), night = minute(2026, 12, 30, 5, 0);

    SAME(local(a, 9, BC_ALL), "[FM];Loud 97400;Radio 2 88100;Radio 2 89100;Small 96000;[MW];Mid B 1548;Mid A 909;Radio 2 1300;");
    SAME(local(a, 9, BC_FM), "Loud 97400;Radio 2 88100;Radio 2 89100;Small 96000;");
    SAME(local(a, 9, BC_MW), "Mid B 1548;Mid A 909;Radio 2 1300;");
    SAME(local(a, 3, BC_ALL), "Mid B 1548;Mid A 909;");     /* one part: no heading */
    SAME(local(a, 3, BC_FM), "");
    SAME(local(a, 1, BC_ALL), "");
    SAME(local(a, 0, BC_ALL), "");
    SAME(local_at(hours, 5, BC_ALL, noon, true), "Day 830;All 680;Alone 900;");
    SAME(local_at(hours, 5, BC_ALL, noon, false), "Day 830;All 680;Alone 900;-Night 1000;");
    SAME(local_at(hours, 5, BC_ALL, night, true), "All 680;Night 1000;Small 830;");
    SAME(local_at(hours, 5, BC_ALL, night, false), "-*Day 830;All 680;-Alone 900;Night 1000;Small 830;");
    SAME(local_at(hours, 5, BC_FM, night, false), "");
    CHECK(bc_strength(97400000, 80) == 4 && bc_strength(97400000, 41) == 1 && bc_strength(1548000, 80) == 4 &&
          bc_strength(1548000, 60) == 2, "the bars");
}

static void test_local_shipped(void) {
    static const char *const qth[] = {"FN42", "FN42lk", "DM04", "EM10"};
    static bc_local_t rows[600];
    int               n, rows_n;

    CHECK(around_of("", &n) == NULL && !n, "no locator: %d stations", n);
    around_of("JN45", &n);
    CHECK(!n, "northern Italy: %d stations", n);
    for (int k = 0; k < 4; k++) {
        const local_station_t *a = around_of(qth[k], &n), *again;
        int                    wrong = 0;

        CHECK(n > 20 && n < 400, "%s: %d stations", qth[k], n);
        for (int i = 0; i < n; i++) {
            local_station_t s;

            if (i && a[i].khz == a[i - 1].khz) {        /* the one heard while the one before is off */
                wrong += a[i].hours || !a[i - 1].hours;
                continue;
            }
            wrong += !local_stations_find(a[i].khz * 1000, &s) || strcmp(s.name, a[i].name) || s.khz != a[i].khz;
            wrong += i && a[i].khz < a[i - 1].khz;
        }
        CHECK(!wrong, "%s: %d not as the strip has them", qth[k], wrong);
        rows_n = bc_local_rows(a, n, BC_ALL, clock_now, true, rows, 600);
        for (int i = 1; i < rows_n; i++)
            wrong += rows[i].hz && rows[i - 1].hz && rows[i].field > rows[i - 1].field;
        CHECK(!wrong && rows_n > 20 && !rows[0].hz, "%s: %d rows, %d out of order", qth[k], rows_n, wrong);
        local_stations_set_place(k & 1 ? "FN31" : "FN30", NULL);
        CHECK(local_stations_around(&again) == -1, "%s: another locator is not read yet", qth[k]);
    }
    around_of("", &n);
}

/* A station's strength is that of its transmitter heard, not of the first one of its name on the frequency */
static void test_local_uk(void) {
    static const struct {
        const char *qth;
        int32_t    mw[2], fm[4];        /* the loudest on medium wave, in any order; big ones that must be there */
    } known[] = {
        {"IO93", {909, 1089}, {89300, 93700, 98900, 101100}},   {"IO83", {909, 1089}, {89300, 93700, 101100, 105400}},
        {"IO93lx", {909, 1089}, {89300, 91500, 93700, 101100}}, {"IO91wm", {909, 1089}, {89100, 93500, 98800, 100900}},
        {"IO94", {0}, {88500, 92900, 98100, 100300}},           {"IO82", {693}, {88900, 91100, 98500, 104300}},
    };
    static bc_local_t rows[600];
    int               n, rows_n;

    for (size_t k = 0; k < sizeof(known) / sizeof(known[0]); k++) {
        const local_station_t *a = around_of(known[k].qth, &n);

        rows_n = bc_local_rows(a, n, BC_MW, clock_now, false, rows, 600);
        for (int i = 0; i < 2 && known[k].mw[i]; i++)
            CHECK(rows_n > 2 && (rows[0].hz == known[k].mw[i] * 1000 || rows[1].hz == known[k].mw[i] * 1000),
                  "%s: %d kHz is not at the top", known[k].qth, known[k].mw[i]);
        rows_n = bc_local_rows(a, n, BC_FM, clock_now, false, rows, 600);
        for (int i = 0; i < 4; i++) {
            bool there = false;

            for (int r = 0; r < rows_n; r++) there |= rows[r].hz == known[k].fm[i] * 1000;
            CHECK(there, "%s: %d kHz is missing", known[k].qth, known[k].fm[i]);
        }
    }
    around_of("", &n);
}

/* On the air by the season: the P column, a start without an end, the first Saturday of the month */
static void test_seasons(void) {
    static const struct {
        int  mon, day;
        char on[8];         /* each line of the list below */
    } days[] = {
        {12, 31, "0100110"}, {1, 7, "0100110"}, {1, 2, "0100111"},  /* 2 January 2027 is a Saturday, 7 a Thursday */
        {7, 3, "1000111"},   {2, 20, "0100110"}, {8, 15, "1000110"},
    };

    CHECK(own_list("5000;0000-2400;;J;Summer;J;;;5;;\n"
                   "5001;0000-2400;;J;Winter;J;;;4;;\n"
                   "5002;0000-2400;;J;Not On;J;;;8;;\n"
                   "5003;0000-2400;;J;To Come;J;;;1;0110;3110\n"
                   "5004;0000-2400;;J;Since November;J;;;1;0111;\n"
                   "5005;0000-2400;;J;Since June;J;;;1;0106;\n"
                   "5006;0000-2400;1.Sa;FIN;First Saturday;FI;;;1;;\n"), "the list of the seasons");
    for (size_t k = 0; k < sizeof(days) / sizeof(days[0]); k++) {
        int       year = days[k].mon == 12 ? 2026 : 2027;
        time_t    t = minute(year, days[k].mon, days[k].day, 12, 0) * (time_t)60;
        struct tm utc;

        gmtime_r(&t, &utc);
        for (size_t i = 0; i < broadcast_db_count(); i++)
            CHECK(broadcast_db_on_air(i, &utc) == (days[k].on[i] == '1'), "%d-%02d-%02d: %s", year, days[k].mon, days[k].day,
                  broadcast_db_entry(i)->station);
    }
    /* Past midnight the first Saturday is still the one of the evening before */
    CHECK(own_list("5000;2200-0200;1.Sa;FIN;Night;FI;;;1;;\n"), "one over midnight");
    for (int day = 1; day <= 31; day++) {
        time_t    t = minute(2027, 1, day, 1, 0) * (time_t)60;
        struct tm utc;

        gmtime_r(&t, &utc);
        CHECK(broadcast_db_on_air(0, &utc) == (day == 3), "01:00 on 2027-01-%02d", day);
    }
}

static void test_own(void) {
    struct tm utc;

    CHECK(!own_list("") && !bc_world_open(), "an empty list");
    SAME(countries(BC_ALL, false), "");
    CHECK(own_list("198;0000-2400;;G;Too Low;E;WEu;;1;;\n40000;0000-2400;;G;Too High;E;WEu;;1;;\n"), "a list of two");
    CHECK(!bc_world_open(), "nothing on the app's part of the dial");

    CHECK(own_list("198;0000-2400;;G;Radio 4;E;WEu;;1;;\n"
                   "1296;0600-0700;15;G;Radio 4;E;WEu;;1;;\n"
                   "9410;2200-0200;Sa;G;BBC;E;SAs;;1;;\n"
                   "9410;2200-0200;Su;G;BBC;HI,E;ME;;1;;\n"
                   "9410;0200-0300;;G;BBC;E;SAs;;1;;\n"
                   "5900;1200-1300;;G;BBC;XYZ;KRE;;1;;\n"
                   "6070;0000-2400;;D;Channel 292;D,E;Eu;;1;;\n"
                   "1500;1000-1100;135;D;Zwei;D;;;1;;\n"
                   "8000;0000-2400;;ALS;KNLS Wx;E;;;1;;\n"
                   "8912;0000-2400;;ALB;Tirana Volmet;E;Eu;;1;;\n"
                   "2500;0000-2400;;USA;WWV;-TS;;;1;;\n"
                   "8000;0000-2400;USB;USA;BBC;E;;;1;;\n"
                   "9510;2130-2145;14Jun;USA;BBC;E;;;1;;\n"
                   "4996;0000-2400;;RUS;RWM Moscow;-TS;;;1;;\n"
                   "8469;0000-2400;;RUS;Marker C;-CW;;;1;;\n"
                   "3816;0000-2400;LSB;RUS;Meteo;R;;;1;;\n"
                   "6230;0000-0100;;TWN;Hope;M;FE;;1;;\n"
                   "6230;0400-0500;;TWN;Hope;CA;FE;;1;;\n"
                   "6230;0100-0400;;TWN;Hope;M;FE;;1;;\n"
                   "6230;0500-0600;Mo;TWN;Hope;CA;FE;;1;;\n"
                   "9000;0100-0200;;TWN;Hope;E;FE;;1;;\n"
                   "9000;0100-0200;;TWN;Hope;M;CHN;;1;;\n"
                   "9410;2200-0200;Mo;TWN;Hope;E;SAs;;1;;\n"
                   "9410;2200-0200;Fr;TWN;Hope;HI,E;ME;;1;;\n"
                   "9999;0000-2400;;QQQ;Nowhere;E;QQZ;;1;;\n"), "the list of the test");
    CHECK(bc_world_open(), "opened");
    utc = at(1, 1, 0);          /* Sunday 01:00: Saturday's 22-02 is on */
    bc_world_minute(&utc);
    SAME(countries(BC_ALL, false), "Alaska:1;Albania:1;Germany:2;QQQ:1;Russia:3;Taiwan:1;United Kingdom:2;United States:2;");
    SAME(countries(BC_ALL, true), "Alaska:1;Albania:1;Germany:1;QQQ:1;Russia:2;Taiwan:1;United Kingdom:1;United States:1;");
    SAME(countries(BC_MW, false), "Germany:1;United Kingdom:1;");
    SAME(countries(BC_MW, true), "");
    SAME(countries(BC_SW, true), "Alaska:1;Albania:1;Germany:1;QQQ:1;Russia:2;Taiwan:1;United Kingdom:1;United States:1;");
    SAME(countries(BC_FM, false), "");
    SAME(stations("United Kingdom", BC_ALL, false), "BBC:3/1;Radio 4:1/0;");
    SAME(stations("United Kingdom", BC_MW, false), "Radio 4:1/0;");
    SAME(stations("United Kingdom", BC_ALL, true), "BBC:1/1;");
    SAME(stations("Germany", BC_ALL, false), "Channel 292:1/1;Zwei:1/0;");
    SAME(stations("United States", BC_ALL, false), "WWV:1/1;BBC:2/0;");
    SAME(times("United Kingdom", "BBC", BC_ALL, false),
         "*9410 1320-120 Sa English>South Asia AM;"
         "5900 720-780  XYZ>North Korea AM;9410 120-180  English>South Asia AM;");
    SAME(times("United Kingdom", "Radio 4", BC_ALL, false), "1296 360-420 Mo Fr English>Western Europe AM;");
    SAME(times("Germany", "Zwei", BC_ALL, false), "1500 600-660 Mo We Fr German> AM;");
    SAME(times("United States", "WWV", BC_ALL, true), "*2500 0-1440  time signal> AM;");
    SAME(times("United States", "BBC", BC_ALL, false), "8000 0-1440  English> USB;9510 1290-1305 14Jun English> AM;");
    SAME(times("Russia", "RWM Moscow", BC_ALL, true), "*4996 0-1440  time signal> CW;");
    SAME(times("Russia", "Marker C", BC_ALL, true), "*8469 0-1440  Morse> CW;");
    SAME(times("Russia", "Meteo", BC_ALL, false), "3816 0-1440  Russian> LSB;");
    SAME(times("Albania", "Tirana Volmet", BC_ALL, true), "*8912 0-1440  English>Europe USB;");
    SAME(times("QQQ", "Nowhere", BC_ALL, true), "*9999 0-1440  English>QQZ AM;");

    SAME(times("Taiwan", "Hope", BC_ALL, false),
         "*6230 0-240  Mandarin>Far East AM;*9000 60-120  English, Mandarin>Far East, China AM;"
         "6230 240-300  Cantonese>Far East AM;6230 300-360 Mo Cantonese>Far East AM;"
         "9410 1320-120 Mo Fr English, Hindi>South Asia, Middle East AM;");
    SAME(stations("Taiwan", BC_ALL, false), "Hope:5/2;");
    SAME(times("Taiwan", "Hope", BC_ALL, true),
         "*6230 0-240  Mandarin>Far East AM;*9000 60-120  English, Mandarin>Far East, China AM;");

    utc = at(2, 1, 59);         /* Monday 01:59: Sunday's */
    bc_world_minute(&utc);
    SAME(stations("United Kingdom", BC_ALL, true), "BBC:1/1;");
    utc = at(2, 2, 0);          /* and it is over */
    bc_world_minute(&utc);
    SAME(times("United Kingdom", "BBC", BC_ALL, true), "*9410 120-180  English>South Asia AM;");
    utc = at(3, 1, 0);          /* Tuesday 01:00: Monday has none */
    bc_world_minute(&utc);
    SAME(stations("United Kingdom", BC_ALL, true), "");
    utc = at(2, 6, 30);
    bc_world_minute(&utc);
    SAME(countries(BC_MW, true), "United Kingdom:1;");
    utc = at(3, 6, 30);         /* Mondays and Fridays only */
    bc_world_minute(&utc);
    SAME(countries(BC_MW, true), "");

    /* German: another order, and an accent counts for its letter */
    lang = "de";
    CHECK(bc_world_open(), "opened in German");
    SAME(countries(BC_ALL, false), "\xC3\x84laska:1;Albanien:1;Deutschland:2;QQQ:1;Russland:3;Taiwan:1;Vereinigte Staaten:2;"
                                   "Vereinigtes K\xC3\xB6nigreich:2;");
    lang = "";

    CHECK(!bc_world_stale(), "the list as it was");
    broadcast_db_init();
    CHECK(bc_world_stale(), "the list was read again");
    bc_world_close();
    CHECK(!bc_world_stale(), "closed");
}

static void test_flat(void) {
    struct tm        utc = at(2, 12, 0);
    const bc_time_t *t;
    char             s[80];
    int              n, id;

    CHECK(own_list("9410;0000-2400;;G;BBC;E;SAs;/OMA-a;1;;\n"
                   "15400;0000-2400;;G;BBC;E;WAf;/ASC;1;;\n"
                   "7300;0000-2400;;G;BBC;E;ME;/CYP;1;;\n"
                   "5875;0000-0100;;G;BBC;E;Eu;w;1;;\n"
                   "5875;0600-0700;;G;BBC;E;Eu;w;1;;\n"
                   "6000;1100-1200;;USA;zeta;E;NAm;;1;;\n"
                   "6000;1200-1300;;USA;zeta;E;NAm;/GUM;1;;\n"
                   "6000;1300-1400;;USA;zeta;E;NAm;/GUM;1;;\n"
                   "7400;0000-2400;;USA;Radio Europa;E;NAm;;1;;\n"
                   "7500;0000-2400;;HOL;Radio Europa;E;;;1;;\n"
                   "1296;0000-2400;;HOL;alpha;NL;;;1;;\n"
                   "1296;0000-2400;;CLA;Alpha 2;E;;/UZB;1;;\n"
                   "8000;0000-2400;;ALS;4 KNLS;E;QQZ;;1;;\n"
                   "8100;0000-2400;;ALS;4 KNLS;E;WAf;;1;;\n") && bc_world_open(), "the list for the flat view");
    bc_world_minute(&utc);
    bc_world_place(false, 0, 0);        /* no locator: the lowest on the air */
    SAME(world(BC_ALL, false), "4 KNLS, Alaska:2/2/2 8000;alpha, Netherlands:1/1/1 1296;Alpha 2, Clandestine:1/1/1 1296;"
                               "BBC, United Kingdom:5/3/4 7300;Radio Europa, Netherlands:1/1/1 7500;"
                               "Radio Europa, United States:1/1/1 7400;zeta, United States:2/1/1 6000;");
    SAME(world(BC_ALL, true), "4 KNLS, Alaska:2/2/2 8000;alpha, Netherlands:1/1/1 1296;Alpha 2, Clandestine:1/1/1 1296;"
                              "BBC, United Kingdom:3/3/3 7300;Radio Europa, Netherlands:1/1/1 7500;"
                              "Radio Europa, United States:1/1/1 7400;zeta, United States:1/1/1 6000;");
    SAME(world(BC_MW, true), "alpha, Netherlands:1/1/1 1296;Alpha 2, Clandestine:1/1/1 1296;");
    SAME(world(BC_FM, false), "");
    /* The one for the nearest area, of those on the air now; an area not known is the last */
    bc_world_place(true, 6.5, 3.4);     /* Lagos */
    CHECK(strstr(world(BC_ALL, true), "BBC, United Kingdom:3/3/3 15400;") && strstr(text, "KNLS, Alaska:2/2/2 8100;"), "%s", text);
    bc_world_place(true, 19, 73);       /* Mumbai */
    CHECK(strstr(world(BC_ALL, false), "BBC, United Kingdom:5/3/4 9410;"), "%s", text);
    bc_world_place(true, 53.5, -1);     /* IO93: Europe has none now, the Middle East is the nearest */
    CHECK(strstr(world(BC_ALL, false), "BBC, United Kingdom:5/3/4 7300;"), "%s", text);
    bc_world_place(false, 0, 0);

    /* The country's own list has the same rows, those on the air first */
    SAME(stations("United Kingdom", BC_ALL, false), "BBC:5/3;");
    CHECK(country("United Kingdom") >= 0 && !strcmp(flag(bc_country_flag(country("United Kingdom"))), "gb"), "its flag");
    CHECK(!strcmp(flag(bc_country_flag(country("Alaska"))), "us") && bc_country_flag(country("Clandestine")) == -1 &&
          bc_country_flag(-1) == -1 && !bc_country(-1)[0], "flags of others, and none");

    /* From where: only when it is another country than the station's */
    id = station("United Kingdom", "BBC");
    n  = bc_world_times(id, BC_ALL, false, &t);
    text[0] = 0;
    for (int i = 0; i < n; i++) {
        bc_time_from(&t[i], s, sizeof(s));
        add("%g %s %s;", t[i].hz / 1e3, s, flag(bc_time_flag(&t[i])));
    }
    SAME(text, "7300 Cyprus cy;9410 Oman om;15400 Ascension Island sh;5875  gb;5875  gb;");
    CHECK(bc_station_on(id, 9410000) && !bc_station_on(id, 5875000) && !bc_station_on(id, 9411000) &&
          !bc_station_on(-1, 9410000) && !bc_station_on(9999, 9410000), "what it is on now");
    CHECK(bc_station_has(id, 9410000) && bc_station_has(id, 5875000) && !bc_station_has(id, 9411000) &&
          !bc_station_has(-1, 9410000) && !bc_station_has(9999, 9410000), "its frequencies");
    /* Hours in a row are one row from one place only */
    n = bc_world_times(station("United States", "zeta"), BC_ALL, false, &t);
    CHECK(n == 2 && t[0].on_air && t[0].start == 720 && t[0].stop == 840 && t[1].stop == 720, "zeta: %d rows", n);
    bc_world_close();
}

static double now_ms(void) {
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

static bool shipped(void) {
    unlink(LIST);               /* broadcast_db.c takes the image's then */
    return broadcast_db_init() && bc_world_open();
}

static void test_shipped(void) {
    size_t n;

    CHECK(shipped(), "the shipped list");
    n = broadcast_db_count();
    for (int k = 0; k < 8; k++) {
        struct tm           utc = at(1 + k % 7, (k * 7 + 3) % 24, k * 7);
        const bc_country_t *c;
        int                 lands, plain = 0, sum = 0, wrong = 0;
        static uint8_t      seen[20000];

        /* A plain scan: the first line of each station and country on the air */
        bc_world_minute(&utc);
        memset(seen, 0, sizeof(seen));
        for (size_t i = 0; i < n; i++) {
            const broadcast_match_t *m = broadcast_db_entry(i);
            bool                     first = true;

            if (m->freq_khz < 525 || m->freq_khz > 30000 || !broadcast_db_on_air(i, &utc)) continue;
            for (size_t p = 0; p < i && first; p++)
                first = !seen[p] || strcmp(broadcast_db_entry(p)->station, m->station) ||
                        strcmp(broadcast_db_entry(p)->itu, m->itu);
            seen[i] = first;
            plain += first;
        }
        lands = bc_world_countries(BC_ALL, true, &c);
        for (int i = 0; i < lands; i++) {
            const bc_station_t *s;
            int                 stations_n = bc_world_stations(c[i].id, BC_ALL, true, &s);
            uint16_t            ids[300];

            wrong += stations_n != c[i].stations || !c[i].stations || stations_n > 300;
            sum += stations_n;
            for (int j = 0; j < stations_n; j++) ids[j] = s[j].id;
            for (int j = 0; j < stations_n; j++) {
                const bc_time_t *t;
                int              times_n = bc_world_times(ids[j], BC_ALL, true, &t);

                wrong += !times_n;
                for (int r = 0; r < times_n; r++) wrong += !t[r].on_air || bc_part_of(t[r].hz) == BC_ALL;
            }
            bc_world_countries(BC_ALL, true, &c);
        }
        CHECK(sum == plain && !wrong, "%02d:%02d: %d stations on the air, not %d; %d rows wrong", utc.tm_hour, utc.tm_min,
              sum, plain, wrong);

        /* All of them from A to Z: the same ones */
        const bc_station_t *s;

        bc_world_place(k & 1, 53.5, -1);
        for (int air = 0; air < 2; air++) {
            int stations_n = bc_world_stations(BC_WORLD, BC_ALL, air, &s);

            for (int i = 0; i < stations_n; i++) {
                wrong += i && strcasecmp(s[i - 1].name, s[i].name) > 0 && !strpbrk(s[i].name, "\xC3") &&
                         !strpbrk(s[i - 1].name, "\xC3");
                wrong += (s[i].on_air > 0) != s[i].first.on_air || s[i].freqs > s[i].times || s[i].on_air > s[i].times ||
                         !s[i].freqs || !bc_country(s[i].country)[0];
                if (s[i].on_air) wrong += !bc_station_on(s[i].id, s[i].first.hz);
            }
            CHECK((!air || stations_n == plain) && !wrong, "%02d:%02d: %d stations in the flat list, %d on the air; %d wrong",
                  utc.tm_hour, utc.tm_min, stations_n, plain, wrong);
        }
    }

    for (size_t i = 0; i < n; i++) {
        const broadcast_match_t *m = broadcast_db_entry(i);

        if (m->freq_khz < 525) continue;
        CHECK(strcmp(bc_country_name(m->itu), m->itu), "country %s has no name", m->itu);
    }

    /* Every station's texts, for the codes that have no words */
    size_t bare = 0, areas_bare = 0, rows = 0;
    const bc_country_t *c;
    int                 lands = bc_world_countries(BC_ALL, false, &c);

    for (int i = 0; i < lands; i++) {
        const bc_station_t *s;
        int                 stations_n = bc_world_stations(i, BC_ALL, false, &s);
        uint16_t            ids[300];
        const char          *land = bc_country(i);

        CHECK((bc_country_flag(i) < 0) == (!strcmp(land, "Clandestine") || !strcmp(land, "Not identified") ||
                                           !strcmp(land, "International waters")), "%s: flag %d", land, bc_country_flag(i));

        for (int j = 0; j < stations_n; j++) ids[j] = s[j].id;
        for (int j = 0; j < stations_n; j++) {
            const bc_time_t *t;
            int              times_n = bc_world_times(ids[j], BC_ALL, false, &t);

            for (int r = 0; r < times_n; r++) {
                char lng[80], area[80];

                bc_time_languages(&t[r], lng, sizeof(lng));
                bc_time_target(&t[r], area, sizeof(area));
                rows++;
                bare += lng[0] && lng[1] && !(lng[1] >= 'a' && lng[1] <= 'z') && strcmp(lng, "HFDL") && strcmp(lng, "RTTY");
                if (area[0] && area[1] && area[1] >= 'A' && area[1] <= 'Z') {
                    printf("area %s\n", area);
                    areas_bare++;
                }
            }
        }
    }
    CHECK(rows > 5000 && bare < rows / 20 && !areas_bare, "%zu of %zu rows with a language's code, %zu with an area's",
          bare, rows, areas_bare);
    printf("%zu lines, %d countries, %zu rows\n", n, lands, rows);
}

/* ---- the special stations ---- */

static void own_special(const char *lines) {
    FILE *f = fopen(SPECIAL, "w");

    fputs(lines, f);
    fclose(f);
}

static void ship_special(void) {
    FILE   *from = fopen(BOARD_SHARE "/special_stations.csv", "r"), *to = fopen(SPECIAL, "w");
    char   s[4096];
    size_t n;

    while (from && (n = fread(s, 1, sizeof(s), from))) fwrite(s, 1, n, to);
    if (from) fclose(from);
    fclose(to);
}

/* The rows in one text: "[On now];until 15:00 name kHz+1;" */
static const char *rows_text(const sp_row_t *r, int n, int32_t now, bool kinds) {
    text[0] = 0;
    for (int i = 0; i < n; i++) {
        char when[48];

        if (r[i].station < 0) {
            add("[%s];", kinds ? sp_kind_name(r[i].head) : sp_guide_head(&r[i]));
            continue;
        }
        sp_when_text(&r[i], now, when, sizeof(when));
        add("%s %s %g", when, sp_name(r[i].station), r[i].hz / 1e3);
        if (r[i].freqs > 1) add("+%d", r[i].freqs - 1);
        add(";");
    }
    return text;
}

static const char *guide(int32_t now) {
    const sp_row_t *r;
    int            n = sp_guide(now, &r);

    return rows_text(r, n, now, false);
}

static const char *kinds(int32_t now) {
    const sp_row_t *r;
    int            n = sp_kinds(now, -1, &r);

    return rows_text(r, n, now, true);
}

/* One kind's, as the app opens it: no heading */
static const char *kind(int32_t now, sp_kind_t k) {
    const sp_row_t *r;
    int            n = sp_kinds(now, k, &r);

    return rows_text(r, n, now, true);
}

/* The list of the kinds: "Number stations 2/1;", its stations and how many of them are on */
static const char *groups(int32_t now) {
    const sp_group_t *g;
    int              n = sp_groups(now, &g);

    text[0] = 0;
    for (int i = 0; i < n; i++) add("%s %d/%d;", sp_kind_name(g[i].kind), g[i].stations, g[i].on);
    return text;
}

static int special(const char *name, int32_t now) {
    const sp_row_t *r;
    int            n = sp_kinds(now, -1, &r);

    for (int i = 0; i < n; i++)
        if (r[i].station >= 0 && !strcmp(sp_name(r[i].station), name)) return r[i].station;
    return -1;
}

/* "when kHz days hours name;" */
static const char *special_times(const char *name, int32_t now) {
    const sp_row_t *r;
    int            n = sp_times(special(name, now), now, &r);

    text[0] = 0;
    for (int i = 0; i < n; i++) {
        char when[48], hours[64];

        sp_when_text(&r[i], now, when, sizeof(when));
        sp_hours_text(&r[i], hours, sizeof(hours));
        add("%s %g %s %s;", when, r[i].hz / 1e3, hours, sp_line_name(&r[i]));
    }
    return text;
}

/* Lists of these alone: the EiBi list's lines, and the file's */
static bool both(const char *list, const char *file) {
    own_list(list);
    bc_world_open();
    own_special(file);
    return sp_open();
}

/* 1 February 2026 was a Sunday */
#define FEB(day, hour, min) minute(2026, 2, day, hour, min)

static void test_special(void) {
    const sp_row_t *r;
    int            n;

    CHECK(both("5000;2300-0100;Sa,Su;RUS;Late;E;;;1;;\n", "numbers;Late one;Late;USB;;;A voice; by night\n"), "one station");
    SAME(guide(FEB(1, 0, 30)), "[On now];until 01:00 Late one 5000;[Next ];23:00 Late one 5000;");      /* Saturday's */
    SAME(guide(FEB(1, 1, 0)), "[Next ];23:00 Late one 5000;");
    SAME(guide(FEB(1, 22, 15)), "[Next ];23:00 in 45 min Late one 5000;");
    SAME(guide(FEB(1, 23, 0)), "[On now];until 01:00 Late one 5000;");
    SAME(guide(FEB(1, 23, 59)), "[On now];until 01:00 Late one 5000;");
    SAME(guide(FEB(2, 0, 59)), "[On now];until 01:00 Late one 5000;");
    SAME(guide(FEB(2, 1, 0)), "[Next ];Sat 23:00 Late one 5000;");
    SAME(sp_text(0), "A voice; by night");
    CHECK(sp_mode(0) == BC_MODE_USB, "mode %d", sp_mode(0));
    SAME(sp_country(0), "Russia");

    /* One start on two frequencies one row, the nearer to 8 MHz shown; the repeat 20 minutes later another */
    CHECK(both("5000;0010-0020;;G;Spy;E;;;1;;\n7000;0010-0020;;G;Spy;E;;;1;;\n9500;0030-0040;;G;Spy;E;;;1;;\n"
               "6000;1200-1210;We;G;Weekly;E;;;1;;\n4625;0000-2400;;RUS;Buzz;;;;1;;\n3756;1400-0530;;RUS;Pip A;;;;1;;\n"
               "5448;0530-1400;;RUS;Pip A;;;;1;;\n6925;0000-2400;irr;USA;Pirate;;;;1;;\n6930;0100-0200;irr;USA;Pirate;;;;1;;\n",
               "marker;Pip;Pip*;USB;;;\nmarker;Buzzer;Buzz;USB;;;\nother;Pirate;Pirate;AM;;;\nnumbers;Weekly;Weekly;AM;;;\n"
               "numbers;Spy;Spy;AM;;;\n"), "several");
    SAME(guide(FEB(1, 23, 30)), "[Next ];00:10 in 40 min Spy 7000+1;tomorrow 00:30 Spy 9500;Wed 12:00 Weekly 6000;"
                                "[All day];all day Pip 3756;all day Buzzer 4625;[No fixed times];no fixed times Pirate 6930+1;");
    SAME(guide(FEB(2, 0, 15)), "[On now];until 00:20 Spy 7000+1;[Next ];00:30 in 15 min Spy 9500;tomorrow 00:10 Spy 7000+1;"
                               "Wed 12:00 Weekly 6000;[All day];all day Pip 3756;all day Buzzer 4625;"
                               "[No fixed times];no fixed times Pirate 6930+1;");
    SAME(kinds(FEB(2, 0, 20)), "[Number stations];00:30 in 10 min Spy 9500;Wed 12:00 Weekly 6000;"
                               "[Markers and beacons];all day Pip 3756;all day Buzzer 4625;"
                               "[Other];no fixed times Pirate 6930+1;");
    SAME(kinds(FEB(4, 12, 9)), "[Number stations];until 12:10 Weekly 6000;tomorrow 00:10 Spy 7000+1;"
                               "[Markers and beacons];all day Pip 5448;all day Buzzer 4625;"
                               "[Other];no fixed times Pirate 6930+1;");
    /* Grouped: the kinds that have stations, then the stations of the one opened */
    SAME(groups(FEB(2, 0, 20)), "Number stations 2/0;Markers and beacons 2/2;Other 1/0;");
    SAME(groups(FEB(4, 12, 9)), "Number stations 2/1;Markers and beacons 2/2;Other 1/0;");
    SAME(kind(FEB(4, 12, 9), SP_NUMBERS), "until 12:10 Weekly 6000;tomorrow 00:10 Spy 7000+1;");
    SAME(kind(FEB(4, 12, 9), SP_MARKERS), "all day Pip 5448;all day Buzzer 4625;");
    SAME(kind(FEB(4, 12, 9), SP_OTHER), "no fixed times Pirate 6930+1;");
    SAME(kind(FEB(4, 12, 9), SP_JAMMERS), "");
    CHECK(sp_kind_of(special("Spy", FEB(4, 12, 9))) == SP_NUMBERS && sp_kind_of(special("Pip", FEB(4, 12, 9))) == SP_MARKERS &&
          sp_kind_of(-1) == -1 && sp_kind_of(99) == -1, "a station's kind");
    SAME(sp_kind_name(SP_KINDS), "");
    CHECK(strstr(guide(FEB(3, 12, 1)), "tomorrow 12:00 Weekly 6000;"), "within a day: %s", text);
    CHECK(strstr(guide(FEB(4, 12, 10)), "11 Feb 12:00 Weekly 6000;"), "a week on, with its date: %s", text);
    CHECK(strstr(guide(FEB(4, 12, 0)), "until 12:10 Weekly 6000;"), "on from its first minute: %s", text);
    SAME(special_times("Pip", FEB(4, 12, 0)), "until 14:00 5448 05:30-14:00 ;14:00 3756 14:00-05:30 ;");
    SAME(special_times("Spy", FEB(4, 0, 20)), "00:30 in 10 min 9500 00:30-00:40 ;tomorrow 00:10 5000 00:10-00:20 ;"
                                              "tomorrow 00:10 7000 00:10-00:20 ;");
    n = sp_guide(FEB(2, 0, 15), &r);
    CHECK(n > 1 && sp_row_has(&r[1], 5000000) && sp_row_has(&r[1], 7000000) && !sp_row_has(&r[1], 9500000) &&
          !sp_row_has(&r[0], 5000000) && !sp_row_has(&r[1], 0), "the frequencies of a row");
    CHECK(sp_times(99, FEB(2, 0, 15), &r) == 0 && sp_times(-1, FEB(2, 0, 15), &r) == 0, "no such station");
}

/* Seasons, and which lines count */
static void test_special_lines(void) {
    /* The frequency of winter and of spring, 27 February 2026 a Friday; the winter over the new year */
    CHECK(both("8000;1000-1010;Fr;POL;S;E;;;1;0111;2802\n8100;1000-1010;Fr;POL;S;E;;;1;0103;3004\n", "numbers;S;S;USB;;;\n"),
          "two seasons");
    SAME(guide(FEB(27, 10, 5)), "[On now];until 10:10 S 8000;");
    SAME(guide(FEB(27, 10, 10)), "[Next ];6 Mar 10:00 S 8100;");
    SAME(guide(minute(2026, 12, 31, 12, 0)), "[Next ];tomorrow 10:00 S 8000;");
    SAME(guide(minute(2026, 5, 1, 12, 0)), "[Next ];6 Nov 10:00 S 8000;");
    /* 6: a part of this season alone; 4 and 5: every winter's, every summer's; a start and no end: from then on */
    CHECK(both("8000;1000-1010;;POL;Once;E;;;6;0107;3112\n8100;1000-1010;;POL;Winter;E;;;4;;\n"
               "8200;1000-1010;;POL;Summer;E;;;5;;\n8300;1000-1010;;POL;Since;E;;;1;0107;\n",
               "numbers;Once;Once;USB;;;\nnumbers;Winter;Winter;USB;;;\nnumbers;Summer;Summer;USB;;;\n"
               "numbers;Since;Since;USB;;;\n"), "the seasons' marks");
    SAME(guide(minute(2026, 6, 20, 9, 30)), "[Next ];10:00 in 30 min Summer 8200;1 Jul 10:00 Once 8000;1 Jul 10:00 Since 8300;"
                                            "28 Oct 10:00 Winter 8100;");
    SAME(guide(minute(2026, 12, 30, 9, 30)), "[Next ];10:00 in 30 min Once 8000;10:00 in 30 min Winter 8100;"
                                             "10:00 in 30 min Since 8300;28 Mar 10:00 Summer 8200;");
    SAME(guide(minute(2027, 1, 2, 9, 30)), "[Next ];10:00 in 30 min Winter 8100;10:00 in 30 min Since 8300;"
                                           "28 Mar 10:00 Summer 8200;");
    /* The first Saturday of a month: 7 February, 7 March */
    CHECK(both("6170;0000-1800;1.Sa;FIN;W;E;;;1;;\n6180;1000-1100;24Oct;FIN;W;E;;;1;;\n", "other;W;W;AM;;;\n"), "1.Sa");
    SAME(guide(FEB(7, 17, 0)), "[On now];until 18:00 W 6170;");
    SAME(guide(FEB(7, 18, 0)), "[Next ];7 Mar 00:00 W 6170;");

    /* Two frequencies from one start, the first gone after 6 minutes */
    CHECK(both("9864;1300-1306;;TJK;T;E;;;1;;\n9900;1300-1400;;TJK;T;E;;;1;;\n", "other;T;T;AM;;;\n"), "two ends");
    SAME(guide(FEB(1, 13, 5)), "[On now];until 13:06 T 9864+1;[Next ];tomorrow 13:00 T 9864+1;");
    SAME(guide(FEB(1, 13, 6)), "[On now];until 14:00 T 9900;[Next ];tomorrow 13:00 T 9864+1;");

    /* The words of which lines count */
    CHECK(both("8000;1000-1010;Mo,Fr;POL;E1 Spy;E;;;1;;\n8100;1100-1110;Mo,Fr;POL;E1 Spy;E;;;1;;\n"
               "8200.4;1200-1210;Fr;POL;E1 Spy;E;;;1;;\n6000;0000-2400;;RUS;Mark D;-CW;;;1;;\n"
               "6000.1;0000-2400;;RUS;Mark P;-CW;;;1;;\n7000;0000-2400;;RUS;Mark D;-CW;;;1;;\n"
               "9000;0000-2400;;RUS;Marker;-CW;;;1;;\n",
               "numbers;Early;E1 *;USB;;-*@1100 -8200/Fr -8000@1000/Fr;\nnumbers;Eleven;E1 *;USB;;=*@1100;\n"
               "numbers;Nine;E1 *;USB;;=8100@1000 =8200;\nmarker;Marks;Mark *;CW;-;;\nmarker;One;Mark D;CW;;=7000;\n"
               "other;Unknown hours;E1 Spy;AM;;irr =8000;\n"), "which lines");
    SAME(guide(FEB(1, 9, 0)), "[Next ];tomorrow 10:00 Early 8000;tomorrow 11:00 Eleven 8100;Fri 12:00 Nine 8200.4;"
                              "[All day];all day Marks 7000+2;all day One 7000;[No fixed times];no fixed times Unknown hours 8000;");
    SAME(special_times("Marks", FEB(1, 9, 0)), "all day 6000  Mark D;all day 6000.1  Mark P;all day 7000  Mark D;");
    SAME(special_times("One", FEB(1, 9, 0)), "all day 7000  ;");
    CHECK(sp_flag(special("Marks", FEB(1, 9, 0))) == -1, "no flag for more than one country");
    SAME(sp_country(special("Marks", FEB(1, 9, 0))), "");
    SAME(sp_country(special("One", FEB(1, 9, 0))), "Russia");

    /* The file's own times: left out where the list has them by now, on another day or in another season not */
    CHECK(both("8000;1000-1010;Mo;POL;E1 Spy;E;;;1;;\n8300;0000-2400;irr;POL;E1 Spy;E;;;1;;\n",
               "numbers;Spy;E1 *;USB;;;\r\n+8000;1005-1015;Mo,Tu;POL;Spy;E;;;1;;\r\n+8000;1005-1015;Tu;POL;Spy;E;;;1;;\r\n"
               "+8300;1300-1310;;POL;Spy;E;;;1;;\r\nother;Alone;;CW;;;\r\n+14100;0000-2400;;XUU;Alone;-CW;;;1;;\r\n"
               "+18110;0000-2400;;XUU;Alone;-CW;;;1;;\r\nother;Not there;E99 *;AM;;;\r\n"), "own times");
    SAME(guide(FEB(1, 9, 0)), "[Next ];tomorrow 10:00 Spy 8000;[All day];all day Alone 14100+1;");
    SAME(special_times("Spy", FEB(1, 9, 0)), "tomorrow 10:00 8000 Mo 10:00-10:10 ;Tue 10:05 8000 Tu 10:05-10:15 ;"
                                             "no fixed times 8300  ;");
}

static void test_special_broken(void) {
    static const char *const nothing[] = {
        "", "\n\n", "# only words\n", "numbers;Too short;X\n", "nonsense;Name;X *;USB;;;\n", "numbers;Name;X *;FT8;;;\n",
        "+6000;0000-2400;;G;Name;E;;;1;;\n", "numbers;;X *;USB;;;\n", "numbers;Name;X *;USB;;;", "\x01\xFF\xFE;;;;;;;;\n;\n",
    };

    own_list("8000;1000-1010;;POL;Spy;E;;;1;;\n");
    bc_world_open();
    unlink(SPECIAL);
    CHECK(!sp_open() && sp_stale(), "no file");
    for (size_t i = 0; i < sizeof(nothing) / sizeof(nothing[0]); i++) {
        own_special(nothing[i]);
        CHECK(!sp_open() && sp_stale(), "nothing in it, %zu", i);
    }
    /* Broken lines among good ones */
    own_special("numbers;Too short;X\nnumbers;Spy;Spy;USB;;-8000@ -x @ = /Q -9@9/Zz;Text\n+\n+abc;;;;\n+6000;0900-0910;;G;Spy;E;;;1;;\n"
                "+6000;0900;;G;Spy;E;;;1;;\n+99999;0900-0910;;G;Spy;E;;;1;;");
    CHECK(sp_open() && !sp_stale(), "the good lines of a broken file");
    CHECK(strstr(guide(FEB(1, 8, 30)), "09:00 in 30 min Spy 6000;"), "its own time: %s", text);

    /* No list of the world: the file's own times. The list is read again: open it first */
    own_list("");
    CHECK(sp_stale(), "the list was read again");
    bc_world_close();
    CHECK(!bc_world_open() && sp_open(), "no list");
    SAME(guide(FEB(1, 8, 30)), "[Next ];09:00 in 30 min Spy 6000;");
    sp_close();
    CHECK(sp_stale(), "closed");
}

/* What the image has: every station with a time, a name and a text that fit; the modes as Global has them */
static void test_special_shipped(void) {
    int32_t        start = minute(2026, 12, 30, 0, 0);
    const sp_row_t *r;
    int            n, all, wrong = 0;

    unlink(LIST);
    broadcast_db_init();
    bc_world_open();
    ship_special();
    CHECK(sp_open(), "the shipped file");
    all = sp_kinds(start, -1, &r);
    CHECK(all > 40 && all < 80, "%d rows by kind", all);
    for (int i = 0; i < all; i++) {
        if (r[i].station < 0) continue;
        CHECK(strlen(sp_name(r[i].station)) < 32 && sp_text(r[i].station)[0] && strlen(sp_text(r[i].station)) <= 90,
              "%s: %s", sp_name(r[i].station), sp_text(r[i].station));
        wrong += bc_part_of(r[i].hz) != BC_SW && bc_part_of(r[i].hz) != BC_MW;
    }
    /* The list of the kinds has every station once, and each kind opens with its own */
    {
        const sp_group_t *g;
        sp_group_t       gs[SP_KINDS];
        int              gn = sp_groups(start, &g), sum = 0, odd = 0;

        memcpy(gs, g, gn * sizeof(*g));
        for (int i = 0; i < gn; i++) {
            int of = sp_kinds(start, gs[i].kind, &r), on = 0;

            for (int k = 0; k < of; k++) {
                odd += r[k].station < 0 || sp_kind_of(r[k].station) != gs[i].kind;
                on += r[k].when == SP_ON || r[k].when == SP_ALL_DAY;
            }
            CHECK(of == gs[i].stations && on == gs[i].on && of > 0, "%s: %d stations, %d on; its rows %d, %d on",
                  sp_kind_name(gs[i].kind), gs[i].stations, gs[i].on, of, on);
            sum += of;
        }
        CHECK(gn == SP_KINDS && sum + gn == all && !odd, "%d kinds with %d stations of %d rows, %d odd", gn, sum, all, odd);
    }
    /* Each hour of a week and one of July: the parts in order, what is on is on, a next one within a day unless it is
     * the station's only row */
    for (int h = 0; h < 14 * 24; h++) {
        int32_t now = start + h * 60 + h % 60 + (h >= 7 * 24 ? 190 * 1440 : 0);

        n = sp_guide(now, &r);
        for (int i = 0; i < n; i++) {
            int same = 0;

            if (i) wrong += r[i].when < r[i - 1].when;
            if (r[i].station < 0) continue;
            for (int k = 0; k < n; k++) same += r[k].station == r[i].station;
            if (r[i].when == SP_ON) wrong += r[i].start > now || r[i].stop <= now;
            if (r[i].when == SP_NEXT) wrong += r[i].start <= now || (r[i].start >= now + 1440 && same > 1);
            if (r[i].when == SP_NEXT && r[i - 1].station >= 0) wrong += r[i].start < r[i - 1].start;
            wrong += r[i].freqs > 1 && !sp_row_has(&r[i], r[i].hz);
        }
        wrong += n < 50 || n > 150;
    }
    CHECK(!wrong, "%d wrong", wrong);

    /* Hours the file has of its own: M01 on Thursdays by its winter's frequency; Bulgaria's an hour later in winter */
    CHECK(strstr(guide(minute(2026, 12, 31, 17, 50)), "18:00 in 10 min M01 numbers in Morse 5320;"), "M01: %s", text);
    CHECK(strstr(special_times("UM04 Bulgarian Morse", minute(2026, 12, 31, 7, 50)), "08:00 in 10 min 4735 08:00-08:15 ;"),
          "UM04: %s", text);
    CHECK(strstr(special_times("UM04 Bulgarian Morse", minute(2026, 7, 1, 6, 50)), "07:00 in 10 min 4735 07:00-07:15 ;"),
          "UM04 in July: %s", text);

    /* Global tunes these in the same mode */
    struct tm utc = at(1, 12, 0);

    bc_world_minute(&utc);
    all = sp_kinds(start, -1, &r);
    static sp_row_t of[80];
    memcpy(of, r, all * sizeof(*r));
    for (int i = 0; i < all; i++) {
        const bc_station_t *st;
        bool               found = false;

        if (of[i].station < 0) continue;
        n = bc_world_stations(BC_WORLD, BC_ALL, false, &st);
        for (int k = 0; k < n && !found; k++)
            if (sp_is_named(of[i].station, st[k].name)) {
                found = true;
                CHECK(bc_time_mode(&st[k].first) == sp_mode(of[i].station), "%s: Global tunes mode %d, Special %d", st[k].name,
                      bc_time_mode(&st[k].first), sp_mode(of[i].station));
            }
    }
}

static void bench(void) {
    struct tm           utc = at(1, 14, 0);
    const bc_country_t *c;
    const bc_station_t *s;
    const bc_time_t    *t;
    double              t0, t1;
    int                 n = 0;

    if (!shipped()) return;
#define TIME(what, call) \
    do { \
        t0 = now_ms(); \
        for (int k = 0; k < 20; k++) call; \
        t1 = now_ms(); \
        printf("%-44s %7.2f ms\n", what, (t1 - t0) / 20); \
    } while (0)
    TIME("open", bc_world_open());
    TIME("a new minute", bc_world_minute(&utc));
    TIME("countries, all", n = bc_world_countries(BC_ALL, false, &c));
    TIME("countries, on the air", n = bc_world_countries(BC_ALL, true, &c));
    bc_world_place(true, 53.5, -1);
    TIME("all stations, all", n = bc_world_stations(BC_WORLD, BC_ALL, false, &s));
    printf("  %d of them\n", n);
    TIME("all stations, on the air", n = bc_world_stations(BC_WORLD, BC_ALL, true, &s));
    printf("  %d of them\n", n);
    TIME("stations of China, all", n = bc_world_stations(country("China"), BC_ALL, false, &s));
    TIME("stations of the US, all", n = bc_world_stations(country("United States"), BC_ALL, false, &s));
    int id = station("Taiwan", "Sound of Hope");
    TIME("times of the longest, all", n = bc_world_times(id, BC_ALL, false, &t));
    printf("  %d of them\n", n);
    TIME("times of the longest, on the air", n = bc_world_times(id, BC_ALL, true, &t));

    static bc_local_t      rows[600];
    int                    a_n;
    const local_station_t *a = around_of("FN42", &a_n);

    TIME("local, FN42", n = bc_local_rows(a, a_n, BC_ALL, clock_now, true, rows, 600));
    printf("  %d of %d\n", n, a_n);

    const sp_row_t *r;
    int32_t         m = clock_now / 60;

    ship_special();
    TIME("special, open", sp_open());
    TIME("special, a new minute by time", n = sp_guide(++m, &r));
    printf("  %d rows\n", n);
    TIME("special, a new minute by kind", n = sp_kinds(++m, -1, &r));
    printf("  %d rows\n", n);
    unlink(SPECIAL);
}

int main(int argc, char **argv) {
    clock_now = (time_t)minute(2026, 12, 30, 18, 0) * 60;       /* day in all the US */
    if (argc > 1 && !strcmp(argv[1], "bench")) {
        bench();
        return 0;
    }
    test_parts();
    test_local();
    test_local_shipped();
    test_local_uk();
    test_seasons();
    test_own();
    test_flat();
    test_shipped();
    test_special();
    test_special_lines();
    test_special_broken();
    test_special_shipped();
    sp_close();
    bc_world_close();
    unlink(LIST);
    unlink(SPECIAL);
    printf("%s: %d checks, %d failed\n", bad ? "FAILED" : "ok", cases, bad);
    return bad != 0;
}
