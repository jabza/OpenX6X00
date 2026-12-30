/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  src/mcp_signal.c on signals made here, each in noise
 */

#include "../../src/mcp_signal.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RATE 11025

static float x[RATE * 30];
static int   bad;

static double unit(void) { return rand() / (RAND_MAX + 1.0); }
static double gauss(void) { return sqrt(-2.0 * log(unit() + 1e-12)) * cos(2.0 * M_PI * unit()); }

static size_t noise(int s, double level) {
    size_t n = (size_t)s * RATE;

    for (size_t i = 0; i < n; i++) x[i] = level * gauss();
    return n;
}

static double num(const cJSON *o, const char *name) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, name);

    return cJSON_IsNumber(v) ? v->valuedouble : -1;
}

static cJSON *measure(const char *what, size_t n, const cJSON **first) {
    cJSON *r = mcp_signal_measure(x, n, RATE, 100, 3900), *w;
    char  *s;

    *first = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(r, "signals"), 0);
    w      = cJSON_DetachItemFromObjectCaseSensitive(r, "waterfall");
    if (!w || num(w, "width") * num(w, "height") != strlen(cJSON_GetObjectItemCaseSensitive(w, "levels")->valuestring) ||
        num(w, "height") < 10) {
        printf("FAIL %s: the waterfall\n", what);
        bad++;
    }
    s = cJSON_PrintUnformatted(r);
    printf("%s: %s\n", what, s);
    free(s);
    cJSON_Delete(w);
    return r;
}

static void near(const char *what, double got, double want, double off) {
    if (fabs(got - want) <= off) return;
    printf("FAIL %s: %g, not %g (%g)\n", what, got, want, off);
    bad++;
}

static void text(const char *what, const cJSON *o, const char *name, const char *want) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, name);

    if (cJSON_IsString(v) && !strcmp(v->valuestring, want)) return;
    printf("FAIL %s: %s, not %s\n", what, cJSON_IsString(v) ? v->valuestring : "(none)", want);
    bad++;
}

/* FSK: tone[k] for sym seconds each; half: RTTY's stop bit of one and a half after each seven */
static void fsk(size_t n, const double *tone, int tones, double baud, double level, int rtty) {
    double phase = 0, left = 0, f = tone[0];
    int    bit = 0;

    for (size_t i = 0; i < n; i++, left -= 1.0 / RATE) {
        if (left <= 0) {
            left += 1.0 / baud;
            if (rtty) {
                int b = bit % 7;

                f = b == 0 ? tone[0] : b == 6 ? tone[1] : tone[rand() % 2];
                if (b == 6) left += 0.5 / baud;
                bit++;
            } else {
                f = tone[rand() % tones];
            }
        }
        phase += 2.0 * M_PI * f / RATE;
        x[i] += level * sin(phase);
    }
}

/* Phase keyed, each symbol's change over a raised cosine of its level when shaped (PSK31) */
static void psk(size_t n, double f, double baud, int phases, double level, int shaped) {
    double re = 1, im = 0, to_re = 1, to_im = 0, at = 1;

    for (size_t i = 0; i < n; i++) {
        if (at >= 1) {
            double a = 2.0 * M_PI * (rand() % phases) / phases;

            at -= 1;
            re    = to_re;
            im    = to_im;
            to_re = cos(a);
            to_im = sin(a);
        }
        double g = shaped ? 0.5 - 0.5 * cos(M_PI * at) : at > 0.8 ? (at - 0.8) / 0.2 : 0, c = 2.0 * M_PI * f * i / RATE;
        double r = re + (to_re - re) * g, q = im + (to_im - im) * g;

        x[i] += level * (r * cos(c) - q * sin(c));
        at += baud / RATE;
    }
}

static void morse(size_t n, double f, double wpm, double level) {
    static const char *const letters[] = {".-", "-.-.", "-..", ".", "--.", "-.-", ".-..", "--.-", "...", "-"};
    double                   dot = 1.2 / wpm;
    size_t                   i   = 0;

    while (i < n) {
        for (const char *c = letters[rand() % 10]; *c && i < n; c++) {
            for (size_t k = (size_t)(dot * (*c == '-' ? 3 : 1) * RATE); k-- && i < n; i++) x[i] += level * sin(2 * M_PI * f * i / RATE);
            i += (size_t)(dot * RATE);
        }
        i += (size_t)(dot * 2 * RATE);
    }
}

