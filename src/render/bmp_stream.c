#include <stdlib.h>
#include <string.h>

#include "core/file_replace.h"
#include "render/bmp_stream.h"

#define BMP_HEADER_BYTES 54

static void put16(uint8_t *p, unsigned v)
{
   p[0] = (uint8_t) v;
   p[1] = (uint8_t) (v >> 8);
}

static void put32(uint8_t *p, uint32_t v)
{
   put16(p, v & 0xFFFF);
   put16(p + 2, v >> 16);
}

const char *bmp_stream_size_problem(int64_t w, int64_t h)
{
   if ((w <= 0) || (h <= 0))
      return "the image has no pixels";
   if ((w > 0x7FFFFFFF) || (h > 0x7FFFFFFF))
      return "the image is wider or taller than 2^31 pixels";
   /* w, h < 2^31 so w * h * 4 fits in 64 bits; the BMP file size field is 32 */
   if (w > ((int64_t) 0xFFFFFFFFu - BMP_HEADER_BYTES) / 4 / h)
      return "the image is over 4 GB, more than a BMP file can describe";
   return NULL;
}

int bmp_stream_begin(BMP_STREAM *b, const char *path, int32_t w, int32_t h)
{
   uint8_t hdr[BMP_HEADER_BYTES];

   if (b == NULL)
      return 0;
   memset(b, 0, sizeof(*b));
   if ((path == NULL) || (strlen(path) >= sizeof(b->path)) ||
       (bmp_stream_size_problem(w, h) != NULL))
      return 0;
   strcpy(b->path, path);
   if (!file_replace_part_path(b->part, sizeof(b->part), path))
      return 0;
   b->w = w;
   b->h = h;
   memset(hdr, 0, sizeof(hdr));
   hdr[0] = 'B';
   hdr[1] = 'M';
   put32(hdr + 2, (uint32_t) ((int64_t) w * h * 4 + BMP_HEADER_BYTES));
   put32(hdr + 10, BMP_HEADER_BYTES);
   put32(hdr + 14, 40);
   put32(hdr + 18, (uint32_t) w);
   put32(hdr + 22, (uint32_t) -h);          /* negative: rows run top to bottom */
   put16(hdr + 26, 1);
   put16(hdr + 28, 32);
   put32(hdr + 34, (uint32_t) ((int64_t) w * h * 4));
   b->f = file_replace_fopen(b->part, "wb");
   if (b->f == NULL)
      return 0;
   if (fwrite(hdr, 1, sizeof(hdr), b->f) != sizeof(hdr))
   {
      bmp_stream_abort(b);
      return 0;
   }
   b->ok = 1;
   return 1;
}

int bmp_stream_rows(BMP_STREAM *b, const uint8_t *rgba, int32_t n, size_t pitch)
{
   uint8_t *row;
   int32_t  y, x;

   if ((b == NULL) || !b->ok || (rgba == NULL) || (n < 0) || (b->rows + n > b->h) ||
       (pitch < (size_t) b->w * 4))
   {
      if (b != NULL)
         b->ok = 0;
      return 0;
   }
   row = (uint8_t *) malloc((size_t) b->w * 4);
   if (row == NULL)
   {
      b->ok = 0;
      return 0;
   }
   for (y = 0; b->ok && (y < n); y++)
   {
      const uint8_t *s = rgba + (size_t) y * pitch;

      for (x = 0; x < b->w; x++)
      {
         const size_t o = (size_t) x * 4;

         row[o + 0] = s[o + 2];
         row[o + 1] = s[o + 1];
         row[o + 2] = s[o + 0];
         row[o + 3] = 0xFF;
      }
      b->ok = (fwrite(row, 1, (size_t) b->w * 4, b->f) == (size_t) b->w * 4);
   }
   free(row);
   b->rows += n;
   return b->ok;
}

int bmp_stream_finish(BMP_STREAM *b)
{
   int ok;

   if (b == NULL)
      return 0;
   ok = b->ok && (b->rows == b->h);
   if (b->f != NULL)
   {
      if (fclose(b->f) != 0)
         ok = 0;
      b->f = NULL;
      if (!ok)
         file_replace_remove(b->part);          /* incomplete: only the part goes */
      b->finished = ok;
   }
   else
      ok = 0;
   b->ok = 0;
   return ok;
}

int bmp_stream_end(BMP_STREAM *b)
{
   if (!bmp_stream_finish(b))
      return 0;
   b->finished = 0;
   return file_replace(b->part, b->path, NULL, 0) == 0;    /* on failure the part is kept */
}

void bmp_stream_abort(BMP_STREAM *b)
{
   if (b == NULL)
      return;
   if (b->f != NULL)
   {
      fclose(b->f);
      b->f = NULL;
      file_replace_remove(b->part);
   }
   else if (b->finished)
      file_replace_remove(b->part);             /* finished but not to be published */
   b->finished = 0;
   b->ok = 0;
}
