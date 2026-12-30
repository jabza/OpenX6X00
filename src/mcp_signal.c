/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  OpenX6X00 - A piece of the receiver's audio measured (mcp_signal.h).
 *
 *  The mean spectrum gives the noise and what stands out of it. Each of those is then cut out of one long transform of
 *  the whole piece and turned back at a rate of its own (narrow()): a signal alone, its frequency at 0, without a filter
 *  to design. Its envelope says whether it is keyed, its frequency from sample to sample which tones it uses, the
 *  moments at which it changes how fast, and its square and fourth power whether it is phase keyed.
 */

#include "mcp_signal.h"

#include <complex.h>
#include <liquid/liquid.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef float complex cf;

#define PSD_N      4096         /* 2.7 Hz a bin at 11025 */
#define PICTURE_N  1024
#define PICTURE_H  240
#define SIGNALS    8            /* the strongest */
#define NEAR_HZ    45.0f        /* parts closer than that are one signal */
#define TONES      16

/* n a power of two, in place; back: the inverse, not scaled */
static void fft(cf *a, size_t n, bool back) {
    cf *out = malloc(n * sizeof(cf));

    if (!out) return;
    fft_run(n, a, out, back ? LIQUID_FFT_BACKWARD : LIQUID_FFT_FORWARD, 0);
    memcpy(a, out, n * sizeof(cf));
    free(out);
}

static size_t power_of_two(size_t n) {
    size_t p = 1;

    while (p < n) p <<= 1;
    return p;
}

static float power(cf z) {
    return crealf(z) * crealf(z) + cimagf(z) * cimagf(z);
}

static float db(float p) {
    return 10.0f * log10f(p + 1e-20f);
}

static int by_value(const void *a, const void *b) {
    float x = *(const float *)a, y = *(const float *)b;

    return x < y ? -1 : x > y;
}

/* The value a share of them is under */
static float quantile(const float *v, size_t n, float share) {
    float *s = malloc(n * sizeof(float)), q;

    if (!s || !n) {
        free(s);
        return 0;
    }
    memcpy(s, v, n * sizeof(float));
    qsort(s, n, sizeof(float), by_value);
    q = s[(size_t)(share * (n - 1))];
    free(s);
    return q;
}

static double tenth(double v) {
    return round(v * 10.0) / 10.0;
}

/* ---- the whole piece ---- */

typedef struct {
    const float *x;
    size_t       n;
    int          rate;
    float        low, high;
    float        psd[PSD_N / 2 + 1];    /* mean power a bin */
    int          frames;
    float        noise;                 /* a bin's */
    cf          *whole;                 /* the transform of all of it */
    size_t       whole_n;
} piece_t;

static bool spectrum(piece_t *p) {
    cf   *a = malloc(PSD_N * sizeof(cf));
    float mean = 0;

    if (!a) return false;
    for (size_t i = 0; i < p->n; i++) mean += p->x[i];
    mean /= p->n;
    for (size_t at = 0; at + PSD_N <= p->n || at == 0; at += PSD_N / 2) {
        for (size_t i = 0; i < PSD_N; i++)
            a[i] = at + i < p->n ? (p->x[at + i] - mean) * (0.5f - 0.5f * cosf(2.0f * (float)M_PI * i / PSD_N)) : 0.0f;
        fft(a, PSD_N, false);
        for (int k = 0; k <= PSD_N / 2; k++) p->psd[k] += power(a[k]);
        p->frames++;
    }
    free(a);
    for (int k = 0; k <= PSD_N / 2; k++) p->psd[k] /= p->frames;
    return true;
}

static int bin_of(const piece_t *p, float hz) {
    int k = lroundf(hz * PSD_N / p->rate);

    return k < 0 ? 0 : k > PSD_N / 2 ? PSD_N / 2 : k;
}

/* ---- one signal ---- */

typedef struct {
    int   from, to;         /* bins of the mean spectrum */
    float sum;              /* its power over the noise */
    float low, high, peak;  /* Hz */
    float top;              /* its strongest bin over the noise, dB */
} part_t;

typedef struct {
    cf    *z;
    size_t n;
    float  rate;
} narrow_t;

