/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  Host test of src/local_stations.c, which is included for its insides: the names in the US and the UK on the list the
 *  image ships, with locators of 4 and 6 characters; the edges of the tolerance, two channels side by side, one station
 *  from several transmitters, an aerial that favours a side, lines that are broken or out of order, on a list of its
 *  own; stations licensed for the day or the night only, by the sun at the transmitter, near a pole too; no locator, no
 *  file, a locator that changes while the list is read. scheduler_put() is a queue the test empties, as the GUI's loop
 *  does, and the time is the test's.
 *
 *  `local_stations_test bench [locator ...]`: how long a list takes to read, and a lookup.
 */

#include <time.h>

static const char *list_file;
#define LOCAL_STATIONS_FILE list_file

static time_t clock_now;

static time_t test_time(time_t *t) {
    if (t) *t = clock_now;
    return clock_now;
}
#define time test_time

#include "local_stations.c"

#undef time

#define SHIPPED BOARD_SHARE "/local_stations.csv"
#define OWN     "test_list.csv"

static int cases, bad, changes;

#define CHECK(ok, ...) do { cases++; if (!(ok)) { bad++; printf("FAIL %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)

/* ---- the GUI's queue ---- */

static pthread_mutex_t  lock = PTHREAD_MUTEX_INITIALIZER;
static scheduler_fn_t   put_fn;
static void             *put_arg;
static int              refuse;     /* so many times the queue is full */

bool scheduler_put(scheduler_fn_t fn, void *arg, size_t size) {
    bool ok;

    pthread_mutex_lock(&lock);
    ok = refuse-- <= 0 && !put_fn;
    if (ok) {
        put_arg = malloc(size);
        memcpy(put_arg, arg, size);
        put_fn = fn;
    }
    pthread_mutex_unlock(&lock);
    return ok;
}

static void changed(void) {
    changes++;
}

/* The GUI's loop until nothing is read any more */
static void settle(void) {
    while (reading) {
        scheduler_fn_t  fn;
        void            *arg;

        pthread_mutex_lock(&lock);
        fn = put_fn;
        arg = put_arg;
        put_fn = NULL;
        pthread_mutex_unlock(&lock);
        if (fn) {
            fn(arg);
            free(arg);
        } else {
            usleep(500);
        }
    }
}

/* From nothing: this list, at this locator */
static void at(const char *file, const char *qth) {
    local_stations_set_place("", changed);
    list_file = file;
    local_stations_set_place(qth, changed);
    settle();
}

static const char *name(int32_t hz) {
    static local_station_t s;

    return local_stations_find(hz, &s) ? s.name : "";
}

static void want(const char *qth, int32_t hz, const char *station) {
    CHECK(!strcmp(name(hz), station), "%s %.3f kHz: \"%s\", not \"%s\"", qth, hz / 1e3, name(hz), station);
}

static void own_list(const char *lines) {
    FILE *f = fopen(OWN, "w");

    fputs(lines, f);
    fclose(f);
}

/* ---- the shipped list ---- */

typedef struct {
    const char  *qth;
    int32_t     khz;
    const char  *station;
} real_t;

static void want_real(const real_t *r, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (!i || strcmp(r[i].qth, r[i - 1].qth)) at(SHIPPED, r[i].qth);
        want(r[i].qth, r[i].khz * 1000, r[i].station);
    }
}

