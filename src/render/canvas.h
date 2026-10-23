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
#include <stdio.h>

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

/* Blend log (parity gate): every pixel written through a table is recorded
   with the table's id, the source index and the destination index it
   replaced, so a stack of blends can be replayed exactly. Tables are known
   by pointer (canvas_blend_log_table); an unknown one is logged as id 255.
   Only rows [keep_y0, keep_y1) are kept; a record's pixel is
   (row + y_off) * width + column. */
typedef struct DS1_BLEND_LOG
{
   uint8_t       *rec;                /* 8 bytes per record: u32 pixel, id, src, dst, 0 */
   size_t         n, cap;
   const uint8_t *table[16];
   uint8_t        id[16];
   int            tables;
   int64_t        y_off, width;
   int32_t        keep_y0, keep_y1;
   int            failed;             /* an allocation failed: the log is incomplete */
} DS1_BLEND_LOG;

void canvas_blend_log_reset(DS1_BLEND_LOG *log);
void canvas_blend_log_table(DS1_BLEND_LOG *log, const uint8_t *table, uint8_t id);
/* "DS1BLOG1", u32 record count, the records. 1 on success. */
int  canvas_blend_log_write(const DS1_BLEND_LOG *log, const char *path);
void canvas_blend_log_free(DS1_BLEND_LOG *log);

