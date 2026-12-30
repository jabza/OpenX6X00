/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  Host test of src/local_stations.c, which is included for its insides: the names in the US on the list the image
 *  ships, with locators of 4 and 6 characters; the edges of the tolerance, two channels side by side, one station from
 *  several transmitters, lines that are broken or out of order, on a list of its own; no locator, no file, a locator
 *  that changes while the list is read. The UK's (Classic FM on 101.1 MHz in IO93) is skipped, and says so, as long as
 *  the shipped list has no UK part. scheduler_put() is a queue the test empties, as the GUI's loop does.
 *
 *  `local_stations_test bench [locator ...]`: how long a list takes to read, and a lookup.
 */

#include <time.h>

static const char *list_file;
#define LOCAL_STATIONS_FILE list_file

#include "local_stations.c"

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

static void test_us(void) {
    static const struct {
        const char  *qth;
        int32_t     khz;
        const char  *station;
    } us[] = {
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
        {"EN82mh", 760, "WJR Detroit"}, {"EN82mh", 101100, "WRIF Detroit"}, {"IO91", 90900, ""}, {"IO91", 1030, ""},
    };

    for (size_t i = 0; i < sizeof(us) / sizeof(us[0]); i++) {
        if (!i || strcmp(us[i].qth, us[i - 1].qth)) at(SHIPPED, us[i].qth);
        want(us[i].qth, us[i].khz * 1000, us[i].station);
    }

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

/* The UK's own part, once Ofcom's list is in the shipped one (make_list.py --uk) */
static void test_uk(void) {
    FILE *f = fopen(SHIPPED, "r");
    char line[256];
    bool uk = false;

    while (f && fgets(line, sizeof(line), f) && line[0] == '#') uk |= !strncmp(line, "# UK:", 5);
    if (f) fclose(f);
    if (!uk) {
        puts("SKIPPED: Classic FM on 101.100 in IO93: the shipped list has no UK part yet (make_list.py --uk TxParams.xlsx)");
        return;
    }
    at(SHIPPED, "IO93");
    want("IO93", 101100000, "Classic FM");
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
             "909;53.5;-1;50;;Medium\n"
             "1000;49.0;-1;10;;Weak\n"
             "198;52.3;-2.1;500;;Long\n");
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
    want("IO93", 198000, "Long");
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
            bench("FN42li");
        }
        for (int i = 2; i < argc; i++) bench(argv[i]);
        return 0;
    }
    test_fields();
    test_us();
    test_uk();
    test_own();
    test_place();
    local_stations_set_place("", changed);
    unlink(OWN);
    printf("%s: %d cases, %d bad\n", bad ? "FAIL" : "OK", cases, bad);
    return bad ? 1 : 0;
}
