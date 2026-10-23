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

int sc_zoom_frame_centre(const DS1EDIT_INDEX_FRAME *src, int zoom, DS1EDIT_INDEX_FRAME *dst)
{
   int     mul, div, low_x = (zoom & SC_ZOOM_LOW_X) != 0, low_y = (zoom & SC_ZOOM_LOW_Y) != 0;
   int32_t w, h, x, y, sx, sy;

   zoom &= ~(SC_ZOOM_CENTRE | SC_ZOOM_LOW_X | SC_ZOOM_LOW_Y);
   if (dst == NULL)
      return 0;
   memset(dst, 0, sizeof(*dst));
   if (!frame_ok(src) || !sc_zoom_ratio(zoom, &mul, &div))
      return 0;
   if (div == 1)
      return sc_zoom_frame(src, zoom, dst);
   /* k such that (k + 0.5) * div < width: floor((2w + div - 1) / (2 div)) */
   w = (2 * src->width + div - 1) / (2 * div);
   h = (2 * src->height + div - 1) / (2 * div);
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
   for (y = 0; y < h; y++)
   {
      sy = (2 * y + 1) * div / 2 - low_y;
      for (x = 0; x < w; x++)
      {
         sx = (2 * x + 1) * div / 2 - low_x;
         dst->pixels[(size_t) y * w + x] = src->pixels[(size_t) sy * src->stride + (size_t) sx];
      }
   }
   return 1;
}

/* opaque: index 0 is a copy pixel. mask (with opaque): only pixels whose mask
   byte is non-zero are copy pixels, index 0 included; the rest are skipped. */
