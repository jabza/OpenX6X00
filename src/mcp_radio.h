/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  OpenX6X00 - What a client of the web server's MCP server may ask of the radio (webserver
 *  mcp_server.py): what the receiver is on and hears, the lists of stations, the DX spots and the FT8 decodes, and
 *  the receiver's settings. Receive only: nothing here keys the radio, sets what it transmits with or opens an app,
 *  and tools/mcp fails when this file calls anything that is not on its list of receiver functions. The questions come
 *  through the configurator's socket (cfg_socket.cpp: rx_get, rx_set, rx_spectrum, rx_broadcasts, rx_spots, rx_ft8).
 */

#pragma once

#include "cJSON.h"

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The answers are new JSON objects, the caller's; NULL: no memory, or *err says why not, a short line */

/* The receiver as it is, its signal in dBm, the open app, and "held": why a client can't tune now, "" when it can. Any
 * thread */
cJSON *mcp_radio_state(void);

/* On the air, or about to be: nothing is changed under a transmission. Why a client can't tune now, "" when it can. A
 * mode's name, NULL none. LVGL thread */
bool        mcp_radio_on_air(void);
const char *mcp_radio_held(void);

/* VFO B, borrowed by a client's tune: the client is done, or gone; and to be called now and then. LVGL thread */
void mcp_radio_done(void);
void mcp_radio_tick(void);
const char *mcp_radio_mode_name(int mode);

/* The latest spectrum, dB a bin from the low edge up; with "from" and "to" in Hz, the bins there and the noise of all.
 * One thread at a time */
cJSON *mcp_radio_spectrum(const cJSON *req, const char **err);

/* {"hz","mode","filter":[low,high],"agc","pre","att","nb","nr","sql","rfg","vol","step","span"}, those to change: all
 * checked first, then set, or none. NULL done, else why not. The display says who tuned it: {"who":"MCP"}. LVGL
 * thread */
const char *mcp_radio_set(const cJSON *req);

/* The stations of the Broadcasts app: {"list":"local"|"global"|"special","part":"all"|"fm"|"mw"|"sw","on_air":bool,
 * "search":text,"max":n}. LVGL thread */
cJSON *mcp_radio_broadcasts(const cJSON *req, const char **err);

/* The DX cluster's spots, newest first, and the open FT8 app's decodes, newest first. LVGL thread */
cJSON *mcp_radio_spots(const cJSON *req);
cJSON *mcp_radio_ft8(const cJSON *req);

#ifdef __cplusplus
}
#endif