static void test_us(void) {
    static const real_t us[] = {
        /* Boston and the square around it */
        {"FN42", 90900, "WBUR Boston"}, {"FN42", 89700, "WGBH Boston"}, {"FN42", 100700, "WZLX Boston"},
        {"FN42", 107900, "WXKS Medford"}, {"FN42", 1030, "WBZ Boston"}, {"FN42", 680, "WRKO Boston"},
        {"FN42", 850, "WEEI Boston"}, {"FN42li", 90900, "WBUR Boston"}, {"FN42li", 1030, "WBZ Boston"},
        {"FN42li", 101700, "WBWL Lynn"}, {"fn42LI", 90900, "WBUR Boston"}, {"FN42li55", 90900, "WBUR Boston"},
        /* the same dial elsewhere in the country */
        {"FN20xr", 93900, "WNYC New York"}, {"FN20xr", 880, "WHSQ New York"}, {"DM04", 640, "KFI Los Angeles"},
        {"DM04", 1070, "KNX Los Angeles"}, {"EN61eu", 93100, "WXRT Chicago"}, {"EN61", 720, "WGN Chicago"},
        {"CN87", 94900, "KUOW Seattle"}, {"BL11", 88100, "KHPR Honolulu"}, {"FK68", 580, "WKAQ San Juan"},
        /* Windsor, Ontario: the US side of the border counts, no country is set. In London no US station is heard */
        {"EN82mh", 760, "WJR Detroit"}, {"EN82mh", 101100, "WRIF Detroit"}, {"IO91", 1030, ""}, {"IO91wm", 1030, ""},
    };

    want_real(us, sizeof(us) / sizeof(us[0]));

    /* The station of the most of a square is not that of each place in it: Worcester has its own on 90.5 */
    at(SHIPPED, "FN42fg");
    want("FN42fg", 90500000, "WICN Worcester");
    CHECK(here->points == 1 && here->tx_n > 50, "6 characters: %d points, %zu stations", here->points, here->tx_n);
    at(SHIPPED, "FN42");
    want("FN42", 90500000, "WSMA Scituate");
    CHECK(here->points == SIDE * SIDE && here->tx_n > 200 && here->tx_n < 2000, "4 characters: %d points, %zu stations",
          here->points, here->tx_n);

    local_station_t s;
    CHECK(local_stations_find(1030000, &s) && s.strong && s.khz == 1030, "WBZ is strong");
    CHECK(local_stations_find(660000, &s) && !s.strong, "New York's 660 is weak in Boston's square");
}

static void test_uk(void) {
    static const real_t uk[] = {
        /* The square from Sheffield and Leeds to Hull: Holme Moss serves the most of it */
        {"IO93", 101100, "Classic FM"}, {"IO93", 98900, "BBC Radio 1"}, {"IO93", 89300, "BBC Radio 2"},
        {"IO93", 91500, "BBC Radio 3"}, {"IO93", 93700, "BBC Radio 4"}, {"IO93", 92400, "BBC Radio Leeds"},
        {"IO93", 104100, "BBC Radio Sheffield"}, {"IO93", 95900, "BBC Radio Humberside"},
        {"IO93", 103700, "BBC Radio York"}, {"IO93", 104700, "Greatest Hits Radio"}, {"IO93", 105100, "Capital"},
        {"IO93", 106200, "Heart"}, {"IO93", 909, "BBC Radio 5 live"}, {"IO93", 1089, "talkSPORT"},
        /* York, at its north edge */
        {"IO93lx", 101100, "Classic FM"}, {"IO93lx", 98900, "BBC Radio 1"}, {"IO93lx", 89300, "BBC Radio 2"},
        {"IO93lx", 91500, "BBC Radio 3"}, {"IO93lx", 93700, "BBC Radio 4"}, {"IO93lx", 103700, "BBC Radio York"},
        {"IO93lx", 104300, "BBC Radio York"}, {"IO93lx", 88300, "University Radio York"},
        {"IO93lx", 94800, "Jorvik Radio"}, {"IO93lx", 102800, "YO1 Radio"}, {"IO93lx", 104700, "Greatest Hits Radio"},
        {"IO93lx", 105100, "Capital"}, {"IO93lx", 106200, "Heart"}, {"IO93lx", 96900, "Hits Radio"},
        {"IO93lx", 95000, "BBC Radio Tees"}, {"IO93lx", 909, "BBC Radio 5 live"}, {"IO93lx", 1089, "talkSPORT"},
        /* Holme Moss sends these two to the west and the south, not there */
        {"IO93lx", 95100, ""}, {"IO93lx", 104100, ""},
        {"IO93kx", 101100, "Classic FM"}, {"IO93kx", 103700, "BBC Radio York"}, {"IO93kx", 104300, "BBC Radio York"},
        /* London, Edinburgh, Cardiff, Belfast, Norfolk, the Great Glen, Gibraltar */
        {"IO91", 89100, "BBC Radio 2"}, {"IO91", 95800, "Capital"}, {"IO91", 558, "Panjab Radio"},
        {"IO82", 100700, "Classic FM"}, {"IO82wl", 100700, "Heart"},     /* the manual's example */
        {"IO91wm", 94900, "BBC Radio London"}, {"IO91wm", 97300, "LBC"}, {"IO91wm", 104900, "Radio X"},
        {"JO01", 100900, "Classic FM"}, {"JO01", 98800, "BBC Radio 1"}, {"IO85", 97300, "Forth 1"},
        {"IO85", 94300, "BBC Radio Scotland"}, {"IO85", 810, "BBC Radio Scotland"}, {"IO81", 96800, "BBC Radio Cymru"},
        {"IO81", 105400, "Heart"}, {"IO81", 882, "BBC Radio Wales"}, {"IO74", 97400, "Cool FM"},
        {"IO74", 94500, "BBC Radio Ulster"}, {"IO74", 105800, "U105"}, {"JO02", 101500, "Classic FM"},
        {"JO02", 95100, "BBC Radio Norfolk"}, {"IO77", 102300, "Nevis Radio"}, {"IM76", 91300, "GBC Radio Gibraltar"},
        /* One licence, two stations: the list names both, the transmitter's RDS name says which */
        {"IO91rf", 104600, "BBC Radio Surrey"}, {"IO90wu", 95300, "BBC Radio Sussex"}, {"IO65ia", 93100, "BBC Radio Foyle"},
    };

    want_real(uk, sizeof(uk) / sizeof(uk[0]));

    /* Before the short-wave list or behind it */
    local_station_t s;
    at(SHIPPED, "IO93lx");
    CHECK(local_stations_find(909000, &s) && s.strong, "Moorside Edge's 909 is strong in York");
    CHECK(local_stations_find(1053000, &s) && !s.strong, "Droitwich's 1053 is weak in York");
}

