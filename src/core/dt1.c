/* Derived from win_ds1edit by Paul Siramy (originally dt1misc.c).
 * See NOTICE at the repository root for attribution and license status. */

#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include "structs.h"
#include "error.h"
#include "core/dt1_draw.h"
#include "misc.h"
#include "mpq/MpqView.h"
#include "core/dt1.h"
#include "core/rgba_cache.h"

#define DT1_FIXED_HEADER_SIZE 276
#define DT1_MAX_BLOCK_DIM     2048  /* far above any real tile (<= ~160 x 512) */
#define DT1_BLOCK_HEADER_SIZE 96

/* Little-endian fields of the file buffer, read byte by byte: the buffer
 * has no alignment guarantee (CODING_STANDARDS.md, "Reading game files",
 * rule 3). */
static int32_t dt1_le_i32(const UBYTE *p)
{
   return (int32_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
                    ((uint32_t)p[3] << 24));
}

static uint16_t dt1_le_u16(const UBYTE *p)
{
   return (uint16_t)(p[0] | (p[1] << 8));
}

// ==========================================================================
// check if this dt1 is already loaded (multiple ds1 can use the same dt1)
int dt1_already_loaded(char *dt1name, int *idx)
{
   int i;

   for (i = 0; i < DT1_MAX; i++)
   {
      if (stricmp(glb_dt1[i].name, dt1name) == 0)
      {
         *idx = i;
         return TRUE;
      }
   }
   *idx = -1;
   return FALSE;
}

// ==========================================================================
// memory free of a dt1
int dt1_free(int i)
{
   ALLEGRO_BITMAP *bmp_ptr;
   int size = glb_dt1[i].buff_len + glb_dt1[i].bh_buff_len;
   int z, b;

   if (strlen(glb_dt1[i].name) == 0)
      return 0;

   fprintf(stderr, "      . %s\n", glb_dt1[i].name);
   fflush(stderr);

   // bitmaps in all zoom format
   for (z = 0; z < ZM_MAX; z++)
   {
      if (glb_dt1[i].block_zoom[z] != NULL)
      {
         for (b = 0; b < glb_dt1[i].block_num; b++)
         {
            bmp_ptr = *(glb_dt1[i].block_zoom[z] + b);
            if (bmp_ptr != NULL)
            {
               size += al_get_bitmap_width(bmp_ptr) * al_get_bitmap_height(bmp_ptr) + 64 /* approx sizeof bitmap header */;
               al_destroy_bitmap(bmp_ptr);
            }
         }
         size += glb_dt1[i].bz_size[z];
         free(glb_dt1[i].block_zoom[z]);
      }

      // free cached tiles (Allegro 5 migration)
      if (glb_dt1[i].block_cache[z] != NULL)
      {
         for (b = 0; b < glb_dt1[i].block_num; b++)
         {
            cache_tile_destroy(glb_dt1[i].block_cache[z][b]);
         }
         free(glb_dt1[i].block_cache[z]);
      }
   }

   // block headers of dt1
   if (glb_dt1[i].bh_buffer != NULL)
   {
      free(glb_dt1[i].bh_buffer);
   }

   // dt1 buffer
   if (glb_dt1[i].buffer != NULL)
   {
      free(glb_dt1[i].buffer);
   }

   // end
   memset(&glb_dt1[i], 0, sizeof(DT1_S));
   return size;
}

// ==========================================================================
// a ds1 don't need to use a dt1 anymore
// if the dt1 is still use by another ds1, no change (except the usage count)
// else, free it
/* ---- keeping tilesets alive across a map switch ---- */

/* Indices retained by dt1_retain_loaded(), released by dt1_release_retained().
   A plain list rather than a flag per DT1 so the release side cannot mistake a
   newly-loaded DT1 for one it retained. */
static int s_dt1_retained[DT1_MAX];
static int s_dt1_retained_num = 0;