typedef struct DS1_CANVAS
{
   uint8_t *pixels;                 /* stride * h palette indices          */
   uint8_t *tags;                   /* optional, same layout; NULL = off   */
   uint8_t *cover, *depth;          /* optional coverage planes (parity
                                       gate): layers written on the pixel,
                                       table writes since the last opaque
                                       one; NULL = off                    */
   DS1_BLEND_LOG *log;              /* optional blend log; NULL = off      */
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
/* with_tags: CANVAS_PLANE_TAGS for the tag plane (1 keeps its old meaning),
   plus CANVAS_PLANE_COVERAGE for the coverage and depth planes. */
#define CANVAS_PLANE_TAGS     1
#define CANVAS_PLANE_COVERAGE 2
int  canvas_create(DS1_CANVAS *cv, int32_t w, int32_t h, int with_tags);
/* Planes a canvas of these flags holds, the index plane included (1, 2 or 4). */
int  canvas_plane_count(int with_tags);
/* Turn the coverage planes on for a view (same layout as pixels), NULL = off. */
void canvas_attach_coverage(DS1_CANVAS *cv, uint8_t *cover, uint8_t *depth);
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

/* RLE blits. (x, y) is where sprite pixel (0,0) lands; with `flip` (an editor
   feature, the game has none) the sprite is mirrored horizontally inside the
   same w-wide box. Every write is clipped. Tables are flat: cmap is 256x256
   indexed [dst * 256 + src], as the game's blend tables are read (D2CMP
   0x6fe20270: *d = T[*d * 0x100 + s]); table is 256 entries. A NULL table
   draws nothing. The opaque blit tags EXACT, the others TABLE. */
void canvas_blit_rle      (DS1_CANVAS *cv, const DS1_RLE *spr, int32_t x, int32_t y, int flip);
void canvas_blit_rle_cmap (DS1_CANVAS *cv, const DS1_RLE *spr, int32_t x, int32_t y, int flip,
                           const uint8_t *cmap);    /* dst = cmap[dst*256 + src] (blend) */
void canvas_blit_rle_lit  (DS1_CANVAS *cv, const DS1_RLE *spr, int32_t x, int32_t y, int flip,
                           const uint8_t *table);   /* dst = table[src] (darkness on the sprite) */
void canvas_blit_rle_shade(DS1_CANVAS *cv, const DS1_RLE *spr, int32_t x, int32_t y, int flip,
                           const uint8_t *table);   /* dst = table[dst] under opaque pixels (shadows) */
/* The game's unit shadow (D2CMP 0x6fe1fec0): every second source row, from
   the bottom one up, so the shadow is half height; each output row one pixel
   left of the row below it (a shear); dst = table[dst] under opaque pixels.
   Output row k (k = 0 the bottom) is source row h-1-2k, drawn at
   (x - k, y + h - 1 - k): the shadow stands on the sprite's bottom line.
   Never mirrored. Tags TABLE. */
void canvas_blit_rle_shadow(DS1_CANVAS *cv, const DS1_RLE *spr, int32_t x, int32_t y,
                            const uint8_t *table);
/* Translucent lit layer: darken the source first, then blend, as the game does
   (DrawImage 0x6f8765e0): dst = cmap[dst*256 + dark[src]]. `tag` is the value
   written to the tag plane (CANVAS_TAG_TABLE for a normal translucent layer). */
void canvas_blit_rle_cmap_lit(DS1_CANVAS *cv, const DS1_RLE *spr, int32_t x, int32_t y, int flip,
                              const uint8_t *cmap, const uint8_t *dark, uint8_t tag);

/* Per-pixel darkness, the game's Gouraud tile path (D2Gfx 0x6fa8abf0): the
   darkness row of sprite pixel (i, j) is interpolated bilinearly between the
   four corner rows over the sprite's box,
      row = (tl*(W-i)*(H-j) + tr*i*(H-j) + br*i*j + bl*(W-i)*j + W*H/2) / (W*H),
   W = w - 1 and H = h - 1 (1 for a one-pixel side), and the pixel becomes
   dark[row][src]. dark holds rows 0..32; corner rows are clamped to 1..32, the
   game's levels. Tiles are never mirrored, so there is no flip. Tags TABLE. */
void canvas_blit_rle_gouraud(DS1_CANVAS *cv, const DS1_RLE *spr, int32_t x, int32_t y,
                             const uint8_t (*dark)[256], int tl, int tr, int br, int bl);

/* Write the indices (and tags) in the DS1IDX1 format read by
   scripts/equivalence/renderer_parity.py. 1 on success. The flag byte after
   the size is 0 (indices only), 1 (then the tag plane) or 3 (then the tag,
   coverage and depth planes).
   canvas_write_dump() writes <path>.ds1part and moves it over <path> in one
   step (core/file_replace.h), so <path> holds its old bytes or the complete
   new file, never a truncated one: a failed write removes only the part, and
   if only the final move failed the complete part is kept.
   canvas_write_dump_file() writes exactly `path`, directly (for a caller that
   is already writing to a part file of its own). */
int  canvas_write_dump(const DS1_CANVAS *cv, const char *path);
int  canvas_write_dump_file(const DS1_CANVAS *cv, const char *path);

/* The same file written band by band, for maps too large to hold in one
   canvas: indices stream to `path` as bands arrive, tags to `path` + ".tags.tmp"
   and are appended on canvas_dump_end(), so the result is byte for byte what
   canvas_write_dump writes for the whole canvas. Every band is w wide; its tag
   plane is used when with_tags is set and the band has one. */
typedef struct DS1_CANVAS_DUMP
{
   FILE   *f, *ft, *fc, *fd;
   char    path[1040];
   char    part[1052];             /* written here (<path>.ds1part), then moved over path */
   char    tmp[1052];
   char    tmp_cover[1052], tmp_depth[1052];
   int32_t w, h, rows;
   int     with_tags, ok;
   int     finished;               /* the part is complete and not yet published */
} DS1_CANVAS_DUMP;

int  canvas_dump_begin(DS1_CANVAS_DUMP *d, const char *path, int32_t w, int32_t h, int with_tags);
int  canvas_dump_band(DS1_CANVAS_DUMP *d, const DS1_CANVAS *band);
/* canvas_dump_finish(): 1 only when exactly h rows were written and nothing
   failed; always closes the files and removes the temporary tags file. On
   success the complete <path>.ds1part stays for the caller to publish
   (file_replace(d->part, d->path, ...)) or discard (canvas_dump_abort); on
   failure it is removed.
   canvas_dump_end(): finish, then move the part over <path> in one step. 1
   when <path> holds the new dump; 0 otherwise, with <path> unchanged (and the
   complete part kept if only the move failed). <path> is never truncated. */
int  canvas_dump_finish(DS1_CANVAS_DUMP *d);
int  canvas_dump_end(DS1_CANVAS_DUMP *d);
/* The caller gave up: close and remove the part (open or finished) and the
   temporary file. Never touches <path>. */
void canvas_dump_abort(DS1_CANVAS_DUMP *d);

#ifdef __cplusplus
}
#endif

#endif
