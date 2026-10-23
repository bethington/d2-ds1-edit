/* See canvas.h. */

#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#include <string.h>

#include "core/file_replace.h"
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

/* The coverage planes (parity gate): every write counts one more layer on
   the pixel; a table write deepens the stack of blends since the last opaque
   write, any other write resets it. Both saturate at 255. */
static void mark(DS1_CANVAS *cv, size_t off, size_t n, uint8_t tag)
{
   uint8_t *cov, *dep;
   size_t   i;

   if (cv->cover == NULL)
      return;
   cov = cv->cover + off;
   dep = cv->depth + off;
   for (i = 0; i < n; i++)
   {
      if (cov[i] < 255)
         cov[i]++;
      if (tag == CANVAS_TAG_TABLE)
      {
         if (dep[i] < 255)
            dep[i]++;
      }
      else
         dep[i] = 0;
   }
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
   mark(cv, off, 1, tag);
}

static void span(DS1_CANVAS *cv, int32_t y, int32_t x0, int32_t x1, uint8_t c)
{
   size_t off = (size_t) y * (size_t) cv->stride + (size_t) x0;
   size_t n   = (size_t) (x1 - x0 + 1);

   memset(cv->pixels + off, c, n);
   if (cv->tags != NULL)
      memset(cv->tags + off, CANVAS_TAG_EXACT, n);
   mark(cv, off, n, CANVAS_TAG_EXACT);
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
   size_t   n, planes = (size_t) canvas_plane_count(with_tags);
   uint8_t *mem;

   if (cv == NULL)
      return 0;
   memset(cv, 0, sizeof(*cv));
   if ((w <= 0) || (h <= 0))
      return 0;
   if ((size_t) w > SIZE_MAX / 4 / (size_t) h)
      return 0;
   n   = (size_t) w * (size_t) h;
   mem = (uint8_t *) calloc(n * planes, 1);
   if (mem == NULL)
      return 0;
   canvas_init_view(cv, mem, (with_tags & CANVAS_PLANE_TAGS) ? mem + n : NULL, w, h, w);
   if ((with_tags & CANVAS_PLANE_TAGS) && (with_tags & CANVAS_PLANE_COVERAGE))
      canvas_attach_coverage(cv, mem + 2 * n, mem + 3 * n);
   cv->owned = mem;
   return 1;
}

int canvas_plane_count(int with_tags)
{
   if (!(with_tags & CANVAS_PLANE_TAGS))
      return 1;
   return (with_tags & CANVAS_PLANE_COVERAGE) ? 4 : 2;
}

void canvas_attach_coverage(DS1_CANVAS *cv, uint8_t *cover, uint8_t *depth)
{
   if (cv == NULL)
      return;
   cv->cover = (cover != NULL) && (depth != NULL) ? cover : NULL;
   cv->depth = (cover != NULL) && (depth != NULL) ? depth : NULL;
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
   {
      span(cv, y, cv->clip.x0, cv->clip.x1 - 1, c);
      if (cv->cover != NULL)                   /* a fill is a clear: nothing drawn yet */
      {
         size_t off = (size_t) y * (size_t) cv->stride + (size_t) cv->clip.x0;
         size_t n   = (size_t) (cv->clip.x1 - cv->clip.x0);

         memset(cv->cover + off, 0, n);
         memset(cv->depth + off, 0, n);
      }
   }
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

int canvas_write_dump_file(const DS1_CANVAS *cv, const char *path)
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
   hdr[16] = (cv->tags == NULL) ? 0 : (cv->cover != NULL) ? 3 : 1;

   f = file_replace_fopen(path, "wb");
   if (f == NULL)
      return 0;
   ok = (fwrite(hdr, 1, sizeof(hdr), f) == sizeof(hdr));
   for (y = 0; ok && (y < cv->h); y++)
      ok = (fwrite(cv->pixels + (size_t) y * cv->stride, 1, (size_t) cv->w, f)
            == (size_t) cv->w);
   for (y = 0; ok && (cv->tags != NULL) && (y < cv->h); y++)
      ok = (fwrite(cv->tags + (size_t) y * cv->stride, 1, (size_t) cv->w, f)
            == (size_t) cv->w);
   for (y = 0; ok && (cv->tags != NULL) && (cv->cover != NULL) && (y < cv->h); y++)
      ok = (fwrite(cv->cover + (size_t) y * cv->stride, 1, (size_t) cv->w, f)
            == (size_t) cv->w);
   for (y = 0; ok && (cv->tags != NULL) && (cv->cover != NULL) && (y < cv->h); y++)
      ok = (fwrite(cv->depth + (size_t) y * cv->stride, 1, (size_t) cv->w, f)
            == (size_t) cv->w);
   if (fclose(f) != 0)
      ok = 0;
   return ok;
}

