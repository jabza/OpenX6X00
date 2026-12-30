/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  OpenX6X00 - Every Morse signal in the receiver's audio at once (mcp_morse.h). For each tone: mixed down to zero,
 *  filtered while one sample in 11 is kept, four made of each again, and put at 700 Hz. That is 4009 samples a second,
 *  which the receiver takes for its 4000: speed and tone are a quarter of a percent off. No resampler: its filters take
 *  the radio half a second to work out, for each tone, on the audio thread.
 */

#include "mcp_morse.h"

#include "cw_decoder/receiver.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <complex>
#include <memory>
#include <new>
#include <string>

#include <liquid/liquid.h>

namespace {

constexpr float  RATE    = 11025.0f;
constexpr size_t N       = 1024;            /* 10.8 Hz a bin, 93 ms */
constexpr size_t HOP     = 512;
constexpr size_t BINS    = N / 2;
constexpr float  BIN     = RATE / N;
constexpr int    LOOKS   = 21;              /* spectra between two looks for tones: a second */
constexpr int    DOWN    = 11, UP = 4;
constexpr float  FED     = RATE * UP / DOWN / cw::RX_RATE;     /* the receiver's seconds are that much shorter */
constexpr float  MIDDLE  = 700.0f;          /* of the receiver's audio */
constexpr float  ACROSS  = 110.0f;          /* two tones nearer than that are one */
constexpr float  OVER_DB = 16.0f;           /* over the noise, a key down */
constexpr int    PAUSE   = 5;               /* s without a character: the text goes out */
constexpr int    USELESS = 12;              /* s without a word: the receiver is free, and the tone left alone for */
constexpr int    ALONE   = 45;              /* so many s */
constexpr size_t LINE    = 160;

using cf = std::complex<float>;

/* Letters thrown together by the noise are nearly all E, I and T */
bool makes_sense(const std::string &s) {
    int real = 0, all = 0;

    for (char c : s) {
        if (c == ' ') continue;
        all++;
        if (!strchr("EIT5SH", c)) real++;
    }
    return real >= 3 && real * 4 >= all;
}

struct Filters {
    std::array<float, 2 * DOWN * 5 + 1> down;
    std::array<float, 2 * UP * 4 + 1>   up;

    Filters() {
        liquid_firdes_kaiser(down.size(), 0.5f / DOWN, 60.0f, 0.0f, down.data());
        liquid_firdes_kaiser(up.size(), 0.5f / UP, 50.0f, 0.0f, up.data());
    }
};

class Tone {
  public:
    Tone(float hz, Filters &f)
        : hz_(hz), rx_([this](const char *s, bool) { put(s); }, [](bool) {}) {
        nco_  = nco_crcf_create(LIQUID_NCO);
        down_ = firdecim_crcf_create(DOWN, f.down.data(), f.down.size());
        up_   = firinterp_crcf_create(UP, f.up.data(), f.up.size());
        back_ = nco_crcf_create(LIQUID_NCO);
        nco_crcf_set_frequency(nco_, 2.0f * static_cast<float>(M_PI) * hz / RATE);
        nco_crcf_set_frequency(back_, 2.0f * static_cast<float>(M_PI) * MIDDLE / cw::RX_RATE);
        rx_.set_band(MIDDLE - 130.0f, MIDDLE + 130.0f);
    }
    ~Tone() {
        nco_crcf_destroy(nco_);
        firdecim_crcf_destroy(down_);
        firinterp_crcf_destroy(up_);
        nco_crcf_destroy(back_);
    }
    Tone(const Tone &)            = delete;
    Tone &operator=(const Tone &) = delete;

    /* HOP samples */
    void feed(const float *x) {
        std::array<cf, DOWN> in;
        std::array<cf, UP>   out;
        unsigned             n = 0;

        std::copy_n(in_.begin(), have_, in.begin());
        for (size_t i = 0; i < HOP; i++) {
            nco_crcf_mix_down(nco_, cf(x[i], 0.0f), &in[have_++]);
            nco_crcf_step(nco_);
            if (have_ < DOWN) continue;
            have_ = 0;
            cf y;
            firdecim_crcf_execute(down_, in.data(), &y);
            firinterp_crcf_execute(up_, y, out.data());
            for (cf v : out) {
                nco_crcf_mix_up(back_, v, &y);
                nco_crcf_step(back_);
                real_[n++] = y.real();
            }
        }
        std::copy_n(in.begin(), have_, in_.begin());
        rx_.feed(real_.data(), n);
    }

    float hz() const { return hz_; }

    /* Once a second: false when the receiver is of more use elsewhere */
    bool second(mcp_morse_text_t out, float snr) {
        snr_ = std::max(snr, snr_);
        quiet_++;
        if (quiet_ >= PAUSE || text_.size() >= LINE) say(out);
        return ++idle_ < USELESS;
    }
    void say(mcp_morse_text_t out) {
        if (makes_sense(text_)) {
            out(hz_ + (rx_.lock_hz() - MIDDLE) * FED, rx_.wpm() * FED, snr_, text_.c_str());
            idle_ = 0;
        }
        text_.clear();
        snr_ = 0.0f;
    }

  private:
    void put(const char *s) {
        if (text_.empty() && *s == ' ') return;
        text_ += s;
        if (*s != ' ') quiet_ = 0;
        if (makes_sense(text_)) idle_ = 0;
    }

