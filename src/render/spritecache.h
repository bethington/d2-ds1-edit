/* Sprite cache for the software renderer.
 *
 * Converts the decoders' raw palette-index frames (the DS1EDIT_INDEX_FRAME
 * seam, src/core/index_frame.h; DT1 blocks and COF layer frames arrive as
 * CACHED_TILE index buffers wrapped in a frame view) into game-style RLE, one
 * copy per asset per zoom level, built on first use and freed when the source
 * buffers are freed (spritecache_clear, Task 4). No Allegro dependency. */

#ifndef DS1EDIT_RENDER_SPRITECACHE_H
#define DS1EDIT_RENDER_SPRITECACHE_H

#include <stddef.h>
#include <stdint.h>

#include "core/index_frame.h"
#include "render/canvas.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Same values as ZOOM_E in structs.h (map_sw.c asserts it at compile time);
   this header stays free of the editor's Allegro-dependent structs. */
enum
{
   SC_ZOOM_21 = 0,   /* 2:1, pixel doubling */
   SC_ZOOM_11,
   SC_ZOOM_12,
   SC_ZOOM_14,
   SC_ZOOM_18,
   SC_ZOOM_116,
   SC_ZOOM_MAX
};

int  sc_zoom_ratio(int zoom, int *mul, int *div);

/* Nearest-pixel copy of `src` at `zoom` (2:1 doubles; 1:N samples
   src(x*sw/dw, y*sh/dh), the rule of index_buf_scale_down). dst->pixels is
   malloc'd; free() it. Returns 0 (dst zeroed) for invalid input or a copy that
   decimates to nothing. */
int  sc_zoom_frame(const DS1EDIT_INDEX_FRAME *src, int zoom, DS1EDIT_INDEX_FRAME *dst);

/* Flag OR'ed into a zoom code passed to the spritecache_get* calls: at 1:N
   decimate at each destination pixel's centre, source pixel floor((k + 0.5)
   * N), ceil(w / N - 0.5) pixels across -- the GPU path's nearest-texel
   sampling of a bitmap drawn N times smaller. Without the flag the copy keeps
   index_buf_scale_down's pixel k * w / dw. Used only by the parity gate's
   zoom-decimation switch (map_sw.h); 2:1 and 1:1 are the same either way. */
#define SC_ZOOM_CENTRE 0x200
/* With SC_ZOOM_CENTRE: take the source pixel one before the centre on that
   axis, floor((k + 0.5) * N) - 1. A GPU's rasteriser may round a texel
   coordinate that falls exactly on a texel boundary either way; the parity
   gate renders these variants to recognise either choice. */
#define SC_ZOOM_LOW_X  0x400
#define SC_ZOOM_LOW_Y  0x800
int  sc_zoom_frame_centre(const DS1EDIT_INDEX_FRAME *src, int zoom, DS1EDIT_INDEX_FRAME *dst);

/* Index 0 is transparent: it becomes skip bytes, never copy pixels. */
int  rle_encode(const DS1EDIT_INDEX_FRAME *f, DS1_RLE *out);

/* Same stream format, but index 0 is an ordinary copy pixel, so every pixel of
   the frame is drawn. For isometric floor blocks, which the game draws opaque.
   opaque_count is then w * h. */
int  rle_encode_opaque(const DS1EDIT_INDEX_FRAME *f, DS1_RLE *out);

/* Opaque inside a mask: every pixel whose mask byte is non-zero is a copy
   pixel, index 0 included; every other pixel is skipped. The mask is a frame of
   the same width and height. For floor tiles, whose isometric blocks the game
   writes opaque (D2Gfx 0x6fa893e0) but whose box corners lie outside every
   block. 0 for a missing or mismatched mask. */
int  rle_encode_masked(const DS1EDIT_INDEX_FRAME *f, const DS1EDIT_INDEX_FRAME *mask, DS1_RLE *out);

void rle_free(DS1_RLE *r);

/* Expand into dst (w x h at dst_stride); index 0 where the sprite is
   transparent. Test and debugging helper. */
int  rle_decode(const DS1_RLE *r, uint8_t *dst, int32_t dst_stride);

typedef struct SPRITECACHE_STATS
{
   size_t        entries;          /* cached (key, zoom) copies          */
   size_t        bytes;            /* RLE bytes held, approximately      */
   unsigned long builds;
   unsigned long hits;
   unsigned long placeholders;     /* distinct placeholder boxes built   */
   unsigned long failures_logged;
} SPRITECACHE_STATS;

/* The RLE copy of `src_1x1` at `zoom`, built on first use. `key` names the
   source buffer (the CACHED_TILE that owns the indices); the result stays
   valid until spritecache_clear(). NULL when there is nothing to draw: bad
   input, a copy that decimates to nothing, or allocation failure. */
const DS1_RLE *spritecache_get(const void *key, const DS1EDIT_INDEX_FRAME *src_1x1, int zoom);

/* Same, but index 0 is drawn like any other pixel (rle_encode_opaque): for
   isometric floor blocks. A separate entry from spritecache_get's for the same
   key and zoom. */
const DS1_RLE *spritecache_get_opaque(const void *key, const DS1EDIT_INDEX_FRAME *src_1x1, int zoom);

/* spritecache_get_opaque's entry, built with rle_encode_masked: only the
   pixels the mask marks are drawn. The mask's zoom copy is decimated by the
   same rule as the pixels. Shares the opaque slot of (key, zoom): whichever
   of the two builds it first, both return that copy. NULL for a NULL mask. */
const DS1_RLE *spritecache_get_opaque_masked(const void *key, const DS1EDIT_INDEX_FRAME *src_1x1,
                                             const DS1EDIT_INDEX_FRAME *mask_1x1, int zoom);

/* The opaque copy of (key, zoom) when it is already cached, else NULL; builds
   nothing. Lets a caller skip preparing a mask on a cache hit. */
const DS1_RLE *spritecache_find_opaque(const void *key, int zoom);

/* A w x h box filled with `index` (the magenta placeholder for a sprite that
   failed to decode). Built once per (w, h, index). NULL for index 0. */
const DS1_RLE *spritecache_placeholder(int32_t w, int32_t h, uint8_t index);

/* Log "render: <what> failed to decode; drawing a placeholder box" to stderr
   the first time `key` is reported. Returns 1 when it logged. */
int  spritecache_log_failure_once(const void *key, const char *what);

/* Free every cached copy, placeholder and failure record. Called before the
   source buffers are freed (dt1_free, anim_destroy_cof). */
void spritecache_clear(void);

void spritecache_stats(SPRITECACHE_STATS *out);

#ifdef __cplusplus
}
#endif

#endif