int canvas_write_dump(const DS1_CANVAS *cv, const char *path)
{
   char part[1100];

   if ((cv == NULL) || (cv->pixels == NULL) || (path == NULL) ||
       !file_replace_part_path(part, sizeof(part), path))
      return 0;
   if (!canvas_write_dump_file(cv, part))
   {
      file_replace_remove(part);                /* incomplete: only the part goes */
      return 0;
   }
   return file_replace(part, path, NULL, 0) == 0;          /* on failure the part is kept */
}

int canvas_dump_begin(DS1_CANVAS_DUMP *d, const char *path, int32_t w, int32_t h, int with_tags)
{
   static const uint8_t magic[8] = { 'D', 'S', '1', 'I', 'D', 'X', '1', 0 };
   uint8_t hdr[17];

   if (d == NULL)
      return 0;
   memset(d, 0, sizeof(*d));
   if ((path == NULL) || (w <= 0) || (h <= 0) || (strlen(path) >= sizeof(d->path)))
      return 0;
   strcpy(d->path, path);
   if (!file_replace_part_path(d->part, sizeof(d->part), path))
      return 0;
   d->w = w;
   d->h = h;
   d->with_tags = !(with_tags & CANVAS_PLANE_TAGS) ? 0 :
                  (with_tags & CANVAS_PLANE_COVERAGE) ? 3 : 1;
   memcpy(hdr, magic, sizeof(magic));
   put_le32(hdr + 8, (uint32_t) w);
   put_le32(hdr + 12, (uint32_t) h);
   hdr[16] = (uint8_t) d->with_tags;
   d->f = file_replace_fopen(d->part, "wb");
   if (d->f == NULL)
      return 0;
   d->ok = 1;
   if (fwrite(hdr, 1, sizeof(hdr), d->f) != sizeof(hdr))
   {
      canvas_dump_abort(d);
      return 0;
   }
   if (d->with_tags)
   {
      sprintf(d->tmp, "%s.tags.tmp", path);
      d->ft = file_replace_fopen(d->tmp, "wb");
      if (d->ft == NULL)
      {
         canvas_dump_abort(d);
         return 0;
      }
   }
   if (d->with_tags == 3)
   {
      sprintf(d->tmp_cover, "%s.cover.tmp", path);
      sprintf(d->tmp_depth, "%s.depth.tmp", path);
      d->fc = file_replace_fopen(d->tmp_cover, "wb");
      d->fd = (d->fc != NULL) ? file_replace_fopen(d->tmp_depth, "wb") : NULL;
      if (d->fd == NULL)
      {
         canvas_dump_abort(d);
         return 0;
      }
   }
   return 1;
}