/* What lies width around centre, alone, its middle at 0 */
static bool narrow(const piece_t *p, float centre, float width, narrow_t *out) {
    float  hz_bin = (float)p->rate / p->whole_n;
    long   mid = lroundf(centre / hz_bin), half = lroundf(width / 2.0f / hz_bin);
    size_t m = power_of_two((size_t)half * 4 + 64);

    if (m > p->whole_n) m = p->whole_n;
    if (!(out->z = calloc(m, sizeof(cf)))) return false;
    for (long k = -half; k <= half; k++) {
        long from = mid + k;
        /* the edges let down over a tenth of it, or it rings */
        float edge = (half - labs(k)) / (0.1f * half + 1.0f);

        if (from <= 0 || from >= (long)p->whole_n / 2) continue;
        out->z[(k + (long)m) % (long)m] = p->whole[from] * (edge < 1.0f ? 0.5f - 0.5f * cosf((float)M_PI * edge) : 1.0f);
    }
    fft(out->z, m, true);
    for (size_t i = 0; i < m; i++) out->z[i] *= 2.0f / p->whole_n;
    out->rate = hz_bin * m;
    out->n    = (size_t)((double)p->n * m / p->whole_n);
    return out->n > 32;
}

/* The strongest line of y (n real or complex values at rate) from low to high Hz: how far it stands over the rest, dB */
static float line(const cf *y, size_t n, float rate, float low, float high, float *hz) {
    size_t m = power_of_two(n) * 2, from, to, best = 0;
    cf    *a = calloc(m, sizeof(cf));
    float *mag, over = 0;
    cf     mean = 0;

    if (!a) return 0;
    for (size_t i = 0; i < n; i++) mean += y[i];
    mean /= n;
    if (low <= 0) mean = 0;
    for (size_t i = 0; i < n; i++) a[i] = (y[i] - mean) * (0.5f - 0.5f * cosf(2.0f * (float)M_PI * i / n));
    fft(a, m, false);
    from = (size_t)(fabsf(low) * m / rate);
    to   = (size_t)(high * m / rate);
    if (to > m / 2 - 1) to = m / 2 - 1;
    if (to > from + 8 && (mag = malloc((to - from + 1) * 2 * sizeof(float)))) {
        size_t count = 0;

        for (size_t k = from; k <= to; k++) {
            float v = power(a[k]);

            mag[count++] = v;
            if (v > power(a[best]) || !best) best = k;
            if (low < 0 && k) {                     /* both sides of 0 */
                mag[count++] = power(a[m - k]);
                if (power(a[m - k]) > power(a[best])) best = m - k;
            }
        }
        over = db(power(a[best])) - db(quantile(mag, count, 0.5f));
        *hz  = (best > m / 2 ? (float)best - (float)m : (float)best) * rate / m;
        free(mag);
    }
    free(a);
    return over;
}

/* On and off: how far apart, and the shortest that is sent again and again (a dot) */
static void keying(cJSON *r, const narrow_t *w, float *on_off, float *share) {
    size_t n = w->n, smooth = (size_t)(w->rate * 0.004f) + 1, runs = 0;
    float *e = malloc(n * sizeof(float)), *run = malloc(n * sizeof(float)), low, high, limit, sum = 0;
    size_t on = 0, len = 0;
    bool   is = false;

    *on_off = *share = 0;
    if (e && run) {
        for (size_t i = 0; i < n; i++) {
            sum += cabsf(w->z[i]);
            if (i >= smooth) sum -= cabsf(w->z[i - smooth]);
            e[i] = sum / (i < smooth ? i + 1 : smooth);
        }
        low     = quantile(e, n, 0.1f);
        high    = quantile(e, n, 0.9f);
        *on_off = 20.0f * log10f((high + 1e-12f) / (low + 1e-12f));
        limit   = sqrtf(low * high);
        if (limit < high * 0.35f) limit = high * 0.35f;
        for (size_t i = 0; i < n; i++) {
            bool now = is ? e[i] > limit * 0.85f : e[i] > limit * 1.15f;

            on += now;
            if (now != is) {
                if (is && len > w->rate * 0.012f) run[runs++] = len / w->rate;
                len = 0;
                is  = now;
            }
            len++;
        }
        *share = (float)on / n;
        /* A dot: the median of the short half of the marks. Dashes are three of them */
        if (runs >= 6 && *on_off > 14.0f) {
            float d = quantile(run, runs, 0.25f), sum_d = 0, sum_h = 0;
            int   dots = 0, dashes = 0;

            for (size_t i = 0; i < runs; i++) {
                if (run[i] < d * 1.9f && run[i] > d * 0.6f) {
                    sum_d += run[i];
                    dots++;
                } else if (run[i] > d * 2.2f && run[i] < d * 4.2f) {
                    sum_h += run[i];
                    dashes++;
                }
            }
            if (dots >= 3 && dashes >= 2 && dots + dashes >= (int)(runs * 0.8f)) {
                cJSON *k = cJSON_AddObjectToObject(r, "keying");

                cJSON_AddNumberToObject(k, "dot_ms", lroundf(1000.0f * sum_d / dots));
                cJSON_AddNumberToObject(k, "dots", dots);
                cJSON_AddNumberToObject(k, "dashes", dashes);
                if (dashes) cJSON_AddNumberToObject(k, "dash_ms", lroundf(1000.0f * sum_h / dashes));
                cJSON_AddNumberToObject(k, "wpm", lroundf(1.2f / (sum_d / dots)));
            }
        }
    }
    free(e);
    free(run);
}

