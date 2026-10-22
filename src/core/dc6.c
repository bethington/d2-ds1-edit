/* Derived from win_ds1edit by Paul Siramy (originally dc6info.c).
 * See NOTICE at the repository root for attribution and license status. */

#include "structs.h"
#include <limits.h>
#include <stdint.h>
#include "misc.h"
#include "core/dc6.h"
#include "core/cof.h"


// ==========================================================================
// Select `dst` and hold a write lock across a whole frame decode.
//
// These decoders used a5_putpixel, which switches the target bitmap twice per
// pixel. Against a memory bitmap that is merely wasteful; against a video
// bitmap -- which is what al_create_bitmap hands out once a display exists --
// every pixel takes its own texture lock and a frame costs hundreds of
// milliseconds. dt1_all_zoom_make() measured the same mistake at ~280 ms per
// block versus ~0.4 ms locked, so do here what it does there.
//
// Re-entrant by design: a caller that already holds a lock on `dst` keeps it,
// and we neither take nor release a second one.
typedef struct DC6_PIXEL_TARGET_S
{
   ALLEGRO_BITMAP * prev_target;
   int              locked_here;
} DC6_PIXEL_TARGET_S;

static void dc6_pixel_target_begin(DC6_PIXEL_TARGET_S * pt, ALLEGRO_BITMAP * dst)
{
   pt->prev_target = al_get_target_bitmap();
   pt->locked_here = 0;

   al_set_target_bitmap(dst);

   if (!al_is_bitmap_locked(dst))
      pt->locked_here = (al_lock_bitmap(dst, ALLEGRO_PIXEL_FORMAT_ANY,
                                        ALLEGRO_LOCK_READWRITE) != NULL);
}

static void dc6_pixel_target_end(DC6_PIXEL_TARGET_S * pt, ALLEGRO_BITMAP * dst)
{
   if (pt->locked_here)
      al_unlock_bitmap(dst);

   al_set_target_bitmap(pt->prev_target);
}


// ==========================================================================
typedef void (*DC6_EMIT)(void *context, int64_t x, int64_t y, uint8_t index);

static int dc6_error(char *error, size_t cap, const char *message)
{
   if (error && cap) snprintf(error, cap, "DC6: %s", message);
   return 0;
}

/* One RLE implementation for raw frames and legacy bitmap entry points.
 * A zero width disables frame-shape validation for the historical clipped
 * bitmap API, which receives only a stream and a destination origin. */
static int dc6_walk(const uint8_t *source, size_t length, int64_t x0, int64_t y0,
                     int64_t width, int64_t height, DC6_EMIT emit, void *context,
                     char *error, size_t cap)
{
   size_t pos = 0, rows = 0, count, n;
   int64_t x = x0, y = y0;
   unsigned code;
   while (pos < length)
   {
      code = source[pos++];
      if (height && rows >= (size_t)height)
         return dc6_error(error, cap, "data after final scanline");
      if (code == 0x80)
      {
         x = x0; --y; ++rows;
      }
      else
      {
         count = code & 0x7f;
         if (width && (x > x0 + width - (int64_t)count))
            return dc6_error(error, cap, "run exceeds frame width");
         if (code & 0x80) x += count;
         else
         {
            if (count > length - pos)
               return dc6_error(error, cap, "truncated literal run");
            for (n = 0; n < count; ++n) emit(context, x++, y, source[pos++]);
         }
      }
   }
   if (height && rows != (size_t)height)
      return dc6_error(error, cap, "incomplete scanlines");
   return 1;
}

typedef struct DC6_BITMAP_S { const UBYTE *remap; } DC6_BITMAP_S;
static void dc6_bitmap_pixel(void *context, int64_t x, int64_t y, uint8_t index)
{
   DC6_BITMAP_S *target = context;
   if (target->remap) index = target->remap[index];
   if (x >= INT_MIN && x <= INT_MAX && y >= INT_MIN && y <= INT_MAX)
      al_put_pixel((int)x, (int)y, pal_color(index));
}
static void dc6_bitmap_stream(void *src, ALLEGRO_BITMAP *dst, long size,
                              int x0, int y0, const UBYTE *remap)
{
   DC6_PIXEL_TARGET_S lock;
   DC6_BITMAP_S target = {remap};
   if (!dst || !src || size <= 0) return;
   dc6_pixel_target_begin(&lock, dst);
   dc6_walk(src, (size_t)size, x0, y0, 0, 0, dc6_bitmap_pixel, &target, NULL, 0);
   dc6_pixel_target_end(&lock, dst);
}
void dc6_decomp_norm(void *src, ALLEGRO_BITMAP *dst, long size, int x0, int y0)
{ dc6_bitmap_stream(src, dst, size, x0, y0, NULL); }
void dc6_decomp_cmap(void *src, ALLEGRO_BITMAP *dst, long size, int x0, int y0, UBYTE *remap)
{ dc6_bitmap_stream(src, dst, size, x0, y0, remap); }