int canvas_dump_band(DS1_CANVAS_DUMP *d, const DS1_CANVAS *band)
{
   int32_t y;

   if ((d == NULL) || !d->ok || (band == NULL) || (band->pixels == NULL) ||
       (band->w != d->w) || (band->h < 0) || (d->rows + band->h > d->h) ||
       (d->with_tags && (band->tags == NULL)) ||
       ((d->with_tags == 3) && (band->cover == NULL)))
   {
      if (d != NULL)
         d->ok = 0;
      return 0;
   }
   for (y = 0; d->ok && (y < band->h); y++)
      d->ok = (fwrite(band->pixels + (size_t) y * band->stride, 1, (size_t) d->w, d->f)
               == (size_t) d->w);
   for (y = 0; d->ok && d->with_tags && (y < band->h); y++)
      d->ok = (fwrite(band->tags + (size_t) y * band->stride, 1, (size_t) d->w, d->ft)
               == (size_t) d->w);
   for (y = 0; d->ok && (d->with_tags == 3) && (y < band->h); y++)
      d->ok = (fwrite(band->cover + (size_t) y * band->stride, 1, (size_t) d->w, d->fc)
               == (size_t) d->w) &&
              (fwrite(band->depth + (size_t) y * band->stride, 1, (size_t) d->w, d->fd)
               == (size_t) d->w);
   d->rows += band->h;
   return d->ok;
}

/* Close a plane's temporary file, append it to the dump when all is well,
   and remove it either way. */
static int dump_append(DS1_CANVAS_DUMP *d, FILE **fp, const char *tmp, int ok)
{
   if (*fp == NULL)
      return ok;
   if (fclose(*fp) != 0)
      ok = 0;
   *fp = NULL;
   if (ok)
   {
      FILE *t = file_replace_fopen(tmp, "rb");
      static uint8_t buf[65536];
      size_t n;

      ok = (t != NULL);
      while (ok && ((n = fread(buf, 1, sizeof(buf), t)) > 0))
         ok = (fwrite(buf, 1, n, d->f) == n);
      if (t != NULL)
         fclose(t);
   }
   file_replace_remove(tmp);
   return ok;
}

int canvas_dump_finish(DS1_CANVAS_DUMP *d)
{
   int ok;

   if (d == NULL)
      return 0;
   ok = d->ok && (d->rows == d->h) && (d->f != NULL);
   ok = dump_append(d, &d->ft, d->tmp, ok);
   ok = dump_append(d, &d->fc, d->tmp_cover, ok);
   ok = dump_append(d, &d->fd, d->tmp_depth, ok);
   if (d->f != NULL)
   {
      if (fclose(d->f) != 0)
         ok = 0;
      d->f = NULL;
      if (!ok)
         file_replace_remove(d->part);          /* incomplete: only the part goes */
      d->finished = ok;
   }
   d->ok = 0;
   return ok;
}

int canvas_dump_end(DS1_CANVAS_DUMP *d)
{
   if (!canvas_dump_finish(d))
      return 0;
   d->finished = 0;
   return file_replace(d->part, d->path, NULL, 0) == 0;    /* on failure the part is kept */
}

void canvas_dump_abort(DS1_CANVAS_DUMP *d)
{
   if (d == NULL)
      return;
   if (d->ft != NULL)
   {
      fclose(d->ft);
      d->ft = NULL;
      file_replace_remove(d->tmp);
   }
   if (d->fc != NULL)
   {
      fclose(d->fc);
      d->fc = NULL;
      file_replace_remove(d->tmp_cover);
   }
   if (d->fd != NULL)
   {
      fclose(d->fd);
      d->fd = NULL;
      file_replace_remove(d->tmp_depth);
   }
   if (d->f != NULL)
   {
      fclose(d->f);
      d->f = NULL;
      file_replace_remove(d->part);
   }
   else if (d->finished)
      file_replace_remove(d->part);             /* finished but not to be published */
   d->finished = 0;
   d->ok = 0;
}

/* ---- blend log ------------------------------------------------------------ */

void canvas_blend_log_reset(DS1_BLEND_LOG *log)
{
   if (log == NULL)
      return;
   log->n = 0;
   log->failed = 0;
   log->tables = 0;
   log->y_off = 0;
   log->width = 0;
   log->keep_y0 = INT32_MIN;
   log->keep_y1 = INT32_MAX;
}

void canvas_blend_log_table(DS1_BLEND_LOG *log, const uint8_t *table, uint8_t id)
{
   if ((log == NULL) || (table == NULL) || (log->tables >= 16))
      return;
   log->table[log->tables] = table;
   log->id[log->tables] = id;
   log->tables++;
}