/* Take a reference on every currently-loaded DT1.
 *
 * Call before tearing down the old map. Without it the teardown drops the last
 * reference on each DT1 and dt1_free discards the tileset, so the map being
 * loaded next has to decode it all over again -- which is where 99.7% of a
 * sidebar click used to go. */
void dt1_retain_loaded(void)
{
   int i;

   s_dt1_retained_num = 0;
   for (i = 0; i < DT1_MAX; i++)
   {
      if (glb_dt1[i].ds1_usage > 0)
      {
         glb_dt1[i].ds1_usage++;
         s_dt1_retained[s_dt1_retained_num++] = i;
      }
   }
}

/* Drop the references taken by dt1_retain_loaded().
 *
 * Call after the new map has loaded. Anything it also wanted is still held by
 * its own reference and survives; anything it did not falls to zero here and
 * is freed, exactly as it would have been by the teardown. */
void dt1_release_retained(void)
{
   int k;

   for (k = 0; k < s_dt1_retained_num; k++)
   {
      int i = s_dt1_retained[k];

      if (i >= 0 && i < DT1_MAX && glb_dt1[i].ds1_usage > 0)
      {
         glb_dt1[i].ds1_usage--;
         if (glb_dt1[i].ds1_usage == 0)
            dt1_free(i);
      }
   }
   s_dt1_retained_num = 0;
}

int dt1_del(int i)
{
   if ((i < 0) || (i >= DT1_MAX))
      return 2;

   if (glb_dt1[i].ds1_usage <= 0)
      return 1;

   glb_dt1[i].ds1_usage--;
   if (glb_dt1[i].ds1_usage == 0)
      dt1_free(i);
   return 0;
}

// ==========================================================================
// fill the block header data of a dt1 with the data from the file
void dt1_bh_update(int i)
{
   BLOCK_S *bh_ptr = glb_dt1[i].bh_buffer;
   UBYTE *ptr;
   int b, t, idxtable[25] = {20, 21, 22, 23, 24, 15, 16, 17, 18, 19, 10, 11, 12, 13, 14, 5, 6, 7, 8, 9, 0, 1, 2, 3, 4};

   ptr = (UBYTE *)glb_dt1[i].buffer + glb_dt1[i].bh_start;
   for (b = 0; b < glb_dt1[i].block_num; b++)
   {
      bh_ptr->direction = dt1_le_i32(ptr);
      /* D2Client zero-extends this roof offset from the DT1's 16-bit word. */
      bh_ptr->roof_y = dt1_le_u16(ptr + 4);
      bh_ptr->sound = *(UBYTE *)(ptr + 6);
      bh_ptr->animated = *(UBYTE *)(ptr + 7);
      bh_ptr->size_y = dt1_le_i32(ptr + 8);
      bh_ptr->size_x = dt1_le_i32(ptr + 12);
      // skip 4 bytes : zeros1
      bh_ptr->orientation = dt1_le_i32(ptr + 20);
      bh_ptr->main_index = dt1_le_i32(ptr + 24);
      bh_ptr->sub_index = dt1_le_i32(ptr + 28);
      bh_ptr->rarity = dt1_le_i32(ptr + 32);
      // skip 4 bytes : unknown_a thru unknown_d
      for (t = 0; t < 25; t++)
         bh_ptr->sub_tiles_flags[idxtable[t]] = *(UBYTE *)(ptr + 40 + t);
      // skip 7 bytes : zeros2
      bh_ptr->tiles_ptr = dt1_le_i32(ptr + 72);
      bh_ptr->tiles_length = dt1_le_i32(ptr + 76);
      bh_ptr->tiles_number = dt1_le_i32(ptr + 80);
      // skip 12 bytes : zeros3

      // next block header
      bh_ptr++;
      ptr += 96;
   }
}

