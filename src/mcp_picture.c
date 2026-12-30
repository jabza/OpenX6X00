/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  OpenX6X00 - A received picture as a small JPEG (mcp_picture.h)
 */

#include "mcp_picture.h"

#include "sstv/sstv_png.h"
#include "wefax/thumb.h"

#include <stdio.h>      /* before jpeglib.h, which wants FILE */
#include <stdlib.h>
#include <string.h>
#include <jpeglib.h>
#include <setjmp.h>

#define PNG_SIDE_MAX 4096       /* of a colour picture: 3 bytes a pixel, twice while it is read */
#define OVERLAP      20         /* a quarter reaches 1/20 of the side over the middle: no word cut in two */

typedef struct {
    struct jpeg_error_mgr mgr;
    jmp_buf               jb;
} jpeg_err_t;

static void jpeg_fail(j_common_ptr c) {
    longjmp(((jpeg_err_t *)c->err)->jb, 1);
}

static bool jpeg_write(const uint8_t *px, unsigned w, unsigned h, int ch, int quality, uint8_t **out,
                       unsigned long *size) {
    struct jpeg_compress_struct c;
    jpeg_err_t                  err;

    *out  = NULL;
    *size = 0;
    c.err = jpeg_std_error(&err.mgr);
    err.mgr.error_exit = jpeg_fail;
    jpeg_create_compress(&c);
    if (setjmp(err.jb)) {
        jpeg_destroy_compress(&c);
        *out = NULL;            /* no memory: whose buffer it is by then, libjpeg does not say */
        return false;
    }
    jpeg_mem_dest(&c, out, size);
    c.image_width      = w;
    c.image_height     = h;
    c.input_components = ch;
    c.in_color_space   = ch == 1 ? JCS_GRAYSCALE : JCS_RGB;
    jpeg_set_defaults(&c);
    jpeg_set_quality(&c, quality, TRUE);
    jpeg_start_compress(&c, TRUE);
    while (c.next_scanline < h) {
        JSAMPROW row = (JSAMPROW)(px + (size_t)c.next_scanline * w * ch);

        jpeg_write_scanlines(&c, &row, 1);
    }
    jpeg_finish_compress(&c);
    jpeg_destroy_compress(&c);
    return true;
}

/* From the picture's x0, y0 a part of pw x ph pixels as ow x oh, each the mean of its box: a chart's thin lines stay */
static void shrink(const uint8_t *src, unsigned w, int ch, unsigned x0, unsigned y0, unsigned pw, unsigned ph,
                   uint8_t *dst, unsigned ow, unsigned oh) {
    for (unsigned y = 0; y < oh; y++) {
        unsigned ya = y0 + (unsigned)((uint64_t)y * ph / oh), yb = y0 + (unsigned)((uint64_t)(y + 1) * ph / oh);

        for (unsigned x = 0; x < ow; x++) {
            unsigned xa = x0 + (unsigned)((uint64_t)x * pw / ow), xb = x0 + (unsigned)((uint64_t)(x + 1) * pw / ow);

            for (int c = 0; c < ch; c++) {
                uint32_t sum = 0;

                for (unsigned yy = ya; yy < yb; yy++)
                    for (unsigned xx = xa; xx < xb; xx++) sum += src[((size_t)yy * w + xx) * ch + c];
                *dst++ = (uint8_t)(sum / ((yb - ya) * (xb - xa)));
            }
        }
    }
}

/* The part of a side of n pixels: all of it, its first half and a bit or its second */
static void part_of(unsigned n, bool all, bool second, unsigned *from, unsigned *len) {
    *len  = all ? n : n / 2 + n / OVERLAP;
    if (!*len || *len > n) *len = n;
    *from = second ? n - *len : 0;
}

bool mcp_picture_make(const char *path, bool grey, mcp_part_t part, mcp_picture_t *out) {
    unsigned      w = 0, h = 0, x, y, pw, ph, ow, oh;
    int           ch  = grey ? 1 : 3;
    uint8_t      *src = grey ? wefax_png_read_grey(path, &w, &h) : sstv_png_read(path, PNG_SIDE_MAX, true, &w, &h), *px;
    unsigned long size = 0;
    bool          ok   = false;

    memset(out, 0, sizeof(*out));
    if (!src) return false;
    part_of(w, part == MCP_PART_ALL, part == MCP_PART_TOP_RIGHT || part == MCP_PART_BOTTOM_RIGHT, &x, &pw);
    part_of(h, part == MCP_PART_ALL, part == MCP_PART_BOTTOM_LEFT || part == MCP_PART_BOTTOM_RIGHT, &y, &ph);
    ow = pw;
    oh = ph;
    if (ow > MCP_PICTURE_SIDE || oh > MCP_PICTURE_SIDE) {       /* never made larger */
        unsigned side = ow > oh ? ow : oh;

        ow = (unsigned)((uint64_t)ow * MCP_PICTURE_SIDE / side);
        oh = (unsigned)((uint64_t)oh * MCP_PICTURE_SIDE / side);
        if (!ow) ow = 1;
        if (!oh) oh = 1;
    }
    px = malloc((size_t)ow * oh * ch);
    if (px) {
        shrink(src, w, ch, x, y, pw, ph, px, ow, oh);
        /* a chart full of noise is the one that stays large: once more, coarser */
        for (int quality = 80; quality >= 20; quality -= 20) {
            free(out->jpeg);
            ok = jpeg_write(px, ow, oh, ch, quality, &out->jpeg, &size);
            if (!ok || size <= MCP_PICTURE_MAX) break;
        }
        free(px);
    }
    free(src);
    out->size = size;
    out->w = ow, out->h = oh;
    out->full_w = w, out->full_h = h;
    return ok;
}
