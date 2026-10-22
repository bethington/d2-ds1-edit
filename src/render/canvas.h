/* 8-bit palette-index canvas: the software renderer's drawing surface.
 *
 * Every primitive clips against cv->clip, and canvas_set_clip() keeps the clip
 * inside the pixel buffer, so no caller-supplied coordinate can write out of
 * bounds -- sprite offsets in particular are never trusted. The optional tag
 * plane records how each pixel was last written, for the parity harness:
 * CANVAS_TAG_EXACT (copy or fill), CANVAS_TAG_TABLE (through a colour table),
 * CANVAS_TAG_LINE (canvas_line). No Allegro dependency. */

#ifndef DS1EDIT_RENDER_CANVAS_H
#define DS1EDIT_RENDER_CANVAS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CANVAS_TAG_EXACT 0
#define CANVAS_TAG_TABLE 1
#define CANVAS_TAG_LINE  2

/* Longest line canvas_line() will rasterize, in either axis. Anything longer
   comes from a corrupt coordinate and is refused rather than walked. */
#define CANVAS_MAX_LINE_SPAN (1 << 20)

typedef struct DS1_RECT
{
   int32_t x0, y0, x1, y1;          /* half-open: [x0, x1) x [y0, y1) */
} DS1_RECT;

typedef struct DS1_CANVAS
{
   uint8_t *pixels;                 /* stride * h palette indices          */
   uint8_t *tags;                   /* optional, same layout; NULL = off   */
   int32_t  w, h, stride;
   DS1_RECT clip;
   uint8_t *owned;                  /* allocation made by canvas_create    */
} DS1_CANVAS;

/* A sprite in game-style RLE. Row y's stream is data[row[y] .. row[y+1]):
   repeated (skip u8, count u8, count index bytes). Trailing transparency is
   implicit. Built by rle_encode() in spritecache.c. */
typedef struct DS1_RLE
{
   int32_t   w, h;
   int32_t   origin_x, origin_y;    /* sprite-space position of pixel (0,0) */
   uint32_t *row;                   /* h + 1 offsets into data              */
   uint8_t  *data;
   size_t    data_len;
   int32_t   opaque_count;          /* non-zero pixels                      */
} DS1_RLE;

void canvas_init_view(DS1_CANVAS *cv, uint8_t *pixels, uint8_t *tags,
                      int32_t w, int32_t h, int32_t stride);
int  canvas_create(DS1_CANVAS *cv, int32_t w, int32_t h, int with_tags);
void canvas_destroy(DS1_CANVAS *cv);

void canvas_set_clip(DS1_CANVAS *cv, int32_t x0, int32_t y0, int32_t x1, int32_t y1);
void canvas_reset_clip(DS1_CANVAS *cv);

void canvas_fill(DS1_CANVAS *cv, uint8_t c);
void canvas_putpixel(DS1_CANVAS *cv, int32_t x, int32_t y, uint8_t c);
void canvas_hline(DS1_CANVAS *cv, int32_t x0, int32_t x1, int32_t y, uint8_t c);
void canvas_vline(DS1_CANVAS *cv, int32_t x, int32_t y0, int32_t y1, uint8_t c);
void canvas_line(DS1_CANVAS *cv, int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint8_t c);
void canvas_rect(DS1_CANVAS *cv, int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint8_t c);
void canvas_rectfill(DS1_CANVAS *cv, int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint8_t c);

/* Write the indices (and tags) to `path` in the DS1IDX1 format read by
   scripts/equivalence/renderer_parity.py. 1 on success. */
int  canvas_write_dump(const DS1_CANVAS *cv, const char *path);

#ifdef __cplusplus
}
#endif

#endif