static int dt1_headers_are_valid(int i)
{
   long header_bytes;

   if (glb_dt1[i].buffer == NULL)
      return FALSE;
   if (glb_dt1[i].buff_len < DT1_FIXED_HEADER_SIZE)
      return FALSE;
   /* The second dword is flags, not a minor version. Bit 0 can be set on
    * serialized tile resources; the disk layout we decode has bits 1/2 set. */
   if (glb_dt1[i].x1 != 7 || (glb_dt1[i].x2 & ~1) != 6)
      return FALSE;
   if (glb_dt1[i].block_num < 0 || glb_dt1[i].bh_start < 0)
      return FALSE;
   if (glb_dt1[i].bh_start > glb_dt1[i].buff_len)
      return FALSE;

   header_bytes = glb_dt1[i].buff_len - glb_dt1[i].bh_start;
   if (glb_dt1[i].block_num > (header_bytes / DT1_BLOCK_HEADER_SIZE))
      return FALSE;

   return TRUE;
}

static void dt1_reset_failed_load(int i)
{
   if (glb_dt1[i].buffer != NULL)
      free(glb_dt1[i].buffer);

   memset(&glb_dt1[i], 0, sizeof(DT1_S));
}

// ==========================================================================
// fill the sub-tile structure with the right sub-header data from the file
void dt1_fill_subt(SUB_TILE_S *ptr, int i, long tiles_ptr, int s)
{
   UBYTE *st_ptr;

   st_ptr = (UBYTE *)glb_dt1[i].buffer + tiles_ptr + (20 * s);
   ptr->x_pos = (WORD)dt1_le_u16(st_ptr);
   ptr->y_pos = (WORD)dt1_le_u16(st_ptr + 2);
   // skip 2 bytes : unknown1
   ptr->x_grid = *(UBYTE *)(st_ptr + 6);
   ptr->y_grid = *(UBYTE *)(st_ptr + 7);
   ptr->format = (WORD)dt1_le_u16(st_ptr + 8);
   /* The RLE length is a 16-bit field. Bytes 12-15 are reserved, and may
    * contain data in a modded DT1 without extending this payload. */
   ptr->length = dt1_le_u16(st_ptr + 10);
   // skip 2 bytes : unknown2
   ptr->data_offset = dt1_le_i32(st_ptr + 16);
}

// ==========================================================================
// make the bitmap of 1 tile, for 1 zoom
// also creates a CACHED_TILE from the source index buffer
void dt1_zoom(ALLEGRO_BITMAP *src, int i, int b, int z,
              const uint8_t *src_indices, int src_w, int src_h)
{
   ALLEGRO_BITMAP *dst;
   CACHED_TILE *ct;
   int w = src_w, h = src_h, d = 1;
   char tmp_str[100];

   switch (z)
   {
   case ZM_21:
      d = -2;
      break; /* negative = scale up */
   case ZM_11:
      break;
   case ZM_12:
      d = 2;
      break;
   case ZM_14:
      d = 4;
      break;
   case ZM_18:
      d = 8;
      break;
   case ZM_116:
      d = 16;
      break;
   }
   if (d < 0)
   {
      w *= (-d);
      h *= (-d);
   }
   else
   {
      w /= d;
      h /= d;
   }

   if (w <= 0 || h <= 0)
      return; /* skip 0-dimension tiles */

   // create the zoomed tile bitmap
   dst = al_create_bitmap(w, h);
   if (dst == NULL)
   {
      sprintf(tmp_str, "dt1_zoom(%i, %i, %i), can't make a bitmap "
                       "of %i * %i pixels\n",
              i, b, z, w, h);
      ds1edit_error(tmp_str);
   }
   /* al_create_bitmap does not clear, and the blit alpha-blends: without this
      the transparent pixels kept whatever the allocation held */
   a5_clear(dst);
   a5_stretch_blit(src, dst, 0, 0, al_get_bitmap_width(src), al_get_bitmap_height(src), 0, 0, w, h);
   *(glb_dt1[i].block_zoom[z] + b) = dst;

   // CACHED_TILE with index data
   ct = cache_tile_create(w, h);
   if (ct != NULL)
   {
      if (d == 1)
      {
         // 1:1 zoom — direct copy from source indices
         memcpy(ct->indices, src_indices, w * h);
      }
      else
      {
         // downscale the index buffer
         index_buf_scale_down(src_indices, src_w, src_h,
                              ct->indices, w, h);
      }
   }
   glb_dt1[i].block_cache[z][b] = ct;
}

