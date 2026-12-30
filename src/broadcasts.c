/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  The Broadcasts app's lists (broadcasts.h).
 *
 *  The EiBi list has some 9600 lines of 700 bytes: they are read through once at the start, for a short line each with
 *  the number of its station, in the lists' order, and after that a list is made from those and the lines it shows only.
 *  A minute's change goes through them once more, for what is on the air.
 */

#include "broadcasts.h"

#include "broadcast_db.h"
#include "countries.h"
#include "flags.h"
#include "i18n.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MW_MIN_HZ   525000
#define MW_MAX_HZ   1705000
#define SW_MAX_HZ   30000000
#define FM_MIN_HZ   87500000
#define FM_MAX_HZ   108000000
#define SAME_DB     20.0f       /* a name's other transmitters: much weaker than this they only make the list long */
#define NONE        0xFFFF

bc_part_t bc_part_of(int32_t hz) {
    if (hz >= FM_MIN_HZ && hz <= FM_MAX_HZ) return BC_FM;
    if (hz >= MW_MIN_HZ && hz <= MW_MAX_HZ) return BC_MW;
    if (hz > MW_MAX_HZ && hz <= SW_MAX_HZ) return BC_SW;
    return BC_ALL;
}

/* A letter of a name for the order of a list: small, without its accent ("Ägypten" beside "Albanien"). Other UTF-8
 * stays in its code's order */