/* ---- lists of the test's own, around IO93 (its middle 53.5 N 1.0 W), names made up ---- */

static void test_own(void) {
    own_list("# a comment\r\n"
             "\n"
             "101100;53.5;-1;100;200;Alpha FM\r\n"        /* halfway between it and the next: the stronger */
             "101200;53.5;-1;1;50;Beta FM\n"
             "101300;53.5;-1\n"                           /* broken: fields missing, no name, no power, text */
             "101300;53.5;-1;1;50;\n"
             "101300;53.5;-1;;50;No Power\n"
             "words;53.5;-1;1;50;No Frequency\n"
             "not a line at all\n"
             "99999999999;53.5;-1;1;50;Too High\n"
             "101500;53.5;-1;1;;No Height\n"
             "102000;53.9;-1.8;50;300;Corner North West\n"    /* one frequency, three stations over the square */
             "102000;53.1;-1.8;2;100;Spread\n"                /* won in fewer points than its two together */
             "102000;53.1;-0.2;2;100;Spread\n"
             "103000;53.5;-1;0.01;20;Small And Far\n"
             "103000;56.5;-1;100;300;Too Far\n"
             "95000;53.5;-1;1;50;Out Of Order\n"
             "104000;53.5;-1;100;100;To The North;AAAJTZZZTJAA\n"     /* south of it the weaker one is heard */
             "104000;53.5;-1;1;100;All Round\n"
             "105000;53.5;-1;1;50;Letters Missing;ZZZ\n"              /* then as if it favoured no side */
             "105500;53.5;-1;1;50;Other Letters;zzzzzzzzzzzz\r\n"
             "909;53.5;-1;50;;Medium\n"
             "1000;49.0;-1;10;;Weak\n");
    at(OWN, "IO93");
    want("IO93", 101100000, "Alpha FM");
    want("IO93", 101050000, "Alpha FM");        /* 50 kHz below it, and one more */
    want("IO93", 101049999, "");
    want("IO93", 101149000, "Alpha FM");
    want("IO93", 101150000, "Alpha FM");
    want("IO93", 101151000, "Beta FM");         /* the nearest first, weaker as it is */
    want("IO93", 101200000, "Beta FM");
    want("IO93", 101250000, "Beta FM");
    want("IO93", 101250001, "");
    want("IO93", 101300000, "");
    want("IO93", 101500000, "No Height");
    want("IO93", 95000000, "Out Of Order");
    want("IO93", 102000000, "Corner North West");
    want("IO93", 103000000, "Small And Far");
    want("IO93", 909000, "Medium");
    want("IO93", 911000, "Medium");
    want("IO93", 907000, "Medium");
    want("IO93", 911001, "");
    want("IO93", 906999, "");
    want("IO93", 105000000, "Letters Missing");
    want("IO93", 105500000, "Other Letters");
    want("IO93", 1000000, "");
    want("IO93", 0, "");
    want("IO93", 1000000000, "");

    at(OWN, "IO93mm");                          /* 0.01 kW at 20 m is heard there, not at the square's edge */
    want("IO93mm", 103000000, "Small And Far");
    at(OWN, "IO93am");
    want("IO93am", 103000000, "");
    at(OWN, "IO93ac");                          /* in the corners each has its own */
    want("IO93ac", 102000000, "Spread");
    at(OWN, "IO93av");
    want("IO93av", 102000000, "Corner North West");
    at(OWN, "IO93mr");                          /* 24 km north and 26 km south of the two on 104 MHz */
    want("IO93mr", 104000000, "To The North");
    at(OWN, "IO93mg");
    want("IO93mg", 104000000, "All Round");
}

