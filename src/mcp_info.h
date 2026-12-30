/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  OpenX6X00 - What this radio has that no one else can tell, for the web server's MCP server (Remote > Claude;
 *  webserver mcp_info.py): its own state, what its JS8 app decoded, the pictures it received, the dial frequencies set
 *  on it. It reads, and changes nothing (tools/mcp/no_tx.py looks at that)
 */

#pragma once

#include "cJSON.h"

#ifdef __cplusplus
extern "C" {
#endif

/* One request of the configurator's socket (cfg_socket.cpp), on its thread: what belongs to the LVGL thread is copied
 * there with scheduler_call, a moment each; the JSON is this thread's work, a picture its own thread's. A new JSON
 * object, the caller's; NULL: no memory, or *err says why not, a short line without quotes.
 *
 *  rx_info_list {"list":"digital"|"hfdl"}   the apps' dial frequencies, the user's among them; HFDL's ground stations
 *  rx_info_js8 {"max"}                 the messages the JS8 app decoded, the newest first; whether it is open
 *  rx_info_device {}                   the battery, the supply, GPS, clock, Bluetooth, WiFi, the station's call, place
 *  rx_info_picture {"kind":"sstv"|"wefax","name","part":0-4}   a received picture as a small JPEG;
 *                                      "ready" false while it is made: asked again until it is true */
cJSON *mcp_info_answer(const char *cmd, const cJSON *req, const char **err);

#ifdef __cplusplus
}
#endif
