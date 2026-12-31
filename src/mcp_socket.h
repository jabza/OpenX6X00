/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  OpenX6X00 - What the web server's MCP server asks on the configurator's socket (cfg_socket.cpp), receive only:
 *
 *  {"cmd":"rx_get"}, {"cmd":"rx_set",...}, {"cmd":"rx_spectrum"}, {"cmd":"rx_broadcasts",...}, {"cmd":"rx_spots",...},
 *  {"cmd":"rx_ft8",...}     mcp_radio.h has the fields. rx_set answers as rx_get, with what is now
 *  {"cmd":"rx_info_...",...}   what the radio knows: mcp_info.h
 *  {"cmd":"rx_ear",...}     the receiver lent to a decoder without a window: mcp_ear.h
 *  {"cmd":"rx_client","on":bool}, {"cmd":"rx_say",...}, {"cmd":"rx_done"}  a client is there, its words for the screen,
 *                           and what it borrowed given back: mcp_icon.h, mcp_radio.h
 *  {"cmd":"mcp_pair"}       -> {"t":"mcp_pair","wait":s}: a pair code on the radio's screen (0), or none for s seconds yet
 *  {"cmd":"mcp_pair","code":"123456","who":ip}   -> {"t":"ok"} or {"t":"err",...}: the code typed on the page
 */

#pragma once

#include "cJSON.h"

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

bool mcp_socket_is(const char *cmd);        /* one of these */

/* The answer's line, the caller's to free; NULL: *err says why not. Not on the LVGL thread */
char *mcp_socket_answer(const char *cmd, const cJSON *req, const char **err);

/* Off, by VOL held while a client is there: none gets an answer any more, a listening job ends and the radio is the
 * operator's again, and it stays so after a restart. The switch is a key's (Settings > Keys, "MCP on/off"): on, those
 * connected before are let in again. LVGL thread */
void mcp_socket_off(void);
bool mcp_socket_on(void);           /* clients are let in */
void mcp_socket_switch(void);

/* Settings > General > MCP SERVER: on also before anything is connected, which lets nobody in without a key; and how
 * many connections are kept, on or off. LVGL thread */
void mcp_socket_set(bool on);
int  mcp_socket_kept(void);

#ifdef __cplusplus
}
#endif
