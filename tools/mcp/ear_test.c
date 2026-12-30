/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  OpenX6X00 - The decoders of a listening job (mcp_ear_modes.c), each on a signal the radio's own encoders made: in the
 *  whole host GUI's code, without its window, its radio and its sound card (ear_test.py links it and runs a case each).
 *  The clock is the audio's: a slot or a minute of it takes less than that
 */

#include "mcp_ear_modes.h"

#include "ale_tx.h"
#include "audio.h"
#include "cfg/cfg_api.h"
#include "cw.h"
#include "feld_hell.h"
#include "ft8/ft2.h"
#include "ft8/gfsk.h"
#include "ft8/msg_encode.h"
#include "gui_wake.h"
#include "js8/js8_transmit.h"
#include "jtty.h"
#include "jtty_tx.h"
#include "mcp_ear.h"
#include "olivia_tx.h"
#include "params/db.h"
#include "params/params.h"
#include "psk_tx.h"
#include "rtty.h"
#include "rtty_tx.h"
#include "scheduler.h"
#include "sstv/sstv_tx.h"
#include "tx_player.h"
#include "wefax/encoder.h"
#include "wspr/wspr.h"

#include <assert.h>
#include <ft8lib/encode.h>
#include <liquid/liquid.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define RATE AUDIO_PLAY_RATE

/* ---- the signal, as a sound card would play it ---- */

static int16_t *tape;
static size_t   tape_n, tape_room;

static void put(const int16_t *x, size_t n) {
    if (tape_n + n > tape_room) {
        tape_room = (tape_n + n) * 2;
        tape      = realloc(tape, tape_room * sizeof(*tape));
        assert(tape);
    }
    if (x) memcpy(tape + tape_n, x, n * sizeof(*x));
    else memset(tape + tape_n, 0, n * sizeof(*x));
    tape_n += n;
}

static void quiet(float seconds) { put(NULL, (size_t)(seconds * RATE)); }

static void fill_from(tx_fill_fn_t fill, void *ctx) {
    int16_t block[2048];

    for (size_t n; (n = fill(block, 2048, ctx)) > 0;) put(block, n);
}

/* The apps' transmissions come here instead of to the radio */
bool __wrap_tx_player_stream(tx_fill_fn_t fill, void *ctx, int32_t hz, float gain, tx_abort_fn_t abort, void *arg) {
    fill_from(fill, ctx);
    return true;
}

float __wrap_tx_player_base_gain_offset(void) { return 0; }

static void tone(float hz, float seconds, float amp) {
    static double phase;

    for (size_t n = (size_t)(seconds * RATE); n > 0; n--) {
        int16_t v = (int16_t)(amp * sin(phase));

        phase += 2 * M_PI * hz / RATE;
        put(&v, 1);
    }
}

/* ---- the clock: a slot begins at 0 ---- */

static bool             own_clock;
static _Atomic uint64_t played;         /* samples */

#define EPOCH 1800000000                /* a whole hour */

int    __real_clock_gettime(clockid_t id, struct timespec *t);
time_t __real_time(time_t *t);

int __wrap_clock_gettime(clockid_t id, struct timespec *t) {
    uint64_t n = atomic_load(&played);

    if (!own_clock || id != CLOCK_REALTIME) return __real_clock_gettime(id, t);
    *t = (struct timespec){EPOCH + n / RATE, n % RATE * 1000000000ULL / RATE};
    return 0;
}

time_t __wrap_time(time_t *t) {
    time_t now = own_clock ? (time_t)(EPOCH + atomic_load(&played) / RATE) : __real_time(NULL);

    if (t) *t = now;
    return now;
}

/* ---- what was heard ---- */

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static char            heard[1 << 20];
static size_t          heard_n;
static atomic_int      rows;

static void note(const char *s) {
    size_t n = strlen(s);

    pthread_mutex_lock(&lock);
    assert(heard_n + n < sizeof(heard));
    memcpy(heard + heard_n, s, n + 1);
    heard_n += n;
    pthread_mutex_unlock(&lock);
}

void __wrap_ear_row(cJSON *row) {
    char *s = cJSON_PrintUnformatted(row);

    note(s);
    note("\n");
    free(s);
    cJSON_Delete(row);
    atomic_fetch_add(&rows, 1);
}

void __wrap_ear_text(const char *s) { note(s); }

/* ---- the signals ---- */