typedef struct {
    int   found;
    float hz[TONES];        /* from the middle */
    float spacing;
    float share;            /* of the time on one of them */
} tones_t;

/* s: its frequency at each sample, averaged over half samples each way; what it stays on */
static void tones_at(const narrow_t *w, const double complex *turn, size_t half, float level, float span, float *s, tones_t *t) {
    enum { BINS = 400, NEAR = 4 };
    float  hist[BINS] = {0}, look[BINS], top = 0, bin = span / BINS, gap[TONES];
    size_t n = w->n, on = 0, of = 0;

    t->found = 0;
    t->share = 0;
    for (size_t i = 0; i < n; i++) {
        size_t a = i > half ? i - half : 0, b = i + half < n ? i + half : n - 1;
        int    k;

        s[i] = carg(turn[b] - turn[a] + 1e-30) * w->rate / (2.0f * (float)M_PI);
        k    = (int)((s[i] + span / 2.0f) / bin);
        if (cabsf(w->z[i]) > 0.4f * level && k >= 0 && k < BINS) hist[k] += 1.0f;
    }
    for (int k = 0; k < BINS; k++) {
        look[k] = 0;
        for (int j = -NEAR; j <= NEAR; j++)
            if (k + j >= 0 && k + j < BINS) look[k] += hist[k + j] * (NEAR + 1 - abs(j));
        if (look[k] > top) top = look[k];
    }
    for (int k = 1, last = 0; k < BINS - 1 && t->found < TONES; k++) {
        float valley = look[k];

        if (look[k] < top * 0.2f || look[k] < look[k - 1] || look[k] <= look[k + 1]) continue;
        if (t->found) {     /* one of its own: down to half of it since the last one */
            for (int j = last; j < k; j++) valley = fminf(valley, look[j]);
            if (valley > 0.6f * fminf(look[k], look[last])) {
                if (look[k] <= look[last]) continue;
                t->found--;
            }
        }
        t->hz[t->found++] = (k + 0.5f) * bin - span / 2.0f;
        last              = k;
    }
    if (t->found < 2) return;
    for (int i = 1; i < t->found; i++) gap[i - 1] = t->hz[i] - t->hz[i - 1];
    t->spacing = quantile(gap, t->found - 1, 0.5f);
    for (size_t i = 0; i < n; i++) {
        float off = span;

        if (cabsf(w->z[i]) <= 0.4f * level) continue;
        for (int k = 0; k < t->found; k++) off = fminf(off, fabsf(s[i] - t->hz[k]));
        on += off < 0.2f * t->spacing;
        of++;
    }
    t->share = of ? (float)on / of : 0;
}

/* The tones it goes between, from how fast it turns, and how often it changes. False: it does not stay on tones, as a
 * phase keyed signal or a voice does not */
