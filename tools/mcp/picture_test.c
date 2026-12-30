/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  OpenX6X00 - Host test of src/mcp_picture.c: a received picture as a small JPEG for a model. PNGs made here are read
 *  back as the JPEG: its size, the colour of each quarter, the parts, one that will not get small, files that are none.
 *  picture_test <a folder to write its pictures in>
 */

#include "../../src/mcp_picture.h"

#include <png.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <jpeglib.h>

static char dir[400], path[512];
static int  failed;

#define CHECK(cond, ...)                                        \
    do {                                                        \
        if (!(cond)) {                                          \
            failed++;                                           \
            printf("FAIL line %d: %s: ", __LINE__, #cond);      \
            printf(__VA_ARGS__);                                \
            printf("\n");                                       \
        }                                                       \
    } while (0)

/* Its quarters red, green, blue and white; in grey 0, 80, 160 and 240; or noise */
static uint8_t pixel(unsigned x, unsigned y, unsigned w, unsigned h, int c, bool grey, bool noise) {
    static const uint8_t rgb[4][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 255}};
    int                  q = (x >= w / 2) + 2 * (y >= h / 2);

    return noise ? (uint8_t)(rand() >> 7) : grey ? (uint8_t)(q * 80) : rgb[q][c];
}

static void png_make(const char *name, unsigned w, unsigned h, bool grey, bool noise) {
    int       ch  = grey ? 1 : 3;
    uint8_t  *px  = malloc((size_t)w * h * ch), *p = px;
    png_image img = {.version = PNG_IMAGE_VERSION, .width = w, .height = h,
                     .format = grey ? PNG_FORMAT_GRAY : PNG_FORMAT_RGB};

    for (unsigned y = 0; y < h; y++)
        for (unsigned x = 0; x < w; x++)
            for (int c = 0; c < ch; c++) *p++ = pixel(x, y, w, h, c, grey, noise);
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    CHECK(png_image_write_to_file(&img, path, 0, px, 0, NULL), "%s", img.message);
    free(px);
}

/* The JPEG's pixels, RGB or grey, and that its size is the one said */
static uint8_t *unpack(const mcp_picture_t *p, int ch) {
    struct jpeg_decompress_struct d;
    struct jpeg_error_mgr         err;
    uint8_t                      *px = calloc((size_t)p->w * p->h, ch);

    d.err = jpeg_std_error(&err);
    jpeg_create_decompress(&d);
    jpeg_mem_src(&d, p->jpeg, p->size);
    jpeg_read_header(&d, TRUE);
    jpeg_start_decompress(&d);
    if (d.output_width == p->w && d.output_height == p->h && d.output_components == ch) {
        while (d.output_scanline < d.output_height) {
            JSAMPROW row = px + (size_t)d.output_scanline * p->w * ch;

            jpeg_read_scanlines(&d, &row, 1);
        }
        jpeg_finish_decompress(&d);
    } else {
        CHECK(false, "the JPEG is %ux%u of %d", d.output_width, d.output_height, d.output_components);
    }
    jpeg_destroy_decompress(&d);
    return px;
}

static bool near(const uint8_t *px, const mcp_picture_t *p, int ch, double x, double y, int r, int g, int b) {
    const uint8_t *q       = px + ((size_t)(y * p->h) * p->w + (size_t)(x * p->w)) * ch;
    int            want[3] = {r, g, b};

    for (int c = 0; c < ch; c++)
        if (abs(q[c] - want[c]) > 12) return false;
    return true;
}

static void whole(const char *name, unsigned w, unsigned h, bool grey, unsigned ow, unsigned oh) {
    mcp_picture_t p;
    int           ch = grey ? 1 : 3;

    png_make(name, w, h, grey, false);
    CHECK(mcp_picture_make(path, grey, MCP_PART_ALL, &p), "%s", name);
    if (!p.jpeg) return;
    CHECK(p.w == ow && p.h == oh && p.full_w == w && p.full_h == h, "%s: %ux%u of %ux%u", name, p.w, p.h, p.full_w,
          p.full_h);
    CHECK(p.size > 100 && p.size <= MCP_PICTURE_MAX, "%s: %zu bytes", name, p.size);
    uint8_t *px = unpack(&p, ch);
    if (grey)
        CHECK(near(px, &p, 1, .25, .25, 0, 0, 0) && near(px, &p, 1, .75, .25, 80, 0, 0) &&
              near(px, &p, 1, .25, .75, 160, 0, 0) && near(px, &p, 1, .75, .75, 240, 0, 0), "%s: quarters", name);
    else
        CHECK(near(px, &p, 3, .25, .25, 255, 0, 0) && near(px, &p, 3, .75, .25, 0, 255, 0) &&
              near(px, &p, 3, .25, .75, 0, 0, 255) && near(px, &p, 3, .75, .75, 255, 255, 255), "%s: quarters", name);
    free(px);
    free(p.jpeg);
}

int main(int argc, char **argv) {
    static const int grey_of[MCP_PARTS] = {0, 0, 80, 160, 240};
    mcp_picture_t    p;

    if (argc != 2) return 2;
    snprintf(dir, sizeof(dir), "%s", argv[1]);

    whole("test_sstv.png", 320, 256, false, 320, 256);          /* as it is: never made larger */
    whole("test_large.png", 1600, 1200, false, 1024, 768);
    whole("test_chart.png", 1810, 2400, true, 772, 1024);

    /* a quarter of a chart is as sharp as the chart, and mostly its own */
    png_make("test_chart.png", 1810, 1200, true, false);
    for (int part = MCP_PART_TOP_LEFT; part < MCP_PARTS; part++) {
        CHECK(mcp_picture_make(path, true, part, &p), "part %d", part);
        if (!p.jpeg) continue;
        CHECK(p.w == 905 + 90 && p.h == 600 + 60, "part %d: %ux%u", part, p.w, p.h);
        uint8_t *px = unpack(&p, 1);
        CHECK(near(px, &p, 1, .5, .5, grey_of[part], 0, 0), "part %d", part);
        free(px);
        free(p.jpeg);
    }

    png_make("test_noise.png", 1500, 1500, false, true);        /* nothing is harder to make small */
    CHECK(mcp_picture_make(path, false, MCP_PART_ALL, &p) && p.size <= MCP_PICTURE_MAX, "noise: %zu bytes", p.size);
    free(p.jpeg);

    CHECK(!mcp_picture_make("/nonexistent.png", false, MCP_PART_ALL, &p) && !p.jpeg, "no file");
    snprintf(path, sizeof(path), "%s/test_none.png", dir);
    FILE *f = fopen(path, "w");
    fputs("not a picture", f);
    fclose(f);
    CHECK(!mcp_picture_make(path, false, MCP_PART_ALL, &p) && !p.jpeg, "no PNG, colour");
    CHECK(!mcp_picture_make(path, true, MCP_PART_ALL, &p) && !p.jpeg, "no PNG, grey");

    if (failed)
        printf("FAIL: %d\n", failed);
    else
        printf("OK: pictures made small for a model\n");
    return failed != 0;
}