int main(void) {
    const cJSON *s, *k;
    cJSON       *r;
    size_t       n;

    r = measure("noise", noise(5, 0.01), &s);
    near("noise alone: signals", cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(r, "signals")), 0, 0);
    cJSON_Delete(r);

    n = noise(5, 0.01);
    for (size_t i = 0; i < n; i++) x[i] += 0.02 * sin(2 * M_PI * 1234.5 * i / RATE);
    r = measure("carrier", n, &s);
    near("carrier: strongest_hz", num(s, "strongest_hz"), 1234.5, 0.6);
    near("carrier: one line", num(s, "in_one_line_pct"), 100, 5);
    near("carrier: drift", num(s, "drift_hz_per_s"), 0, 0.2);
    near("carrier: snr", num(s, "snr_db"), 10 * log10(0.0002 / (0.0001 * 2500 / (RATE / 2.0))), 2);
    near("carrier: signals", cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(r, "signals")), 1, 0);
    cJSON_Delete(r);

    n = noise(10, 0.01);
    morse(n, 700, 20, 0.05);
    r = measure("CW 20 WPM", n, &s);
    k = cJSON_GetObjectItemCaseSensitive(s, "keying");
    near("CW: hz", num(s, "strongest_hz"), 700, 1.5);
    near("CW: wpm", num(k, "wpm"), 20, 2);
    cJSON_Delete(r);

    n = noise(10, 0.01);
    fsk(n, (double[]){1915, 2085}, 2, 45.45, 0.03, 1);
    r = measure("RTTY 45/170", n, &s);
    near("RTTY: hz", num(s, "hz"), 2000, 15);
    near("RTTY: shift", num(s, "tone_spacing_hz"), 170, 12);
    near("RTTY: rate", num(s, "symbols_per_s"), 45.45, 1.0);
    cJSON_Delete(r);

    n = noise(10, 0.01);
    fsk(n, (double[]){1775, 2225}, 2, 50, 0.03, 1);
    r = measure("RTTY 50/450", n, &s);
    near("RTTY 450: shift", num(s, "tone_spacing_hz"), 450, 15);
    near("RTTY 450: rate", num(s, "symbols_per_s"), 50, 1.0);
    cJSON_Delete(r);

    n = noise(5, 0.01);
    fsk(n, (double[]){915, 1085}, 2, 100, 0.03, 0);
    r = measure("NAVTEX", n, &s);
    near("NAVTEX: rate", num(s, "symbols_per_s"), 100, 1.0);
    near("NAVTEX: shift", num(s, "tone_spacing_hz"), 170, 20);
    cJSON_Delete(r);

    n = noise(10, 0.01);
    fsk(n, (double[]){750, 1000, 1250, 1500, 1750, 2000, 2250, 2500}, 8, 125, 0.03, 0);
    r = measure("ALE", n, &s);
    near("ALE: tones", cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(s, "tones_hz")), 8, 0);
    near("ALE: spacing", num(s, "tone_spacing_hz"), 250, 15);
    near("ALE: rate", num(s, "symbols_per_s"), 125, 2);
    cJSON_Delete(r);

    n = noise(10, 0.01);
    psk(n, 1000, 31.25, 2, 0.03, 1);
    r = measure("PSK31", n, &s);
    k = cJSON_GetObjectItemCaseSensitive(s, "phase_keying");
    near("PSK31: hz", num(s, "hz"), 1000, 5);
    near("PSK31: rate", num(k, "symbols_per_s"), 31.25, 0.5);
    text("PSK31: phases", k, "phases", "2");
    cJSON_Delete(r);

    n = noise(5, 0.003);
    psk(n, 1800, 600, 4, 0.03, 0);
    r = measure("QPSK 600", n, &s);
    k = cJSON_GetObjectItemCaseSensitive(s, "phase_keying");
    near("QPSK: rate", num(k, "symbols_per_s"), 600, 2);
    text("QPSK: phases", k, "phases", "4");
    cJSON_Delete(r);

    /* A radar: a sweep over 1 kHz each 40 ms */
    n = noise(5, 0.005);
    for (size_t i = 0; i < n; i++) {
        double t = fmod(i / (double)RATE, 0.04);

        if (t < 0.02) x[i] += 0.05 * sin(2 * M_PI * (1500 * t + 0.5 * 1000 / 0.02 * t * t));
    }
    r = measure("radar", n, &s);
    near("radar: repeats", num(r, "repeats_every_ms"), 40, 1);
    cJSON_Delete(r);

    /* An AM station, its carrier in the middle: a tone and noise in its sidebands */
    n = noise(5, 0.003);
    for (size_t i = 0; i < n; i++)
        x[i] += 0.1 * (1 + 0.4 * sin(2 * M_PI * 400 * i / RATE) * (0.5 + 0.5 * sin(2 * M_PI * 3 * i / RATE))) * sin(2 * M_PI * 2000 * i / RATE);
    r = measure("AM", n, &s);
    near("AM: carrier", num(s, "strongest_hz"), 2000, 1);
    cJSON_Delete(r);

    /* The same with many tones, as a voice has: one signal */
    n = noise(5, 0.003);
    for (size_t i = 0; i < n; i++) {
        double t = i / (double)RATE, a = 0;

        for (int k = 1; k < 40; k++) a += 0.02 * sin(2 * M_PI * 27 * k * t + k * k) * (1 + sin(2 * M_PI * (0.7 + 0.13 * k) * t));
        x[i] += 0.1 * (1 + a) * sin(2 * M_PI * 2000 * t);
    }
    r = measure("AM voice", n, &s);
    near("AM voice: carrier", num(s, "strongest_hz"), 2000, 1);
    k = cJSON_GetObjectItemCaseSensitive(s, "sidebands");
    near("AM voice: width", num(k, "reach_hz"), 1080, 60);
    near("AM voice: sidebands", num(k, "alike_pct"), 100, 10);
    cJSON_Delete(r);

    printf(bad ? "%d FAILED\n" : "OK: signals measured\n", bad);
    return bad != 0;
}