/* A directed aerial's loss: on its bearings, between two of them, and over north */
/* A minute of 2026, UTC */
static time_t minute(int mon, int day, int hour, int min) {
    struct tm utc = {.tm_year = 126, .tm_mon = mon - 1, .tm_mday = day, .tm_hour = hour, .tm_min = min};

    return timegm(&utc);
}

/* By day only and by night only: who is named on a frequency, and the list around */
static void test_hours(void) {
    static const struct {
        const char *what;
        int        mon, day, hour, min;
        bool       day_on;
    } boston[] = {      /* sunrise 12:13, sunset 21:20 UTC on 30 December; 09:07 and 00:25 on 21 June */
        {"noon", 12, 30, 17, 0, true},             {"midnight", 12, 30, 5, 0, false},
        {"before sunrise", 12, 30, 12, 5, false},  {"after sunrise", 12, 30, 12, 21, true},
        {"before sunset", 12, 30, 21, 12, true},   {"after sunset", 12, 30, 21, 28, false},
        {"a June evening", 6, 21, 0, 15, true},    {"a June night", 6, 21, 0, 35, false},
    };
    local_station_t       s, barrow = {.hours = 'D', .lat = 71.3f, .lon = -156.8f}, any = {.lat = 71.3f, .lon = -156.8f};
    const local_station_t *a;
    int                   n, days = 0, nights = 0;

    own_list("640;42.35;-71.06;10;;Night;N\n"
             "700;42.35;-71.06;10;;Day Alone;D\n"
             "830;42.35;-71.06;50;;Day;D\n"
             "830;42.36;-71.10;1;;Small\n"
             "900;42.35;-71.06;10;;Always\n"
             "950;42.35;-71.06;10;;Odd Mark;X\n"
             "88100;42.35;-71.06;10;100;FM;D\n");
    clock_now = minute(12, 30, 17, 0);
    at(OWN, "FN42li");
    for (size_t i = 0; i < sizeof(boston) / sizeof(boston[0]); i++) {
        clock_now = minute(boston[i].mon, boston[i].day, boston[i].hour, boston[i].min);
        CHECK(!strcmp(name(830000), boston[i].day_on ? "Day" : "Small"), "%s: \"%s\" on 830", boston[i].what, name(830000));
        CHECK(!strcmp(name(700000), "Day Alone"), "%s: \"%s\" on 700", boston[i].what, name(700000));
        CHECK(local_stations_find(700000, &s) && s.hours == 'D' && s.strong == boston[i].day_on &&
              local_station_on(&s, clock_now) == boston[i].day_on, "%s: the station on 700 by day", boston[i].what);
        CHECK(local_stations_find(640000, &s) && s.hours == 'N' && s.strong != boston[i].day_on &&
              local_station_on(&s, clock_now) != boston[i].day_on, "%s: the station on 640 by night", boston[i].what);
        CHECK(local_stations_find(900000, &s) && !s.hours && s.strong && local_station_on(&s, clock_now), "%s: 900 is on",
              boston[i].what);
        CHECK(local_stations_find(950000, &s) && !s.hours && s.strong, "%s: another mark is none", boston[i].what);
    }
    /* Right behind one of the day the one that is heard while it is off */
    n = local_stations_around(&a);
    CHECK(n == 7 && !strcmp(a[2].name, "Day") && !strcmp(a[3].name, "Small") && a[2].khz == 830 && a[3].khz == 830 &&
          a[2].hours == 'D' && !a[3].hours, "the list around: %d stations", n);
    CHECK(fabsf(a[2].lat - 42.35f) < 0.01f && fabsf(a[2].lon + 71.06f) < 0.01f, "it is at %g %g", a[2].lat, a[2].lon);

    /* North of Alaska: the sun does not set in June nor rise in December */
    for (int h = 0; h < 24; h++) {
        days   += local_station_on(&barrow, minute(6, 21, h, 0));
        nights += local_station_on(&barrow, minute(12, 21, h, 0));
        CHECK(local_station_on(&any, minute(6, 21, h, 0)) && local_station_on(&any, minute(12, 21, h, 0)), "always on");
    }
    CHECK(days == 24 && !nights, "by day only at 71 N: on %d hours in June, %d in December", days, nights);
    barrow.hours = 'N';
    CHECK(!local_station_on(&barrow, minute(6, 21, 9, 0)) && local_station_on(&barrow, minute(12, 21, 21, 0)),
          "by night only at 71 N");

    /* The shipped list: known daytimers, and clear channels that are on all night */
    static const struct {
        const char *qth;
        int32_t    khz;
        const char *station;
        char       hours;
    } known[] = {
        {"EN34iv", 770, "KUOM Minneapolis", 'D'},  {"EN61fx", 750, "WNDZ Portage", 'D'},
        {"FN42li", 1030, "WBZ Boston", 0},         {"EN61eu", 720, "WGN Chicago", 0},
        {"EM66oe", 650, "WSM Nashville", 0},       {"EN34iv", 830, "WCCO Minneapolis", 0},
    };

    for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); i++) {
        clock_now = minute(12, 30, 18, 0);
        at(SHIPPED, known[i].qth);
        CHECK(local_stations_find(known[i].khz * 1000, &s) && !strcmp(s.name, known[i].station) && s.hours == known[i].hours,
              "%s %d kHz: \"%s\", hours %d", known[i].qth, known[i].khz, s.name, s.hours);
        CHECK(local_station_on(&s, clock_now) && local_station_on(&s, minute(12, 30, 6, 0)) == !known[i].hours,
              "%s by night", known[i].station);
    }
}