static bool tones(cJSON *r, const narrow_t *w, float centre, float width) {
    static const float over[] = {0.6f, 1.5f, 3.0f, 6.0f};    /* of the time the width lets it change in */
    size_t             n = w->n, moves = 0, since = 0;
    float             *s = malloc(n * sizeof(float)), *stay = malloc(n * sizeof(float)), level = 0, baud = 0;
    double complex    *turn = malloc(n * sizeof(double complex));
    cf                *change = calloc(n, sizeof(cf));
    tones_t            best = {0}, now;
    float              half = 0;
    int                last = -1;
    cJSON             *list;

    if (!s || !stay || !turn || !change || n < 64) goto none;
    for (size_t i = 0; i < n; i++) level += cabsf(w->z[i]) / n;
    turn[0] = 0;
    for (size_t i = 1; i < n; i++) turn[i] = turn[i - 1] + w->z[i] * conjf(w->z[i - 1]);
    for (size_t k = 0; k < sizeof(over) / sizeof(*over); k++) {
        float h = fmaxf(1.0f, w->rate / width * over[k]);

        tones_at(w, turn, (size_t)h, level, width * 1.2f, s, &now);
        if (now.found >= 2 && now.share > best.share + 0.03f) {
            best = now;
            half = h;
        }
    }
    if (best.share < 0.65f) goto none;
    tones_at(w, turn, (size_t)half, level, width * 1.2f, s, &best);
    list = cJSON_AddArrayToObject(r, "tones_hz");
    for (int i = 0; i < best.found; i++) cJSON_AddItemToArray(list, cJSON_CreateNumber(tenth(centre + best.hz[i])));
    cJSON_AddNumberToObject(r, "tone_spacing_hz", tenth(best.spacing));
    /* The moments it leaves a tone for another: their spectrum has a line at the symbol rate */
    for (size_t i = 0; i < n; i++) {
        int near = 0;

        for (int k = 1; k < best.found; k++)
            if (fabsf(s[i] - best.hz[k]) < fabsf(s[i] - best.hz[near])) near = k;
        /* there, not on the way past it */
        if (fabsf(s[i] - best.hz[near]) > 0.3f * best.spacing) continue;
        if (last >= 0 && near != last) {
            change[i]     = 1.0f;
            stay[moves++] = (i - since) / w->rate;
            since         = i;
        }
        last = near;
    }
    if (moves >= 12 && line(change, n, w->rate, 8.0f, fminf(w->rate / 2.0f, width * 2.0f), &baud) > 14.0f) {
        /* The line can be at a multiple of the rate: RTTY's stop bit of one and a half puts every other letter half a bit
         * off. The shortest stays are one symbol */
        int d = lroundf(quantile(stay, moves, 0.15f) * baud);

        if (d >= 2 && d <= 4) baud /= d;
        cJSON_AddNumberToObject(r, "symbols_per_s", round(baud * 100.0) / 100.0);
    }
    cJSON_AddNumberToObject(r, "tone_changes_per_s", tenth(moves * w->rate / n));
none:
    free(s);
    free(stay);
    free(turn);
    free(change);
    return best.share >= 0.65f;
}

/* Phase keying: the signal times itself has a steady line when its phase only turns by halves, times itself twice more
 * by quarters; its level beats at the symbol rate */
static bool phases(cJSON *r, const narrow_t *w, float width) {
    size_t n = w->n;
    cf    *y = malloc(n * sizeof(cf));
    float  two = 0, four = 0, beat = 0, hz2 = 0, hz4 = 0, rate = 0;

    if (!y) return false;
    for (size_t i = 0; i < n; i++) y[i] = w->z[i] * w->z[i];
    two = line(y, n, w->rate, -0.01f, width, &hz2);
    for (size_t i = 0; i < n; i++) y[i] *= y[i];
    four = line(y, n, w->rate, -0.01f, width * 2.0f, &hz4);
    for (size_t i = 0; i < n; i++) y[i] = power(w->z[i]);
    beat = line(y, n, w->rate, 8.0f, width * 1.3f, &rate);
    if (beat > 20.0f) {
        cJSON *k = cJSON_AddObjectToObject(r, "phase_keying");

        cJSON_AddNumberToObject(k, "symbols_per_s", round(rate * 100.0) / 100.0);
        cJSON_AddStringToObject(k, "phases", two > 30.0f ? "2" : four > 24.0f ? "4" : "more than 4, or not known");
    }
    free(y);
    return beat > 20.0f;
}