// ==========================================================================
// make all bitmaps in all zoom of all tiles of 1 dt1
void dt1_all_zoom_make(int i)
{
   BLOCK_S *b_ptr, *my_b_ptr; // pointers to current block header
   SUB_TILE_S st_ptr;         // current sub-tile header
   ALLEGRO_BITMAP *tmp_bmp;
   int b, w, h, s, x0, y0, length, y_add, z, mem_size;
   UBYTE *data;
   WORD format;
   long orientation;
   char tmp_str[100];
   int t_mi, t_si, my_idx;
   int verbose_progress = (glb_ds1edit.cmd_line.debug_mode == TRUE);
   uint8_t *idx_buf = NULL; // temporary index buffer for decoding

   b_ptr = (BLOCK_S *)glb_dt1[i].bh_buffer;

   if (verbose_progress)
   {
      fprintf(stderr, "making zoom for glb_dt1[%i] (%s) ", i, glb_dt1[i].name);
      fflush(stderr);
   }
   // get mem for table of pointers
   for (z = 0; z < ZM_MAX; z++)
   {
      mem_size = sizeof(ALLEGRO_BITMAP *) * glb_dt1[i].block_num;
      glb_dt1[i].block_zoom[z] = (ALLEGRO_BITMAP **)malloc(mem_size);
      if (glb_dt1[i].block_zoom[z] == NULL)
      {
         sprintf(tmp_str, "dt1_all_zoom_make(%i), zoom %i, not enough mem "
                          "for %i bytes\n",
                 i, z, mem_size);
         ds1edit_error(tmp_str);
      }
      memset(glb_dt1[i].block_zoom[z], 0, mem_size);
      glb_dt1[i].bz_size[z] = mem_size;

      // allocate parallel cache table
      mem_size = sizeof(CACHED_TILE *) * glb_dt1[i].block_num;
      glb_dt1[i].block_cache[z] = (CACHED_TILE **)malloc(mem_size);
      if (glb_dt1[i].block_cache[z] != NULL)
         memset(glb_dt1[i].block_cache[z], 0, mem_size);
   }

   // make the bitmaps
   for (b = 0; b < glb_dt1[i].block_num; b++) // for each blocks of a dt1
   {
      // get infos
      orientation = b_ptr->orientation;

      // prepare tmp bitmap size
      w = b_ptr->size_x;
      if ((orientation == 10) || (orientation == 11))
         w = 160; // set it to 160 because we'll draw infos over it later
      // a corrupt height is skipped below as an empty block; out of range,
      // -size_y doesn't fit an int and h -= 32 overflows
      if ((b_ptr->size_y < -DT1_MAX_BLOCK_DIM) || (b_ptr->size_y > DT1_MAX_BLOCK_DIM))
         h = 0;
      else
         h = (int)-b_ptr->size_y;

      // adjustment (which y line in the bitmap is the zero line ?)

      // by default, when orientation > 15 : lower wall
      y_add = 96;
      if ((orientation == 0) || (orientation == 15)) // floor or roof
      {
         if (b_ptr->size_y)
         {
            b_ptr->size_y = -80;
            h = 80;
            y_add = 0;
         }
      }
      else if (orientation < 15) // upper wall, shadow, special
      {
         if (b_ptr->size_y)
         {
            b_ptr->size_y += 32;
            h -= 32;
            y_add = h;
         }
      }

      // anti-bug (for empty block)
      if ((w == 0) || (h == 0)
          || (w < 0) || (h < 0) || (w > DT1_MAX_BLOCK_DIM) || (h > DT1_MAX_BLOCK_DIM))
      {
         /* also: a corrupt size must not reach the allocation below, where
          * w * h wraps a 32-bit size_t and the decoder then writes past it */
         if (verbose_progress)
         {
            fprintf(stderr, "0");
            fflush(stderr);
         }
         b_ptr++;
         continue;
      }

      // normal block (non-empty)
      //
      // Sub-tiles decode once, into palette indices; the block bitmap is made
      // from those indices below. (There used to be a second, bitmap-writing
      // decoder running alongside this one.)
      idx_buf = (uint8_t *)calloc((size_t)w * (size_t)h, 1);
      if (idx_buf == NULL)
      {
         sprintf(tmp_str, "dt1_all_zoom_make(%i), can't make an index buffer "
                          "of %i * %i pixels\n",
                 i, w, h);
         ds1edit_error(tmp_str);
         b_ptr++;
         continue;
      }

      for (s = 0; s < b_ptr->tiles_number; s++) // for each sub-tiles
      {
         /* 64-bit: tiles_ptr and data_offset come from the file, and their
          * sums wrap a 32-bit long */
         int64_t buff_len = glb_dt1[i].buff_len;
         int64_t hdr = (int64_t) b_ptr->tiles_ptr + 20 * (int64_t) s;

         // the sub-tile header and its data must lie inside the file
         if ((b_ptr->tiles_ptr < 0) || (hdr < 0) || (hdr + 20 > buff_len))
            break;

         // get the sub-tile info
         dt1_fill_subt(&st_ptr, i, b_ptr->tiles_ptr, s);
         if ((st_ptr.data_offset < 0)
             || ((int64_t) b_ptr->tiles_ptr + st_ptr.data_offset > buff_len)
             || ((int64_t) st_ptr.length
                 > buff_len - b_ptr->tiles_ptr - (int64_t) st_ptr.data_offset))
            continue;

         // get infos
         x0 = st_ptr.x_pos;
         y0 = y_add + st_ptr.y_pos;
         data = (UBYTE *)((UBYTE *)glb_dt1[i].buffer + b_ptr->tiles_ptr + st_ptr.data_offset);
         length = st_ptr.length;
         format = st_ptr.format;

         if (format == 0x0001)
            decode_sub_tile_isometric(idx_buf, w, h, x0, y0, data, length);
         else
            decode_sub_tile_normal(idx_buf, w, h, x0, y0, data, length);
      }

      // if a game's special tile, draw my own info over it
      if ((glb_ds1edit.cmd_line.no_vis_debug == FALSE) &&
          (i != 0) && ((orientation == 10) || (orientation == 11)))
      {
         // get info
         t_mi = b_ptr->main_index;
         t_si = b_ptr->sub_index;
         my_b_ptr = (BLOCK_S *)glb_dt1[0].bh_buffer;

         // search same info in my dt1
         for (my_idx = 0; my_idx < glb_dt1[0].block_num; my_idx++)
         {
            if ((my_b_ptr[my_idx].orientation == orientation) &&
                (my_b_ptr[my_idx].main_index == t_mi) &&
                (my_b_ptr[my_idx].sub_index == t_si))
            {
               // also overlay in the index buffer from the cached tile
               if (idx_buf != NULL && glb_dt1[0].block_cache[ZM_11] != NULL)
               {
                  CACHED_TILE *spr_ct = glb_dt1[0].block_cache[ZM_11][my_idx];
                  if (spr_ct != NULL)
                  {
                     int sx, sy, dy_off = h - spr_ct->height;
                     for (sy = 0; sy < spr_ct->height; sy++)
                     {
                        for (sx = 0; sx < spr_ct->width && sx < w; sx++)
                        {
                           uint8_t pidx = spr_ct->indices[sy * spr_ct->width + sx];
                           if (pidx != 0 && (dy_off + sy) >= 0)
                              idx_buf[(dy_off + sy) * w + sx] = pidx;
                        }
                     }
                  }
               }

               // stop the search
               my_idx = glb_dt1[0].block_num;
            }
         }
      }

      // the block image, from the indices
      /* Scratch surface, composed pixel by pixel then blitted once by
         dt1_zoom. It stays in system memory: on the GPU each write takes a
         texture lock (~280 ms per block against ~0.4 ms here). */
      { int prev_flags = al_get_new_bitmap_flags();
        al_set_new_bitmap_flags(ALLEGRO_MEMORY_BITMAP);
        tmp_bmp = al_create_bitmap(w, h);
        al_set_new_bitmap_flags(prev_flags); }
      if (tmp_bmp == NULL)
      {
         sprintf(tmp_str, "dt1_all_zoom_make(%i), can't make a bitmap "
                          "of %i * %i pixels\n",
                 i, w, h);
         ds1edit_error(tmp_str);
         free(idx_buf);
         idx_buf = NULL;
         b_ptr++;
         continue;
      }
      { ALLEGRO_BITMAP *prev_target = al_get_target_bitmap();
        ALLEGRO_LOCKED_REGION *blk_lock;
        int px, py;
        al_set_target_bitmap(tmp_bmp);
        blk_lock = al_lock_bitmap(tmp_bmp, ALLEGRO_PIXEL_FORMAT_ANY,
                                  ALLEGRO_LOCK_WRITEONLY);
        for (py = 0; py < h; py++)
           for (px = 0; px < w; px++)
           {
              uint8_t v = idx_buf[(size_t)py * w + px];
              al_put_pixel(px, py, v ? pal_color(v) : al_map_rgba(0, 0, 0, 0));
           }
        if (blk_lock != NULL)
           al_unlock_bitmap(tmp_bmp);
        al_set_target_bitmap(prev_target); }

      // Only generate ZM_11 (1:1) — all other zoom levels use GPU scaling
      dt1_zoom(tmp_bmp, i, b, ZM_11, idx_buf, w, h);

      // destroy tmp bitmap and index buffer
      al_destroy_bitmap(tmp_bmp);
      free(idx_buf);
      idx_buf = NULL;

      // next block header
      b_ptr++;
      if (verbose_progress)
      {
         fprintf(stderr, ".");
         fflush(stderr);
      }
   }
   if (verbose_progress)
   {
      fprintf(stderr, "\n");
      fflush(stderr);
   }
}