static uint8_t blend_log_id(const DS1_BLEND_LOG *log, const uint8_t *table)
{
   int i;

   for (i = 0; i < log->tables; i++)
      if (log->table[i] == table)
         return log->id[i];
   return 255;
}

static void blend_log_add(DS1_BLEND_LOG *log, int64_t row, int64_t col, uint8_t id,
                          uint8_t src, uint8_t dst)
{
   uint64_t px;
   uint8_t *r;

   if ((row < log->keep_y0) || (row >= log->keep_y1) || log->failed)
      return;
   if (log->n == log->cap)
   {
      size_t   cap = log->cap ? log->cap * 2 : 65536;
      uint8_t *p = (uint8_t *) realloc(log->rec, cap * 8);

      if (p == NULL)
      {
         log->failed = 1;
         return;
      }
      log->rec = p;
      log->cap = cap;
   }
   px = (uint64_t) (row + log->y_off) * (uint64_t) log->width + (uint64_t) col;
   r = log->rec + log->n * 8;
   r[0] = (uint8_t) px;
   r[1] = (uint8_t) (px >> 8);
   r[2] = (uint8_t) (px >> 16);
   r[3] = (uint8_t) (px >> 24);
   r[4] = id;
   r[5] = src;
   r[6] = dst;
   r[7] = 0;
   log->n++;
}

int canvas_blend_log_write(const DS1_BLEND_LOG *log, const char *path)
{
   static const uint8_t magic[8] = { 'D', 'S', '1', 'B', 'L', 'O', 'G', '1' };
   uint8_t hdr[12];
   FILE   *f;
   int     ok;

   if ((log == NULL) || (path == NULL) || log->failed || (log->n > 0xFFFFFFFFu))
      return 0;
   memcpy(hdr, magic, 8);
   put_le32(hdr + 8, (uint32_t) log->n);
   f = fopen(path, "wb");
   if (f == NULL)
      return 0;
   ok = (fwrite(hdr, 1, sizeof(hdr), f) == sizeof(hdr)) &&
        ((log->n == 0) || (fwrite(log->rec, 8, log->n, f) == log->n));
   if (fclose(f) != 0)
      ok = 0;
   return ok;
}

void canvas_blend_log_free(DS1_BLEND_LOG *log)
{
   if (log == NULL)
      return;
   free(log->rec);
   log->rec = NULL;
   log->n = log->cap = 0;
}

/* ---- RLE blits ------------------------------------------------------------ */

/* One clipped run of n source pixels is written through a per-mode function,
   walking dst in direction `step` (+1, or -1 when mirrored). The run is already
   clipped, so these loops are plain int/pointer arithmetic with no per-pixel
   mode branch. Blend tables are read as T[dst * 256 + src]. */

typedef struct BLIT_TABLES
{
   const uint8_t *t1, *t2;
} BLIT_TABLES;

typedef void (*BLIT_RUN_FN)(uint8_t *, const uint8_t *, int, int, const BLIT_TABLES *);

static void run_opaque(uint8_t *d, const uint8_t *s, int n, int step, const BLIT_TABLES *t)
{
   int i;

   (void) t;
   if (step > 0)
      memcpy(d, s, (size_t) n);
   else
      for (i = 0; i < n; i++)
         d[-i] = s[i];
}

static void run_cmap(uint8_t *d, const uint8_t *s, int n, int step, const BLIT_TABLES *t)
{
   const uint8_t *cm = t->t1;
   int            i;

   if (step > 0)
      for (i = 0; i < n; i++)
         d[i] = cm[((unsigned) d[i] << 8) + s[i]];
   else
      for (i = 0; i < n; i++)
         d[-i] = cm[((unsigned) d[-i] << 8) + s[i]];
}

