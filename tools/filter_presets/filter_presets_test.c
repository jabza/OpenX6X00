/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  Host test of the filter presets (src/filter_presets.h): see the Makefile.
 */
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "filter_presets.h"
#include "wfm_filter.h"

static int checks, failed;

static void check(bool ok, int mode, int i, const char *what) {
    checks++;
    if (ok) return;
    failed++;
    printf("mode %d, preset %d: %s\n", mode, i + 1, what);
}

int main(void) {
    for (int m = 0; m <= radio_mode_last; m++) {
        const filter_preset_t *p = filter_presets(m);
        bool                   ssb = m <= radio_mode_usb_dig, cw = m == radio_mode_cw || m == radio_mode_cwr;
        int                    max = m == radio_mode_wfm ? WFM_BW_MAX / 2 : 6000;
        int                    reset_lo = ssb ? 50 : 0;
        int                    reset_hi = ssb ? 2950 : cw ? 500 : m == radio_mode_wfm ? 8000 : 4000;

        for (int i = 0; i < FILTER_PRESETS; i++) {
            char label[64];

            check(p[i].low >= 0 && p[i].low < p[i].high && p[i].high <= max, m, i, "edges the mode does not take");
            check(ssb ? p[i].low > 0 : p[i].low == 0, m, i, "a low edge only in SSB and the digital modes");
            check(p[i].low != reset_lo || p[i].high != reset_hi, m, i, "the same as Filter reset");
            check(!i || p[i].high - p[i].low > p[i - 1].high - p[i - 1].low, m, i, "not wider than the one before");
            /* text() of button_bar.cpp holds 32 bytes; CW's edges have four digits at most (key tone 1200) */
            check(snprintf(label, sizeof(label), "%s:\n%i-%i Hz", p[i].name, (int)p[i].low, (int)p[i].high) < 29, m, i,
                  "a label too long");
            /* a name says what the preset is for, not its width again ("1.8 kHz", as up to v0.3.17.5): the second
             * line has the edges. Short enough for a button, and once in a mode */
            float w;
            char  unit[4];
            check(p[i].name[0] && strlen(p[i].name) <= 10, m, i, "no name, or one too long for the button");
            check(!(sscanf(p[i].name, "%f %3s", &w, unit) == 2 && (!strcmp(unit, "Hz") || !strcmp(unit, "kHz"))), m, i,
                  "a width for a name");
            for (int k = 0; k < i; k++) check(strcmp(p[i].name, p[k].name) != 0, m, i, "a name twice in one mode");
        }
    }
    check(filter_presets(radio_mode_lsb) == filter_presets(radio_mode_usb), 0, 0, "LSB and USB keep one filter");
    check(filter_presets(radio_mode_lsb_dig) == filter_presets(radio_mode_usb_dig), 1, 0, "LSB-D and USB-D keep one");
    check(filter_presets(radio_mode_cw) == filter_presets(radio_mode_cwr), 4, 0, "CW and CW-R keep one");
    check(filter_presets(radio_mode_am) == filter_presets(radio_mode_sam), 6, 0, "AM and SAM keep one");
    printf("filter_presets: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