// ==========================================================================
// fill / make all the datas of 1 dt1
int dt1_struct_update(int i)
{
   void *ptr = glb_dt1[i].buffer;
   int size;
   char tmp[100];

   if (ptr == NULL)
      return FALSE;
   if (glb_dt1[i].buff_len < DT1_FIXED_HEADER_SIZE)
   {
      fprintf(stderr, "invalid DT1 %s: file is too small (%li bytes)\n",
              glb_dt1[i].name, glb_dt1[i].buff_len);
      fflush(stderr);
      return FALSE;
   }

   glb_dt1[i].x1 = dt1_le_i32((const UBYTE *)ptr);
   glb_dt1[i].x2 = dt1_le_i32((const UBYTE *)ptr + 4);
   glb_dt1[i].block_num = dt1_le_i32((const UBYTE *)ptr + 268);
   glb_dt1[i].bh_start = dt1_le_i32((const UBYTE *)ptr + 272);

   if (!dt1_headers_are_valid(i))
   {
      fprintf(stderr,
              "invalid DT1 %s: bad header or block table bounds (sig=%li/%li, blocks=%li, bh_start=0x%0lX, len=%li)\n",
              glb_dt1[i].name,
              glb_dt1[i].x1,
              glb_dt1[i].x2,
              glb_dt1[i].block_num,
              glb_dt1[i].bh_start,
              glb_dt1[i].buff_len);
      fflush(stderr);
      glb_dt1[i].block_num = 0;
      glb_dt1[i].bh_start = 0;
      return FALSE;
   }

   // debug
   printf("struct data of glb_dt1[%i] :\n", i);
   printf("   x1        = %li\n", glb_dt1[i].x1);
   printf("   x2        = %li\n", glb_dt1[i].x2);
   printf("   block_num = %li\n", glb_dt1[i].block_num);
   printf("   bh_start  = 0x%0lX\n", glb_dt1[i].bh_start);

   // blocks
   size = sizeof(BLOCK_S) * glb_dt1[i].block_num;
   glb_dt1[i].bh_buffer = (void *)malloc(size);
   if (glb_dt1[i].bh_buffer == NULL)
   {
      sprintf(tmp, "dt1_struct_update(%i), not enough memory for %i bytes\n",
              i, size);
      ds1edit_error(tmp);
   }
   glb_dt1[i].bh_buff_len = size;
   dt1_bh_update(i);
   dt1_all_zoom_make(i);
   return TRUE;
}

