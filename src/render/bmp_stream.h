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
   char    part[1052];             /* written here (<path>.ds1part), then moved over path */
   int32_t w, h, rows;
   int     ok;
   int     finished;               /* the part is complete and not yet published */
} BMP_STREAM;

/* NULL when a w x h file can be written, else why not (a static string). The
   product is computed in 64 bits: nothing wraps. */
const char *bmp_stream_size_problem(int64_t w, int64_t h);

int  bmp_stream_begin(BMP_STREAM *b, const char *path, int32_t w, int32_t h);
/* `n` rows of w pixels, R,G,B,A bytes each (Allegro ABGR_8888_LE memory
   order), `pitch` bytes apart. */
int  bmp_stream_rows(BMP_STREAM *b, const uint8_t *rgba, int32_t n, size_t pitch);
/* The file is written beside its destination as <path>.ds1part; <path>
   itself is touched only when the complete part is moved over it in one step
   (core/file_replace.h: MoveFileExW on Windows, rename(2) on POSIX).

   bmp_stream_finish(): closes the part and checks it: 1 only when exactly h
   rows were written and nothing failed, and then the complete part stays on
   disk for the caller to publish (file_replace(b->part, b->path, ...)) or
   discard (bmp_stream_abort). On failure the part is removed.

   bmp_stream_end(): finish, then publish. 1 when <path> now holds the new
   file. 0 otherwise, and then <path> is unchanged (old bytes, or still
   absent); if only the final move failed, the complete part is kept. */
int  bmp_stream_finish(BMP_STREAM *b);
int  bmp_stream_end(BMP_STREAM *b);

/* The caller gave up: close and remove the part, open or finished (no effect
   on a stream that never opened or was already published). Never touches
   <path>. */
void bmp_stream_abort(BMP_STREAM *b);

#ifdef __cplusplus
}
#endif

#endif
