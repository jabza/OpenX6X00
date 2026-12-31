/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  src/mcp_morse.cpp on a PC: seven stations at once in 5 kHz of noise, at speeds of 12 to 32 words a minute and of
 *  different strengths, a steady carrier and a hum that is keyed at random among them. Each station's text and speed
 *  have to come out at its tone, and nothing from the others. It says what a second of audio costs.
 */
#include "mcp_morse.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <string>
#include <vector>

static const char *const CODE[] = {".-", "-...", "-.-.", "-..", ".", "..-.", "--.", "....", "..", ".---", "-.-", ".-..", "--",
                                   "-.", "---", ".--.", "--.-", ".-.", "...", "-", "..-", "...-", ".--", "-..-", "-.--", "--..",
                                   "-----", ".----", "..---", "...--", "....-", ".....", "-....", "--...", "---..", "----."};
static const float RATE = 11025.0f;
static std::vector<float> audio(static_cast<size_t>(RATE * 40));

static double unit() { return rand() / (RAND_MAX + 1.0); }

static void key(double from, double seconds, double hz, double level, double *phase) {
    size_t a = static_cast<size_t>(from * RATE), n = static_cast<size_t>(seconds * RATE), edge = static_cast<size_t>(0.005 * RATE);

    for (size_t i = 0; i < n && a + i < audio.size(); i++) {
        double e = i < edge ? static_cast<double>(i) / edge : i > n - edge ? static_cast<double>(n - i) / edge : 1.0;

        audio[a + i] += static_cast<float>(level * e * sin(*phase));
        *phase += 2.0 * M_PI * hz / RATE;
    }
}

static void station(const char *text, double hz, double wpm, double level, double at) {
    double dot = 1.2 / wpm, phase = 0;

    while (at < 38)
        for (const char *c = text; ; c++) {
            if (!*c || *c == ' ') at += 4 * dot;
            if (!*c) {
                at += 1.5;
                break;
            }
            if (*c == ' ') continue;
            for (const char *s = CODE[*c <= '9' ? 26 + *c - '0' : *c - 'A']; *s; s++) {
                double d = *s == '-' ? 3 * dot : dot;

                key(at, d, hz, level, &phase);
                at += d + dot;
            }
            at += 2 * dot;
        }
}

struct Heard {
    std::string text;
    float       hz, wpm;
};
static std::map<int, Heard> heard;      /* by 100 Hz, the nearest full 50 in its middle */

static void text(float hz, float wpm, float snr, const char *s) {
    Heard &h = heard[static_cast<int>((hz + 25.0f) / 100.0f)];

    printf("%7.1f Hz %4.1f wpm %5.1f dB: %s\n", hz, wpm, snr, s);
    h.text += std::string(s) + " ";
    h.hz  = hz;
    h.wpm = wpm;
}

int main() {
    static const struct { const char *text; float hz, wpm, level; } on[] = {
        {"CQ CQ DE M7TKE M7TKE K", 500, 20, 0.10f}, {"CQ TEST EA1ABC EA1ABC", 1210, 32, 0.05f},
        {"DL1XYZ DE OK2AB UR 599 599", 1750, 25, 0.02f}, {"QRL DE F5NQL", 2330, 16, 0.20f},
        {"VVV DE GB3RAL 73", 3120, 12, 0.05f}, {"CQ DE IK2XYZ IK2XYZ", 3900, 22, 0.015f},
        {"JA1ABC DE W1AW K", 4700, 28, 0.05f}};
    int     bad = 0;
    double  phase = 0, at = 0;
    clock_t begin;

    srand(4);
    for (float &x : audio) x = static_cast<float>(0.02 * sqrt(-2.0 * log(unit() + 1e-12)) * cos(2.0 * M_PI * unit()));
    for (auto &s : on) station(s.text, s.hz, s.wpm, s.level, unit() * 2);
    key(0, 40, 2800, 0.1, &phase);                          /* a carrier */
    for (phase = 0; at < 39; at += 0.05 + unit() * 0.6) {   /* a thermostat, or what it is */
        double d = 0.02 + unit() * 0.5;

        key(at, d, 4300, 0.05, &phase);
        at += d;
    }
    begin = clock();
    if (!mcp_morse_open(text)) return 1;
    for (size_t i = 0; i + 1102 <= audio.size(); i += 1102) mcp_morse_feed(&audio[i], 1102);
    printf("reading %d at the end\n", mcp_morse_count());
    mcp_morse_close();
    printf("%.1f ms for each second of audio\n", 1000.0 * (clock() - begin) / CLOCKS_PER_SEC / 40);
    for (auto &s : on) {
        auto h  = heard.find(static_cast<int>((s.hz + 25.0f) / 100.0f));
        bool ok = h != heard.end() && h->second.text.find(s.text) != std::string::npos &&
                  fabsf(h->second.hz - s.hz) < 8 && fabsf(h->second.wpm - s.wpm) < 0.12f * s.wpm;

        if (!ok) {
            printf("FAIL: %.0f Hz: %s\n", s.hz, s.text);
            bad++;
        }
        if (h != heard.end()) heard.erase(h);
    }
    for (auto &h : heard) {
        printf("FAIL: nobody is there: %.0f Hz %s\n", h.second.hz, h.second.text.c_str());
        bad++;
    }
    if (!bad) puts("OK: seven stations read at once");
    return bad ? 1 : 0;
}