static void test_aerial(void) {
    tx_t t = {.khz = 98100, .power = 20, .height = 40, .directed = true, .loss = {0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22}};
    static const struct { float bearing, db; } want[] = {
        {0, 0}, {30, 2}, {45, 3}, {90, 6}, {179.99f, 12}, {180, 12}, {180.01f, 12}, {270, 18}, {330, 22}, {345, 11}, {359.99f, 0},
    };

    for (size_t i = 0; i < sizeof(want) / sizeof(want[0]); i++) {
        float   a = want[i].bearing * (float)M_PI / 180.0f, db = aerial_loss(&t, 50 * sinf(a), 50 * cosf(a));
        CHECK(fabsf(db - want[i].db) < 0.02f, "%g degrees: %.2f dB, not %g", want[i].bearing, db, want[i].db);
    }
    CHECK(aerial_loss(&t, 0, 0) < 0.01f, "at the mast itself");
    CHECK(fabsf(fm_field(&t, 40) - 6 - field_at(&t, 40, 0)) < 0.01f, "40 km east: 6 dB less");
}

static void test_place(void) {
    static const char *const none[] = {"", "I", "IO", "IO9", "ZZ99", "IO93mm12345"};

    for (size_t i = 0; i < sizeof(none) / sizeof(none[0]); i++) {
        at(OWN, none[i]);
        want(none[i], 101100000, "");
        CHECK(!here && !reading, "\"%s\": nothing is read", none[i]);
    }

    /* The old stations stay until the new are there, then changed() runs; the same locator again does nothing */
    at(OWN, "IO93");
    changes = 0;
    local_stations_set_place("IO93", changed);
    CHECK(!reading, "the same locator is not read again");
    list_file = SHIPPED;
    local_stations_set_place("FN42", changed);
    want("IO93 until FN42 is read", 101100000, "Alpha FM");
    settle();
    want("FN42", 101100000, "WGIR Manchester");
    CHECK(changes == 1, "changed() %d times, not once", changes);

    /* Two changes while a list is read: the last counts, the one between is never shown */
    changes = 0;
    local_stations_set_place("DM04", changed);
    local_stations_set_place("EN61", changed);
    local_stations_set_place("FN42", changed);
    settle();
    want("FN42 at last", 90900000, "WBUR Boston");
    CHECK(changes == 1, "changed() %d times, not once", changes);

    /* Taken out while a list is read, and after; the queue full for a while */
    changes = 0;
    local_stations_set_place("DM04", changed);
    local_stations_set_place("", changed);
    want("no locator", 90900000, "");
    settle();
    want("no locator", 640000, "");
    CHECK(!here && changes == 1, "no locator: %d changes", changes);
    refuse = 2;
    at(SHIPPED, "FN42");
    want("FN42", 90900000, "WBUR Boston");

    at("no-such-file.csv", "FN42");
    want("no file", 90900000, "");
}

