/*
 * libFuzzer harness: MPQ archives (src/mpq/).
 *
 * The input is the archive. It is opened through mpq_batch_open_stream() --
 * the reader mpq_batch_open() uses once it has the file open -- and a fixed
 * set of member names is extracted through mpq_batch_load_in_mem(): the
 * listfile the area browser and asset export read, and the names the crafted
 * seeds (test/fuzz/make_seeds.py) store with every compression and
 * encryption mode the reader supports on this platform.
 *
 * ds1edit_error() ends the editor, so reaching it on archive data is a
 * finding: it aborts here.
 */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* fmemopen */
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "structs.h"
#include "error.h"
#include "mpq/MpqView.h"

void ds1edit_error(const char *text)
{
   fprintf(stderr, "fuzz_mpq: ds1edit_error() reached: %s\n", text ? text : "");
   abort();
}

/* mod_load_in_mem() (not fuzzed) normalises paths through platform.c, which
 * would pull in the rest of the editor. */
void ds1_path_normalize(char *path)
{
   (void)path;
}

static char *s_names[] = {
   "(listfile)",       "data\\global\\excel\\levels.txt",
   "fuzz\\stored.bin", "fuzz\\zlib.bin",
   "fuzz\\dcl.bin",    "fuzz\\encrypted.bin",
   "fuzz\\multi.bin",
};

/* The reader takes a FILE: give it the bytes without touching the disk where
 * the C library can (fmemopen is POSIX), through a temporary file elsewhere. */
static FILE *open_bytes(const uint8_t *data, size_t size)
{
#if defined(_WIN32)
   FILE *fp = tmpfile();

   if (fp == NULL)
      return NULL;
   if (fwrite(data, 1, size, fp) != size || fseek(fp, 0, SEEK_SET) != 0)
   {
      fclose(fp);
      return NULL;
   }
   return fp;
#else
   return fmemopen((void *)data, size, "rb");
#endif
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
   static GLB_MPQ_S mpq;
   FILE *fp;
   size_t i;

   if (size == 0)
      return 0;
   fp = open_bytes(data, size);
   if (fp == NULL)
      return 0;

   memset(&mpq, 0, sizeof(mpq));
   glb_mpq = &mpq;
   if (mpq_batch_open_stream(fp, "fuzz.mpq") != 0)
      return 0;

   for (i = 0; i < sizeof(s_names) / sizeof(s_names[0]); i++)
   {
      void *buf = NULL;
      long len = 0;

      if (mpq_batch_load_in_mem(s_names[i], &buf, &len, 0) != -1)
         free(buf);
   }
   mpq_batch_close();
   return 0;
}
