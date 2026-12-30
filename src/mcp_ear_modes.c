/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  OpenX6X00 - The decoders of a session without a window (mcp_ear_modes.h), each as its app sets it up
 */

#include "mcp_ear_modes.h"

#include "ale.h"
#include "ale_modem.h"
#include "audio.h"
#include "beacons.h"
#include "board.h"
#include "cfg/cfg_api.h"
#include "cw.h"
#include "cw_decoder.h"
#include "dxcc.h"
#include "feld_hell.h"
#include "freedv_rx.h"
#include "ft8/audio_worker.h"
#include "ft8/ft2.h"
#include "ft8/worker.h"
#include "hfdl.h"
#include "hfdl_decoder.h"
#include "js8/js8_receive.h"
#include "jtty_rx.h"
#include "mcp_ear.h"
#include "mcp_morse.h"
#include "mcp_radio.h"
#include "mcp_signal.h"
#include "navtex/dsc.h"
#include "navtex/sitorb.h"
#include "olivia_resamp.h"
#include "olivia_rx.h"
#include "params/params.h"
#include "psk_rx.h"
#include "psk_tx.h"
#include "qth/qth.h"
#include "recorder.h"
#include "rtty.h"
#include "smeter.h"
#include "sstv/sstv_image.h"
#include "sstv/sstv_png.h"
#include "sstv/sstv_sync.h"
#include "sstv/sstv_vis.h"
#include "wefax/decoder.h"
#include "wefax/plan.h"
#include "wefax/quality.h"
#include "wefax/thumb.h"
#include "wefax/tilt.h"
#include "wspr/wspr.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <sys/resource.h>
#include <sndfile.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define SSTV_DIR  BOARD_DATA "/sstv"
#define WEFAX_DIR BOARD_DATA "/wefax"

static int32_t dial_hz;     /* of the session, for the rows' radio frequencies */