static void run_lit(uint8_t *d, const uint8_t *s, int n, int step, const BLIT_TABLES *t)
{
   const uint8_t *tb = t->t1;
   int            i;

   if (step > 0)
      for (i = 0; i < n; i++)
         d[i] = tb[s[i]];
   else
      for (i = 0; i < n; i++)
         d[-i] = tb[s[i]];
}

static void run_shade(uint8_t *d, const uint8_t *s, int n, int step, const BLIT_TABLES *t)
{
   const uint8_t *tb = t->t1;
   int            i;

   (void) s;
   if (step > 0)
      for (i = 0; i < n; i++)
         d[i] = tb[d[i]];
   else
      for (i = 0; i < n; i++)
         d[-i] = tb[d[-i]];
}

static void run_cmap_lit(uint8_t *d, const uint8_t *s, int n, int step, const BLIT_TABLES *t)
{
   const uint8_t *cm = t->t1, *dk = t->t2;
   int            i;

   if (step > 0)
      for (i = 0; i < n; i++)
         d[i] = cm[((unsigned) d[i] << 8) + dk[s[i]]];
   else
      for (i = 0; i < n; i++)
         d[-i] = cm[((unsigned) d[-i] << 8) + dk[s[i]]];
}

static int rle_ok(const DS1_CANVAS *cv, const DS1_RLE *spr)
{
   return (cv != NULL) && (cv->pixels != NULL) && (spr != NULL) &&
          (spr->row != NULL) && (spr->data != NULL) && (spr->w > 0) && (spr->h > 0);
}

/* Source row sy of spr, its pixel (0, sy) landing at canvas (x, dy). */
static void blit_rle_row(DS1_CANVAS *cv, const DS1_RLE *spr, int32_t sy, int64_t x, int64_t dy,
                         int flip, BLIT_RUN_FN run, const BLIT_TABLES *tb, uint8_t tag)
{
   const uint8_t *p, *end;
   int64_t        sx = 0;
   uint8_t       *drow, *trow;

   if ((dy < cv->clip.y0) || (dy >= cv->clip.y1))
      return;
   drow = cv->pixels + (size_t) dy * (size_t) cv->stride;
   trow = (cv->tags != NULL) ? cv->tags + (size_t) dy * (size_t) cv->stride : NULL;
   p    = spr->data + spr->row[sy];
   end  = spr->data + spr->row[sy + 1];

   while (p + 2 <= end)
   {
      int64_t n, d0, lo, hi;

      sx += p[0];
      n = p[1];
      p += 2;
      if (n > end - p)
         n = end - p;                    /* a truncated run draws what it has */

      /* Pixel k of this run lands at d0 + k, or d0 - k when flipped. Work
         out the k range that stays inside the clip once per run, in 64-bit,
         so no offset can wrap; the pixel loop then uses plain ints. */
      if (!flip)
      {
         d0 = x + sx;
         lo = cv->clip.x0 - d0;
         hi = cv->clip.x1 - d0;
      }
      else
      {
         d0 = x + (spr->w - 1 - sx);
         lo = d0 - (cv->clip.x1 - 1);
         hi = d0 - cv->clip.x0 + 1;
      }
      if (lo < 0)
         lo = 0;
      if (hi > n)
         hi = n;

      if (hi > lo)
      {
         int     m   = (int) (hi - lo);
         int64_t dx0 = flip ? d0 - lo : d0 + lo;        /* where pixel `lo` lands */
         int64_t low = flip ? dx0 - (m - 1) : dx0;      /* leftmost written pixel */

         uint8_t before[256];
         int     k, logged = (cv->log != NULL) && (tag == CANVAS_TAG_TABLE) && (tb != NULL);

         for (k = 0; logged && (k < m); k++)
            before[k] = drow[flip ? dx0 - k : dx0 + k];
         run(drow + dx0, p + lo, m, flip ? -1 : 1, tb);
         if (logged)
         {
            uint8_t id = blend_log_id(cv->log, tb->t1);

            for (k = 0; k < m; k++)
               blend_log_add(cv->log, dy, flip ? dx0 - k : dx0 + k, id, p[lo + k], before[k]);
         }
         if (trow != NULL)
            memset(trow + low, tag, (size_t) m);
         mark(cv, (size_t) dy * (size_t) cv->stride + (size_t) low, (size_t) m, tag);
      }
      p += n;
      sx += n;
   }
}

