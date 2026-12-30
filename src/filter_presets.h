/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  OpenX6X00 - the receive filter's presets, three for each kind of mode (DFL 2:2)
 *
 *  Beside Filter reset, which gives the filter a mode comes new with (50-2950 Hz in SSB and the digital modes, 500 Hz
 *  in CW, 0-4000 Hz in AM and NFM, 0-8000 Hz in WFM). Edges as the radio keeps them for a mode (p_mode_filter_low and
 *  _high): in CW the high one is the width, centred on the key tone, and in AM and FM it is the edge on both sides of
 *  the dial. Header only, so a host test (tools/filter_presets) checks them against what the modes take.
 */

#pragma once

#include <stdint.h>

#include "radio_types.h"

#define FILTER_PRESETS 3

typedef struct {
    const char *name;       /* the width, or in AM and FM, whose edge is not their width, a word */
    int32_t     low, high;
} filter_preset_t;

/* Voice: most of what makes speech clear is at 300 to 2700 Hz; the narrow one still reads in a contest's crowd */
static const filter_preset_t filter_presets_ssb[FILTER_PRESETS] = {
    {"1.8 kHz", 400, 2200}, {"2.2 kHz", 300, 2500}, {"2.5 kHz", 200, 2700}};

/* The digital modes around 1500 Hz: one PSK, Olivia or 500 Hz ARDOP signal; the 2300 Hz modes of VARA, ARDOP and
 * Mercury; the whole FT8 window, past the 2950 Hz Filter reset ends at */
static const filter_preset_t filter_presets_digi[FILTER_PRESETS] = {
    {"500 Hz", 1250, 1750}, {"2.4 kHz", 300, 2700}, {"3.1 kHz", 100, 3200}};

static const filter_preset_t filter_presets_cw[FILTER_PRESETS] = {
    {"150 Hz", 0, 150}, {"250 Hz", 0, 250}, {"1 kHz", 0, 1000}};

/* AM: a broadcast station with another 5 kHz away, the amateurs' AM, a clear station */
static const filter_preset_t filter_presets_am[FILTER_PRESETS] = {
    {"Narrow", 0, 2500}, {"Medium", 0, 3200}, {"Wide", 0, 5000}};

/* NFM: a weak signal, a 12.5 kHz channel, as wide as the radio goes */
static const filter_preset_t filter_presets_nfm[FILTER_PRESETS] = {
    {"Narrow", 0, 3000}, {"Medium", 0, 5000}, {"Wide", 0, 6000}};

/* Wide FM: Filter reset's 8000 is the widest, these are for a station with a strong one beside it */
static const filter_preset_t filter_presets_wfm[FILTER_PRESETS] = {
    {"Narrow", 0, 4000}, {"Medium", 0, 5500}, {"Wide", 0, 7000}};

/* The FILTER_PRESETS presets of a mode */
static inline const filter_preset_t *filter_presets(int32_t mode) {
    switch (mode) {
        case radio_mode_lsb_dig:
        case radio_mode_usb_dig:
            return filter_presets_digi;
        case radio_mode_cw:
        case radio_mode_cwr:
            return filter_presets_cw;
        case radio_mode_am:
        case radio_mode_sam:
            return filter_presets_am;
        case radio_mode_nfm:
            return filter_presets_nfm;
        case radio_mode_wfm:
            return filter_presets_wfm;
        default:
            return filter_presets_ssb;
    }
}