static double now_s(void) {
    struct timespec t;

    clock_gettime(CLOCK_REALTIME, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

/* A thread for what takes long (a decode, a picture), behind the GUI, the audio and the DSP: it may outlive its session,
 * and what it heard is then nobody's */
static atomic_uint session;
static atomic_int  working;

typedef struct {
    void *(*fn)(void *);
    void *job;
} task_t;

static void *behind(void *arg) {
    task_t t = *(task_t *)arg;

    free(arg);
    setpriority(PRIO_PROCESS, 0, 10);       /* Linux: this thread only */
    return t.fn(t.job);
}

static void row_of(unsigned of, cJSON *row) {
    if (of == atomic_load(&session)) ear_row(row);
    else cJSON_Delete(row);
}

static bool work(void *(*fn)(void *), void *job) {
    pthread_attr_t attr;
    pthread_t      t;
    task_t        *task = malloc(sizeof(*task));
    bool           ok;

    if (!task) return false;
    *task = (task_t){fn, job};
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 8 << 20);      /* wsprd keeps big tables on the stack */
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    atomic_fetch_add(&working, 1);
    ok = pthread_create(&t, &attr, behind, task) == 0;
    pthread_attr_destroy(&attr);
    if (!ok) {
        free(task);
        atomic_fetch_sub(&working, 1);
    }
    return ok;
}

static void work_state(cJSON *r) {
    cJSON_AddBoolToObject(r, "working", atomic_load(&working) > 0);
}

/* ---- FT8, FT4, FT2 ---- */

static audio_worker_t *ftx;
static int             ftx_proto;

/* The sender and its locator, from the message as shown: "CQ [DX] CALL GRID", "TO CALL ..." */
static void ftx_sender(const char *text, char call[16], char grid[8]) {
    char  buf[64], *save = NULL, *word[6];
    int   n = 0, at = 1;

    call[0] = grid[0] = 0;
    snprintf(buf, sizeof(buf), "%s", text);
    for (char *w = strtok_r(buf, " ", &save); w && n < 6; w = strtok_r(NULL, " ", &save)) word[n++] = w;
    if (n < 2) return;
    if (!strcmp(word[0], "CQ")) {
        /* a word for whom it is comes first in some: it has no digit, or is one number */
        bool letter = false, digit = false;

        for (const char *c = word[1]; *c; c++) {
            letter |= isalpha((unsigned char)*c) != 0;
            digit |= isdigit((unsigned char)*c) != 0;
        }
        if (!(letter && digit) && word[1][0] != '<') at = 2;
    }
    if (at >= n) return;
    char *c = word[at];

    if (*c == '<') c++;
    snprintf(call, 16, "%.*s", (int)strcspn(c, ">"), c);
    if (!strpbrk(call, "0123456789")) call[0] = 0;      /* "...", or free text */
    if (at + 1 < n && strlen(word[at + 1]) == 4 && qth_grid_check(word[at + 1]) && strcmp(word[at + 1], "RR73"))
        snprintf(grid, 8, "%s", word[at + 1]);
}

static void ftx_message(const char *text, int snr, float hz, float time_sec, const slot_info_t *slot, void *ctx) {
    char   call[16], grid[8];
    double period = ftx_slot_time(ftx_proto), t = (slot->rx_start_ns ? slot->rx_start_ns / 1e9 : now_s() - period) + time_sec;
    double start = round((t - 0.5) / period) * period;
    cJSON *row = cJSON_CreateObject();

    (void)ctx;
    if (!row) return;
    cJSON_AddNumberToObject(row, "at", start);
    ear_ascii(row, "message", text);
    cJSON_AddNumberToObject(row, "snr_db", snr);
    cJSON_AddNumberToObject(row, "audio_hz", lroundf(hz));
    cJSON_AddNumberToObject(row, "dt", round((t - start - (ftx_proto == FTX_PROTOCOL_FT8 ? 0.5 : 0.0)) * 10.0) / 10.0);
    ftx_sender(text, call, grid);
    ear_station(row, call, grid);
    ear_row(row);
}

static bool ftx_open(int proto) {
    audio_worker_cb_t cb = {.on_message = ftx_message};

    ftx_proto = proto;
    ftx_worker_set_own_call(params.callsign.x);
    ftx = audio_worker_create(EAR_RATE, (ftx_protocol_t)proto, 100, 3000, &cb);
    return ftx && audio_worker_start(ftx) == 0;
}

static bool ft8_open(const ear_want_t *w, const char **err) { return ftx_open(FTX_PROTOCOL_FT8); }
static bool ft4_open(const ear_want_t *w, const char **err) { return ftx_open(FTX_PROTOCOL_FT4); }
static bool ft2_open(const ear_want_t *w, const char **err) { return ftx_open(FTX_PROTOCOL_FT2); }

static void ftx_feed(const float *x, unsigned n) {
    audio_worker_feed(ftx, n, (float *)x);
}

static void ftx_close(void) {
    if (ftx) audio_worker_destroy(ftx);
    ftx = NULL;
}

/* ---- JS8 ---- */

static js8_rx_t *js8;

static void js8_message(const js8_rx_msg_t *m, void *user) {
    static const char *const speeds[] = {"normal", "fast", "turbo", "", "slow"};
    cJSON                   *row;

    (void)user;
    if (m->partial || !(row = cJSON_CreateObject())) return;
    ear_ascii(row, "message", m->text);
    cJSON_AddNumberToObject(row, "snr_db", m->snr);
    cJSON_AddNumberToObject(row, "audio_hz", lroundf(m->freq_hz));
    cJSON_AddStringToObject(row, "speed", m->submode < 5 ? speeds[m->submode] : "");
    if (m->to[0]) ear_ascii(row, "to", m->to);
    if (m->to_me) cJSON_AddBoolToObject(row, "to_you", true);
    if (m->heartbeat) cJSON_AddBoolToObject(row, "heartbeat", true);
    if (m->low_confidence) cJSON_AddBoolToObject(row, "uncertain", true);
    ear_station(row, m->from, "");
    ear_row(row);
}

static bool js8_open(const ear_want_t *w, const char **err) {
    js8_rx_cb_t cb = {.on_message = js8_message};

    js8 = js8_rx_create(EAR_RATE, JS8_SUBMODE_NORMAL | JS8_SUBMODE_FAST | JS8_SUBMODE_TURBO | JS8_SUBMODE_SLOW,
                        params.callsign.x, &cb);
    return js8 != NULL;
}

static void js8_feed(const float *x, unsigned n) {
    js8_rx_feed(js8, x, n);
}

static void js8_close(void) {
    js8_rx_destroy(js8);
    js8 = NULL;
}

/* ---- WSPR: a cycle recorded from its even minute, decoded on a thread at 1:54 ---- */

#define WSPR_CYCLE_S  120
#define WSPR_DECODE_S 114.0
#define WSPR_LATE_S   2.0

typedef struct {
    unsigned of;
    time_t   cycle;
    uint32_t dial;
    unsigned n;
    float   *i, *q;
} wspr_job_t;

static wspr_bb_t *wspr;
static time_t     wspr_cycle;
static bool       wspr_whole;       /* this cycle is heard from its start */

static void *wspr_thread(void *arg) {
    wspr_job_t *j = arg;
    wspr_spot_t spot[64];
    int         n = wspr_decode_iq(j->i, j->q, j->n, j->dial, spot, 64);

    for (int k = 0; k < n; k++) {
        cJSON *row = cJSON_CreateObject();

        if (!row) break;
        cJSON_AddNumberToObject(row, "at", j->cycle);
        cJSON_AddNumberToObject(row, "snr_db", spot[k].snr);
        cJSON_AddNumberToObject(row, "khz", spot[k].freq_hz / 1000.0);
        cJSON_AddNumberToObject(row, "power_dbm", spot[k].dbm);
        cJSON_AddNumberToObject(row, "drift", spot[k].drift);
        ear_station(row, spot[k].call, spot[k].loc);
        row_of(j->of, row);
    }
    free(j->i);
    free(j->q);
    free(j);
    atomic_fetch_sub(&working, 1);
    return NULL;
}

static bool wspr_open(const ear_want_t *w, const char **err) {
    double now = now_s();

    wspr_cycle = (time_t)(now / WSPR_CYCLE_S) * WSPR_CYCLE_S;
    wspr_whole = now - wspr_cycle < WSPR_LATE_S;
    return (wspr = wspr_bb_create(EAR_RATE)) != NULL;
}

static void wspr_feed(const float *x, unsigned n) {
    wspr_bb_feed(wspr, x, n);
}

static void wspr_tick(void) {
    double      now = now_s();
    time_t      c   = (time_t)(now / WSPR_CYCLE_S) * WSPR_CYCLE_S;
    wspr_job_t *j;

    if (c != wspr_cycle) {
        wspr_cycle = c;
        wspr_whole = true;
        wspr_bb_reset(wspr);
    }
    if (!wspr_whole || now - c < WSPR_DECODE_S) return;
    wspr_whole = false;
    if (!(j = calloc(1, sizeof(*j)))) return;
    j->of    = atomic_load(&session);
    j->cycle = c;
    j->dial  = dial_hz;
    j->i     = malloc(sizeof(float) * WSPR_SAMPLES);
    j->q     = malloc(sizeof(float) * WSPR_SAMPLES);
    if (j->i && j->q) {
        j->n = wspr_bb_take(wspr, j->i, j->q);
        if (work(wspr_thread, j)) return;
    }
    free(j->i);
    free(j->q);
    free(j);
}

static void wspr_state(cJSON *r) {
    work_state(r);
    cJSON_AddBoolToObject(r, "receiving", wspr_whole);
}

static void wspr_close(void) {
    wspr_bb_destroy(wspr);
    wspr = NULL;
}

/* ---- CW: the main screen's decoder, its text here ---- */

static atomic_int cw_speed;

static void cw_text(const char *s, bool own) {
    if (!own) ear_text(s);
}

static void cw_wpm(int wpm) {
    atomic_store(&cw_speed, wpm);
}

static void cw_ahead(const char *s) {
    (void)s;
}

static bool ear_cw_open(const ear_want_t *w, const char **err) {
    atomic_store(&cw_speed, 0);
    cw_decoder_set_sink(cw_text, cw_wpm);
    cw_console_set(cw_ahead);
    return true;
}

static void ear_cw_close(void) {
    cw_console_set(NULL);
    cw_decoder_set_sink(NULL, NULL);
}

static void ear_cw_state(cJSON *r) {
    if (atomic_load(&cw_speed) > 0) cJSON_AddNumberToObject(r, "wpm", atomic_load(&cw_speed));
}

/* ---- every Morse signal in some kHz at once ---- */

static void morse_row(float hz, float wpm, float snr, const char *text) {
    cJSON *row = cJSON_CreateObject();

    if (!row) return;
    cJSON_AddNumberToObject(row, "audio_hz", lroundf(hz));
    cJSON_AddNumberToObject(row, "wpm", lroundf(wpm));
    cJSON_AddNumberToObject(row, "over_noise_db", lroundf(snr));
    ear_ascii(row, "text", text);
    ear_row(row);
}

static bool morse_open(const ear_want_t *w, const char **err) {
    return mcp_morse_open(morse_row);
}

static void morse_state(cJSON *r) {
    cJSON_AddNumberToObject(r, "reading", mcp_morse_count());
}

/* ---- RTTY ---- */

static void char_heard(char c) {
    char s[2] = {c, 0};

    ear_text(s);
}

static bool ear_rtty_open(const ear_want_t *w, const char **err) {
    rtty_listen(w->rate, w->shift, w->reverse, char_heard);
    return true;
}

static void ear_rtty_feed(const float *x, unsigned n) {
    rtty_put_audio_samples(n, (float *)x);
}

static void ear_rtty_close(void) {
    rtty_listen(0, 0, false, NULL);
}

/* ---- PSK31, PSK63 ---- */

#define PSK_CENTRE 1000

static uint16_t psk_own_centre;

static bool psk_open(float baud) {
    psk_own_centre = psk_tx_get_center();
    psk_tx_set_center(PSK_CENTRE);
    psk_rx_set_baud(baud);
    psk_rx_init();
    psk_rx_set_text_cb(char_heard);
    psk_rx_set_audio_tap(NULL);
    psk_rx_set_active(true);
    return true;
}

static bool psk31_open(const ear_want_t *w, const char **err) { return psk_open(31.25f); }
static bool psk63_open(const ear_want_t *w, const char **err) { return psk_open(62.5f); }

static void psk_feed(const float *x, unsigned n) {
    psk_rx_put_audio_samples(n, (float *)x);
}

static void psk_close(void) {
    psk_rx_set_active(false);
    psk_rx_set_text_cb(NULL);
    psk_tx_set_center(psk_own_centre);
}

static void psk_state(cJSON *r) {
    cJSON_AddNumberToObject(r, "quality_pct", psk_rx_quality());
    cJSON_AddNumberToObject(r, "off_hz", round(psk_rx_freq_error() * 10.0) / 10.0);
}

/* ---- Olivia, Contestia ---- */

#define OLIVIA_CENTRE 1500
#define OLIVIA_RATE   8000

static olivia_rx_t     olivia;
static olivia_resamp_t olivia_rs;
static bool            olivia_up;
static atomic_bool     olivia_locked;

static void olivia_chars(void *user, const uint8_t *chars, int count) {
    char s[2] = {0};

    (void)user;
    for (int i = 0; i < count; i++) {
        s[0] = (char)olivia_char_decode(&olivia.cfg, chars[i] & 0x7F);
        if (s[0] == '\r') s[0] = '\n';
        if (s[0]) ear_text(s);
    }
}

static bool olivia_open(const ear_want_t *w, const char **err) {
    if (olivia_rx_init(&olivia, w->contestia ? OLIVIA_PROTO_CONTESTIA : OLIVIA_PROTO_OLIVIA, w->tones, w->width,
                       OLIVIA_RATE, OLIVIA_CENTRE - w->width / 2.0, 4) < 0) {
        *err = "No such Olivia: tones 4 to 64 and a bandwidth of 125 to 2000 Hz";
        return false;
    }
    if (olivia_resamp_init(&olivia_rs, EAR_RATE, OLIVIA_RATE) != 0) {
        olivia_rx_free(&olivia);
        return false;
    }
    olivia_rx_set_callback(&olivia, olivia_chars, NULL);
    olivia_up = true;
    return true;
}

static void olivia_feed(const float *x, unsigned n) {
    float out[1024];

    for (unsigned i = 0; i < n; i += 1024) {
        int k = n - i < 1024 ? n - i : 1024;

        olivia_rx_process(&olivia, out, olivia_resamp_process(&olivia_rs, x + i, k, out));
    }
    atomic_store(&olivia_locked, olivia_rx_locked(&olivia));
}

static void olivia_close(void) {
    if (!olivia_up) return;
    olivia_rx_free(&olivia);
    olivia_resamp_free(&olivia_rs);
    olivia_up = false;
}

static void olivia_state(cJSON *r) {
    cJSON_AddBoolToObject(r, "locked", atomic_load(&olivia_locked));
}

/* ---- JTTY ---- */

static void jtty_message(const jtty_rx_msg_t *m) {
    cJSON *row = cJSON_CreateObject();

    if (!row) return;
    cJSON_AddNumberToObject(row, "message_id", m->id);      /* a later row with it replaces it */
    ear_ascii(row, "message", m->text);
    cJSON_AddNumberToObject(row, "snr_db", m->snr);
    cJSON_AddNumberToObject(row, "audio_hz", lroundf(m->freq));
    cJSON_AddBoolToObject(row, "complete", m->complete);
    ear_station(row, m->call, "");
    ear_row(row);
}

static bool jtty_open(const ear_want_t *w, const char **err) {
    jtty_rx_set_range(200.0f, 3000.0f);
    jtty_rx_start(jtty_message);
    return true;
}

static void jtty_feed(const float *x, unsigned n) {
    jtty_rx_put_audio(n, x);
}

static void jtty_close(void) {
    jtty_rx_stop();
}

/* ---- Feld Hell: its columns, for a picture of the text (webserver mcp_picture.py) ---- */

#define HELL_KEPT 2400      /* columns between two answers: over two minutes */

static hell_rx_t       hell;
static pthread_mutex_t hell_lock = PTHREAD_MUTEX_INITIALIZER;
static char            hell_cols[HELL_KEPT * HELL_ROWS + 1];
static size_t          hell_n;

static void hell_column(const uint8_t ink[HELL_ROWS], void *ctx) {
    (void)ctx;
    pthread_mutex_lock(&hell_lock);
    for (int i = 0; i < HELL_ROWS && hell_n < sizeof(hell_cols) - 1; i++)
        hell_cols[hell_n++] = MCP_LEVEL_CHAR(ink[i] * (MCP_LEVELS - 1) / 255);
    pthread_mutex_unlock(&hell_lock);
}

static bool hell_open(const ear_want_t *w, const char **err) {
    memset(&hell, 0, sizeof(hell));
    hell_n = 0;
    return true;
}

static void hell_feed(const float *x, unsigned n) {
    hell_rx_audio(&hell, x, n, hell_column, NULL);
}

static void hell_state(cJSON *r) {
    pthread_mutex_lock(&hell_lock);
    hell_cols[hell_n] = 0;
    cJSON_AddNumberToObject(r, "column_height", HELL_ROWS);
    cJSON_AddStringToObject(r, "columns", hell_cols);
    hell_n = 0;
    pthread_mutex_unlock(&hell_lock);
}

/* ---- NAVTEX and DSC ---- */

#define NAVTEX_CENTRE 1000

static navtex_decoder_t *navtex;
static dsc_rx_t          dsc;

static void navtex_char(int c, void *user) {
    (void)user;
    if (c != '\r') char_heard((char)c);
}

static void dsc_call(const dsc_call_t *c, void *user) {
    cJSON      *row = cJSON_CreateObject();
    const char *country;

    (void)user;
    if (!row) return;
    ear_ascii(row, "category", dsc_cat_name(c));
    ear_ascii(row, "from_mmsi", c->from);
    if ((country = dsc_country(c->from, NULL))) ear_ascii(row, "country", country);
    if (c->to[0]) ear_ascii(row, "to", c->to);
    if (c->dmmsi[0]) ear_ascii(row, "in_distress_mmsi", c->dmmsi);
    if (c->nature >= 0) ear_ascii(row, "nature", dsc_nature_name(c->nature));
    if (c->tc1 >= 0 && dsc_tc_name(c->tc1)[0]) ear_ascii(row, "asks_for", dsc_tc_name(c->tc1));
    if (c->pos[0]) cJSON_AddStringToObject(row, "position", c->pos);
    if (c->utc[0]) ear_ascii(row, "utc", c->utc);
    if (c->freq[0]) ear_ascii(row, "work_on", c->freq);
    cJSON_AddBoolToObject(row, "checked", c->ecc_ok);
    ear_row(row);
}

static void dsc_bit(int mark, void *user) {
    (void)user;
    dsc_rx_bit(&dsc, !mark);        /* the higher tone is B (0) */
}

static bool navtex_open(const ear_want_t *w, const char **err) {
    if (!(navtex = navtex_decoder_create(0))) return false;
    navtex_decoder_set_char_callback(navtex, navtex_char, NULL);
    return true;
}

static bool dsc_open(const ear_want_t *w, const char **err) {
    if (!(navtex = navtex_decoder_create(0))) return false;
    dsc_rx_init(&dsc, dsc_call, NULL);
    navtex_decoder_set_bit_callback(navtex, dsc_bit, NULL);
    return true;
}

static void navtex_feed(const float *x, unsigned n) {
    navtex_decoder_process(navtex, x, n);
}

static void navtex_close(void) {
    if (navtex) navtex_decoder_destroy(navtex);
    navtex = NULL;
}

/* ---- ALE: who sounds and who calls whom ---- */

static ale_rx_t    *ale;
static ale_reader_t ale_reader;
static atomic_uint  ale_words;

static void ale_frame_heard(void) {
    ale_reader_t *f   = &ale_reader;
    cJSON        *row = cJSON_CreateObject(), *to;
    uint8_t       sinad, ber;

    if (!row) return;
    ale_read_quality(f, &sinad, &ber);
    ear_ascii(row, "what", f->called ? "call" : f->over ? "end of a link" : "sound");
    if (f->have_from) ear_ascii(row, "from", f->from);
    if (f->to_n && (to = cJSON_AddArrayToObject(row, "to")))
        for (int i = 0; i < f->to_n; i++) cJSON_AddItemToArray(to, cJSON_CreateString(f->to[i]));
    if (f->message) cJSON_AddBoolToObject(row, "carries_a_message", true);
    if (sinad <= 30) cJSON_AddNumberToObject(row, "sinad_db", sinad);
    ear_row(row);
}

static void ale_got(ale_read_t r) {
    if (r == ALE_READ_DONE) ale_frame_heard();
    if (r == ALE_READ_DONE || r == ALE_READ_BROKEN) ale_read_start(&ale_reader);
}

static void ale_heard(const ale_heard_t *h, void *ctx) {
    ale_read_t r;

    (void)ctx;
    if (h->type == ALE_HEARD_TONES) return;
    if (h->type == ALE_HEARD_GAP) {
        ale_got(ale_read_gap(&ale_reader, h->tones));
        return;
    }
    atomic_fetch_add(&ale_words, 1);
    if (h->fresh) ale_read_start(&ale_reader);
    r = ale_read_word(&ale_reader, h->word, h->votes, h->noise);
    if (r == ALE_READ_DONE) {       /* the word begins the next frame: the one before ended with the last */
        ale_got(r);
        r = ale_read_word(&ale_reader, h->word, h->votes, h->noise);
    }
    ale_got(r);
}

static bool ear_ale_open(const ear_want_t *w, const char **err) {
    ale_read_start(&ale_reader);
    atomic_store(&ale_words, 0);
    return (ale = ale_rx_new(ale_heard, NULL)) != NULL;
}

static void ear_ale_feed(const float *x, unsigned n) {
    ale_rx_put(ale, x, n);
}

static void ear_ale_close(void) {
    if (ale) ale_rx_free(ale);
    ale = NULL;
}

static void ear_ale_state(cJSON *r) {
    cJSON_AddNumberToObject(r, "words", atomic_load(&ale_words));
}

/* ---- HFDL: aircraft ---- */

#define DUMPHFDL "/usr/bin/dumphfdl"

static hfdl_data_t *planes;

static void hfdl_line(const char *line) {
    unsigned before = planes->messages;
    int      tracks = planes->count;

    hfdl_parse(planes, dial_hz, line, time(NULL));
    if (planes->messages != before) {
        cJSON *row = cJSON_CreateObject();

        if (row) ear_ascii(row, "message", planes->log[before % HFDL_HISTORY]);
        ear_row(row);
    }
    (void)tracks;
}

static bool ear_hfdl_open(const ear_want_t *w, const char **err) {
    if (access(DUMPHFDL, X_OK)) {
        *err = "This radio has no HFDL decoder";
        return false;
    }
    if (w->hz % 1000) {
        *err = "HFDL channels are whole kHz";
        return false;
    }
    if (!(planes = calloc(1, sizeof(*planes)))) return false;
    return hfdl_start(DUMPHFDL, w->hz);
}

static void ear_hfdl_feed(const float *x, unsigned n) {
    hfdl_feed(x, n);
}

static void ear_hfdl_tick(void) {
    hfdl_expire(planes, time(NULL));
    hfdl_read(hfdl_line);
}

static void ear_hfdl_state(cJSON *r) {
    cJSON *list;

    cJSON_AddNumberToObject(r, "frames", planes->frames);
    if (!(list = cJSON_AddArrayToObject(r, "aircraft"))) return;
    for (int i = 0; i < planes->count; i++) {
        cJSON *a = cJSON_CreateObject();

        if (!a) return;
        cJSON_AddItemToArray(list, a);
        ear_ascii(a, "name", planes->tracks[i].name);
        cJSON_AddNumberToObject(a, "lat", round(planes->tracks[i].lat * 1000.0) / 1000.0);
        cJSON_AddNumberToObject(a, "lon", round(planes->tracks[i].lon * 1000.0) / 1000.0);
        cJSON_AddNumberToObject(a, "seconds_ago", difftime(time(NULL), planes->tracks[i].seen));
    }
}

static void ear_hfdl_close(void) {
    hfdl_stop();
    free(planes);
    planes = NULL;
}

/* ---- RADE: who is there, not what they say ---- */

static uint32_t rade_overs;
static bool     rade_sync;

static bool rade_open_rx(const ear_want_t *w, const char **err) {
    if (!freedv_rx_available()) {
        *err = "This radio has no RADE decoder";
        return false;
    }
    rade_overs = 0;
    rade_sync  = false;
    return freedv_rx_start();
}

static void rade_feed(const float *x, unsigned n) {
    freedv_rx_put_audio(n, x);
}

static void rade_tick(void) {
    freedv_rx_stats_t s;
    cJSON            *row;

    freedv_rx_get_stats(&s);
    if (s.sync == rade_sync && s.eoo_count == rade_overs) return;
    if ((row = cJSON_CreateObject())) {
        ear_ascii(row, "what", s.eoo_count != rade_overs ? "end of an over" : s.sync ? "a signal" : "gone");
        if (s.sync) {
            cJSON_AddNumberToObject(row, "snr_db", lroundf(s.snr_db));
            cJSON_AddNumberToObject(row, "off_hz", lroundf(s.foff_hz));
        }
        if (s.eoo_count != rade_overs) ear_station(row, s.callsign, "");
        ear_row(row);
    }
    rade_sync  = s.sync;
    rade_overs = s.eoo_count;
}

static void rade_state(cJSON *r) {
    cJSON_AddBoolToObject(r, "signal", rade_sync);
}

static void rade_close_rx(void) {
    freedv_rx_stop();
}

/* ---- SSTV: the header found, the picture recorded, decoded on a thread and saved for the app's gallery ---- */

#define SSTV_RING  (2 * SSTV_RATE)      /* before a header */
#define SSTV_VIS_N SSTV_RATE            /* where one is looked for */
#define SSTV_EVERY (SSTV_RATE / 20)
#define SSTV_HITS  8                    /* line syncs less than that: the header was noise */

typedef struct {
    unsigned           of;
    const sstv_mode_info_t *mode;
    float             *x;
    long               n;
    uint32_t           hits;
} sstv_job_t;

static float                  *sstv_ring, *sstv_win, *sstv_rec;
static size_t                  sstv_at, sstv_len, sstv_since;
static long                    sstv_n, sstv_want;
static const sstv_mode_info_t *sstv_now;
static sstv_sync_t             sstv_sync;
static _Atomic(sstv_job_t *)   sstv_done;       /* a recording over, for the LVGL thread to have it decoded */
static atomic_int              sstv_pct;

/* The time in the name of a picture, local as the apps' */
static void stamp(char *out, size_t size, const char *form) {
    time_t    now = time(NULL);
    struct tm tm;

    localtime_r(&now, &tm);
    strftime(out, size, form, &tm);
}

static void *sstv_thread(void *arg) {
    sstv_job_t *j    = arg;
    uint8_t    *rgb  = calloc(1, SSTV_MAX_W * SSTV_MAX_H * 3);
    int         rows = rgb && j->hits >= SSTV_HITS ? sstv_decode(j->x, j->n, j->mode->mode, rgb) : 0;
    char        name[48], path[96];
    cJSON      *row = cJSON_CreateObject();

    stamp(name, sizeof(name), "sstv-%Y%m%d-%H%M%S.png");
    snprintf(path, sizeof(path), SSTV_DIR "/%s", name);
    if (rows > 0) mkdir(SSTV_DIR, 0775);
    if (row && rows > 0 && sstv_png_write(path, rgb, j->mode->width, j->mode->height)) {
        ear_ascii(row, "picture", path);
        ear_ascii(row, "sstv_mode", j->mode->name);
        cJSON_AddNumberToObject(row, "width", j->mode->width);
        cJSON_AddNumberToObject(row, "height", j->mode->height);
        cJSON_AddNumberToObject(row, "lines", rows);
        row_of(j->of, row);
    } else {
        cJSON_Delete(row);
    }
    free(rgb);
    free(j->x);
    free(j);
    atomic_fetch_sub(&working, 1);
    return NULL;
}

static bool sstv_open(const ear_want_t *w, const char **err) {
    sstv_ring = malloc(SSTV_RING * sizeof(float));
    sstv_win  = malloc(SSTV_VIS_N * sizeof(float));
    sstv_rec  = NULL;
    sstv_now  = NULL;
    sstv_at = sstv_len = sstv_since = 0;
    atomic_store(&sstv_pct, 0);
    return sstv_ring && sstv_win;
}

static void sstv_over(void) {
    sstv_job_t *j = calloc(1, sizeof(*j));

    if (j) {
        j->of   = atomic_load(&session);
        j->mode = sstv_now;
        j->x    = sstv_rec;
        j->n    = sstv_n;
        j->hits = sstv_sync.st.hits;
        if ((j = atomic_exchange(&sstv_done, j))) free(j->x);
    } else {
        free(sstv_rec);
    }
    free(j);
    sstv_rec = NULL;
    sstv_now = NULL;
    atomic_store(&sstv_pct, 0);
}

static void sstv_header(void) {
    size_t     from = (sstv_at + SSTV_RING - SSTV_VIS_N) % SSTV_RING;
    sstv_vis_t v;

    for (size_t i = 0; i < SSTV_VIS_N; i++) sstv_win[i] = sstv_ring[(from + i) % SSTV_RING];
    if (!sstv_vis_find(sstv_win, SSTV_VIS_N, &v)) return;
    /* A header in the middle of a picture is noise, or the one before was: the lines tell */
    if (sstv_now && sstv_sync.st.hits >= SSTV_HITS && sstv_sync.st.state == SSTV_SYNC_LOCKED) return;
    free(sstv_rec);
    sstv_now  = sstv_mode_info(v.mode);
    sstv_want = (long)((sstv_now->capture_s + 2.0f) * SSTV_RATE);
    if (!(sstv_rec = malloc(sstv_want * sizeof(float)))) {
        sstv_now = NULL;
        return;
    }
    from = (sstv_at + SSTV_RING - sstv_len) % SSTV_RING;
    for (sstv_n = 0; sstv_n < (long)sstv_len; sstv_n++) sstv_rec[sstv_n] = sstv_ring[(from + sstv_n) % SSTV_RING];
    sstv_sync_init(&sstv_sync, v.mode);
    sstv_sync_feed(&sstv_sync, sstv_rec, sstv_n);
    sstv_len = 0;       /* the next one in new audio only */
}

static void sstv_feed(const float *x, unsigned n) {
    if (sstv_now) {
        long k = sstv_want - sstv_n < (long)n ? sstv_want - sstv_n : (long)n;

        memcpy(sstv_rec + sstv_n, x, k * sizeof(float));
        sstv_n += k;
        sstv_sync_feed(&sstv_sync, x, k);
        atomic_store(&sstv_pct, (int)(sstv_n * 100L / sstv_want));
        if (sstv_n >= sstv_want) sstv_over();
    }
    for (unsigned i = 0; i < n; i++) {
        sstv_ring[sstv_at] = x[i];
        sstv_at            = (sstv_at + 1) % SSTV_RING;
        if (sstv_len < SSTV_RING) sstv_len++;
    }
    if ((sstv_since += n) >= SSTV_EVERY && sstv_len >= SSTV_VIS_N) {
        sstv_since = 0;
        sstv_header();
    }
}

static void sstv_tick(void) {
    sstv_job_t *j = atomic_exchange(&sstv_done, NULL);

    if (j && !work(sstv_thread, j)) {
        free(j->x);
        free(j);
    }
}

static void sstv_state(cJSON *r) {
    int pct = atomic_load(&sstv_pct);

    work_state(r);
    cJSON_AddBoolToObject(r, "receiving", pct > 0);
    if (pct > 0) cJSON_AddNumberToObject(r, "received_pct", pct);
}

static void sstv_close(void) {
    sstv_job_t *j = atomic_exchange(&sstv_done, NULL);

    if (j) free(j->x);
    free(j);
    free(sstv_ring);
    free(sstv_win);
    free(sstv_rec);
    sstv_ring = sstv_win = sstv_rec = NULL;
    sstv_now = NULL;
}

/* ---- WeFax: a chart going on is taken from where it is, the next from its start tone ---- */

#define FAX_GROW  200
#define FAX_ROWS  3000      /* 25 minutes */
#define FAX_LEAST 120       /* a minute: less is no picture */

typedef struct {
    unsigned of;
    uint8_t *img;
    unsigned rows;
    bool     no_stop;
} fax_job_t;

static wefax_decoder_t *fax;
static pthread_mutex_t  fax_lock = PTHREAD_MUTEX_INITIALIZER;
static uint8_t         *fax_img;
static unsigned         fax_rows, fax_room;
static uint32_t         fax_gen;

/* Kept when it looks like a chart, so a night of noise leaves no pictures on the card */
static void *fax_thread(void *arg) {
    fax_job_t *j = arg;
    int        q = (int)lroundf(wefax_quality(j->img, WEFAX_WIDTH, j->rows, j->no_stop, NULL)), tilt = 0;
    char       name[96], path[160];
    time_t     now = time(NULL);
    struct tm  tm;
    cJSON     *row = cJSON_CreateObject();

    if (q >= 60) wefax_auto_tilt(j->img, WEFAX_WIDTH, j->rows, &tilt);
    localtime_r(&now, &tm);
    wefax_plan_file_name(name, sizeof(name), &tm, "", q);
    snprintf(path, sizeof(path), WEFAX_DIR "/%s", name);
    if (q >= 25) {
        mkdir(WEFAX_DIR, 0775);
        if (wefax_png_write_fixed(path, j->img, WEFAX_WIDTH, j->rows, 0, tilt)) {
            ear_ascii(row, "picture", path);
            wefax_preview_make(WEFAX_DIR, name);
        }
    }
    cJSON_AddNumberToObject(row, "quality", q);
    cJSON_AddNumberToObject(row, "width", WEFAX_WIDTH);
    cJSON_AddNumberToObject(row, "lines", j->rows);
    cJSON_AddBoolToObject(row, "whole", !j->no_stop);
    row_of(j->of, row);
    free(j->img);
    free(j);
    atomic_fetch_sub(&working, 1);
    return NULL;
}

/* fax_lock held */
static void fax_over(bool no_stop) {
    fax_job_t *j = fax_rows >= FAX_LEAST ? calloc(1, sizeof(*j)) : NULL;

    if (j) {
        j->of      = atomic_load(&session);
        j->img     = fax_img;
        j->rows    = fax_rows;
        j->no_stop = no_stop;
        if (!work(fax_thread, j)) {
            free(j->img);
            free(j);
        }
    } else {
        free(fax_img);
    }
    fax_img  = NULL;
    fax_rows = fax_room = 0;
}

static void fax_row(const uint8_t *row, unsigned width, unsigned number, void *user) {
    (void)number;
    (void)user;
    if (width != WEFAX_WIDTH || !wefax_decoder_auto_fax_confirmed(fax) || fax_rows >= FAX_ROWS) return;
    if (fax_rows == fax_room) {
        uint8_t *more = realloc(fax_img, (size_t)(fax_room + FAX_GROW) * WEFAX_WIDTH);

        if (!more) return;
        fax_img = more;
        fax_room += FAX_GROW;
    }
    memcpy(fax_img + (size_t)fax_rows++ * WEFAX_WIDTH, row, WEFAX_WIDTH);
}

static bool fax_open(const ear_want_t *w, const char **err) {
    if (!(fax = wefax_decoder_create())) return false;
    fax_img  = NULL;
    fax_rows = fax_room = 0;
    wefax_decoder_set_row_callback(fax, fax_row, NULL);
    wefax_decoder_set_mode(fax, WEFAX_MODE_AUTO);
    wefax_decoder_auto_join(fax);
    fax_gen = wefax_decoder_auto_start_generation(fax);
    return true;
}

static void fax_feed(const float *x, unsigned n) {
    pthread_mutex_lock(&fax_lock);
    wefax_decoder_process(fax, x, n);
    if (wefax_decoder_auto_stop_detected(fax)) {
        fax_over(false);
        wefax_decoder_set_mode(fax, WEFAX_MODE_AUTO);
    } else if (wefax_decoder_auto_start_generation(fax) != fax_gen || fax_rows >= FAX_ROWS) {
        fax_over(true);         /* another chart's start: the end of the one before was not heard */
    }
    fax_gen = wefax_decoder_auto_start_generation(fax);
    pthread_mutex_unlock(&fax_lock);
}

static void fax_state(cJSON *r) {
    pthread_mutex_lock(&fax_lock);
    work_state(r);
    cJSON_AddBoolToObject(r, "receiving", fax_rows > 0);
    cJSON_AddNumberToObject(r, "lines", fax_rows);
    pthread_mutex_unlock(&fax_lock);
}

static void fax_close(void) {
    if (fax) wefax_decoder_destroy(fax);
    fax = NULL;
    fax_over(true);
}

/* ---- A signal measured, and its waterfall ---- */

typedef struct {
    unsigned of;
    float   *x;
    size_t   n;
} signal_job_t;

static float          *sig;
static size_t          sig_n, sig_want;
static atomic_int      sig_pct;
static atomic_bool     sig_full;

static void *signal_thread(void *arg) {
    signal_job_t *j   = arg;
    cJSON        *row = mcp_signal_measure(j->x, j->n, EAR_RATE, EAR_SIGNAL_LOW, EAR_SIGNAL_HIGH);

    if (row) row_of(j->of, row);
    free(j->x);
    free(j);
    atomic_fetch_sub(&working, 1);
    return NULL;
}

static bool signal_open(const ear_want_t *w, const char **err) {
    sig_n    = 0;
    sig_want = (size_t)w->seconds * EAR_RATE;
    atomic_store(&sig_pct, 0);
    atomic_store(&sig_full, false);
    return (sig = malloc(sig_want * sizeof(float))) != NULL;
}

static void signal_feed(const float *x, unsigned n) {
    size_t k = sig_want - sig_n < n ? sig_want - sig_n : n;

    if (!k) return;
    memcpy(sig + sig_n, x, k * sizeof(float));
    sig_n += k;
    atomic_store(&sig_pct, (int)(sig_n * 100 / sig_want));
    if (sig_n == sig_want) atomic_store(&sig_full, true);
}

static void signal_tick(void) {
    signal_job_t *j;

    if (!atomic_exchange(&sig_full, false) || !(j = calloc(1, sizeof(*j)))) return;
    j->of = atomic_load(&session);
    j->n  = sig_n;
    if ((j->x = malloc(sig_n * sizeof(float)))) {
        memcpy(j->x, sig, sig_n * sizeof(float));       /* sig is full: the audio thread writes no more */
        if (work(signal_thread, j)) return;
    }
    free(j->x);
    free(j);
}

static void signal_state(cJSON *r) {
    work_state(r);
    cJSON_AddNumberToObject(r, "received_pct", atomic_load(&sig_pct));
}

static void signal_close(void) {
    free(sig);
    sig = NULL;
}

/* ---- The NCDXF beacons: one band of them, each slot scored as the Propagation app does ---- */

static int      bcn_band;
static uint32_t bcn_seq;
static time_t   bcn_told;       /* the last slot that made a row */

static bool beacons_open(const ear_want_t *w, const char **err) {
    if ((bcn_band = beacon_band_at(dial_hz)) < 0) {
        *err = "No beacons on that frequency";
        return false;
    }
    if (!w->again) beacons_reset();
    beacons_retune((int64_t)(now_s() * 1000.0));
    bcn_told = time(NULL) / 10 * 10;        /* what was before is not this session's */
    return true;
}

static void beacons_tick(void) {
    time_t                slot = time(NULL) / 10 * 10 - 10;
    int                   i    = beacon_on(bcn_band, slot);
    const beacon_heard_t *h;
    cJSON                *row;

    if (meter_seq() != bcn_seq) {
        bcn_seq = meter_seq();
        beacons_sample((int64_t)(now_s() * 1000.0), bcn_band, meter_get_db());
    }
    if (slot <= bcn_told || i < 0) return;
    h = beacons_heard(i, bcn_band);
    if (h->snr == BEACON_NONE || h->when != slot || !(row = cJSON_CreateObject())) return;
    bcn_told = slot;
    cJSON_AddNumberToObject(row, "at", slot);
    ear_ascii(row, "beacon", beacons[i].call);
    ear_ascii(row, "where", beacons[i].where);
    ear_ascii(row, "band", beacon_band_name[bcn_band]);
    cJSON_AddBoolToObject(row, "heard", h->heard);
    if (h->heard) {
        cJSON_AddNumberToObject(row, "snr_db", h->snr);
        ear_ascii(row, "down_to", beacon_power_heard(h->snr));
    }
    ear_station(row, "", beacons[i].grid);
    ear_row(row);
}

/* ---- Recordings, in the radio's own folder of them: the Recorder window and the web Gallery play and delete them ----
 * record: the recorder itself, what the operator would hear. record-signal: the audio as it comes, with the filter
 * wide open and nothing taken away, for a program to decode or measure */

static char record_name[64];
static char recorder_name[32];

static SNDFILE        *wav;             /* under wav_lock, as the next */
static bool            wav_failed;
static pthread_mutex_t wav_lock = PTHREAD_MUTEX_INITIALIZER;
static atomic_bool     wav_on;

static void record_named(const ear_want_t *w, const char *kind) {
    int32_t mode = cparam_i_get(cfg_cur_mode);
    size_t  n;

    stamp(record_name, sizeof(record_name), "mcp-%Y%m%d-%H%M%S");
    n = strlen(record_name);
    snprintf(record_name + n, sizeof(record_name) - n, "-%dkHz-%s.%s", (int)((w->hz + 500) / 1000),
             mcp_radio_mode_name(mode) ? mcp_radio_mode_name(mode) : "", kind);
}

static bool record_open(const ear_want_t *w, const char **err) {
    if (recorder_is_on()) {
        *err = "The recorder is on already";
        return false;
    }
    record_named(w, "mp3");
    stamp(recorder_name, sizeof(recorder_name), "REC_%Y%m%d_%H%M%S.mp3");   /* as recorder.c names it */
    recorder_set_on(true);
    if (!recorder_is_on()) *err = "The recorder could not write to the card";
    return recorder_is_on();
}

static void record_close(void) {
    char from[128], to[128];

    recorder_set_on(false);
    snprintf(from, sizeof(from), "%s/%s", recorder_path, recorder_name);
    snprintf(to, sizeof(to), "%s/%s", recorder_path, record_name);
    if (rename(from, to)) snprintf(record_name, sizeof(record_name), "%s", recorder_name);
}

static void record_state(cJSON *r) {
    cJSON_AddStringToObject(r, "file", record_name);
    cJSON_AddBoolToObject(r, "recording", recorder_is_on());
}

static bool wav_open(const ear_want_t *w, const char **err) {
    SF_INFO info = {.samplerate = AUDIO_CAPTURE_RATE, .channels = 1, .format = SF_FORMAT_WAV | SF_FORMAT_PCM_16};
    char    path[128];

    record_named(w, "wav");
    snprintf(path, sizeof(path), "%s/%s", recorder_path, record_name);
    wav_failed = false;
    if (!(wav = sf_open(path, SFM_WRITE, &info))) *err = "The file could not be written to the card";
    atomic_store(&wav_on, wav != NULL);
    return wav != NULL;
}

/* Audio thread, as recorder_put_audio_samples() */
void mcp_ear_put_raw(size_t n, const int16_t *x) {
    if (!atomic_load(&wav_on)) return;
    pthread_mutex_lock(&wav_lock);
    if (wav && !wav_failed) wav_failed = sf_write_short(wav, x, n) != (sf_count_t)n;
    pthread_mutex_unlock(&wav_lock);
}

static void wav_close(void) {
    atomic_store(&wav_on, false);
    pthread_mutex_lock(&wav_lock);
    if (wav) sf_close(wav);
    wav = NULL;
    pthread_mutex_unlock(&wav_lock);
}

static void wav_state(cJSON *r) {
    pthread_mutex_lock(&wav_lock);
    cJSON_AddStringToObject(r, "file", record_name);
    cJSON_AddBoolToObject(r, "recording", wav && !wav_failed);
    pthread_mutex_unlock(&wav_lock);
}

/* ---- all of them ---- */

#define DIGI radio_mode_usb_dig

static const ear_mode_t modes[] = {
    {"ft8", DIGI, 100, 3100, 0, ft8_open, ftx_feed, ftx_close, NULL, NULL},
    {"ft4", DIGI, 100, 3100, 0, ft4_open, ftx_feed, ftx_close, NULL, NULL},
    {"ft2", DIGI, 100, 3100, 0, ft2_open, ftx_feed, ftx_close, NULL, NULL},
    {"js8", DIGI, 200, 3000, 0, js8_open, js8_feed, js8_close, NULL, NULL},
    {"wspr", DIGI, 1200, 1800, 0, wspr_open, wspr_feed, wspr_close, wspr_tick, wspr_state},
    {"cw", radio_mode_cw, -250, 0, 0, ear_cw_open, NULL, ear_cw_close, NULL, ear_cw_state},
    {"morse", DIGI, MORSE_LOW - 50, MORSE_HIGH + 100, 0, morse_open, mcp_morse_feed, mcp_morse_close, NULL, morse_state},
    {"rtty", DIGI, 200, 3000, -1, ear_rtty_open, ear_rtty_feed, ear_rtty_close, NULL, NULL},
    {"psk31", DIGI, 700, 1300, PSK_CENTRE, psk31_open, psk_feed, psk_close, NULL, psk_state},
    {"psk63", DIGI, 700, 1300, PSK_CENTRE, psk63_open, psk_feed, psk_close, NULL, psk_state},
    {"olivia", DIGI, 200, 2900, OLIVIA_CENTRE, olivia_open, olivia_feed, olivia_close, NULL, olivia_state},
    {"jtty", DIGI, 200, 3000, 0, jtty_open, jtty_feed, jtty_close, NULL, NULL},
    {"hell", DIGI, 1200, 1800, HELL_TONE_HZ, hell_open, hell_feed, NULL, NULL, hell_state},
    {"navtex", DIGI, 700, 1300, NAVTEX_CENTRE, navtex_open, navtex_feed, navtex_close, NULL, NULL},
    {"dsc", DIGI, 700, 1300, NAVTEX_CENTRE, dsc_open, navtex_feed, navtex_close, NULL, NULL},
    {"ale", radio_mode_usb, 300, 3000, 0, ear_ale_open, ear_ale_feed, ear_ale_close, NULL, ear_ale_state},
    {"hfdl", radio_mode_usb, 200, 2900, 0, ear_hfdl_open, ear_hfdl_feed, ear_hfdl_close, ear_hfdl_tick, ear_hfdl_state},
    {"rade", DIGI, 300, 2900, 0, rade_open_rx, rade_feed, rade_close_rx, rade_tick, rade_state},
    {"sstv", radio_mode_usb, 300, 2900, 0, sstv_open, sstv_feed, sstv_close, sstv_tick, sstv_state},
    {"sstv-lsb", radio_mode_lsb, 300, 2900, 0, sstv_open, sstv_feed, sstv_close, sstv_tick, sstv_state},
    {"wefax", radio_mode_usb, 500, 2600, WEFAX_CENTER_HZ, fax_open, fax_feed, fax_close, NULL, fax_state},
    {"signal", DIGI, EAR_SIGNAL_LOW, EAR_SIGNAL_HIGH, EAR_SIGNAL_CENTRE, signal_open, signal_feed, signal_close,
     signal_tick, signal_state},
    {"beacons", radio_mode_cw, -250, 0, 0, beacons_open, NULL, NULL, beacons_tick, NULL},
    {"record", EAR_MODE_ASKED, 0, 0, 0, record_open, NULL, record_close, NULL, record_state},
    {"record-signal", EAR_MODE_ASKED, 0, 6000, 0, wav_open, NULL, wav_close, NULL, wav_state},
};

const ear_mode_t *ear_mode_find(const char *name) {
    for (size_t i = 0; i < sizeof(modes) / sizeof(modes[0]); i++)
        if (!strcmp(modes[i].name, name)) return &modes[i];
    return NULL;
}

int ear_mode_centre(const ear_mode_t *m) {
    return m->centre < 0 ? params.rtty_center : m->centre;
}

void ear_mode_session(int32_t dial) {
    dial_hz = dial;
    atomic_fetch_add(&session, 1);
}