int dc6_draw_index_frame(const DS1EDIT_INDEX_FRAME *frame, ALLEGRO_BITMAP *destination,
                         int x0, int y0, const UBYTE *remap)
{
   DC6_PIXEL_TARGET_S lock;
   DC6_BITMAP_S target = {remap};
   int x, y;
   size_t offset;
   if (!frame || !destination || !frame->pixels || frame->width <= 0 || frame->height <= 0 ||
       frame->stride < frame->width || (size_t)frame->height > SIZE_MAX/(size_t)frame->stride ||
       frame->pixels_len < (size_t)frame->stride*(size_t)frame->height) return 0;
   dc6_pixel_target_begin(&lock, destination);
   for (y = 0; y < frame->height; ++y)
      for (x = 0; x < frame->width; ++x)
      {
         offset = (size_t)y*(size_t)frame->stride + (size_t)x;
         if (!frame->write_mask || frame->write_mask[offset])
            dc6_bitmap_pixel(&target, (int64_t)x0+x, (int64_t)y0+y, frame->pixels[offset]);
      }
   dc6_pixel_target_end(&lock, destination);
   return 1;
}

static uint32_t dc6_word(const uint8_t *bytes)
{
   return (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8 |
          (uint32_t)bytes[2] << 16 | (uint32_t)bytes[3] << 24;
}
static void dc6_index_pixel(void *context, int64_t x, int64_t y, uint8_t index)
{
   DS1EDIT_INDEX_FRAME *frame = context;
   size_t offset = (size_t)y * (size_t)frame->stride + (size_t)x;
   frame->pixels[offset] = index;
   frame->write_mask[offset] = 1;
}

int dc6_decode_indices(const void *bytes, size_t len, int direction,
    DS1EDIT_INDEX_FRAME **frames, size_t *count, char *error, size_t cap)
{
   const uint8_t *data = bytes, *header;
   uint32_t dirs, per_dir, offset, width, height, length;
   uint64_t entries, pixels, total_pixels = 0;
   int64_t origin_y;
   DS1EDIT_INDEX_FRAME *result = NULL;
   size_t f;
   if (frames) *frames = NULL;
   if (count) *count = 0;
   if (error && cap) error[0] = 0;
   if (!frames || !count || !data || len < 24)
      return dc6_error(error, cap, "missing output or short header");
   if (dc6_word(data) != 6 || dc6_word(data+4) != 1 || dc6_word(data+8) != 0)
      return dc6_error(error, cap, "unsupported header");
   dirs = dc6_word(data+16); per_dir = dc6_word(data+20);
   entries = (uint64_t)dirs * per_dir;
   if (!dirs || dirs > 32 || !per_dir || entries >= 16384 ||
       entries > (len-24)/4 || direction < 0 || (uint32_t)direction >= dirs)
      return dc6_error(error, cap, "invalid direction/frame table");
   result = calloc(per_dir, sizeof *result);
   if (!result) return dc6_error(error, cap, "cannot allocate frame descriptors");
   for (f = 0; f < per_dir; ++f)
   {
      offset = dc6_word(data+24+((size_t)direction*per_dir+f)*4);
      if (offset < 24+entries*4 || offset > len || len-offset < 32)
      { dc6_error(error, cap, "invalid frame offset/header"); goto failed; }
      header = data+offset;
      width = dc6_word(header+4); height = dc6_word(header+8);
      length = dc6_word(header+28);
      pixels = (uint64_t)width * height;
      origin_y = (int32_t)dc6_word(header+16) - (int64_t)height + 1;
      /* Explicit decode resource budget: all selected frames together may
       * contain at most 64 Mi pixels (128 MiB including explicit-write masks).
       * This bounds compressed-image allocation independently of encoded size. */
      if (!width || !height || width > INT32_MAX || height > INT32_MAX ||
          pixels > SIZE_MAX || pixels > 64u*1024u*1024u - total_pixels ||
          origin_y < INT32_MIN || origin_y > INT32_MAX || length > len-offset-32)
      { dc6_error(error, cap, "invalid frame dimensions, length or decode budget"); goto failed; }
      total_pixels += pixels;
      result[f].width = result[f].stride = (int32_t)width;
      result[f].height = (int32_t)height;
      result[f].origin_x = (int32_t)dc6_word(header+12);
      result[f].origin_y = (int32_t)origin_y;
      result[f].source_flags = dc6_word(header);
      result[f].frame = (int32_t)f; result[f].direction = direction;
      result[f].pixels_len = (size_t)pixels;
      result[f].pixels = calloc((size_t)pixels, 1);
      result[f].write_mask = calloc((size_t)pixels, 1);
      if (!result[f].pixels || !result[f].write_mask)
      { dc6_error(error, cap, "cannot allocate frame pixels/mask"); goto failed; }
      if (!dc6_walk(header+32, length, 0, height-1, width, height,
                     dc6_index_pixel, &result[f], error, cap)) goto failed;
   }
   *frames = result; *count = per_dir;
   return 1;
failed:
   ds1edit_index_frames_free(result, per_dir);
   return 0;
}


// ==========================================================================
int anim_load_dc6(char *name, COF_S *cof, int lay_idx, long user_dir, UBYTE *palshift)
{
   char *buffer = NULL, error[256];
   long length = 0;
   int direction, width, height, status = 1;
   int64_t xmin = INT64_MAX, ymin = INT64_MAX, xmax = INT64_MIN, ymax = INT64_MIN;
   DS1EDIT_INDEX_FRAME *frames = NULL;
   ALLEGRO_BITMAP **bitmaps = NULL;
   size_t count = 0, f;
   LAY_INF_S *layer;
   if (!cof || lay_idx < 0 || lay_idx >= COMPOSIT_NB || user_dir < 0 || user_dir >= 32) return 1;
   switch (cof->dir)
   {
      case 1: direction = glb_ds1edit.new_dir1[user_dir]; break;
      case 4: direction = glb_ds1edit.new_dir4[user_dir]; break;
      case 8: direction = glb_ds1edit.new_dir8[user_dir]; break;
      case 16: direction = glb_ds1edit.new_dir16[user_dir]; break;
      case 32: direction = glb_ds1edit.new_dir32[user_dir]; break;
      default: return 1;
   }
   if (misc_load_mpq_file(name, &buffer, &length, FALSE) == -1 || !buffer || length < 24)
      goto cleanup;
   if (dc6_word((const uint8_t *)buffer+16) != cof->dir ||
       !dc6_decode_indices(buffer, (size_t)length, direction, &frames, &count, error, sizeof error))
      goto cleanup;
   for (f = 0; f < count; ++f)
   {
      int64_t right = (int64_t)frames[f].origin_x + frames[f].width;
      int64_t bottom = (int64_t)frames[f].origin_y + frames[f].height;
      if (frames[f].origin_x < xmin) xmin = frames[f].origin_x;
      if (frames[f].origin_y < ymin) ymin = frames[f].origin_y;
      if (right > xmax) xmax = right;
      if (bottom > ymax) ymax = bottom;
   }
   if (xmax <= xmin || ymax <= ymin || xmax-xmin > INT_MAX || ymax-ymin > INT_MAX ||
       (uint64_t)(xmax-xmin)*(uint64_t)(ymax-ymin) > (64u*1024u*1024u)/count)
      goto cleanup;
   width = (int)(xmax-xmin); height = (int)(ymax-ymin);
   bitmaps = calloc(count, sizeof *bitmaps);
   if (!bitmaps) goto cleanup;
   for (f = 0; f < count; ++f)
   {
      bitmaps[f] = al_create_bitmap(width, height);
      if (!bitmaps[f]) goto cleanup;
      a5_clear(bitmaps[f]);
      if (!dc6_draw_index_frame(&frames[f], bitmaps[f], (int)(frames[f].origin_x-xmin),
                                (int)(frames[f].origin_y-ymin), palshift)) goto cleanup;
   }
   /* Publish only a complete decoded direction. Caller owns any prior layer
    * teardown, as with the historical animation loader. */
   layer = &cof->lay_inf[lay_idx];
   layer->bmp = bitmaps; bitmaps = NULL;
   layer->bmp_num = (int)count; layer->off_x = (int)xmin; layer->off_y = (int)ymin;
   anim_build_layer_cache(layer);
   status = 0;
cleanup:
   if (bitmaps)
   {
      for (f = 0; f < count; ++f) if (bitmaps[f]) al_destroy_bitmap(bitmaps[f]);
      free(bitmaps);
   }
   ds1edit_index_frames_free(frames, count);
   free(buffer);
   return status;
}
