/* See spritecache.h. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "render/spritecache.h"
#include "core/dt1_draw.h"

/* Wider than any real sprite; protects the w * 2 and w * h arithmetic. */
#define SC_MAX_DIM (1 << 15)

int sc_zoom_ratio(int zoom, int *mul, int *div)
{
   static const int k_mul[SC_ZOOM_MAX] = { 2, 1, 1, 1, 1, 1 };
   static const int k_div[SC_ZOOM_MAX] = { 1, 1, 2, 4, 8, 16 };

   if ((zoom < 0) || (zoom >= SC_ZOOM_MAX) || (mul == NULL) || (div == NULL))
      return 0;
   *mul = k_mul[zoom];
   *div = k_div[zoom];
   return 1;
}

static int32_t floor_div(int32_t a, int32_t b)
{
   int32_t q = a / b;
   if (((a % b) != 0) && ((a < 0) != (b < 0)))
      q--;
   return q;
}

static int frame_ok(const DS1EDIT_INDEX_FRAME *f)
{
   return (f != NULL) && (f->pixels != NULL) && (f->width > 0) && (f->height > 0) &&
          (f->width <= SC_MAX_DIM) && (f->height <= SC_MAX_DIM) &&
          (f->stride >= f->width) && (f->stride <= SC_MAX_DIM) &&
          /* the last row need not carry its stride padding; dims and stride are
             capped above, so this product cannot overflow */
          ((size_t) f->stride * (size_t) (f->height - 1) + (size_t) f->width <=
           f->pixels_len);
}

int sc_zoom_frame(const DS1EDIT_INDEX_FRAME *src, int zoom, DS1EDIT_INDEX_FRAME *dst)
{
   int            mul, div;
   int32_t        w, h, x, y;
   uint8_t       *packed = NULL;
   const uint8_t *s;

   if (dst == NULL)
      return 0;
   memset(dst, 0, sizeof(*dst));
   if (!frame_ok(src) || !sc_zoom_ratio(zoom, &mul, &div))
      return 0;
   w = src->width * mul / div;
   h = src->height * mul / div;
   if ((w <= 0) || (h <= 0))
      return 0;

   dst->pixels = (uint8_t *) malloc((size_t) w * (size_t) h);
   if (dst->pixels == NULL)
      return 0;
   dst->width      = w;
   dst->height     = h;
   dst->stride     = w;
   dst->pixels_len = (size_t) w * (size_t) h;
   dst->origin_x   = floor_div(src->origin_x * mul, div);
   dst->origin_y   = floor_div(src->origin_y * mul, div);
   dst->frame      = src->frame;
   dst->direction  = src->direction;

   if (mul == 2)
   {
      for (y = 0; y < h; y++)
         for (x = 0; x < w; x++)
            dst->pixels[(size_t) y * w + x] =
               src->pixels[(size_t) (y / 2) * src->stride + (size_t) (x / 2)];
      return 1;
   }
   if (div == 1)
   {
      for (y = 0; y < h; y++)
         memcpy(dst->pixels + (size_t) y * w,
                src->pixels + (size_t) y * src->stride, (size_t) w);
      return 1;
   }

   s = src->pixels;
   if (src->stride != src->width)
   {
      packed = (uint8_t *) malloc((size_t) src->width * (size_t) src->height);
      if (packed == NULL)
      {
         free(dst->pixels);
         memset(dst, 0, sizeof(*dst));
         return 0;
      }
      for (y = 0; y < src->height; y++)
         memcpy(packed + (size_t) y * src->width,
                src->pixels + (size_t) y * src->stride, (size_t) src->width);
      s = packed;
   }
   index_buf_scale_down(s, src->width, src->height, dst->pixels, w, h);
   free(packed);
   return 1;
}

static int rle_encode_impl(const DS1EDIT_INDEX_FRAME *f, DS1_RLE *out, int opaque)
{
   size_t   cap;
   uint8_t *p, *data;
   int32_t  x, y;

   if (out == NULL)
      return 0;
   memset(out, 0, sizeof(*out));
   if (!frame_ok(f))
      return 0;

   /* Worst case per row: alternating pixels cost 3 bytes per 2 pixels, a long
      transparent gap 2 bytes per 255; 2w + 4 covers both. */
   cap  = (size_t) f->height * ((size_t) f->width * 2 + 4);
   data = (uint8_t *) malloc(cap > 0 ? cap : 1);
   out->row = (uint32_t *) malloc(((size_t) f->height + 1) * sizeof(uint32_t));
   if ((data == NULL) || (out->row == NULL))
   {
      free(data);
      free(out->row);
      memset(out, 0, sizeof(*out));
      return 0;
   }

   p = data;
   for (y = 0; y < f->height; y++)
   {
      const uint8_t *src = f->pixels + (size_t) y * f->stride;

      out->row[y] = (uint32_t) (p - data);
      x = 0;
      while (x < f->width)
      {
         int32_t skip = 0, run = 0, start, first = 1;

         while (!opaque && (x < f->width) && (src[x] == 0))
         {
            x++;
            skip++;
         }
         if (x >= f->width)
            break;                          /* trailing transparency: implicit */
         start = x;
         while ((x < f->width) && (opaque || (src[x] != 0)))
         {
            x++;
            run++;
         }
         out->opaque_count += run;
         while (skip > 255)
         {
            *p++ = 255;
            *p++ = 0;
            skip -= 255;
         }
         while (run > 0)
         {
            int32_t n = (run > 255) ? 255 : run;
            *p++ = (uint8_t) (first ? skip : 0);
            *p++ = (uint8_t) n;
            memcpy(p, src + start, (size_t) n);
            p += n;
            start += n;
            run -= n;
            first = 0;
         }
      }
   }
   out->row[f->height] = (uint32_t) (p - data);

   out->data_len = (size_t) (p - data);
   out->data     = (uint8_t *) realloc(data, out->data_len > 0 ? out->data_len : 1);
   if (out->data == NULL)
      out->data = data;                     /* shrinking failed: keep the big block */
   out->w        = f->width;
   out->h        = f->height;
   out->origin_x = f->origin_x;
   out->origin_y = f->origin_y;
   return 1;
}

int rle_encode(const DS1EDIT_INDEX_FRAME *f, DS1_RLE *out)
{
   return rle_encode_impl(f, out, 0);
}

int rle_encode_opaque(const DS1EDIT_INDEX_FRAME *f, DS1_RLE *out)
{
   return rle_encode_impl(f, out, 1);
}

void rle_free(DS1_RLE *r)
{
   if (r == NULL)
      return;
   free(r->data);
   free(r->row);
   memset(r, 0, sizeof(*r));
}

int rle_decode(const DS1_RLE *r, uint8_t *dst, int32_t dst_stride)
{
   int32_t y;

   if ((r == NULL) || (dst == NULL) || (r->row == NULL) || (dst_stride < r->w))
      return 0;
   for (y = 0; y < r->h; y++)
   {
      const uint8_t *p   = r->data + r->row[y];
      const uint8_t *end = r->data + r->row[y + 1];
      uint8_t       *out = dst + (size_t) y * dst_stride;
      int32_t        x   = 0;

      memset(out, 0, (size_t) r->w);
      while (p + 2 <= end)
      {
         int32_t n;
         x += p[0];
         n = p[1];
         p += 2;
         if ((x + n > r->w) || (n > end - p))
            return 0;
         memcpy(out + x, p, (size_t) n);
         p += n;
         x += n;
      }
   }
   return 1;
}
