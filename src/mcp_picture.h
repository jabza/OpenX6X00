/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  OpenX6X00 - A received picture made small enough for a model to look at (mcp_info.c): a PNG of the card as a JPEG in
 *  memory. No screen and no radio in it: tools/mcp/picture_test.c runs it on a PC
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MCP_PICTURE_SIDE 1024           /* its longer side at most: about what the model sees of a picture */
#define MCP_PICTURE_MAX  (300 * 1024)   /* bytes of the JPEG: a third more as base64, in one answer */

/* The whole picture, or a quarter of it and a bit over, for its small print */
typedef enum {
    MCP_PART_ALL, MCP_PART_TOP_LEFT, MCP_PART_TOP_RIGHT, MCP_PART_BOTTOM_LEFT, MCP_PART_BOTTOM_RIGHT, MCP_PARTS,
} mcp_part_t;

typedef struct {
    uint8_t *jpeg;          /* malloc'ed */
    size_t   size;
    unsigned w, h;          /* the JPEG's */
    unsigned full_w, full_h;    /* the picture's on the card */
} mcp_picture_t;

/* False: not a PNG this reads, or no memory. grey: a weather chart, read as such, a third of the memory. Slow (a chart
 * takes the radio seconds): not on the LVGL thread */
bool mcp_picture_make(const char *path, bool grey, mcp_part_t part, mcp_picture_t *out);

#ifdef __cplusplus
}
#endif