static int rle_encode_impl(const DS1EDIT_INDEX_FRAME *f, const DS1EDIT_INDEX_FRAME *mask,
                           DS1_RLE *out, int opaque)
{
   size_t   cap;
   uint8_t *p, *data;
   int32_t  x, y;

   if (out == NULL)
      return 0;
   memset(out, 0, sizeof(*out));
   if (!frame_ok(f))
      return 0;
   if ((mask != NULL) && (!frame_ok(mask) || (mask->width != f->width) ||
                          (mask->height != f->height)))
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
      const uint8_t *msk = (mask != NULL) ? mask->pixels + (size_t) y * mask->stride : NULL;

      out->row[y] = (uint32_t) (p - data);
      x = 0;
      while (x < f->width)
      {
         int32_t skip = 0, run = 0, start, first = 1;

         while ((x < f->width) && (msk != NULL ? (msk[x] == 0) : (!opaque && (src[x] == 0))))
         {
            x++;
            skip++;
         }
         if (x >= f->width)
            break;                          /* trailing transparency: implicit */
         start = x;
         while ((x < f->width) && (msk != NULL ? (msk[x] != 0) : (opaque || (src[x] != 0))))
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
   return rle_encode_impl(f, NULL, out, 0);
}

int rle_encode_opaque(const DS1EDIT_INDEX_FRAME *f, DS1_RLE *out)
{
   return rle_encode_impl(f, NULL, out, 1);
}

int rle_encode_masked(const DS1EDIT_INDEX_FRAME *f, const DS1EDIT_INDEX_FRAME *mask, DS1_RLE *out)
{
   if (mask == NULL)
   {
      if (out != NULL)
         memset(out, 0, sizeof(*out));
      return 0;
   }
   return rle_encode_impl(f, mask, out, 1);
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

/* ---- the cache ------------------------------------------------------------- */

typedef struct SC_ENTRY
{
   const void *key;            /* NULL = empty slot */
   int32_t     zoom;
   DS1_RLE    *rle;            /* separately allocated: stable address */
} SC_ENTRY;

#define SC_PLACEHOLDER_MAX 16
#define SC_FAIL_MAX        4096

static SC_ENTRY          *s_tab;
static size_t             s_cap, s_count;
static SPRITECACHE_STATS  s_stats;

static struct
{
   int      used;
   int32_t  w, h;
   uint8_t  index;
   DS1_RLE  rle;
} s_ph[SC_PLACEHOLDER_MAX];

static const void *s_failed[SC_FAIL_MAX];
static size_t      s_failed_count;

static size_t sc_slot(const void *key, int32_t zoom, size_t cap)
{
   uint64_t h = (uint64_t) (uintptr_t) key;

   h ^= (uint64_t) (uint32_t) zoom * UINT64_C(0x9E3779B97F4A7C15);
   h ^= h >> 33;
   h *= UINT64_C(0xFF51AFD7ED558CCD);
   h ^= h >> 33;
   return (size_t) h & (cap - 1);
}

static int sc_grow(void)
{
   size_t    new_cap = s_cap ? s_cap * 2 : 1024, i, j;
   SC_ENTRY *nt = (SC_ENTRY *) calloc(new_cap, sizeof(*nt));

   if (nt == NULL)
      return 0;
   for (i = 0; i < s_cap; i++)
   {
      if (s_tab[i].key == NULL)
         continue;
      j = sc_slot(s_tab[i].key, s_tab[i].zoom, new_cap);
      while (nt[j].key != NULL)
         j = (j + 1) & (new_cap - 1);
      nt[j] = s_tab[i];
   }
   free(s_tab);
   s_tab = nt;
   s_cap = new_cap;
   return 1;
}

static SC_ENTRY *sc_find(const void *key, int32_t zoom)
{
   size_t j;

   if (s_cap == 0)
      return NULL;
   j = sc_slot(key, zoom, s_cap);
   while (s_tab[j].key != NULL)
   {
      if ((s_tab[j].key == key) && (s_tab[j].zoom == zoom))
         return &s_tab[j];
      j = (j + 1) & (s_cap - 1);
   }
   return NULL;
}

static size_t rle_bytes(const DS1_RLE *r)
{
   return r->data_len + ((size_t) r->h + 1) * sizeof(uint32_t) + sizeof(*r);
}

/* The opaque copy of a sprite is its own entry: the zoom field carries a flag. */
#define SC_OPAQUE_FLAG 0x100

static int sc_encode(const DS1EDIT_INDEX_FRAME *f, const DS1EDIT_INDEX_FRAME *mask,
                     DS1_RLE *r, int opaque)
{
   if (mask != NULL)
      return rle_encode_masked(f, mask, r);
   return opaque ? rle_encode_opaque(f, r) : rle_encode(f, r);
}

static const DS1_RLE *sc_get(const void *key, const DS1EDIT_INDEX_FRAME *src_1x1,
                             const DS1EDIT_INDEX_FRAME *mask_1x1, int zoom, int opaque)
{
   SC_ENTRY            *e;
   DS1_RLE             *r;
   DS1EDIT_INDEX_FRAME  zf, zm;
   int                  ok, mul, div, tag, centre = (zoom & SC_ZOOM_CENTRE) != 0, flags;
   size_t               j;
   int (*zoom_fn)(const DS1EDIT_INDEX_FRAME *, int, DS1EDIT_INDEX_FRAME *);

   flags = zoom & (SC_ZOOM_CENTRE | SC_ZOOM_LOW_X | SC_ZOOM_LOW_Y);
   zoom &= ~(SC_ZOOM_CENTRE | SC_ZOOM_LOW_X | SC_ZOOM_LOW_Y);
   if ((key == NULL) || (src_1x1 == NULL) || !sc_zoom_ratio(zoom, &mul, &div))
      return NULL;
   if ((div == 1) || !centre)
      flags = 0;                      /* the same copy: share the entry */
   zoom_fn = flags ? sc_zoom_frame_centre : sc_zoom_frame;
   tag = zoom | (opaque ? SC_OPAQUE_FLAG : 0) | flags;
   e = sc_find(key, tag);
   if (e != NULL)
   {
      s_stats.hits++;
      return e->rle;
   }

   r = (DS1_RLE *) calloc(1, sizeof(*r));
   if (r == NULL)
      return NULL;
   if (zoom == SC_ZOOM_11)
      ok = sc_encode(src_1x1, mask_1x1, r, opaque);
   else
   {
      ok = zoom_fn(src_1x1, zoom | flags, &zf);
      if (ok && (mask_1x1 != NULL))
      {
         /* the mask decimates by the same rule, so it stays on its pixels */
         ok = zoom_fn(mask_1x1, zoom | flags, &zm);
         if (ok)
         {
            ok = sc_encode(&zf, &zm, r, opaque);
            free(zm.pixels);
         }
         free(zf.pixels);
      }
      else if (ok)
      {
         ok = sc_encode(&zf, NULL, r, opaque);
         free(zf.pixels);
      }
   }
   if (!ok)
   {
      free(r);
      return NULL;
   }
   if (((s_count + 1) * 10 > s_cap * 7) && !sc_grow())
   {
      rle_free(r);
      free(r);
      return NULL;
   }
   j = sc_slot(key, tag, s_cap);
   while (s_tab[j].key != NULL)
      j = (j + 1) & (s_cap - 1);
   s_tab[j].key  = key;
   s_tab[j].zoom = tag;
   s_tab[j].rle  = r;
   s_count++;
   s_stats.entries = s_count;
   s_stats.bytes  += rle_bytes(r);
   s_stats.builds++;
   return r;
}

const DS1_RLE *spritecache_get(const void *key, const DS1EDIT_INDEX_FRAME *src_1x1, int zoom)
{
   return sc_get(key, src_1x1, NULL, zoom, 0);
}

const DS1_RLE *spritecache_get_opaque(const void *key, const DS1EDIT_INDEX_FRAME *src_1x1, int zoom)
{
   return sc_get(key, src_1x1, NULL, zoom, 1);
}

const DS1_RLE *spritecache_get_opaque_masked(const void *key, const DS1EDIT_INDEX_FRAME *src_1x1,
                                             const DS1EDIT_INDEX_FRAME *mask_1x1, int zoom)
{
   if (mask_1x1 == NULL)
      return NULL;
   return sc_get(key, src_1x1, mask_1x1, zoom, 1);
}

const DS1_RLE *spritecache_find_opaque(const void *key, int zoom)
{
   SC_ENTRY *e;
   int       flags = zoom & (SC_ZOOM_CENTRE | SC_ZOOM_LOW_X | SC_ZOOM_LOW_Y), mul, div;

   zoom &= ~(SC_ZOOM_CENTRE | SC_ZOOM_LOW_X | SC_ZOOM_LOW_Y);
   if ((key == NULL) || (zoom < 0) || (zoom >= SC_ZOOM_MAX) || !sc_zoom_ratio(zoom, &mul, &div))
      return NULL;
   if ((div == 1) || !(flags & SC_ZOOM_CENTRE))
      flags = 0;
   e = sc_find(key, zoom | SC_OPAQUE_FLAG | flags);
   if (e == NULL)
      return NULL;
   s_stats.hits++;
   return e->rle;
}

const DS1_RLE *spritecache_placeholder(int32_t w, int32_t h, uint8_t index)
{
   DS1EDIT_INDEX_FRAME f;
   uint8_t *px;
   int i;

   if ((w <= 0) || (h <= 0) || (w > 4096) || (h > 4096) || (index == 0))
      return NULL;
   for (i = 0; i < SC_PLACEHOLDER_MAX; i++)
      if (s_ph[i].used && (s_ph[i].w == w) && (s_ph[i].h == h) && (s_ph[i].index == index))
         return &s_ph[i].rle;
   for (i = 0; i < SC_PLACEHOLDER_MAX; i++)
      if (!s_ph[i].used)
         break;
   if (i == SC_PLACEHOLDER_MAX)
      return NULL;

   px = (uint8_t *) malloc((size_t) w * (size_t) h);
   if (px == NULL)
      return NULL;
   memset(px, index, (size_t) w * (size_t) h);
   memset(&f, 0, sizeof(f));
   f.width      = w;
   f.height     = h;
   f.stride     = w;
   f.pixels     = px;
   f.pixels_len = (size_t) w * (size_t) h;
   if (!rle_encode(&f, &s_ph[i].rle))
   {
      free(px);
      return NULL;
   }
   free(px);
   s_ph[i].used  = 1;
   s_ph[i].w     = w;
   s_ph[i].h     = h;
   s_ph[i].index = index;
   s_stats.placeholders++;
   return &s_ph[i].rle;
}

int spritecache_log_failure_once(const void *key, const char *what)
{
   size_t i;

   if ((key == NULL) || (s_failed_count >= SC_FAIL_MAX))
      return 0;
   for (i = 0; i < s_failed_count; i++)
      if (s_failed[i] == key)
         return 0;
   s_failed[s_failed_count++] = key;
   fprintf(stderr, "render: %s failed to decode; drawing a placeholder box\n",
           (what != NULL) ? what : "a sprite");
   fflush(stderr);
   s_stats.failures_logged++;
   return 1;
}

void spritecache_clear(void)
{
   size_t i;
   int    p;

   for (i = 0; i < s_cap; i++)
   {
      if (s_tab[i].rle != NULL)
      {
         rle_free(s_tab[i].rle);
         free(s_tab[i].rle);
      }
   }
   free(s_tab);
   s_tab   = NULL;
   s_cap   = 0;
   s_count = 0;
   for (p = 0; p < SC_PLACEHOLDER_MAX; p++)
      if (s_ph[p].used)
         rle_free(&s_ph[p].rle);
   memset(s_ph, 0, sizeof(s_ph));
   s_failed_count = 0;
   memset(&s_stats, 0, sizeof(s_stats));
}

void spritecache_stats(SPRITECACHE_STATS *out)
{
   if (out != NULL)
      *out = s_stats;
}
