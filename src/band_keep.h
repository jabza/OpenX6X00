/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  The bands an app tunes across, left as it found them. A tune into a band stores the app's frequency and mode in it
 *  (the band's memory, as a band key or a tune by hand does), so after a beacon sweep the 20 m key went to 14.100 in
 *  CW, after a Channels scan each band to its last channel in that channel's mode, and after FT8, JS8 or PSK each band
 *  visited there to its frequency in USB-D. The radio itself goes back on close (dialog_t.restore_radio,
 *  MEM_BACKUP_ID) and so does the band it was on; the others did not.
 *
 *  Every app that puts the radio back is kept: app_window.c begins and ends it, for RTTY, which has no window,
 *  screen_main.c. While it is on, each band the radio goes to, by the app, a band key, the dial, CAT or the browser, is
 *  taken as the settings file has it before anything there changes (cfg_on_band_enter), the frequencies between the bands
 *  too (they share one mode). band_keep_end() takes the radio back first (the VFO in use at the opening, then the backup
 *  memory) and puts each band's dial and the other VFO back. A power-off with the app open calls it before the
 *  settings are flushed (screen_main.c), in receive only: it retunes, so on the air the bands stay as the app left
 *  them. A second begin while it is on (the Scanner's and Propagation's own) does nothing, nor a call with no app open.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* The backup memory saved by the caller just before (mem_save(MEM_BACKUP_ID)) */
void band_keep_begin(void);
void band_keep_tune(int32_t freq);
/* False: it was not on, and the radio was left where it is */
bool band_keep_end(void);
/* The app ends because a program, a band key or the browser took the radio elsewhere: the other bands as they were, the
 * radio where it is now. For a window that puts the radio back: called just before dialog_destruct() */
void band_keep_stay(void);
