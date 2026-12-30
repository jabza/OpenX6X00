/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  OpenX6X00 - Every Morse signal in the receiver's audio read at once, for the MCP server's listening
 *  (mcp_ear_modes.c): the filter is open for some kHz, a spectrum of the audio finds the tones, and each gets a receiver
 *  of its own (src/cw_decoder), up to MORSE_MAX. What has no text of sense, a carrier or a noise, gives its receiver up
 *  again.
 */

#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MORSE_LOW  150      /* Hz of the audio that is looked at */
#define MORSE_HIGH 5000
#define MORSE_MAX  8        /* the strongest */

/* One station's text so far: after a pause, a long line, or at its end. hz: its tone. On the thread that feeds */
typedef void (*mcp_morse_text_t)(float hz, float wpm, float snr_db, const char *text);

bool mcp_morse_open(mcp_morse_text_t text);     /* false: no memory */
void mcp_morse_feed(const float *x, unsigned n);    /* 11025 Hz */
void mcp_morse_close(void);                     /* the last texts come out of it. Never beside the feed */
int  mcp_morse_count(void);                     /* signals being read. Any thread */

#ifdef __cplusplus
}
#endif