// ==========================================================================
// ask to load a dt1 from a mpq
// if the dt1 was already loaded by another ds1, just use the same dt1
//    (and update the usage counter)
// else load it
int dt1_add(char *dt1name)
{
   int i, idx, entry;
   char tmp[256];

   if (dt1_already_loaded(dt1name, &idx) == TRUE)
   {
      glb_dt1[idx].ds1_usage++;
      return idx;
   }
   else
   {
      // search the first available dt1
      for (i = 0; i < DT1_MAX; i++)
      {
         if (glb_dt1[i].ds1_usage == 0)
         {
            // this one is emtpy, now load it
            entry = misc_load_mpq_file(
                dt1name,
                (char **)&glb_dt1[i].buffer,
                &glb_dt1[i].buff_len,
                TRUE);
            if (entry == -1)
            {
               sprintf(tmp, "dt1_add() : file %s not found", dt1name);
               ds1edit_error(tmp);
            }

            // dt1 update
            strcpy(glb_dt1[i].name, dt1name);
            glb_dt1[i].ds1_usage = 1;
            if (!dt1_struct_update(i))
            {
               fprintf(stderr, "skipping invalid DT1 %s\n", dt1name);
               fflush(stderr);
               dt1_reset_failed_load(i);
               return -1;
            }

            // free the copy of the dt1 in mem
            free(glb_dt1[i].buffer);
            glb_dt1[i].buffer = NULL;
            glb_dt1[i].buff_len = 0;

            // tell to the ds1 which idx in the glb_dt1[] have been choosen
            return i;
         }
      }
      sprintf(tmp, "can't load %s from mpq,\ntoo much dt1 already loaded (%i)",
              dt1name, DT1_MAX);
      ds1edit_error(tmp);
      return -1; // useless, just for not having a vc6 warning
   }
}

