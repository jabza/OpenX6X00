/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  The Broadcasts app: the broadcast stations around the radio and the world's (dialog_broadcasts.c)
 */

#pragma once

#include "app_window.h"

#ifdef __cplusplus
extern "C" {
#endif

extern dialog_t *dialog_broadcasts;

/* The special stations' lists (special_stations.h) for another reader (mcp_radio.c), whether the app is open or not:
 * opened, false when their file is missing; and done with, which ends the rows it got. The app, when it is open, reads
 * its own again. LVGL thread */
bool dialog_broadcasts_lists_open(void);
void dialog_broadcasts_lists_done(void);

#ifdef __cplusplus
}
#endif