/* What comes again and again: a radar's sweeps, a fax's lines */
static void repeats(cJSON *r, const piece_t *p) {
    size_t step = p->rate / 1000, n = p->n / step, m = power_of_two(n) * 2, best = 0, first = 1;
    cf    *a = calloc(m, sizeof(cf));
    float  mean = 0, zero;

    if (!a) return;
    for (size_t i = 0; i < n; i++) {
        float e = 0;

        for (size_t k = 0; k < step; k++) e += p->x[i * step + k] * p->x[i * step + k];
        a[i] = sqrtf(e);
        mean += crealf(a[i]) / n;
    }
    for (size_t i = 0; i < n; i++) a[i] -= mean;
    fft(a, m, false);
    for (size_t i = 0; i < m; i++) a[i] = power(a[i]);
    fft(a, m, true);
    zero = crealf(a[0]);
    /* From where it is no more like itself (or after 15 ms) to a third of the piece; the first that is nearly as good as
     * the best */
    while (first < n / 3 && crealf(a[first]) > 0.3f * zero) first++;
    /* a beat, or the tone of a voice: no sweep, no line */
    for (size_t i = first; i < 15; i++)
        if (crealf(a[i]) > 0.7f * zero) zero = 0;
    if (first < 15) first = 15;
    for (size_t i = first; i < n / 3; i++)
        if (!best || crealf(a[i]) / (n - i) > crealf(a[best]) / (n - best)) best = i;
    for (size_t i = first; best && i < best; i++)
        if (crealf(a[i]) > 0.85f * crealf(a[best]) && crealf(a[i]) >= crealf(a[i - 1]) && crealf(a[i]) >= crealf(a[i + 1])) best = i;
    if (best && zero > 0 && crealf(a[best]) * n / (n - best) > 0.5f * zero) {
        cJSON_AddNumberToObject(r, "repeats_every_ms", tenth((double)best * step * 1000.0 / p->rate));
        cJSON_AddNumberToObject(r, "repeats_alike", round(100.0 * crealf(a[best]) * n / (n - best) / zero));
    }
    free(a);
}

/* The same on both sides of a steady line: a station's carrier (AM), or the clicks of one keyed */
static void sidebands(cJSON *r, const piece_t *p, int k0, float line_power) {
    float  both = 0, any = 0;
    int    a = bin_of(p, p->low), b = bin_of(p, p->high), most = k0 - a < b - k0 ? k0 - a : b - k0, reach = 0;
    cJSON *o;

    for (int d = 6; d + 5 <= most; d += 5) {
        float l = 0, h = 0;

        for (int j = d; j < d + 5; j++) {
            l += p->psd[k0 - j] - p->noise;
            h += p->psd[k0 + j] - p->noise;
        }
        l = fmaxf(l, 0);
        h = fmaxf(h, 0);
        if (fminf(l, h) > 5.0f * p->noise) reach = d + 5;
        both += 2.0f * fminf(l, h);
        any += l + h;
    }
    if (reach * p->rate / PSD_N < 50 || both < 0.5f * any || !(o = cJSON_AddObjectToObject(r, "sidebands"))) return;
    cJSON_AddNumberToObject(o, "reach_hz", reach * p->rate / PSD_N);
    cJSON_AddNumberToObject(o, "alike_pct", lroundf(100.0f * both / any));
    cJSON_AddNumberToObject(o, "under_carrier_db", tenth(db(line_power / any)));
}

static cJSON *describe(const piece_t *p, const part_t *s) {
    cJSON   *r = cJSON_CreateObject();
    float    width = s->high - s->low, centre = (s->low + s->high) / 2.0f, on_off = 0, share = 0, level = 0, var = 0;
    float    hz_bin = (float)p->rate / PSD_N, close = 0, in = 0;
    int      k0 = bin_of(p, s->peak);
    narrow_t w = {0};

    if (!r) return NULL;
    cJSON_AddNumberToObject(r, "hz", tenth(centre));
    cJSON_AddNumberToObject(r, "strongest_hz", tenth(s->peak));
    cJSON_AddNumberToObject(r, "low_hz", lroundf(s->low));
    cJSON_AddNumberToObject(r, "high_hz", lroundf(s->high));
    cJSON_AddNumberToObject(r, "width_hz", lroundf(width));
    /* as digital modes give it, against the noise in 2.5 kHz (a Hann window's noise is 1.5 bins wide) */
    cJSON_AddNumberToObject(r, "snr_db", tenth(db(s->sum / (p->noise * 2500.0f / hz_bin))));
    cJSON_AddNumberToObject(r, "peak_over_noise_db", tenth(s->top));

    /* How much of it is one steady line */
    for (int k = s->from; k <= s->to; k++) {
        float v = fmaxf(p->psd[k] - p->noise, 0);

        in += v;
        if (abs(k - k0) <= 2) close += v;
    }
    cJSON_AddNumberToObject(r, "in_one_line_pct", lroundf(100.0f * close / (in + 1e-20f)));
    if (close > 0.3f * in) sidebands(r, p, k0, close);

    if (!narrow(p, centre, fmaxf(width * 1.25f, 60.0f), &w)) {
        free(w.z);
        return r;
    }
    keying(r, &w, &on_off, &share);
    cJSON_AddNumberToObject(r, "on_off_db", tenth(on_off));
    if (on_off > 8.0f) cJSON_AddNumberToObject(r, "on_pct", lroundf(100.0f * share));
    for (size_t i = 0; i < w.n; i++) level += cabsf(w.z[i]) / w.n;
    for (size_t i = 0; i < w.n; i++) var += (cabsf(w.z[i]) - level) * (cabsf(w.z[i]) - level) / w.n;
    cJSON_AddNumberToObject(r, "level_varies_pct", lroundf(100.0f * sqrtf(var) / (level + 1e-20f)));
    if (width > 15.0f && close < 0.85f * in) {
        if (!tones(r, &w, centre, fmaxf(width * 1.25f, 60.0f)) && on_off < 14.0f) phases(r, &w, fmaxf(width * 1.25f, 60.0f));
    } else if (w.n > 64) {
        /* a line: does it stay? */
        float  first = 0, last = 0;
        size_t q = w.n / 4;
        double complex a = 0, b = 0;

        for (size_t i = 1; i < q; i++) {
            a += w.z[i] * conjf(w.z[i - 1]);
            b += w.z[w.n - i] * conjf(w.z[w.n - i - 1]);
        }
        first = carg(a) * w.rate / (2.0 * M_PI);
        last  = carg(b) * w.rate / (2.0 * M_PI);
        cJSON_AddNumberToObject(r, "drift_hz_per_s", round(100.0 * (last - first) / (0.75 * p->n / p->rate)) / 100.0);
    }
    free(w.z);
    return r;
}