static void ftx(int proto) {
    static const struct {
        float       hz;
        const char *text;
    } said[] = {{800, "CQ EA5XYZ IM98"}, {1500, "M7TKE DL1ABC -12"}, {2300, "CQ JA1ABC PM95"}};
    bool     eight  = proto == FTX_PROTOCOL_FT8;
    float    period = eight ? FT8_SYMBOL_PERIOD : proto == FTX_PROTOCOL_FT4 ? FT4_SYMBOL_PERIOD : FT2_SYMBOL_PERIOD;
    size_t   slot   = (size_t)(ftx_slot_time(proto) * RATE), lead = RATE / 2;
    int16_t *sum    = calloc(slot, sizeof(*sum));

    for (int i = 0; i < 3; i++) {
        ftx_message_t m;
        uint8_t       tones[200];
        uint32_t      n = 0;
        int16_t      *x;

        assert(ftx_encode_text(&m, NULL, said[i].text) == FTX_MESSAGE_RC_OK);
        if (eight) ft8_encode(m.payload, tones);
        else ft4_encode(m.payload, tones);
        x = gfsk_synth(tones, eight ? FT8_NN : FT4_NN, said[i].hz, eight ? 2.0f : 1.0f, period, RATE, &n);
        if (proto == FTX_PROTOCOL_FT2) lead = RATE / 10;
        for (uint32_t k = 0; k < n && lead + k < slot; k++) sum[lead + k] += x[k] / 8;
        free(x);
    }
    put(sum, slot);
    free(sum);
    quiet(ftx_slot_time(proto) * 1.5f);
}

static void wspr(void) {
    uint8_t s[WSPR_SYMBOLS];

    assert(wspr_encode("DL1ABC", "JO62", 30, s));
    quiet(1);
    for (int i = 0; i < WSPR_SYMBOLS; i++) tone((float)(1500 + s[i] * WSPR_TONE_HZ), (float)WSPR_SYMBOL_S, 3000);
    quiet(130 - tape_n / (float)RATE);
}

static void morse(const char *text, float hz, int wpm) {
    static const char *const code[] = {
        ['A'] = ".-",   ['B'] = "-...", ['C'] = "-.-.", ['D'] = "-..",   ['E'] = ".",     ['K'] = "-.-",
        ['L'] = ".-..", ['M'] = "--",   ['Q'] = "--.-", ['T'] = "-",     ['1'] = ".----", ['7'] = "--..."};
    float dot = 1.2f / wpm;

    for (; *text; text++) {
        for (const char *c = *text == ' ' ? "" : code[(int)*text]; *c; c++) {
            tone(hz, *c == '.' ? dot : 3 * dot, 6000);
            quiet(dot);
        }
        quiet(*text == ' ' ? 4 * dot : 2 * dot);
    }
}

static int next_char(void *ctx) {
    const char **p = ctx;

    return **p ? *(*p)++ : -1;
}

static void rtty(void) {
    static rtty_tx_t t;
    const char      *text = "\nCQ CQ DE EA5XYZ EA5XYZ PSE K\n";
    rtty_tx_cfg_t    cfg  = {.rate = RATE, .baud = 45.45f};

    rtty_tones(params.rtty_center, 170, true, &cfg.mark_hz, &cfg.space_hz);
    rtty_tx_start(&t, &cfg, next_char, NULL, &text);
    fill_from(rtty_tx_fill, &t);
}

static void olivia_said(olivia_mode_t mode) {
    olivia_tx_set_mode(mode);
    olivia_tx_set_center(1500);
    assert(olivia_tx_send("CQ CQ DE EA5XYZ EA5XYZ"));
    while (olivia_tx_is_on()) usleep(10000);
}

static void psk(float baud) {
    psk_tx_set_baud(baud);
    assert(psk_tx_send("CQ CQ de EA5XYZ EA5XYZ pse k"));
    while (psk_tx_is_on()) usleep(10000);
}

static void jtty(void) {
    char canon[81];

    jtty_tx_set_freq(1500);
    assert(jtty_tx_send("CQ TEST EA5XYZ", JTTY_PROFILE_RTTY, canon));
    printf("sent: %s\n", canon);
    while (jtty_tx_is_on()) usleep(10000);
}

static void hell(void) {
    static uint16_t columns[4096];
    hell_tx_t       t = {.columns = columns, .count = hell_encode("CQ DE EA5XYZ", columns, 4096)};

    assert(t.count);
    fill_from(hell_tx_fill, &t);
}

