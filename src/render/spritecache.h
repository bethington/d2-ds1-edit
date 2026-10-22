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

/* Index 0 is transparent: it becomes skip bytes, never copy pixels. */
int  rle_encode(const DS1EDIT_INDEX_FRAME *f, DS1_RLE *out);

/* Same stream format, but index 0 is an ordinary copy pixel, so every pixel of
   the frame is drawn. For isometric floor blocks, which the game draws opaque.
   opaque_count is then w * h. */
int  rle_encode_opaque(const DS1EDIT_INDEX_FRAME *f, DS1_RLE *out);

void rle_free(DS1_RLE *r);

/* Expand into dst (w x h at dst_stride); index 0 where the sprite is
   transparent. Test and debugging helper. */
int  rle_decode(const DS1_RLE *r, uint8_t *dst, int32_t dst_stride);

#ifdef __cplusplus
}
#endif

#endif