/* How much the level of what lies from low to high varies, against itself */
static float varies(const piece_t *p, float low, float high) {
    narrow_t w     = {0};
    float    level = 0, var = 0;

    if (!narrow(p, (low + high) / 2.0f, high - low, &w)) {
        free(w.z);
        return 1.0f;
    }
    for (size_t i = 0; i < w.n; i++) level += cabsf(w.z[i]) / w.n;
    for (size_t i = 0; i < w.n; i++) var += (cabsf(w.z[i]) - level) * (cabsf(w.z[i]) - level) / w.n;
    free(w.z);
    return sqrtf(var) / (level + 1e-20f);
}

static int by_frequency(const void *a, const void *b) {
    float x = ((const part_t *)a)->peak, y = ((const part_t *)b)->peak;

    return x < y ? -1 : x > y;
}

static int by_power(const void *a, const void *b) {
    float x = ((const part_t *)a)->sum, y = ((const part_t *)b)->sum;

    return x > y ? -1 : x < y;
}

/* The parts of the mean spectrum that stand out of the noise */
static int parts_of(piece_t *p, part_t *part, int max) {
    int    a = bin_of(p, p->low), b = bin_of(p, p->high), n = 0, reach = (int)(NEAR_HZ * PSD_N / p->rate);
    float  over, *smooth = malloc((PSD_N / 2 + 1) * sizeof(float));
    int    last = -1;

    if (!smooth) return 0;
    for (int k = a; k <= b; k++) {
        float v = 0;
        int   c = 0;

        for (int j = k - 1; j <= k + 1; j++)
            if (j >= a && j <= b) v += p->psd[j], c++;
        smooth[k] = v / c;
    }
    p->noise = quantile(smooth + a, b - a + 1, 0.3f);
    /* few spectra to the mean: the noise itself goes higher */
    over = p->noise * powf(10.0f, (4.0f + 9.0f / sqrtf(p->frames)) / 10.0f);
    for (int k = a; k <= b; k++) {
        if (smooth[k] < over) continue;
        if (last < 0 || k - last > reach) {
            if (n == max) break;
            part[n++] = (part_t){.from = k, .to = k};
        }
        part[n - 1].to = k;
        last           = k;
    }
    for (int i = 0; i < n; i++) {
        part_t *s = &part[i];
        float   top = 0, edge;

        for (int k = s->from; k <= s->to; k++) {
            s->sum += fmaxf(p->psd[k] - p->noise, 0);
            if (smooth[k] > top) {
                top     = smooth[k];
                s->peak = k;
            }
        }
        s->top = db(top / p->noise);
        /* A strong one's skirts are not it: from where it is 26 dB under its top */
        edge = fmaxf(over, top / 400.0f);
        while (s->from < s->to && smooth[s->from] < edge) s->from++;
        while (s->to > s->from && smooth[s->to] < edge) s->to--;
        s->low  = (s->from - 0.5f) * p->rate / PSD_N;
        s->high = (s->to + 0.5f) * p->rate / PSD_N;
        /* the top between the bins */
        {
            int   k = (int)s->peak;
            float l = db(p->psd[k > 0 ? k - 1 : 0]), m = db(p->psd[k]), h = db(p->psd[k + 1]), d = l - 2.0f * m + h;

            s->peak = (k + (fabsf(d) > 1e-6f ? fmaxf(-0.5f, fminf(0.5f, 0.5f * (l - h) / d)) : 0.0f)) * p->rate / PSD_N;
        }
    }
    free(smooth);
    qsort(part, n, sizeof(part_t), by_power);
    return n;
}