/* SITOR-B: each character sent twice, the second time four characters later, 100 baud, 170 Hz */
static void navtex(void) {
    static const struct { uint8_t code; char c; } table[] = {
        {0x17, 'J'}, {0x1b, 'F'}, {0x1d, 'C'}, {0x1e, 'K'}, {0x27, 'W'}, {0x2b, 'Y'}, {0x2d, 'P'}, {0x2e, 'Q'},
        {0x35, 'G'}, {0x39, 'M'}, {0x3a, 'X'}, {0x3c, 'V'}, {0x47, 'A'}, {0x4b, 'S'}, {0x4d, 'I'}, {0x4e, 'U'},
        {0x53, 'D'}, {0x55, 'R'}, {0x56, 'E'}, {0x59, 'N'}, {0x5c, ' '}, {0x63, 'Z'}, {0x65, 'L'}, {0x69, 'H'},
        {0x6c, '\n'}, {0x71, 'O'}, {0x72, 'B'}, {0x74, 'T'}, {0x78, '\r'}};
    static const char text[] = "ZCZC GALE WARNING HUMBER\r\nNNNN\r\n";
    uint8_t           code[200];
    int               n = 0, phasing = 60;

    for (const char *c = text; *c; c++)
        for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); i++)
            if (table[i].c == *c) code[n++] = table[i].code;
    for (int i = 0; i < phasing + 2 * n + 10; i++) {
        /* odd places the first time (DX), even ones again five places after it (RX) */
        int     k = i % 2 == 0 ? (i - phasing) / 2 : (i - 5 - phasing) / 2;
        uint8_t v = i % 2 == 0 ? 0x66 : 0x0f;       /* RQ and alpha: phasing */

        if (i % 2 == 0 ? i >= phasing : i - 5 >= phasing) v = k < n ? code[k] : 0x0f;
        for (int b = 0; b < 7; b++) tone(v >> b & 1 ? 1085 : 915, 0.01f, 6000);
    }
}

static void ale(void) {
    ale_frame_t f;

    ale_tx_allow(true);
    assert(ale_frame(&f, "KM4ABC", "DL1ABC", 0, NULL, true));
    assert(ale_tx_send(&f));
    while (ale_tx_state() == ALE_TX_ON) usleep(10000);
}

static void sstv(const char *png) {
    int16_t *pcm;
    size_t   n;

    assert(sstv_tx_pcm(SSTV_ROBOT36, png, RATE, &pcm, &n) == 0);
    quiet(1);
    put(pcm, n);
    free(pcm);
}

static void wefax(const char *png) {
    int              rc;
    wefax_encoder_t *e = wefax_encoder_open(png, RATE, &rc);

    assert(e);
    fill_from(wefax_encoder_fill, e);
    wefax_encoder_close(e);
}

/* ---- a case ---- */

/* JS8 goes by the system's clock, transmitter and receiver: the frames are heard as they are sent */
static bool js8_play(int16_t *pcm, unsigned n, int frame, int frames, void *ctx) {
    pthread_mutex_lock(&lock);
    put(pcm, n);
    pthread_mutex_unlock(&lock);
    usleep((useconds_t)(n * 1e6 / RATE));
    return true;
}

static bool js8_next(int16_t *x, size_t n) {
    static size_t at;
    bool          on;

    pthread_mutex_lock(&lock);
    on = at + n <= tape_n;
    if (on) memcpy(x, tape + at, n * sizeof(*x));
    else memset(x, 0, n * sizeof(*x));
    if (on) at += n;
    pthread_mutex_unlock(&lock);
    return on;
}

static void js8(const ear_mode_t *m, const char *want) {
    js8_tx_cb_t cb = {.play = js8_play};
    js8_tx_t   *t  = js8_tx_create(RATE, 1500, &cb);
    char        err[JS8_TX_ERR_LEN];
    int16_t     x[2048];
    float       out[512];
    firdecim_rrrf q = firdecim_rrrf_create_kaiser(4, 12, 60.0f);
    struct timespec t0, now;

    assert(t);
    if (!js8_tx_send(t, "EA5XYZ", "IM98", "CQ CQ CQ IM98", 1500, JS8_SPEED_FAST, err, sizeof(err))) puts(err);
    __real_clock_gettime(CLOCK_MONOTONIC, &t0);
    for (size_t done = 0; done < 42 * RATE; done += 2048) {
        js8_next(x, 2048);
        for (int i = 0; i < 512; i++) {
            float in[4];

            for (int k = 0; k < 4; k++) in[k] = x[4 * i + k] / 32768.0f + (rand() % 2001 - 1000) * 1e-6f;
            firdecim_rrrf_execute(q, in, &out[i]);
            out[i] *= 0.25f;
        }
        m->feed(out, 512);
        pthread_mutex_lock(&lock);
        bool there = strstr(heard, want);
        pthread_mutex_unlock(&lock);
        if (there) break;
        __real_clock_gettime(CLOCK_MONOTONIC, &now);
        double early = done / (double)RATE - (now.tv_sec - t0.tv_sec + (now.tv_nsec - t0.tv_nsec) / 1e9);
        if (early > 0) usleep((useconds_t)(early * 1e6));
    }
    firdecim_rrrf_destroy(q);
    js8_tx_destroy(t);
}

