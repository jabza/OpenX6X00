/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  Host test of the Broadcasts app's lists (src/broadcasts.c), with the real broadcast_db.c, local_stations.c and
 *  countries.c; the GUI's language, its queue and the band plan are stand-ins. The cases:
 *  - the parts of the dial: nothing below 525 kHz or above 30 MHz but FM;
 *  - the stations around: strongest first, FM and MW apart with their headings, MW alone (the X6100), a name's weaker
 *    transmitters, none; on the shipped list the same names as the frequency strip's, no locator, one far away, and
 *    while a locator is being read;
 *  - the world on a list of its own: on the air over midnight and by the weekday, a time with two languages one row,
 *    hours in a row one too, countries in the order of the GUI's language, counts, stations and times on the air
 *    first, the modes, the days; no list, and one read again meanwhile;
 *  - all the world's stations from A to Z: the same name in two countries, how many frequencies, of those on the air the
 *    one for the area nearest to the place, the country a relay stands in, the flags;
 *  - the world on the shipped list at eight instants of a week: what is on the air against a plain scan, in both views,
 *    no country empty, every country and area with a name, every country with a flag but the three that are none, 95 %
 *    of the lines with a language's name.
 *  `broadcasts_test bench`: the times only.
 */

#include "broadcasts.h"

#include "broadcast_db.h"
#include "cfg/parameter_api.h"
#include "flags.h"
#include "scheduler.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define LIST "broadcast.csv"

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

static char text[4000];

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

/* "FM;name kHz;.." */
static const char *local(const local_station_t *a, int n, bc_part_t part) {
    static bc_local_t rows[600];
    int               rows_n = bc_local_rows(a, n, part, rows, 600);

    text[0] = 0;
    for (int i = 0; i < rows_n; i++)
        if (rows[i].hz) add("%s %d;", rows[i].name, rows[i].hz / 1000);
        else add("[%s];", rows[i].name);
    return text;
}

static void test_local(void) {
    static const local_station_t a[] = {
        {"Long", 198, 100, true},     {"Mid A", 909, 60, true},     {"Mid B", 1548, 90, true},   {"Radio 2", 88100, 70, true},
        {"Radio 2", 89100, 55, true}, {"Radio 2", 90000, 49, true}, {"Small", 96000, 41, true},  {"Loud", 97400, 95, true},
        {"Radio 2", 1300, 20, false},
    };

    SAME(local(a, 9, BC_ALL), "[FM];Loud 97400;Radio 2 88100;Radio 2 89100;Small 96000;[MW];Mid B 1548;Mid A 909;Radio 2 1300;");
    SAME(local(a, 9, BC_FM), "Loud 97400;Radio 2 88100;Radio 2 89100;Small 96000;");
    SAME(local(a, 9, BC_MW), "Mid B 1548;Mid A 909;Radio 2 1300;");
    SAME(local(a, 3, BC_ALL), "Mid B 1548;Mid A 909;");     /* one part: no heading */
    SAME(local(a, 3, BC_FM), "");
    SAME(local(a, 1, BC_ALL), "");
    SAME(local(a, 0, BC_ALL), "");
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

            wrong += !local_stations_find(a[i].khz * 1000, &s) || strcmp(s.name, a[i].name) || s.khz != a[i].khz;
            wrong += i && a[i].khz <= a[i - 1].khz;
        }
        CHECK(!wrong, "%s: %d not as the strip has them", qth[k], wrong);
        rows_n = bc_local_rows(a, n, BC_ALL, rows, 600);
        for (int i = 1; i < rows_n; i++)
            wrong += rows[i].hz && rows[i - 1].hz && rows[i].field > rows[i - 1].field;
        CHECK(!wrong && rows_n > 20 && !rows[0].hz, "%s: %d rows, %d out of order", qth[k], rows_n, wrong);
        local_stations_set_place(k & 1 ? "FN31" : "FN30", NULL);
        CHECK(local_stations_around(&again) == -1, "%s: another locator is not read yet", qth[k]);
    }
    around_of("", &n);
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

    TIME("local, FN42", n = bc_local_rows(a, a_n, BC_ALL, rows, 600));
    printf("  %d of %d\n", n, a_n);
}

int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "bench")) {
        bench();
        return 0;
    }
    test_parts();
    test_local();
    test_local_shipped();
    test_own();
    test_flat();
    test_shipped();
    bc_world_close();
    unlink(LIST);
    printf("%s: %d checks, %d failed\n", bad ? "FAILED" : "ok", cases, bad);
    return bad != 0;
}