// ==========================================================================
// Like dt1_add(), but the file's bytes come from the caller (`len` bytes,
// copied; the caller keeps `bytes`) instead of the archives. `dt1name` names
// the slot, so a later dt1_add() of the same name shares it. Returns the slot,
// or -1 when the bytes are not a DT1 the editor can use or no slot is free.
int dt1_add_mem(const char *dt1name, const void *bytes, size_t len)
{
   int i, idx;

   if (dt1name == NULL || strlen(dt1name) >= sizeof(glb_dt1[0].name) ||
       (bytes == NULL && len > 0) || len > (size_t)LONG_MAX)
      return -1;
   if (dt1_already_loaded((char *)dt1name, &idx) == TRUE)
   {
      glb_dt1[idx].ds1_usage++;
      return idx;
   }
   for (i = 0; i < DT1_MAX; i++)
   {
      if (glb_dt1[i].ds1_usage != 0)
         continue;
      glb_dt1[i].buffer = malloc(len > 0 ? len : 1);
      if (glb_dt1[i].buffer == NULL)
         return -1;
      if (len > 0)
         memcpy(glb_dt1[i].buffer, bytes, len);
      glb_dt1[i].buff_len = (long)len;
      snprintf(glb_dt1[i].name, sizeof(glb_dt1[i].name), "%s", dt1name);
      glb_dt1[i].ds1_usage = 1;
      if (!dt1_struct_update(i))
      {
         dt1_reset_failed_load(i);
         return -1;
      }
      free(glb_dt1[i].buffer);
      glb_dt1[i].buffer = NULL;
      glb_dt1[i].buff_len = 0;
      return i;
   }
   return -1;
}

