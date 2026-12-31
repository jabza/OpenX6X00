/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  OpenX6X00 - "MCP" in the frequency strip, left of the RX tag: gone while the web server's MCP server (mcp_socket.h)
 *  is off, dim, as NR or NB off, while it is on, and lit while a client is connected. The protocol has no connection of
 *  its own, only requests: it counts as one from a client's first until MCP_ICON_MS without any, and while the receiver
 *  is lent to a listening job (mcp_ear.h). Under it, small, what is being done: the client's own words, else the job's.
 *  LVGL thread
 */

#pragma once

#include "cJSON.h"
#include "lvgl/lvgl.h"

#include <stdbool.h>

#define MCP_ICON_MS (5 * 60 * 1000)

/* screen: the main one; label: the strip's, made as its others and placed in their row; fit: the strip lays itself out
 * again */
void mcp_icon_init(lv_obj_t *screen, lv_obj_t *label, void (*fit)(void));
/* A client asked something; false: its access was taken away */
void mcp_icon_client(bool on);
bool mcp_icon_lit(void);        /* a client is connected */
/* What the listening job does; "" no more */
void mcp_icon_doing(const char *text);
/* The client's words, {"text","popup","who"}: the line, until "" or the client is gone; or with popup, a message over
 * the screen. NULL done, else why not */
const char *mcp_icon_say(const cJSON *req);