    float                             hz_, snr_ = 0.0f;
    int                               quiet_ = 0, idle_ = 0;
    std::string                       text_;
    cw::Receiver                      rx_;
    nco_crcf                          nco_, back_;
    firdecim_crcf                     down_;
    firinterp_crcf                    up_;
    std::array<cf, DOWN>              in_{};
    std::array<float, (HOP / DOWN + 1) * UP> real_{};
    unsigned                          have_ = 0;
};

class Morse {
  public:
    explicit Morse(mcp_morse_text_t text) : text_(text) {
        for (size_t i = 0; i < N; i++) hann_[i] = 0.5f - 0.5f * cosf(2.0f * static_cast<float>(M_PI) * i / N);
        plan_ = fft_create_plan(N, time_.data(), freq_.data(), LIQUID_FFT_FORWARD, 0);
    }
    ~Morse() {
        for (auto &t : tones_)
            if (t) t->say(text_);
        fft_destroy_plan(plan_);
    }
    Morse(const Morse &)            = delete;
    Morse &operator=(const Morse &) = delete;

    void feed(const float *x, unsigned n) {
        while (n) {
            unsigned some = std::min<unsigned>(n, N - have_);

            std::copy_n(x, some, &audio_[have_]);
            have_ += some;
            x += some;
            n -= some;
            if (have_ < N) return;
            for (auto &t : tones_)
                if (t) t->feed(&audio_[HOP]);
            spectrum();
            std::copy_n(&audio_[HOP], N - HOP, audio_.begin());
            have_ = N - HOP;
        }
    }
    int count() const { return count_; }

  private:
    void spectrum() {
        for (size_t i = 0; i < N; i++) time_[i] = audio_[i] * hann_[i];
        fft_execute(plan_);
        for (size_t i = 0; i < BINS; i++) {
            float p = std::norm(freq_[i]);

            sum_[i] += p;
            top_[i] = std::max(top_[i], p);
        }
        if (++looked_ < LOOKS) return;
        looked_ = 0;
        second();
        sum_.fill(0.0f);
        top_.fill(0.0f);
    }

    void second() {
        const size_t first = static_cast<size_t>(MORSE_LOW / BIN), last = static_cast<size_t>(MORSE_HIGH / BIN);

        /* The noise: the lower quarter of the bins' means. A key down is once in that second */
        std::copy(sum_.begin() + first, sum_.begin() + last, sorted_.begin());
        size_t k = (last - first) / 4;
        std::nth_element(sorted_.begin(), sorted_.begin() + k, sorted_.begin() + (last - first));
        float noise = sorted_[k] / LOOKS + 1e-20f;

        count_ = 0;
        for (auto &t : tones_) {
            if (!t) continue;
            if (t->second(text_, over(t->hz(), noise))) {
                count_++;
                continue;
            }
            t->say(text_);
            leave(t->hz());
            t.reset();
        }
        for (auto &d : dull_)
            if (d.seconds) d.seconds--;
        for (size_t tries = 0; tries < tones_.size() && count_ < MORSE_MAX; tries++) {
            size_t best = 0;

            for (size_t i = first; i < last; i++)
                if ((!best || top_[i] > top_[best]) && !known(i * BIN)) best = i;
            if (!best || 10.0f * log10f(top_[best] / noise) < OVER_DB) break;
            for (auto &t : tones_)
                if (!t) {
                    t.reset(new (std::nothrow) Tone(best * BIN, filters_));
                    break;
                }
            count_++;
        }
    }
    float over(float hz, float noise) const {
        size_t at = static_cast<size_t>(hz / BIN + 0.5f);

        return 10.0f * log10f(*std::max_element(&top_[at - 2], &top_[at + 3]) / noise);
    }
    bool known(float hz) const {
        for (auto &t : tones_)
            if (t && fabsf(t->hz() - hz) < ACROSS) return true;
        for (auto &d : dull_)
            if (d.seconds && fabsf(d.hz - hz) < ACROSS / 2) return true;
        return false;
    }
    void leave(float hz) {
        auto d = std::min_element(dull_.begin(), dull_.end(), [](auto &a, auto &b) { return a.seconds < b.seconds; });

        *d = {hz, ALONE};
    }

    struct Dull {
        float hz;
        int   seconds;
    };
    mcp_morse_text_t                             text_;
    Filters                                      filters_;
    std::array<std::unique_ptr<Tone>, MORSE_MAX> tones_;
    std::array<Dull, 24>                         dull_{};
    std::array<float, N>                         audio_{}, hann_;
    std::array<cf, N>                            time_, freq_;
    std::array<float, BINS>                      sum_{}, top_{}, sorted_{};
    fftplan                                      plan_;
    unsigned                                     have_ = 0;
    int                                          looked_ = 0;
    std::atomic<int>                             count_{0};
};

Morse *morse;
std::atomic<int> reading{0};

}  // namespace

bool mcp_morse_open(mcp_morse_text_t text) {
    morse = new (std::nothrow) Morse(text);
    return morse != nullptr;
}

void mcp_morse_feed(const float *x, unsigned n) {
    if (!morse) return;
    morse->feed(x, n);
    reading = morse->count();
}

void mcp_morse_close(void) {
    delete morse;
    morse   = nullptr;
    reading = 0;
}

int mcp_morse_count(void) {
    return reading;
}