static void play(const ear_mode_t *m, float speed) {
    firdecim_rrrf q = firdecim_rrrf_create_kaiser(4, 12, 60.0f);
    float         in[4], out[512];
    unsigned      n = 0;
    double        began, tick = 0;
    struct timespec t;

    __real_clock_gettime(CLOCK_MONOTONIC, &t);
    began = t.tv_sec + t.tv_nsec / 1e9;
    for (size_t i = 0; i + 4 <= tape_n; i += 4) {
        for (int k = 0; k < 4; k++) in[k] = tape[i + k] / 32768.0f + (rand() % 2001 - 1000) * 1e-6f;
        firdecim_rrrf_execute(q, in, &out[n]);
        out[n++] *= 0.25f;
        if (n < 512) continue;
        n = 0;
        if (m->feed) m->feed(out, 512);
        else cw_put_audio_samples(512, out);
        mcp_ear_put_raw(2048, tape + i + 4 - 2048);
        atomic_store(&played, i + 4);
        if ((i + 4) / (double)RATE >= tick && m->tick) {
            m->tick();
            tick += 0.25;
        }
        if (speed > 0) {
            __real_clock_gettime(CLOCK_MONOTONIC, &t);
            double early = (i + 4) / (double)RATE / speed - (t.tv_sec + t.tv_nsec / 1e9 - began);
            if (early > 0) usleep((useconds_t)(early * 1e6));
        }
    }
    firdecim_rrrf_destroy(q);
}

static void state(const ear_mode_t *m) {
    cJSON *r = cJSON_CreateObject();

    if (!m->state) return;
    m->state(r);
    char *s = cJSON_PrintUnformatted(r);
    note(s);
    note("\n");
    free(s);
    cJSON_Delete(r);
}

int __wrap_main(int argc, char **argv) {
    const char       *name = argv[1], *want = argv[2], *png = argv[3];
    const ear_mode_t *m;
    ear_want_t        w     = {.hz = 14074000, .rate = 4545, .shift = 170, .tones = 32, .width = 1000, .seconds = 4};
    const char       *err   = NULL, *mode = name;
    float             speed = 0;

    gui_wake_init();
    scheduler_init();
    assert(database_init());
    cfg_api_init(NULL);
    cw_init();
    rtty_init();
    srand(1);
    if (!strcmp(name, "contestia")) mode = "olivia", w.contestia = true, w.tones = 8, w.width = 500;
    m = ear_mode_find(mode);
    assert(m);

    if (!strcmp(name, "ft8")) ftx(FTX_PROTOCOL_FT8), speed = 4;
    if (!strcmp(name, "ft4")) ftx(FTX_PROTOCOL_FT4), speed = 4;
    if (!strcmp(name, "ft2")) ftx(FTX_PROTOCOL_FT2), speed = 2;
    if (!strcmp(name, "wspr")) wspr(), speed = 20;
    if (!strcmp(name, "cw")) morse("CQ CQ DE DL1ABC DL1ABC K", 700, 20), speed = 4;
    if (!strcmp(name, "morse")) morse("CQ CQ DE M7TKE M7TKE K", 2100, 22);
    if (!strcmp(name, "rtty")) rtty();
    if (!strcmp(name, "olivia")) olivia_said(OLIVIA_MODE_32_1000);
    if (!strcmp(name, "contestia")) olivia_said(CONTESTIA_MODE_8_500);
    if (!strcmp(name, "jtty")) jtty(), speed = 4;
    if (!strcmp(name, "hell")) hell();
    if (!strcmp(name, "navtex")) navtex();
    if (!strcmp(name, "ale")) ale();
    if (!strcmp(name, "sstv")) sstv(png);
    if (!strcmp(name, "wefax")) wefax(png);
    if (!strcmp(name, "signal") || !strcmp(name, "record-signal")) tone(2000, 5, 3000);
    own_clock = strcmp(name, "js8") != 0;

    if (m->mode >= 0) cparam_i_set(cfg_cur_mode, m->mode);
    ear_mode_session(w.hz);
    if (!m->open(&w, &err)) {
        printf("%s does not open: %s\n", name, err ? err : "");
        return 1;
    }
    if (!strncmp(name, "psk", 3)) psk(!strcmp(name, "psk31") ? 31.25f : 62.5f);     /* on the centre it opened with */
    if (own_clock) quiet(4), play(m, speed);
    else js8(m, want);
    for (int i = 0; i < 150 && !strstr(heard, want); i++) {     /* what a thread still decodes */
        usleep(100000);
        if (m->tick) m->tick();
        state(m);
    }
    if (m->close) m->close();
    printf("%s: %.0f s, %d rows: %.1500s\n", name, tape_n / (double)RATE, atomic_load(&rows), heard);
    fflush(stdout);
    _exit(strstr(heard, want) ? 0 : 1);
}
