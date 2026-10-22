/* See canvas.h. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "render/canvas.h"

static int32_t clamp32(int32_t v, int32_t lo, int32_t hi)
{
   if (v < lo)
      return lo;
   if (v > hi)
      return hi;
   return v;
}

static int in_clip(const DS1_CANVAS *cv, int64_t x, int64_t y)
{
   return (x >= cv->clip.x0) && (x < cv->clip.x1) &&
          (y >= cv->clip.y0) && (y < cv->clip.y1);
}

static void plot(DS1_CANVAS *cv, int64_t x, int64_t y, uint8_t c, uint8_t tag)
{
   size_t off;

   if (!in_clip(cv, x, y))
      return;
   off = (size_t) y * (size_t) cv->stride + (size_t) x;
   cv->pixels[off] = c;
   if (cv->tags != NULL)
      cv->tags[off] = tag;
}

static void span(DS1_CANVAS *cv, int32_t y, int32_t x0, int32_t x1, uint8_t c)
{
   size_t off = (size_t) y * (size_t) cv->stride + (size_t) x0;
   size_t n   = (size_t) (x1 - x0 + 1);

   memset(cv->pixels + off, c, n);
   if (cv->tags != NULL)
      memset(cv->tags + off, CANVAS_TAG_EXACT, n);
}

void canvas_init_view(DS1_CANVAS *cv, uint8_t *pixels, uint8_t *tags,
                      int32_t w, int32_t h, int32_t stride)
{
   if (cv == NULL)
      return;
   memset(cv, 0, sizeof(*cv));
   if ((pixels == NULL) || (w <= 0) || (h <= 0) || (stride < w))
      return;
   cv->pixels = pixels;
   cv->tags   = tags;
   cv->w      = w;
   cv->h      = h;
   cv->stride = stride;
   canvas_reset_clip(cv);
}

int canvas_create(DS1_CANVAS *cv, int32_t w, int32_t h, int with_tags)
{
   size_t   n;
   uint8_t *mem;

   if (cv == NULL)
      return 0;
   memset(cv, 0, sizeof(*cv));
   if ((w <= 0) || (h <= 0))
      return 0;
   if ((size_t) w > SIZE_MAX / 2 / (size_t) h)
      return 0;
   n   = (size_t) w * (size_t) h;
   mem = (uint8_t *) calloc(with_tags ? n * 2 : n, 1);
   if (mem == NULL)
      return 0;
   canvas_init_view(cv, mem, with_tags ? mem + n : NULL, w, h, w);
   cv->owned = mem;
   return 1;
}

void canvas_destroy(DS1_CANVAS *cv)
{
   if (cv == NULL)
      return;
   free(cv->owned);
   memset(cv, 0, sizeof(*cv));
}

void canvas_reset_clip(DS1_CANVAS *cv)
{
   if (cv == NULL)
      return;
   cv->clip.x0 = 0;
   cv->clip.y0 = 0;
   cv->clip.x1 = cv->w;
   cv->clip.y1 = cv->h;
}

void canvas_set_clip(DS1_CANVAS *cv, int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
   if (cv == NULL)
      return;
   cv->clip.x0 = clamp32(x0, 0, cv->w);
   cv->clip.y0 = clamp32(y0, 0, cv->h);
   cv->clip.x1 = clamp32(x1, cv->clip.x0, cv->w);
   cv->clip.y1 = clamp32(y1, cv->clip.y0, cv->h);
}

void canvas_fill(DS1_CANVAS *cv, uint8_t c)
{
   int32_t y;

   if ((cv == NULL) || (cv->pixels == NULL) || (cv->clip.x1 <= cv->clip.x0))
      return;
   for (y = cv->clip.y0; y < cv->clip.y1; y++)
      span(cv, y, cv->clip.x0, cv->clip.x1 - 1, c);
}

void canvas_putpixel(DS1_CANVAS *cv, int32_t x, int32_t y, uint8_t c)
{
   if ((cv == NULL) || (cv->pixels == NULL))
      return;
   plot(cv, x, y, c, CANVAS_TAG_EXACT);
}

void canvas_hline(DS1_CANVAS *cv, int32_t x0, int32_t x1, int32_t y, uint8_t c)
{
   int32_t t;

   if ((cv == NULL) || (cv->pixels == NULL))
      return;
   if (x0 > x1)
   {
      t  = x0;
      x0 = x1;
      x1 = t;
   }
   if ((y < cv->clip.y0) || (y >= cv->clip.y1))
      return;
   if ((x1 < cv->clip.x0) || (x0 >= cv->clip.x1))
      return;
   if (x0 < cv->clip.x0)
      x0 = cv->clip.x0;
   if (x1 > cv->clip.x1 - 1)
      x1 = cv->clip.x1 - 1;
   span(cv, y, x0, x1, c);
}

void canvas_vline(DS1_CANVAS *cv, int32_t x, int32_t y0, int32_t y1, uint8_t c)
{
   int32_t t, y;

   if ((cv == NULL) || (cv->pixels == NULL))
      return;
   if (y0 > y1)
   {
      t  = y0;
      y0 = y1;
      y1 = t;
   }
   if ((x < cv->clip.x0) || (x >= cv->clip.x1))
      return;
   if (y0 < cv->clip.y0)
      y0 = cv->clip.y0;
   if (y1 > cv->clip.y1 - 1)
      y1 = cv->clip.y1 - 1;
   for (y = y0; y <= y1; y++)
      plot(cv, x, y, c, CANVAS_TAG_EXACT);
}

void canvas_line(DS1_CANVAS *cv, int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint8_t c)
{
   int64_t dx, dy, sx, sy, err, e2, x, y;

   if ((cv == NULL) || (cv->pixels == NULL))
      return;
   if (((x0 < cv->clip.x0) && (x1 < cv->clip.x0)) ||
       ((x0 >= cv->clip.x1) && (x1 >= cv->clip.x1)) ||
       ((y0 < cv->clip.y0) && (y1 < cv->clip.y0)) ||
       ((y0 >= cv->clip.y1) && (y1 >= cv->clip.y1)))
      return;

   dx = (int64_t) x1 - x0;
   if (dx < 0)
      dx = -dx;
   dy = (int64_t) y1 - y0;
   if (dy < 0)
      dy = -dy;
   if ((dx > CANVAS_MAX_LINE_SPAN) || (dy > CANVAS_MAX_LINE_SPAN))
      return;

   sx  = (x0 < x1) ? 1 : -1;
   sy  = (y0 < y1) ? 1 : -1;
   err = dx - dy;
   x   = x0;
   y   = y0;
   for (;;)
   {
      plot(cv, x, y, c, CANVAS_TAG_LINE);
      if ((x == x1) && (y == y1))
         break;
      e2 = 2 * err;
      if (e2 > -dy)
      {
         err -= dy;
         x += sx;
      }
      if (e2 < dx)
      {
         err += dx;
         y += sy;
      }
   }
}

void canvas_rect(DS1_CANVAS *cv, int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint8_t c)
{
   canvas_hline(cv, x0, x1, y0, c);
   canvas_hline(cv, x0, x1, y1, c);
   canvas_vline(cv, x0, y0, y1, c);
   canvas_vline(cv, x1, y0, y1, c);
}

void canvas_rectfill(DS1_CANVAS *cv, int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint8_t c)
{
   int32_t t, y;

   if ((cv == NULL) || (cv->pixels == NULL))
      return;
   if (x0 > x1)
   {
      t  = x0;
      x0 = x1;
      x1 = t;
   }
   if (y0 > y1)
   {
      t  = y0;
      y0 = y1;
      y1 = t;
   }
   if ((x1 < cv->clip.x0) || (x0 >= cv->clip.x1) ||
       (y1 < cv->clip.y0) || (y0 >= cv->clip.y1))
      return;
   if (x0 < cv->clip.x0)
      x0 = cv->clip.x0;
   if (x1 > cv->clip.x1 - 1)
      x1 = cv->clip.x1 - 1;
   if (y0 < cv->clip.y0)
      y0 = cv->clip.y0;
   if (y1 > cv->clip.y1 - 1)
      y1 = cv->clip.y1 - 1;
   for (y = y0; y <= y1; y++)
      span(cv, y, x0, x1, c);
}

static void put_le32(uint8_t *p, uint32_t v)
{
   p[0] = (uint8_t) v;
   p[1] = (uint8_t) (v >> 8);
   p[2] = (uint8_t) (v >> 16);
   p[3] = (uint8_t) (v >> 24);
}

int canvas_write_dump(const DS1_CANVAS *cv, const char *path)
{
   static const uint8_t magic[8] = { 'D', 'S', '1', 'I', 'D', 'X', '1', 0 };
   uint8_t hdr[17];
   FILE   *f;
   int32_t y;
   int     ok;

   if ((cv == NULL) || (cv->pixels == NULL) || (path == NULL))
      return 0;
   memcpy(hdr, magic, sizeof(magic));
   put_le32(hdr + 8, (uint32_t) cv->w);
   put_le32(hdr + 12, (uint32_t) cv->h);
   hdr[16] = (cv->tags != NULL) ? 1 : 0;

   f = fopen(path, "wb");
   if (f == NULL)
      return 0;
   ok = (fwrite(hdr, 1, sizeof(hdr), f) == sizeof(hdr));
   for (y = 0; ok && (y < cv->h); y++)
      ok = (fwrite(cv->pixels + (size_t) y * cv->stride, 1, (size_t) cv->w, f)
            == (size_t) cv->w);
   for (y = 0; ok && (cv->tags != NULL) && (y < cv->h); y++)
      ok = (fwrite(cv->tags + (size_t) y * cv->stride, 1, (size_t) cv->w, f)
            == (size_t) cv->w);
   if (fclose(f) != 0)
      ok = 0;
   return ok;
}
