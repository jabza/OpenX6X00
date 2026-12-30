/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  OpenX6X00 - The decoders a session of mcp_ear.h can have on the receiver, each as its app uses it but without the
 *  window. What they hear goes to ear_row() and ear_text(), from any thread
 */

#pragma once

#include "cJSON.h"
#include "radio_types.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define EAR_RATE       11025
#define EAR_MODE_ASKED (-1)

/* A signal is measured in this much audio, its frequency in the middle */
#define EAR_SIGNAL_LOW    100
#define EAR_SIGNAL_CENTRE 2000
#define EAR_SIGNAL_HIGH   3900

/* What the client asked for */
typedef struct {
    int32_t hz;             /* the dial, or for a mode with a centre the signal's own frequency */
    int     rate, shift;    /* RTTY: 1/100 baud, Hz */
    bool    reverse;
    int     tones, width;   /* Olivia, Contestia */
    bool    contestia;
    int     seconds;        /* signal: how much is measured */
    bool    again;          /* the session was on elsewhere before */
} ear_want_t;

typedef struct {
    const char  *name;
    int          mode;          /* radio_mode_t, or EAR_MODE_ASKED: the client's, or the one in use */
    int16_t      low, high;     /* the filter: 0, 0 the operator's own; low below 0, that much either side of the CW tone */
    int16_t      centre;        /* ear_mode_centre() */
    /* false: *err says why. LVGL thread, as all but feed, which is the audio thread's and never beside close */
    bool (*open)(const ear_want_t *w, const char **err);
    void (*feed)(const float *x, unsigned n);
    void (*close)(void);        /* no thread of its own runs on */
    void (*tick)(void);         /* every quarter of a second */
    void (*state)(cJSON *r);    /* what it is doing now, added to each answer */
} ear_mode_t;

const ear_mode_t *ear_mode_find(const char *name);
/* Where in the audio the decoder has the signal, Hz: the dial goes that much under it. 0: the client gave the dial */
int ear_mode_centre(const ear_mode_t *m);
/* A session begins on this dial, or goes on there: what a thread still finds of the one before is nobody's */
void ear_mode_session(int32_t dial);

/* One thing heard, the row the caller's no more; its time goes in ("at", UTC seconds) unless it has one */
void ear_row(cJSON *row);
/* Characters, put together to one row an answer */
void ear_text(const char *s);
/* The country, the distance and the bearing of a call or a locator, "" none. Not on the LVGL thread */
void ear_station(cJSON *row, const char *call, const char *grid);
/* Text from the air: printable ASCII only */
void ear_ascii(cJSON *row, const char *name, const char *text);
