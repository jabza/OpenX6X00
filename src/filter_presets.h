/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  OpenX6X00 - the receive filter's presets, four for each kind of mode (DFL 2:2), named for what they are for
 *
 *  Beside Filter reset, which gives the filter a mode comes new with (50-2950 Hz in SSB and the digital modes, 500 Hz
 *  in CW, 0-4000 Hz in AM and NFM, 0-8000 Hz in WFM). Edges as the radio keeps them for a mode (p_mode_filter_low and
 *  _high): in CW the high one is the width, centred on the key tone, and in AM and FM it is the edge on both sides of
 *  the dial. Header only, so a host test (tools/filter_presets) checks them against what the modes take.
 */

#pragma once

#include <stdint.h>

#include "radio_types.h"

#define FILTER_PRESETS 4

typedef struct {
    const char *name;       /* what it is for: the button's first line, the edges are its second */
    int32_t     low, high;
} filter_preset_t;

/* Each kind's from the narrowest to the widest. Up to v0.3.17.5 there were three, SSB's, the digital modes' and CW's
 * named by their width ("1.8 kHz"), which the button's second line says anyway */

/* Voice: most of what makes speech clear is at 300 to 2700 Hz. A crowded band or a contest, where the narrow one still
 * reads; a weak station; everyday; a clear band, for the fuller sound */
static const filter_preset_t filter_presets_ssb[FILTER_PRESETS] = {
    {"Crowded", 400, 2200}, {"DX", 300, 2500}, {"Normal", 200, 2700}, {"Wide", 100, 3100}};

/* The digital modes around 1500 Hz: WSPR's 200 Hz window; one PSK, Olivia or 500 Hz ARDOP signal; the 2300 Hz modes
 * of VARA, ARDOP and Mercury; the whole FT8 window, past the 2950 Hz Filter reset ends at */
static const filter_preset_t filter_presets_digi[FILTER_PRESETS] = {
    {"WSPR", 1400, 1600}, {"PSK", 1250, 1750}, {"VARA", 300, 2700}, {"FT8", 100, 3200}};

/* CW, widths around the key tone: one weak signal out of the noise; a pile-up or a contest; easy listening on a
 * quiet band; tuning along the band for a station */
static const filter_preset_t filter_presets_cw[FILTER_PRESETS] = {
    {"Weak", 0, 150}, {"Crowded", 0, 250}, {"Relaxed", 0, 750}, {"Search", 0, 1200}};

/* AM: a weak station in the noise; a broadcast station with another 5 kHz away; speech, the amateurs' AM and the
 * air band; a clear station with music */
static const filter_preset_t filter_presets_am[FILTER_PRESETS] = {
    {"Weak", 0, 2000}, {"Crowded", 0, 2500}, {"Voice", 0, 3200}, {"Music", 0, 5000}};

/* NFM: a weak signal, and one less weak; a 12.5 kHz channel; a 25 kHz one, as wide as the radio goes */
static const filter_preset_t filter_presets_nfm[FILTER_PRESETS] = {
    {"Weak", 0, 2500}, {"Narrow", 0, 3000}, {"12.5k chan", 0, 5000}, {"25k chan", 0, 6000}};

/* Wide FM: Filter reset's 8000 is the widest, these are for a far station and for one with a strong one beside it */
static const filter_preset_t filter_presets_wfm[FILTER_PRESETS] = {
    {"DX", 0, 3000}, {"Crowded", 0, 4000}, {"Medium", 0, 5500}, {"Wide", 0, 7000}};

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