static void blit_rle(DS1_CANVAS *cv, const DS1_RLE *spr, int32_t x, int32_t y,
                     int flip, BLIT_RUN_FN run, const BLIT_TABLES *tb, uint8_t tag)
{
   int32_t sy;

   if (!rle_ok(cv, spr))
      return;
   flip = (flip != 0);

   for (sy = 0; sy < spr->h; sy++)
   {
      int64_t dy = (int64_t) y + sy;

      if (dy < cv->clip.y0)
         continue;
      if (dy >= cv->clip.y1)
         break;
      blit_rle_row(cv, spr, sy, x, dy, flip, run, tb, tag);
   }
}

void canvas_blit_rle(DS1_CANVAS *cv, const DS1_RLE *spr, int32_t x, int32_t y, int flip)
{
   blit_rle(cv, spr, x, y, flip, run_opaque, NULL, CANVAS_TAG_EXACT);
}

void canvas_blit_rle_cmap(DS1_CANVAS *cv, const DS1_RLE *spr, int32_t x, int32_t y,
                          int flip, const uint8_t *cmap)
{
   BLIT_TABLES t;

   if (cmap == NULL)
      return;
   t.t1 = cmap;
   t.t2 = NULL;
   blit_rle(cv, spr, x, y, flip, run_cmap, &t, CANVAS_TAG_TABLE);
}

void canvas_blit_rle_lit(DS1_CANVAS *cv, const DS1_RLE *spr, int32_t x, int32_t y,
                         int flip, const uint8_t *table)
{
   BLIT_TABLES t;

   if (table == NULL)
      return;
   t.t1 = table;
   t.t2 = NULL;
   blit_rle(cv, spr, x, y, flip, run_lit, &t, CANVAS_TAG_TABLE);
}

void canvas_blit_rle_shade(DS1_CANVAS *cv, const DS1_RLE *spr, int32_t x, int32_t y,
                           int flip, const uint8_t *table)
{
   BLIT_TABLES t;

   if (table == NULL)
      return;
   t.t1 = table;
   t.t2 = NULL;
   blit_rle(cv, spr, x, y, flip, run_shade, &t, CANVAS_TAG_TABLE);
}

void canvas_blit_rle_shadow(DS1_CANVAS *cv, const DS1_RLE *spr, int32_t x, int32_t y,
                            const uint8_t *table)
{
   BLIT_TABLES t;
   int32_t     k;

   if ((table == NULL) || !rle_ok(cv, spr))
      return;
   t.t1 = table;
   t.t2 = NULL;
   /* output row k (0 = bottom) is source row h-1-2k, one pixel further left
      per row up, on the sprite's own bottom line */
   for (k = 0; 2 * k < spr->h; k++)
      blit_rle_row(cv, spr, spr->h - 1 - 2 * k, (int64_t) x - k,
                   (int64_t) y + spr->h - 1 - k, 0, run_shade, &t, CANVAS_TAG_TABLE);
}

void canvas_blit_rle_cmap_lit(DS1_CANVAS *cv, const DS1_RLE *spr, int32_t x, int32_t y,
                              int flip, const uint8_t *cmap, const uint8_t *dark, uint8_t tag)
{
   BLIT_TABLES t;

   if ((cmap == NULL) || (dark == NULL))
      return;
   t.t1 = cmap;
   t.t2 = dark;
   blit_rle(cv, spr, x, y, flip, run_cmap_lit, &t, tag);
}

static int clamp_row(int r)
{
   return (r < 1) ? 1 : (r > 32) ? 32 : r;
}