static void join(part_t *a, const part_t *b) {
    a->from = a->from < b->from ? a->from : b->from;
    a->to   = a->to > b->to ? a->to : b->to;
    a->low  = fminf(a->low, b->low);
    a->high = fmaxf(a->high, b->high);
    a->sum += b->sum;
}

/* Two lines that are never on together are one signal, shifted between them: a wide shift leaves noise in between */
static int join_shifted(const piece_t *p, part_t *part, int n) {
    for (int i = 0; i < n; i++)
        for (int j = i + 1; j < n; j++) {
            part_t  *a = &part[i], *b = &part[j];
            float    apart = fabsf(a->peak - b->peak), wide = fmaxf(a->high - a->low, b->high - b->low);
            narrow_t x = {0}, y = {0};
            float    mx = 0, my = 0, sxy = 0, sxx = 0, syy = 0;

            if (apart < 60.0f || apart > 1100.0f || wide > 0.7f * apart || a->sum > 10.0f * b->sum) continue;
            wide = fmaxf(fminf(apart * 0.8f, 150.0f), 40.0f);
            if (narrow(p, a->peak, wide, &x) && narrow(p, b->peak, wide, &y) && x.n == y.n) {
                for (size_t k = 0; k < x.n; k++) {
                    mx += cabsf(x.z[k]) / x.n;
                    my += cabsf(y.z[k]) / x.n;
                }
                for (size_t k = 0; k < x.n; k++) {
                    float u = cabsf(x.z[k]) - mx, v = cabsf(y.z[k]) - my;

                    sxy += u * v;
                    sxx += u * u;
                    syy += v * v;
                }
            }
            free(x.z);
            free(y.z);
            if (sxy > -0.5f * sqrtf(sxx * syy + 1e-30f)) continue;
            join(a, b);
            part[j--] = part[--n];
        }
    qsort(part, n, sizeof(part_t), by_power);
    return n;
}

/* Three lines or more, evenly apart and alike, whose level is steady together and not alone: one signal of that many
 * tones (ALE) */
static int join_tones(const piece_t *p, part_t *part, int n) {
    qsort(part, n, sizeof(part_t), by_frequency);
    for (int i = 0; i + 2 < n; i++) {
        float apart = part[i + 1].peak - part[i].peak;
        int   last  = i + 1;

        while (last + 1 < n && fabsf(part[last + 1].peak - part[last].peak - apart) < 0.06f * apart + 3.0f) last++;
        for (int k = i + 1; k <= last; k++)
            if (part[k].sum > part[i].sum * 8.0f || part[k].sum < part[i].sum / 8.0f) last = k - 1;
        if (last < i + 2 || varies(p, part[i].low, part[last].high) > 0.5f * varies(p, part[i].low, part[i].high)) continue;
        for (int k = i + 1; k <= last; k++) join(&part[i], &part[k]);
        memmove(part + i + 1, part + last + 1, (n - last - 1) * sizeof(part_t));
        n -= last - i;
    }
    qsort(part, n, sizeof(part_t), by_power);
    return n;
}

/* What is left of a wide strong one beside it is no signal of its own */
static int drop_skirts(part_t *part, int n) {
    for (int i = 0; i < n; i++)
        for (int j = i + 1; j < n; j++) {
            float width = part[i].high - part[i].low, gap = fmaxf(part[j].low - part[i].high, part[i].low - part[j].high);

            if (width > 100.0f && ((gap < width * 0.5f && part[j].sum < part[i].sum / 25.0f) ||
                                   (gap < width && part[j].sum < part[i].sum / 200.0f))) {
                memmove(part + j, part + j + 1, (n - j - 1) * sizeof(part_t));
                n--;
                j--;
            }
        }
    return n;
}