// ==========================================================================
// to load ds1edit.dt1 from the data\ directory (not the mod_dir directory)
int dt1_add_special(char *dt1name)
{
   int i, idx, entry;
   char tmp[256];

   if (dt1_already_loaded(dt1name, &idx) == TRUE)
   {
      glb_dt1[idx].ds1_usage++;
      return idx;
   }
   else
   {
      // search the first available dt1
      for (i = 0; i < DT1_MAX; i++)
      {
         if (glb_dt1[i].ds1_usage == 0)
         {
            // load from ds1edit directory
            entry = mod_load_in_mem(".", dt1name,
                                    &glb_dt1[i].buffer, &glb_dt1[i].buff_len,
                                    TRUE);
            if (entry == -1)
            {
               sprintf(tmp, "(dt1_add_special) file %s not found", dt1name);
               ds1edit_error(tmp);
            }
            else
               printf(", found\n");

            // dt1 update
            strcpy(glb_dt1[i].name, dt1name);
            glb_dt1[i].ds1_usage = 1;
            if (!dt1_struct_update(i))
            {
               fprintf(stderr, "skipping invalid DT1 %s\n", dt1name);
               fflush(stderr);
               dt1_reset_failed_load(i);
               return -1;
            }

            // free the copy of the dt1 in mem
            free(glb_dt1[i].buffer);
            glb_dt1[i].buffer = NULL;
            glb_dt1[i].buff_len = 0;

            // tell to the ds1 which idx in the glb_dt1[] have been choosen
            return i;
         }
      }
      sprintf(tmp, "can't load %s from mpq,\ntoo much dt1 already loaded (%i)",
              dt1name, DT1_MAX);
      ds1edit_error(tmp);
      return -1; // useless, just for not having a vc6 warning
   }
}

// ==========================================================================
// rebuild all DT1 tile bitmaps from cached index data using the given palette
// call this whenever the active palette changes (act switch, gamma change)
void dt1_rebuild_bitmaps_from_cache(const RGBA_PALETTE *pal)
{
   int i, z, b;
   ALLEGRO_BITMAP *old_bmp, *new_bmp;
   CACHED_TILE *ct;

   for (i = 0; i < DT1_MAX; i++)
   {
      if (glb_dt1[i].ds1_usage == 0)
         continue;

      for (z = 0; z < ZM_MAX; z++)
      {
         if (glb_dt1[i].block_cache[z] == NULL || glb_dt1[i].block_zoom[z] == NULL)
            continue;

         for (b = 0; b < glb_dt1[i].block_num; b++)
         {
            ct = glb_dt1[i].block_cache[z][b];
            if (ct == NULL)
               continue;

            new_bmp = cache_tile_to_a5_bitmap(ct, pal);
            if (new_bmp != NULL)
            {
               old_bmp = *(glb_dt1[i].block_zoom[z] + b);
               if (old_bmp != NULL)
                  al_destroy_bitmap(old_bmp);
               *(glb_dt1[i].block_zoom[z] + b) = new_bmp;
            }
         }
      }
   }
}
