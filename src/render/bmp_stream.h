/* Streamed 32-bit BMP writer, for headless renders too large to hold as one
 * bitmap: the caller appends rows (a band at a time) and the file is the same
 * whatever the band height. Top-down BI_RGB, 32 bits per pixel, alpha written
 * opaque. No Allegro dependency. */

#ifndef DS1EDIT_RENDER_BMP_STREAM_H
#define DS1EDIT_RENDER_BMP_STREAM_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct BMP_STREAM
{
   FILE   *f;
   char    path[1040];
   int32_t w, h, rows;
   int     ok;
} BMP_STREAM;

/* NULL when a w x h file can be written, else why not (a static string). The
   product is computed in 64 bits: nothing wraps. */
const char *bmp_stream_size_problem(int64_t w, int64_t h);

int  bmp_stream_begin(BMP_STREAM *b, const char *path, int32_t w, int32_t h);
/* `n` rows of w pixels, R,G,B,A bytes each (Allegro ABGR_8888_LE memory
   order), `pitch` bytes apart. */
int  bmp_stream_rows(BMP_STREAM *b, const uint8_t *rgba, int32_t n, size_t pitch);
/* 1 only when exactly h rows were written and nothing failed; closes the file.
   On failure the partial file is removed. */
int  bmp_stream_end(BMP_STREAM *b);
/* The caller gave up: close and remove the file (no effect on a stream that
   never opened, or one already ended). */
void bmp_stream_abort(BMP_STREAM *b);

#ifdef __cplusplus
}
#endif

#endif