/* The two fields where their curves are known: the FCC's classes at 60 dBuV/m (47 CFR 73.211), 1 kW at 1 km on AM */
static void test_fields(void) {
    static const struct { float kw, m, km; } fcc[] = {
        {6, 100, 28}, {25, 100, 39}, {50, 150, 52}, {100, 299, 72}, {100, 450, 83}, {100, 600, 92},
    };

    for (size_t i = 0; i < sizeof(fcc) / sizeof(fcc[0]); i++) {
        tx_t    t = {.khz = 98100, .power = 10 * log10f(fcc[i].kw), .height = 20 * log10f(fcc[i].m)};
        float   db = fm_field(&t, fcc[i].km);

        CHECK(fabsf(db - 60.0f) < 1.5f, "%g kW at %g m: %.1f dBuV/m at %g km, not 60", fcc[i].kw, fcc[i].m, db, fcc[i].km);
    }
    tx_t am = {.khz = 1000, .power = 0};
    CHECK(fabsf(am_field(&am, 1.0f) - 109.5f) < 1.0f, "1 kW at 1 km: %.1f dBuV/m, not 109.5", am_field(&am, 1.0f));
}

static double now_ms(void) {
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

static void bench(const char *qth) {
    place_t *p = place_new(qth);
    double  t0 = now_ms(), t1, t2, t3;
    int     n = 0, reps = 20;

    place_read(p);
    t1 = now_ms();
    here = p;
    for (int i = 0; i < reps; i++)
        for (int32_t khz = 87500; khz <= 108000; khz += 50, n++) name(khz * 1000);
    t2 = now_ms();
    for (int i = 0; i < reps; i++)
        for (int32_t khz = 530; khz <= 1700; khz += 10) name(khz * 1000);
    t3 = now_ms();
    printf("%-8s read in %.1f ms (in the background): %zu stations, %zu KB; a lookup %.1f us on FM, %.1f us on AM\n", qth,
           t1 - t0, p->tx_n, p->tx_cap * sizeof(*p->tx) / 1024, (t2 - t1) * 1e3 / n, (t3 - t2) * 1e3 / (reps * 118));
    place_free(p);
    here = NULL;
}

int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "bench")) {
        list_file = SHIPPED;
        if (argc == 2) {
            bench("FN42");
            bench("FN20");
            bench("IO91");
            bench("IO93");
            bench("IO93lx");
        }
        for (int i = 2; i < argc; i++) bench(argv[i]);
        return 0;
    }
    clock_now = minute(12, 30, 18, 0);      /* day in all the US, but for the tests of the hours */
    test_fields();
    test_aerial();
    test_us();
    test_uk();
    test_own();
    test_place();
    test_hours();
    local_stations_set_place("", changed);
    unlink(OWN);
    printf("%s: %d cases, %d bad\n", bad ? "FAIL" : "OK", cases, bad);
    return bad ? 1 : 0;
}