/* The interpolated row along one sprite row, walked one pixel at a time:
   row(i) = (left * (wd - i) + right * i + area / 2) / area
          = (num0 + step * i) / area,  num0 = left * wd + area / 2,
   kept as quotient q and remainder r (0 <= r < area), so each pixel costs
   two additions and a compare instead of a division. Exact: the same
   floor division as the closed form (num is never negative). */
typedef struct GOURAUD_WALK
{
   int64_t q, r, sq, sr, area;
} GOURAUD_WALK;

static void gouraud_walk_start(GOURAUD_WALK *g, int64_t left, int64_t right,
                               int64_t wd, int64_t area)
{
   int64_t num0 = left * wd + area / 2, step = right - left;

   g->area = area;
   g->q    = num0 / area;
   g->r    = num0 % area;
   g->sq   = step / area;
   g->sr   = step % area;
   if (g->sr < 0)                       /* floor division for a falling row */
   {
      g->sr += area;
      g->sq -= 1;
   }
}

static void gouraud_walk_next(GOURAUD_WALK *g)
{
   g->q += g->sq;
   g->r += g->sr;
   if (g->r >= g->area)
   {
      g->r -= g->area;
      g->q += 1;
   }
}

void canvas_blit_rle_gouraud(DS1_CANVAS *cv, const DS1_RLE *spr, int32_t x, int32_t y,
                             const uint8_t (*dark)[256], int tl, int tr, int br, int bl)
{
   int32_t sy;
   int64_t wd, ht, area;

   if ((cv == NULL) || (cv->pixels == NULL) || (spr == NULL) || (dark == NULL) ||
       (spr->row == NULL) || (spr->data == NULL) || (spr->w <= 0) || (spr->h <= 0))
      return;
   tl = clamp_row(tl);
   tr = clamp_row(tr);
   br = clamp_row(br);
   bl = clamp_row(bl);
   wd   = (spr->w > 1) ? spr->w - 1 : 1;
   ht   = (spr->h > 1) ? spr->h - 1 : 1;
   area = wd * ht;

   for (sy = 0; sy < spr->h; sy++)
   {
      int64_t        dy = (int64_t) y + sy;
      int64_t        sx = 0;
      const uint8_t *p, *end;
      uint8_t       *drow, *trow;
      GOURAUD_WALK   g;

      if (dy < cv->clip.y0)
         continue;
      if (dy >= cv->clip.y1)
         break;
      /* the row's end values, scaled by ht; the walk divides by area once */
      gouraud_walk_start(&g, (int64_t) tl * (ht - sy) + (int64_t) bl * sy,
                         (int64_t) tr * (ht - sy) + (int64_t) br * sy, wd, area);
      drow = cv->pixels + (size_t) dy * (size_t) cv->stride;
      trow = (cv->tags != NULL) ? cv->tags + (size_t) dy * (size_t) cv->stride : NULL;
      p    = spr->data + spr->row[sy];
      end  = spr->data + spr->row[sy + 1];

      while (p + 2 <= end)
      {
         int64_t n, d0, lo, hi, k;

         for (k = 0; k < p[0]; k++)          /* skipped pixels still advance */
            gouraud_walk_next(&g);
         sx += p[0];
         n = p[1];
         p += 2;
         if (n > end - p)
            n = end - p;
         d0 = (int64_t) x + sx;
         lo = cv->clip.x0 - d0;
         hi = cv->clip.x1 - d0;
         if (lo < 0)
            lo = 0;
         if (hi > n)
            hi = n;
         for (k = 0; k < n; k++)
         {
            if ((k >= lo) && (k < hi))
               drow[d0 + k] = dark[clamp_row((int) g.q)][p[k]];
            gouraud_walk_next(&g);
         }
         if ((trow != NULL) && (hi > lo))
            memset(trow + d0 + lo, CANVAS_TAG_TABLE, (size_t) (hi - lo));
         if (hi > lo)
            mark(cv, (size_t) dy * (size_t) cv->stride + (size_t) (d0 + lo),
                 (size_t) (hi - lo), CANVAS_TAG_TABLE);
         p += n;
         sx += n;
      }
   }
}
