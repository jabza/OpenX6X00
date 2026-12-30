/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  OpenX6X00 - A piece of the receiver's audio measured, for a client of the MCP server that wants to know what a signal
 *  is: its strongest parts, their width and level, what is keyed or shifted and how fast, and its waterfall. Nothing but
 *  arithmetic, so tools/mcp tests it with signals it makes.
 */

#pragma once

#include "cJSON.h"

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Levels as one JSON-safe character each: '#' to '[' */
#define MCP_LEVELS        57
#define MCP_LEVEL_CHAR(v) ((char)('#' + (v)))

/* x: n samples at rate, looked at between low and high Hz. {"rms_dbfs","noise_db","signals":[{...}],"waterfall":{...}}:
 * the signals strongest first. Frequencies are audio Hz. NULL: no memory, or under half a second of it */
cJSON *mcp_signal_measure(const float *x, size_t n, int rate, float low, float high);

#ifdef __cplusplus
}
#endif