static cJSON *waterfall(const piece_t *p) {
    int    a = (int)(p->low * PICTURE_N / p->rate), b = (int)(p->high * PICTURE_N / p->rate), w = b - a + 1, h = 0;
    size_t hop = (p->n - PICTURE_N) / PICTURE_H + 1;
    cf    *f = malloc(PICTURE_N * sizeof(cf));
    char  *grid;
    float  floor_db;
    cJSON *r = cJSON_CreateObject();

    if (hop < 128) hop = 128;
    grid = malloc((size_t)w * (PICTURE_H + 1) + 1);
    if (!f || !grid || !r) {
        free(f);
        free(grid);
        cJSON_Delete(r);
        return NULL;
    }
    /* the noise of the mean spectrum in this one's bins: a window a quarter as long has a quarter of its power */
    floor_db = db(p->noise * PICTURE_N / PSD_N);
    for (size_t at = 0; at + PICTURE_N <= p->n && h < PICTURE_H; at += hop, h++) {
        int   c = hop > PICTURE_N / 2 ? (int)(hop / (PICTURE_N / 2)) : 1;
        float sum[PICTURE_N / 2] = {0};

        for (int j = 0; j < c; j++) {
            size_t from = at + (size_t)j * PICTURE_N / 2;

            for (size_t i = 0; i < PICTURE_N; i++)
                f[i] = from + i < p->n ? p->x[from + i] * (0.5f - 0.5f * cosf(2.0f * (float)M_PI * i / PICTURE_N)) : 0.0f;
            fft(f, PICTURE_N, false);
            for (int k = a; k <= b; k++) sum[k] += power(f[k]) / c;
        }
        for (int k = a; k <= b; k++) {
            int v = lroundf(db(sum[k]) - floor_db + 8.0f);

            grid[h * w + k - a] = MCP_LEVEL_CHAR(v < 0 ? 0 : v >= MCP_LEVELS ? MCP_LEVELS - 1 : v);
        }
    }
    grid[h * w] = 0;
    free(f);
    cJSON_AddNumberToObject(r, "width", w);
    cJSON_AddNumberToObject(r, "height", h);
    cJSON_AddNumberToObject(r, "low_hz", (double)a * p->rate / PICTURE_N);
    cJSON_AddNumberToObject(r, "high_hz", (double)b * p->rate / PICTURE_N);
    cJSON_AddNumberToObject(r, "seconds", (double)h * hop / p->rate);
    cJSON_AddNumberToObject(r, "noise_level", 8);
    cJSON_AddStringToObject(r, "levels", grid);
    free(grid);
    return r;
}

cJSON *mcp_signal_measure(const float *x, size_t n, int rate, float low, float high) {
    piece_t *p = calloc(1, sizeof(*p));
    part_t   part[64];
    cJSON   *r = cJSON_CreateObject(), *list;
    double   sum = 0;
    int      found;

    memset(part, 0, sizeof(part));
    if (!p || !r || n < (size_t)rate / 2) goto none;
    p->x       = x;
    p->n       = n;
    p->rate    = rate;
    p->low     = low;
    p->high    = high;
    p->whole_n = power_of_two(n);
    if (!(p->whole = calloc(p->whole_n, sizeof(cf))) || !spectrum(p)) goto none;
    for (size_t i = 0; i < n; i++) {
        p->whole[i] = x[i];
        sum += x[i] * x[i];
    }
    fft(p->whole, p->whole_n, false);
    found = drop_skirts(part, join_tones(p, part, join_shifted(p, part, parts_of(p, part, 64))));
    cJSON_AddNumberToObject(r, "seconds", tenth((double)n / rate));
    cJSON_AddNumberToObject(r, "audio_dbfs", tenth(10.0 * log10(sum / n + 1e-20)));
    if (!(list = cJSON_AddArrayToObject(r, "signals"))) goto none;
    for (int i = 0; i < found && i < SIGNALS; i++) cJSON_AddItemToArray(list, describe(p, &part[i]));
    if (found > SIGNALS) cJSON_AddNumberToObject(r, "weaker_ones", found - SIGNALS);
    repeats(r, p);
    cJSON_AddItemToObject(r, "waterfall", waterfall(p));
    free(p->whole);
    free(p);
    return r;
none:
    if (p) free(p->whole);
    free(p);
    cJSON_Delete(r);
    return NULL;
}