static int fold(const char **s) {
    static const char latin1[] = "aaaaaaaceeeeiiiidnooooo.ouuuuyts" "aaaaaaaceeeeiiiidnooooo.ouuuuyty";   /* U+00C0.. */
    unsigned char c = (unsigned char)*(*s)++;

    if (c == 0xC3 && ((unsigned char)**s & 0xC0) == 0x80) return latin1[(unsigned char)*(*s)++ & 0x3F];
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

static int cmp_name(const char *a, const char *b) {
    for (;;) {
        int x = *a ? fold(&a) : 0, y = *b ? fold(&b) : 0;

        if (x != y || !x) return x - y;
    }
}

/* ---- around the radio ---- */

static int cmp_local(const void *a, const void *b) {
    const bc_local_t *x = a, *y = b;
    int               px = bc_part_of(x->hz), py = bc_part_of(y->hz);

    if (px != py) return px - py;
    if (x->field != y->field) return x->field > y->field ? -1 : 1;
    return (x->hz > y->hz) - (x->hz < y->hz);
}

int bc_local_rows(const local_station_t *around, int n, bc_part_t part, time_t utc, bool on_air, bc_local_t *rows,
                  int max) {
    int  rows_n = 0, kept = 0, fm = 0;
    bool was_on = false;

    for (int i = 0; i < n && rows_n < max; i++) {
        const local_station_t *st = &around[i];
        bc_part_t             p = bc_part_of(st->khz * 1000);
        bool                  on = local_station_on(st, utc), before = i && st[-1].khz == st->khz && was_on;

        was_on = on;
        if (p == BC_ALL || (part != BC_ALL && p != part)) continue;
        if (before || (on_air && !on)) continue;        /* the one heard while the station before it is off */
        rows[rows_n] = (bc_local_t){.hz = st->khz * 1000, .field = st->field, .hours = st->hours, .on_air = on,
                                    .covered = !on && i + 1 < n && st[1].khz == st->khz};
        snprintf(rows[rows_n].name, sizeof(rows[rows_n].name), "%s", st->name);
        rows_n++;
    }
    qsort(rows, rows_n, sizeof(*rows), cmp_local);

    /* The first of a name is its strongest */
    for (int i = 0; i < rows_n; i++) {
        bool keep = true;

        for (int k = 0; k < kept && keep; k++)
            keep = strcmp(rows[k].name, rows[i].name) || bc_part_of(rows[k].hz) != bc_part_of(rows[i].hz) ||
                   rows[i].field >= rows[k].field - SAME_DB;
        if (keep) rows[kept++] = rows[i];
    }
    /* Both parts there: a heading over each */
    while (fm < kept && bc_part_of(rows[fm].hz) == BC_FM) fm++;
    if (!fm || fm == kept || kept > max - 2) return kept;
    memmove(&rows[fm + 2], &rows[fm], (kept - fm) * sizeof(*rows));
    memmove(&rows[1], rows, fm * sizeof(*rows));
    rows[0]      = (bc_local_t){.name = "FM"};
    rows[fm + 1] = (bc_local_t){.name = "MW"};
    return kept + 2;
}

/* FM: 74 dBuV/m is the US's city grade, 60 its service contour, 50 a weak signal on the radio's own aerial. MW: 80 is
 * 10 mV/m, 66 is 2 mV/m, 54 is 0.5 mV/m */
int bc_strength(int32_t hz, float field) {
    static const float fm[] = {50, 60, 74}, mw[] = {54, 66, 80};
    const float       *t = bc_part_of(hz) == BC_FM ? fm : mw;

    return 1 + (field >= t[0]) + (field >= t[1]) + (field >= t[2]);
}

/* ---- EiBi's codes ---- */

typedef struct {
    const char *code;
    const char *text;
} code_t;

/* The countries: the ISO code, whose name countries.h has and whose flag flags.h, or a name where EiBi has a code of
 * its own */
static const code_t itu_codes[] = {
    {"ABW", "AW"}, {"AFG", "AF"}, {"AFS", "ZA"}, {"AGL", "AO"}, {"AIA", "AI"}, {"ALB", "AL"}, {"ALG", "DZ"},
    {"ALS", N_("Alaska")}, {"AND", "AD"}, {"AOE", "EH"}, {"ARG", "AR"}, {"ARM", "AM"}, {"ARS", "SA"},
    {"ASC", N_("Ascension Island")}, {"ATA", N_("Antarctica")}, {"ATG", "AG"}, {"AUS", "AU"}, {"AUT", "AT"}, {"AZE", "AZ"},
    {"AZR", N_("Azores")}, {"B", "BR"}, {"BAH", "BS"}, {"BDI", "BI"}, {"BEL", "BE"}, {"BEN", "BJ"}, {"BER", "BM"},
    {"BES", "BQ"}, {"BFA", "BF"}, {"BGD", "BD"}, {"BHR", "BH"}, {"BIH", "BA"}, {"BIO", "IO"}, {"BLM", "BL"},
    {"BLR", "BY"}, {"BLZ", "BZ"}, {"BOL", "BO"}, {"BOT", "BW"}, {"BRB", "BB"}, {"BRU", "BN"}, {"BTN", "BT"},
    {"BUL", "BG"}, {"CAF", "CF"}, {"CAN", "CA"}, {"CBG", "KH"}, {"CEU", N_("Ceuta")}, {"CHL", "CL"}, {"CHN", "CN"},
    {"CHR", "CX"}, {"CKH", "CK"}, {"CLA", N_("Clandestine")}, {"CLM", "CO"}, {"CLN", "LK"}, {"CME", "CM"},
    {"CNR", N_("Canary Islands")}, {"COD", "CD"}, {"COG", "CG"}, {"COM", "KM"}, {"CPV", "CV"}, {"CTI", "CI"},
    {"CTR", "CR"}, {"CUB", "CU"}, {"CUW", "CW"}, {"CVA", "VA"}, {"CYM", "KY"}, {"CYP", "CY"}, {"CZE", "CZ"},
    {"D", "DE"}, {"DGA", N_("Diego Garcia")}, {"DJI", "DJ"}, {"DMA", "DM"}, {"DNK", "DK"}, {"DOM", "DO"}, {"E", "ES"},
    {"EGY", "EG"}, {"EQA", "EC"}, {"ERI", "ER"}, {"EST", "EE"}, {"ETH", "ET"}, {"F", "FR"}, {"FIN", "FI"},
    {"FJI", "FJ"}, {"FLK", "FK"}, {"FRO", "FO"}, {"FSM", "FM"}, {"G", "GB"}, {"GAB", "GA"}, {"GDL", "GP"},
    {"GEO", "GE"}, {"GHA", "GH"}, {"GIB", "GI"}, {"GMB", "GM"}, {"GNB", "GW"}, {"GNE", "GQ"},
    {"GPG", N_("Galapagos Islands")}, {"GRC", "GR"}, {"GRD", "GD"}, {"GRL", "GL"}, {"GTM", "GT"}, {"GUF", "GF"},
    {"GUI", "GN"}, {"GUM", "GU"}, {"GUY", "GY"}, {"HKG", "HK"}, {"HND", "HN"}, {"HNG", "HU"}, {"HOL", "NL"},
    {"HRV", "HR"}, {"HTI", "HT"}, {"HWA", N_("Hawaii")}, {"I", "IT"}, {"ICO", "CC"}, {"IND", "IN"}, {"INS", "ID"},
    {"IRL", "IE"}, {"IRN", "IR"}, {"IRQ", "IQ"}, {"ISL", "IS"}, {"ISR", "IL"}, {"IW", N_("International waters")},
    {"J", "JP"}, {"JMC", "JM"}, {"JOR", "JO"}, {"KAL", N_("Kaliningrad")}, {"KAZ", "KZ"}, {"KEN", "KE"}, {"KGZ", "KG"},
    {"KIR", "KI"}, {"KNA", "KN"}, {"KOR", "KR"}, {"KRE", "KP"}, {"KWT", "KW"}, {"LAO", "LA"}, {"LBN", "LB"},
    {"LBR", "LR"}, {"LBY", "LY"}, {"LCA", "LC"}, {"LIE", "LI"}, {"LSO", "LS"}, {"LTU", "LT"}, {"LUX", "LU"},
    {"LVA", "LV"}, {"MAC", "MO"}, {"MAF", "MF"}, {"MAU", "MU"}, {"MCO", "MC"}, {"MDA", "MD"}, {"MDG", "MG"},
    {"MDR", N_("Madeira")}, {"MEL", N_("Melilla")}, {"MEX", "MX"}, {"MHL", "MH"}, {"MKD", "MK"}, {"MLA", "MY"},
    {"MLD", "MV"}, {"MLI", "ML"}, {"MLT", "MT"}, {"MNE", "ME"}, {"MNG", "MN"}, {"MOZ", "MZ"}, {"MRA", "MP"},
    {"MRC", "MA"}, {"MRT", "MQ"}, {"MSR", "MS"}, {"MTN", "MR"}, {"MWI", "MW"}, {"MYA", "MM"}, {"MYT", "YT"},
    {"NCG", "NI"}, {"NCL", "NC"}, {"NFK", "NF"}, {"NGR", "NE"}, {"NIG", "NG"}, {"NIU", "NU"}, {"NMB", "NA"},
    {"NOR", "NO"}, {"NPL", "NP"}, {"NRU", "NR"}, {"NZL", "NZ"}, {"OCE", "PF"}, {"OMA", "OM"}, {"PAK", "PK"},
    {"PAQ", N_("Easter Island")}, {"PHL", "PH"}, {"PLW", "PW"}, {"PNG", "PG"}, {"PNR", "PA"}, {"POL", "PL"},
    {"POR", "PT"}, {"PRG", "PY"}, {"PRU", "PE"}, {"PSE", "PS"}, {"PTC", "PN"}, {"PTR", "PR"}, {"QAT", "QA"},
    {"REU", "RE"}, {"ROU", "RO"}, {"RRW", "RW"}, {"RUS", "RU"}, {"S", "SE"}, {"SDN", "SD"}, {"SEN", "SN"},
    {"SEY", "SC"}, {"SGA", "GS"}, {"SHN", "SH"}, {"SLM", "SB"}, {"SLV", "SV"}, {"SMA", "AS"}, {"SMO", "WS"},
    {"SMR", "SM"}, {"SNG", "SG"}, {"SOM", "SO"}, {"SPM", "PM"}, {"SRB", "RS"}, {"SRL", "SL"}, {"SSD", "SS"},
    {"STP", "ST"}, {"SUI", "CH"}, {"SUR", "SR"}, {"SVB", "SJ"}, {"SVK", "SK"}, {"SVN", "SI"}, {"SWZ", "SZ"},
    {"SXM", "SX"}, {"SYR", "SY"}, {"TCA", "TC"}, {"TCD", "TD"}, {"TGO", "TG"}, {"THA", "TH"}, {"TJK", "TJ"},
    {"TKL", "TK"}, {"TKM", "TM"}, {"TLS", "TL"}, {"TON", "TO"}, {"TRD", "TT"}, {"TUN", "TN"}, {"TUR", "TR"},
    {"TUV", "TV"}, {"TWN", "TW"}, {"TZA", "TZ"}, {"UAE", "AE"}, {"UGA", "UG"}, {"UKR", "UA"},
    {"UN", N_("United Nations")}, {"URG", "UY"}, {"USA", "US"}, {"UZB", "UZ"}, {"VCT", "VC"}, {"VEN", "VE"},
    {"VIR", "VI"}, {"VRG", "VG"}, {"VTN", "VN"}, {"VUT", "VU"}, {"WAL", "WF"}, {"XUU", N_("Not identified")},
    {"YEM", "YE"}, {"ZMB", "ZM"}, {"ZWE", "ZW"},
};

/* The flags of those with a name of their own: the state's they are a part of */
static const code_t itu_flags[] = {
    {"ALS", "US"}, {"ASC", "SH"}, {"ATA", "AQ"}, {"AZR", "PT"}, {"CEU", "ES"}, {"CNR", "ES"}, {"DGA", "IO"}, {"GPG", "EC"},
    {"HWA", "US"}, {"KAL", "RU"}, {"MDR", "PT"}, {"MEL", "ES"}, {"PAQ", "CL"}, {"UN", "UN"},
};

/* The languages of nearly all the list; the others show EiBi's code */
static const code_t languages[] = {
    {"A", N_("Arabic")}, {"AFG", N_("Pashto and Dari")}, {"AH", N_("Amharic")}, {"AL", N_("Albanian")},
    {"AM", N_("Amoy")}, {"AMD", N_("Tibetan")}, {"AR", N_("Armenian")}, {"AZ", N_("Azeri")}, {"BE", N_("Bengali")},
    {"BM", N_("Bambara")}, {"BR", N_("Burmese")}, {"BSL", N_("Bislama")}, {"BU", N_("Bulgarian")},
    {"BY", N_("Belarusian")}, {"C", N_("Chinese")}, {"CA", N_("Cantonese")}, {"CR", N_("Creole")}, {"CZ", N_("Czech")},
    {"D", N_("German")}, {"DA", N_("Danish")}, {"DR", N_("Dari")}, {"E", N_("English")}, {"EO", N_("Esperanto")},
    {"F", N_("French")}, {"FI", N_("Finnish")}, {"FS", N_("Farsi")}, {"FU", N_("Fulani")}, {"GR", N_("Greek")},
    {"HA", N_("Hausa")}, {"HB", N_("Hebrew")}, {"HI", N_("Hindi")}, {"HK", N_("Hakka")}, {"HR", N_("Croatian")},
    {"HU", N_("Hungarian")}, {"I", N_("Italian")}, {"IN", N_("Indonesian")}, {"IS", N_("Icelandic")},
    {"J", N_("Japanese")}, {"K", N_("Korean")}, {"KG", N_("Kyrgyz")}, {"KH", N_("Khmer")}, {"KHA", N_("Tibetan")},
    {"KU", N_("Kurdish")}, {"KZ", N_("Kazakh")}, {"L", N_("Latin")}, {"LAO", N_("Lao")}, {"M", N_("Mandarin")},
    {"ML", N_("Malay")}, {"MO", N_("Mongolian")}, {"NE", N_("Nepali")}, {"NL", N_("Dutch")}, {"NO", N_("Norwegian")},
    {"OO", N_("Oromo")}, {"P", N_("Portuguese")}, {"PJ", N_("Punjabi")}, {"PO", N_("Polish")}, {"PS", N_("Pashto")},
    {"Q", N_("Quechua")}, {"R", N_("Russian")}, {"RO", N_("Romanian")}, {"S", N_("Spanish")}, {"SEF", N_("Ladino")},
    {"SI", N_("Sinhala")}, {"SK", N_("Slovak")}, {"SO", N_("Somali")}, {"SR", N_("Serbian")},
    {"SUD", N_("Sudanese Arabic")}, {"SV", N_("Slovenian")}, {"SWA", N_("Swahili")}, {"SWE", N_("Swedish")},
    {"T", N_("Thai")}, {"TAG", N_("Tagalog")}, {"TAM", N_("Tamil")}, {"TB", N_("Tibetan")}, {"TIG", N_("Tigrinya")},
    {"TJ", N_("Tajik")}, {"TP", N_("Tok Pisin")}, {"TU", N_("Turkish")}, {"UI", N_("Uighur")},
    {"UK", N_("Ukrainian")}, {"UR", N_("Urdu")}, {"UZ", N_("Uzbek")}, {"VN", N_("Vietnamese")},
    /* no speech */
    {"-CW", N_("Morse")}, {"-HF", "HFDL"}, {"-MX", N_("music")}, {"-TS", N_("time signal")}, {"-TY", "RTTY"},
};

/* The areas a station means to reach, and about where their middle is; others are countries, by itu_codes[] */
typedef struct {
    const char *code;
    const char *text;
    int8_t      lat;
    int16_t     lon;
} area_t;

static const area_t areas[] = {
    {"Af", N_("Africa"), 3, 20}, {"Am", N_("Americas"), 10, -80}, {"As", N_("Asia"), 35, 95},
    {"CAf", N_("Central Africa"), 0, 20}, {"CAm", N_("Central America"), 14, -88}, {"CAs", N_("Central Asia"), 43, 67},
    {"CEu", N_("Central Europe"), 49, 15}, {"CNA", N_("Central North America"), 42, -95},
    {"Car", N_("Caribbean"), 18, -72}, {"Cau", N_("Caucasus"), 42, 45}, {"CIS", N_("former USSR"), 55, 60},
    {"EAf", N_("East Africa"), 2, 38}, {"EAs", N_("East Asia"), 36, 120}, {"EEu", N_("Eastern Europe"), 52, 32},
    {"ENA", N_("Eastern North America"), 41, -77}, {"EOc", N_("Eastern Oceania"), -15, -150}, {"Eu", N_("Europe"), 50, 10},
    {"FE", N_("Far East"), 36, 115}, {"Glo", N_("world"), 0, 0}, {"IOc", N_("Indian Ocean"), -15, 75},
    {"In", N_("India"), 22, 79}, {"LAm", N_("Latin America"), -5, -65}, {"ME", N_("Middle East"), 30, 45},
    {"NAf", N_("North Africa"), 30, 10}, {"NAm", N_("North America"), 42, -95}, {"NAO", N_("North Atlantic"), 45, -35},
    {"NAs", N_("North Asia"), 60, 100}, {"NEu", N_("Northern Europe"), 61, 15}, {"NIn", N_("Northern India"), 28, 78},
    {"NOc", N_("Northern Oceania"), 5, 155}, {"Oc", N_("Oceania"), -20, 150}, {"SAf", N_("Southern Africa"), -22, 25},
    {"SAm", N_("South America"), -15, -60}, {"SAO", N_("South Atlantic"), -25, -15}, {"SAs", N_("South Asia"), 24, 78},
    {"SEA", N_("South East Asia"), 8, 107}, {"SEE", N_("South East Europe"), 43, 22}, {"SEu", N_("Southern Europe"), 41, 12},
    {"SIn", N_("Southern India"), 12, 78}, {"SOc", N_("Southern Oceania"), -40, 160}, {"Sib", N_("Siberia"), 60, 100},
    {"Tas", N_("Tasmania"), -42, 147}, {"Tib", N_("Tibet"), 31, 89}, {"WAf", N_("West Africa"), 10, -5},
    {"WAs", N_("West Asia"), 35, 50}, {"WEu", N_("Western Europe"), 49, 1}, {"WNA", N_("Western North America"), 42, -117},
    {"WNW", N_("Western North America"), 45, -120}, {"WOc", N_("Western Oceania"), -8, 140},
};

#define COUNT(a) (int)(sizeof(a) / sizeof((a)[0]))

static const char *code_text(const code_t *t, int n, const char *code) {
    for (int i = 0; i < n; i++)
        if (!strcmp(t[i].code, code)) return t[i].text;
    return NULL;
}

static const area_t *area_of(const char *code) {
    for (int i = 0; i < COUNT(areas); i++)
        if (!strcmp(areas[i].code, code)) return &areas[i];
    return NULL;
}

/* -1 none: clandestine stations, those not identified */
int bc_itu_flag(const char *itu) {
    const char *iso = code_text(itu_flags, COUNT(itu_flags), itu);

    if (!iso) iso = code_text(itu_codes, COUNT(itu_codes), itu);
    for (int i = 0; iso && i < COUNT(flag_iso); i++)
        if (!strcasecmp(flag_iso[i], iso)) return i;
    return -1;
}

const char *bc_country_name(const char *itu) {
    const char *s = code_text(itu_codes, COUNT(itu_codes), itu);

    if (!s) return itu;
    if (strlen(s) == 2) {
        const country_t *c = country_find(s);

        return c ? country_name(c) : itu;
    }
    return _(s);
}

/* ---- the world: the numbers ---- */

typedef struct {
    uint32_t entry;         /* a line of the list with its name */
    uint32_t line;          /* its lines in w.lines are from here on, to the next station's */
    uint16_t country;
    uint16_t by_name;       /* its place among those of all countries */
} station_t;

typedef struct {
    uint32_t   entry;
    int16_t    flag;
    const char *name;
} land_t;

/* A line of the list as the rows are made from it */
typedef struct {
    int32_t  hz;
    int16_t  start, stop;
    uint32_t entry;
    uint16_t station;
    bool     air;           /* on the air this minute */
} line_t;

static struct {
    unsigned     loads;         /* broadcast_db_revision() at the time */
    line_t       *lines;        /* by station, frequency and time */
    station_t    *stations;     /* by country, then by name */
    land_t       *lands;        /* by name */
    int          lines_n, stations_n, lands_n;
    bc_country_t *country_rows;
    bc_station_t *station_rows;
    bc_time_t    *time_rows;
} w;

void bc_world_close(void) {
    free(w.lines);
    free(w.stations);
    free(w.lands);
    free(w.country_rows);
    free(w.station_rows);
    free(w.time_rows);
    memset(&w, 0, sizeof(w));
}

bool bc_world_stale(void) {
    return w.lines_n && w.loads != broadcast_db_revision();
}

static int32_t entry_hz(const broadcast_match_t *m) {
    return m->freq_khz < SW_MAX_HZ / 1000 + 1 ? (int32_t)lrint(m->freq_khz * 1000.0) : 0;
}

static uint32_t hash(const char *s, uint32_t h) {
    while (*s) h = (h ^ (unsigned char)*s++) * 16777619u;      /* FNV-1a */
    return h;
}

/* The number of what is alike (the country, and the station), by an open table of cap numbers + 1; *n counts up for a
 * new one */
static int number_of(uint16_t *table, uint32_t cap, uint32_t h, const uint32_t *first, int *n, uint32_t entry, bool station) {
    const broadcast_match_t *m = broadcast_db_entry(entry);

    for (uint32_t i = h & (cap - 1); ; i = (i + 1) & (cap - 1)) {
        if (!table[i]) {
            if (*n >= NONE - 1 || (uint32_t)*n >= cap / 2) return NONE;
            table[i] = (uint16_t)++*n;
            return *n - 1;
        }
        const broadcast_match_t *o = broadcast_db_entry(first[table[i] - 1]);

        if (!strcmp(o->itu, m->itu) && (!station || !strcmp(o->station, m->station))) return table[i] - 1;
    }
}

static int cmp_land(const void *a, const void *b) {
    const land_t *x = a, *y = b;
    int           c = cmp_name(x->name, y->name);

    return c ? c : (x->entry > y->entry) - (x->entry < y->entry);
}

/* By name, then by country: the world's */
static int cmp_by_name(const void *a, const void *b) {
    const station_t *x = &w.stations[*(const uint16_t *)a], *y = &w.stations[*(const uint16_t *)b];
    int              c = cmp_name(broadcast_db_entry(x->entry)->station, broadcast_db_entry(y->entry)->station);

    return c ? c : x->country != y->country ? x->country - y->country : (x->entry > y->entry) - (x->entry < y->entry);
}

static int cmp_station(const void *a, const void *b) {
    const station_t *x = a, *y = b;

    return x->country != y->country ? x->country - y->country : x->by_name - y->by_name;
}

static int cmp_line(const void *a, const void *b) {
    const line_t *x = a, *y = b;

    if (x->station != y->station) return x->station < y->station ? -1 : 1;
    if (x->hz != y->hz) return x->hz < y->hz ? -1 : 1;
    if (x->start != y->start) return x->start - y->start;
    if (x->stop != y->stop) return x->stop - y->stop;
    return x->entry < y->entry ? -1 : 1;
}

#define CAP 4096            /* of the tables: twice the stations there may be (576 in the list of 2026) */

bool bc_world_open(void) {
    size_t    n = broadcast_db_count();
    uint16_t *st_table = calloc(CAP, sizeof(*st_table)), *co_table = calloc(CAP, sizeof(*co_table));
    uint32_t *st_first = malloc(CAP / 2 * sizeof(*st_first)), *co_first = malloc(CAP / 2 * sizeof(*co_first));
    uint16_t *order = malloc(CAP / 2 * sizeof(*order));
    int       lines_n = 0;

    bc_world_close();
    w.loads     = broadcast_db_revision();
    w.lines     = malloc((n + 1) * sizeof(*w.lines));
    w.time_rows = malloc((n + 1) * sizeof(*w.time_rows));
    if (!st_table || !co_table || !st_first || !co_first || !order || !w.lines || !w.time_rows) goto end;

    for (size_t i = 0; i < n; i++) {
        const broadcast_match_t *m = broadcast_db_entry(i);
        int32_t                  hz = entry_hz(m);
        int                      before = w.stations_n, s;

        if (bc_part_of(hz) == BC_ALL) continue;
        s = number_of(st_table, CAP, hash(m->station, hash(m->itu, 2166136261u)), st_first, &w.stations_n, i, true);
        if (s == NONE) continue;
        if (w.stations_n > before) st_first[s] = (uint32_t)i;
        w.lines[lines_n++] = (line_t){hz, (int16_t)m->start_minute, (int16_t)m->stop_minute, (uint32_t)i, (uint16_t)s, false};
    }
    if (!lines_n) goto end;
    w.stations     = malloc(w.stations_n * sizeof(*w.stations));
    w.station_rows = malloc(w.stations_n * sizeof(*w.station_rows));
    if (!w.stations || !w.station_rows) goto end;
    for (int s = 0; s < w.stations_n; s++) {
        int before = w.lands_n;
        int c = number_of(co_table, CAP, hash(broadcast_db_entry(st_first[s])->itu, 2166136261u), co_first, &w.lands_n,
                          st_first[s], false);

        if (w.lands_n > before) co_first[c] = st_first[s];
        w.stations[s] = (station_t){.entry = st_first[s], .line = (uint32_t)s, .country = (uint16_t)c};
    }

    /* The numbers in the order of the lists: countries by name, their stations by name; .line has the number a station
     * had until then */
    w.lands        = malloc(w.lands_n * sizeof(*w.lands));
    w.country_rows = malloc(w.lands_n * sizeof(*w.country_rows));
    if (!w.lands || !w.country_rows) goto end;
    for (int c = 0; c < w.lands_n; c++) {
        const char *itu = broadcast_db_entry(co_first[c])->itu;

        w.lands[c] = (land_t){co_first[c], (int16_t)bc_itu_flag(itu), bc_country_name(itu)};
    }
    qsort(w.lands, w.lands_n, sizeof(*w.lands), cmp_land);
    for (int c = 0; c < w.lands_n; c++)
        for (int k = 0; k < w.lands_n; k++)
            if (co_first[k] == w.lands[c].entry) order[k] = (uint16_t)c;
    for (int s = 0; s < w.stations_n; s++) w.stations[s].country = order[w.stations[s].country];
    for (int s = 0; s < w.stations_n; s++) order[s] = (uint16_t)s;
    qsort(order, w.stations_n, sizeof(*order), cmp_by_name);
    for (int s = 0; s < w.stations_n; s++) w.stations[order[s]].by_name = (uint16_t)s;
    qsort(w.stations, w.stations_n, sizeof(*w.stations), cmp_station);
    for (int s = 0; s < w.stations_n; s++) order[w.stations[s].line] = (uint16_t)s;

    for (int i = 0; i < lines_n; i++) w.lines[i].station = order[w.lines[i].station];
    qsort(w.lines, lines_n, sizeof(*w.lines), cmp_line);
    for (int i = lines_n - 1; i >= 0; i--) w.stations[w.lines[i].station].line = (uint32_t)i;
    w.lines_n = lines_n;
end:
    free(st_table);
    free(co_table);
    free(st_first);
    free(co_first);
    free(order);
    if (!w.lines_n) bc_world_close();
    return w.lines_n > 0;
}

void bc_world_minute(const struct tm *utc) {
    for (int i = 0; i < w.lines_n; i++) w.lines[i].air = broadcast_db_on_air(w.lines[i].entry, utc);
}

const char *bc_country(int country) {
    return country >= 0 && country < w.lands_n ? w.lands[country].name : "";
}

int bc_country_flag(int country) {
    return country >= 0 && country < w.lands_n ? w.lands[country].flag : -1;
}

/* ---- the world: the rows ---- */

static bool in_part(const line_t *l, bc_part_t part) {
    return part == BC_ALL || bc_part_of(l->hz) == part;
}

static const broadcast_match_t *line_of(const bc_time_t *t, int i) {
    return broadcast_db_entry(w.lines[t->at + i].entry);
}

/* Two lines may share a time by the weekday: of one on the air, what is on the air tells */
static bool shows(const bc_time_t *t, int i) {
    return !t->on_air || w.lines[t->at + i].air;
}

/* The time from lines[i] on (to end) goes on where the one before it (from lines[p] on) stops, with the same programme
 * from the same place */
static bool goes_on(int p, int i, int end) {
    if (w.lines[p].station != w.lines[i].station || w.lines[p].hz != w.lines[i].hz || w.lines[p].stop != w.lines[i].start ||
        i - p != end - i)
        return false;
    for (; i < end; i++, p++) {
        const broadcast_match_t *a = broadcast_db_entry(w.lines[p].entry), *b = broadcast_db_entry(w.lines[i].entry);

        if (strcmp(a->language, b->language) || strcmp(a->target, b->target) ||
            broadcast_db_weekdays(w.lines[p].entry) != broadcast_db_weekdays(w.lines[i].entry) ||
            ((a->remarks[0] == '/' || b->remarks[0] == '/') && strcmp(a->remarks, b->remarks)))
            return false;
    }
    return true;
}

/* A station's lines end here */
static int lines_end(int station) {
    return station + 1 < w.stations_n ? (int)w.stations[station + 1].line : w.lines_n;
}

int bc_world_count(void) {
    return w.stations_n;
}

const char *bc_station_name(int station) {
    return broadcast_db_entry(w.stations[station].entry)->station;
}

int32_t bc_station_entry(int station, int i) {
    i += w.stations[station].line;
    return i < lines_end(station) ? (int32_t)w.lines[i].entry : -1;
}

bool bc_station_on(int station, int32_t hz) {
    if (station < 0 || station >= w.stations_n) return false;
    for (int i = w.stations[station].line; i < lines_end(station); i++)
        if (w.lines[i].hz == hz && w.lines[i].air) return true;
    return false;
}

bool bc_station_has(int station, int32_t hz) {
    if (station < 0 || station >= w.stations_n) return false;
    for (int i = w.stations[station].line; i < lines_end(station); i++)
        if (w.lines[i].hz == hz) return true;
    return false;
}

/* The times of the stations from..to, in order, how many: one for all the lines of a frequency at one time, and one
 * for hours in a row with the same programme */
static int times_of(int from, int to, bc_part_t part, bool on_air) {
    int rows = 0, last = lines_end(to);

    for (int i = w.stations[from].line, end, before = -1; i < last; before = i, i = end) {
        const line_t *l = &w.lines[i];
        bc_time_t    *t = &w.time_rows[rows];

        for (end = i + 1; end < last && w.lines[end].station == l->station && w.lines[end].hz == l->hz &&
                          w.lines[end].start == l->start && w.lines[end].stop == l->stop; )
            end++;
        if (!in_part(l, part)) continue;
        if (before >= 0 && goes_on(before, i, end)) {       /* the same frequency: its row is the one before */
            t = &w.time_rows[rows - 1];
            t->stop = l->stop;
            t->n += end - i;
        } else {
            *t = (bc_time_t){.hz = l->hz, .start = l->start, .stop = l->stop, .at = (uint32_t)i, .n = (uint16_t)(end - i)};
            rows++;
        }
    }
    for (int i = 0, all = rows; i < all; i++) {
        bc_time_t *t = &w.time_rows[i];

        if (!i) rows = 0;
        for (int k = 0; k < t->n; k++) t->on_air |= w.lines[t->at + k].air;
        if (on_air && !t->on_air) continue;
        for (int k = 0; k < t->n; k++)
            if (shows(t, k)) t->wdays |= broadcast_db_weekdays(w.lines[t->at + k].entry);
        w.time_rows[rows++] = *t;
    }
    return rows;
}

int bc_world_countries(bc_part_t part, bool on_air, const bc_country_t **rows) {
    int n = 0;

    *rows = w.country_rows;
    for (int c = 0; c < w.lands_n; c++) w.country_rows[c] = (bc_country_t){(uint16_t)c, 0, w.lands[c].flag, w.lands[c].name};
    for (int i = 0, seen = -1; i < w.lines_n; i++) {
        const line_t *l = &w.lines[i];

        if (l->station == seen || (on_air && !l->air) || !in_part(l, part)) continue;
        seen = l->station;
        w.country_rows[w.stations[seen].country].stations++;
    }
    for (int c = 0; c < w.lands_n; c++)
        if (w.country_rows[c].stations) w.country_rows[n++] = w.country_rows[c];
    return n;
}

/* ---- the nearest ---- */

static struct {
    bool  known;
    float x, y, z;          /* on a globe of radius 1 */
} here;

static void on_globe(float lat, float lon, float *x, float *y, float *z) {
    float a = lat * (float)M_PI / 180, b = lon * (float)M_PI / 180;

    *x = cosf(a) * cosf(b);
    *y = cosf(a) * sinf(b);
    *z = sinf(a);
}

void bc_world_place(bool known, float lat, float lon) {
    here.known = known;
    if (known) on_globe(lat, lon, &here.x, &here.y, &here.z);
}

/* How near the area a time is meant for is: 1 here, -1 at the other end of the globe, and -2 not known. A station with
 * no area in the list is for its own country */
static float nearness(const bc_time_t *t) {
    float best = -2;

    for (int i = 0; i < t->n; i++) {
        const broadcast_match_t *m = line_of(t, i);
        const char              *code = m->target[0] ? m->target : m->itu, *iso;
        const area_t            *a = area_of(code);
        const country_t         *c = NULL;
        float                    x, y, z;

        if (!shows(t, i)) continue;
        if (!a && (iso = code_text(itu_codes, COUNT(itu_codes), code)) && strlen(iso) == 2) c = country_find(iso);
        if (!a && !c) continue;
        on_globe(a ? a->lat : c->lat, a ? a->lon : c->lon, &x, &y, &z);
        x = x * here.x + y * here.y + z * here.z;
        if (x > best) best = x;
    }
    return best;
}

static int cmp_station_row(const void *a, const void *b) {
    const bc_station_t *x = a, *y = b;

    if (!x->on_air != !y->on_air) return x->on_air ? -1 : 1;
    return x->id - y->id;       /* the numbers are in the names' order */
}

static int cmp_world_row(const void *a, const void *b) {
    const bc_station_t *x = a, *y = b;

    return x->place - y->place;
}

int bc_world_stations(int country, bc_part_t part, bool on_air, const bc_station_t **rows) {
    int   from = 0, to = w.stations_n, times, n = 0;
    float best = -2;

    *rows = w.station_rows;
    if (country != BC_WORLD) {
        while (from < w.stations_n && w.stations[from].country < country) from++;
        for (to = from; to < w.stations_n && w.stations[to].country == country; ) to++;
    }
    if (from == to) return 0;
    times = times_of(from, to - 1, part, on_air);
    for (int i = 0; i < times; i++) {
        const bc_time_t *t = &w.time_rows[i];
        uint16_t         id = w.lines[t->at].station;

        if (!n || w.station_rows[n - 1].id != id)
            w.station_rows[n++] = (bc_station_t){.id = id, .place = w.stations[id].by_name, .country = w.stations[id].country,
                                                 .first = *t, .name = bc_time_station(t)};
        bc_station_t *s = &w.station_rows[n - 1];

        s->freqs += !s->times++ || t->hz != t[-1].hz;
        if (!t->on_air) continue;
        if (!s->on_air++) {
            s->first = *t;
            best     = -3;          /* not asked for yet: most stations are on one frequency */
        } else if (here.known) {
            float near = nearness(t);

            if (best == -3) best = nearness(&s->first);
            if (near > best) {
                s->first = *t;
                best     = near;
            }
        }
    }
    qsort(w.station_rows, n, sizeof(*w.station_rows), country == BC_WORLD ? cmp_world_row : cmp_station_row);
    return n;
}

static int cmp_time(const void *a, const void *b) {
    const bc_time_t *x = a, *y = b;

    if (x->on_air != y->on_air) return x->on_air ? -1 : 1;
    return (x->at > y->at) - (x->at < y->at);
}

int bc_world_times(int station, bc_part_t part, bool on_air, const bc_time_t **rows) {
    int n = station >= 0 && station < w.stations_n ? times_of(station, station, part, on_air) : 0;

    *rows = w.time_rows;
    if (n) qsort(w.time_rows, n, sizeof(*w.time_rows), cmp_time);
    return n;
}

/* ---- the texts of a time ---- */

/* s to a list of words, once; not when it no longer fits */
static void add_word(char *out, size_t size, const char *s) {
    size_t n = strlen(out), len = strlen(s);

    for (const char *p = out; len && (p = strstr(p, s)); p += len)
        if ((p == out || p[-1] == ' ') && (!p[len] || p[len] == ',')) return;
    if (!len || n + len + 3 > size) return;
    snprintf(out + n, size - n, "%s%s", n ? ", " : "", s);
}

static void add_languages(const broadcast_match_t *m, char *out, size_t size) {
    char codes[50], *p = codes, *code;

    snprintf(codes, sizeof(codes), "%s", m->language);
    while ((code = strsep(&p, ","))) {
        const char *s = code_text(languages, COUNT(languages), code);

        add_word(out, size, s ? _(s) : code);
    }
}

static void add_target(const broadcast_match_t *m, char *out, size_t size) {
    const area_t *a = area_of(m->target);

    add_word(out, size, a ? _(a->text) : bc_country_name(m->target));
}

void bc_time_languages(const bc_time_t *t, char *out, size_t size) {
    out[0] = 0;
    for (int i = 0; i < t->n; i++)
        if (shows(t, i)) add_languages(line_of(t, i), out, size);
}

void bc_time_target(const bc_time_t *t, char *out, size_t size) {
    out[0] = 0;
    for (int i = 0; i < t->n; i++)
        if (shows(t, i)) add_target(line_of(t, i), out, size);
}

void bc_line_texts(const broadcast_match_t *m, char *languages, size_t lsize, char *target, size_t tsize) {
    languages[0] = target[0] = 0;
    add_languages(m, languages, lsize);
    add_target(m, target, tsize);
}

/* EiBi's code of the country a line is sent from when it is another than the station's, "/OMA-a"; false: none */
static bool sent_from(const broadcast_match_t *m, char *itu, size_t size) {
    size_t n = 0;

    if (m->remarks[0] != '/') return false;
    for (const char *s = m->remarks + 1; *s >= 'A' && *s <= 'Z' && n < size - 1; s++) itu[n++] = *s;
    itu[n] = 0;
    return n && strcmp(itu, m->itu);
}

void bc_time_from(const bc_time_t *t, char *out, size_t size) {
    char itu[8];

    out[0] = 0;
    for (int i = 0; i < t->n; i++)
        if (shows(t, i) && sent_from(line_of(t, i), itu, sizeof(itu))) add_word(out, size, bc_country_name(itu));
}

const char *bc_line_country(const broadcast_match_t *m) {
    char itu[8];

    return bc_country_name(sent_from(m, itu, sizeof(itu)) ? itu : m->itu);
}

int bc_time_flag(const bc_time_t *t) {
    char itu[8];

    for (int i = 0; i < t->n; i++)
        if (shows(t, i) && sent_from(line_of(t, i), itu, sizeof(itu))) return bc_itu_flag(itu);
    return bc_country_flag(w.stations[w.lines[t->at].station].country);
}

void bc_days_text(uint8_t wdays, char *out, size_t size) {
    static const char *const names[] = {N_("Mo"), N_("Tu"), N_("We"), N_("Th"), N_("Fr"), N_("Sa"), N_("Su")};
    size_t                   n = 0;

#define DAY(d) (wdays >> (((d) + 1) % 7) & 1)     /* from Monday on; the list's bit 0 is Sunday */
    out[0] = 0;
    if ((wdays & 0x7F) == 0x7F) return;
    for (int d = 0, to; d < 7 && n < size; d = to + 1) {
        to = d;
        if (!DAY(d)) continue;
        while (to < 6 && DAY(to + 1)) to++;
        if (to - d < 2) to = d;
        n += snprintf(out + n, size - n, "%s%s", n ? " " : "", _(names[d]));
        if (to > d && n < size) n += snprintf(out + n, size - n, "-%s", _(names[to]));
    }
#undef DAY
}

void bc_time_days(const bc_time_t *t, char *out, size_t size) {
    bc_days_text(t->wdays, out, size);
    if (!t->wdays) {        /* no weekday in it: a date, "14Jun"; or the mode */
        const char *s = line_of(t, 0)->days;

        snprintf(out, size, "%s", !strcmp(s, "USB") || !strcmp(s, "LSB") ? "" : s);
    }
}

bool bc_is_digital(const char *name) {
    return strstr(name, "DIGITAL");
}

const char *bc_time_station(const bc_time_t *t) {
    return line_of(t, 0)->station;
}

int bc_metres(int32_t hz) {
    static const struct {
        int16_t from, to, m;        /* kHz */
    } bands[] = {
        {2300, 2495, 120},   {3200, 3400, 90},    {3900, 4000, 75},    {4750, 5060, 60},    {5900, 6200, 49},
        {7200, 7450, 41},    {9400, 9900, 31},    {11600, 12100, 25},  {13570, 13870, 22},  {15100, 15830, 19},
        {17480, 17900, 16},  {18900, 19020, 15},  {21450, 21850, 13},  {25670, 26100, 11},
    };

    for (int i = 0; i < COUNT(bands); i++)
        if (hz >= bands[i].from * 1000 && hz <= bands[i].to * 1000) return bands[i].m;
    return 0;
}

/* Where broadcasters are, some way over the edges of their bands: elsewhere a station named after a place or a call
 * sign is a coast or an air route station */
static bool broadcast_band(int32_t khz) {
    static const int16_t bands[][2] = {
        {525, 1705},    {2300, 2495},   {3200, 3400},   {3900, 4000},   {4750, 5130},   {5800, 6200},   {7200, 7650},
        {9250, 10000},  {11500, 12160}, {13550, 13900}, {15000, 15900}, {17450, 17900}, {18900, 19020}, {21450, 21850},
        {25670, 26100},
    };

    for (int i = 0; i < COUNT(bands); i++)
        if (khz >= bands[i][0] && khz <= bands[i][1]) return true;
    return false;
}

/* The list has no column for the mode. Weather, coast, air and military stations and data are heard in USB */
static bool is_utility(const broadcast_match_t *m, int32_t khz) {
    static const char *const words[] = {
        "Volmet", "Fax", "Meteo", "Coastg", "Navy", "USCG", "NAVTEX", "RTTY", "HFDL", "Marker", "Spy Numbers", "Aeradio",
        "Kystradio", "AF Transport", "Air Force", "Military", "Maritime", "LDOC", "Rescue", "Wx", " USB", "Buzzer",
        "Squeaky", "R.XV", "Romaradio", "Weather Bureau",
    };
    const char *s = m->station, *radio;

    for (int i = 0; i < COUNT(words); i++)
        if (strstr(s, words[i])) return true;
    if (broadcast_band(khz)) return false;
    /* "New York Radio", "Gander Radio A", "San Francisco Radio CAR-B" */
    for (radio = strstr(s, "Radio"); radio; radio = strstr(radio + 1, "Radio"))
        if (radio != s && strlen(radio + 5) <= 6) return true;
    /* "KPH Rio Vista, CA": a call sign first. PBS is China's */
    return strspn(s, "ABCDEFGHIJKLMNOPQRSTUVWXYZ") == 3 && s[3] == ' ' && strncmp(s, "PBS", 3);
}

bc_mode_t bc_line_mode(const broadcast_match_t *m) {
    /* A keyed carrier among the time signals, and voices on one side with a tone the list has among them too */
    static const struct {
        const char *name;
        bc_mode_t  mode;
    } odd[] = {
        {"RWM", BC_MODE_CW},          {"OK0EPB", BC_MODE_CW},         {"The Pip", BC_MODE_USB},
        {"Stalingrad", BC_MODE_USB},  {"Star-Star", BC_MODE_USB},
    };

    for (int i = 0; i < COUNT(odd); i++)
        if (strstr(m->station, odd[i].name)) return odd[i].mode;
    if (!strcmp(m->language, "-CW")) return BC_MODE_CW;
    if (!strcmp(m->language, "-TS")) return BC_MODE_AM;
    if (strstr(m->days, "LSB")) return BC_MODE_LSB;
    if (strstr(m->days, "USB") || !strcmp(m->language, "-HF") || !strcmp(m->language, "-TY")) return BC_MODE_USB;
    return is_utility(m, (int32_t)lrint(m->freq_khz * 1000.0) / 1000) ? BC_MODE_USB : BC_MODE_AM;
}

bc_mode_t bc_time_mode(const bc_time_t *t) {
    for (int i = 0; i < t->n; i++)
        if (shows(t, i)) return bc_line_mode(line_of(t, i));
    return bc_line_mode(line_of(t, 0));
}
