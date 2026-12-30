/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  OpenX6X00 - The receiver lent to a client of the web server's MCP server (mcp_radio.h): tuned somewhere, with one of
 *  the radio's decoders on its audio and no window, then put back as the operator had it. Receive only, as mcp_radio.c:
 *  tools/mcp/no_tx.py reads this file too.
 *
 *  One session at a time. It ends when the client says so, or stops asking (EAR_LEASE_MS: the web server died), and the
 *  radio goes back to the operator's frequency, mode, filter and span (band_keep.h). It is on VFO B meanwhile: VFO A
 *  stays where the operator has it, and their A/B key is the way back to it at any time. The operator always wins: an app
 *  opened on the radio gets it back first (mcp_ear_yield), a dial, a mode or a VFO changed by hand, or a transmission,
 *  ends the session and stays.
 *
 *  Socket: {"cmd":"rx_ear","do":"start","kind":"ft8","hz":14074000, ...} -> {"t":"ear","id":1, ...}, then "read" with
 *  that id every few seconds, then "stop". "start" with the id of the session goes on in it elsewhere.
 */

#pragma once

#include "cJSON.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EAR_LEASE_MS 20000

/* One request; NULL: no memory, or *err says why not, a short line. LVGL thread */
cJSON *mcp_ear_request(const cJSON *req, const char **err);

/* An app that needs the receiver, or the way off: the session ends and the radio is the operator's again before this
 * returns. LVGL thread */
void mcp_ear_yield(void);
void mcp_ear_end(const char *why);      /* the same for another reason, a string that stays */
bool mcp_ear_on(void);          /* a session is on. Any thread */

/* The apps' audio, 11025 Hz. Audio thread */
bool mcp_ear_wants_audio(void);
void mcp_ear_put_audio(size_t n, const float *x);
/* All of it, as the recorder gets it (AUDIO_CAPTURE_RATE): for a recording of the signal. Audio thread */
void mcp_ear_put_raw(size_t n, const int16_t *x);

#ifdef __cplusplus
}
#endif
