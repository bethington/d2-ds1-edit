/* Atomic output replacement. See file_replace.h. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include "core/file_replace.h"

#define FILE_REPLACE_PATH_MAX 1100

// ==========================================================================
// path decoding (Windows) and the default operations

#ifdef _WIN32
/* UTF-8 when the bytes are valid UTF-8, else the ANSI code page. The result
   is malloc'd; NULL on failure. */
static wchar_t *to_wide(const char *s)
{
   UINT     cp = CP_UTF8;
   DWORD    flags = MB_ERR_INVALID_CHARS;
   int      n = MultiByteToWideChar(cp, flags, s, -1, NULL, 0);
   wchar_t *w;

   if (n <= 0)
   {
      cp = CP_ACP;
      flags = 0;
      n = MultiByteToWideChar(cp, flags, s, -1, NULL, 0);
      if (n <= 0)
         return NULL;
   }
   w = (wchar_t *) malloc((size_t) n * sizeof(wchar_t));
   if ((w != NULL) && (MultiByteToWideChar(cp, flags, s, -1, w, n) != n))
   {
      free(w);
      w = NULL;
   }
   return w;
}

static FILE *io_open(const char *path, const char *mode)
{
   wchar_t *wp = to_wide(path), *wm = to_wide(mode);
   FILE    *f = NULL;

   if ((wp != NULL) && (wm != NULL))
      f = _wfopen(wp, wm);
   free(wp);
   free(wm);
   return f;
}

static int io_remove(const char *path)
{
   wchar_t *wp = to_wide(path);
   int      rc = (wp != NULL) ? _wremove(wp) : -1;

   free(wp);
   return rc;
}

static int io_replace(const char *from, const char *to)
{
   wchar_t *wf = to_wide(from), *wt = to_wide(to);
   int      rc = -1;

   if ((wf != NULL) && (wt != NULL) &&
       MoveFileExW(wf, wt, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
      rc = 0;
   free(wf);
   free(wt);
   return rc;
}
#else
static FILE *io_open(const char *path, const char *mode) { return fopen(path, mode); }
static int   io_remove(const char *path) { return remove(path); }
static int   io_replace(const char *from, const char *to) { return rename(from, to); }
#endif

static size_t io_write(const void *p, size_t s, size_t n, FILE *f) { return fwrite(p, s, n, f); }
static int    io_write_byte(int c, FILE *f) { return fputc(c, f); }
static int    io_close(FILE *f) { return fclose(f); }

static const DS1_SAVE_IO default_io = {
   io_open, io_write, io_write_byte, io_close, io_replace, io_remove
};

static const DS1_SAVE_IO *active_io = NULL;

const DS1_SAVE_IO *file_replace_default_io(void)
{
   return &default_io;
}

void file_replace_set_io(const DS1_SAVE_IO *io)
{
   active_io = io;
}

static FILE *op_open(const char *path, const char *mode)
{
   return ((active_io != NULL) && (active_io->open != NULL))
             ? active_io->open(path, mode) : io_open(path, mode);
}

static int op_replace(const char *from, const char *to)
{
   return ((active_io != NULL) && (active_io->rename != NULL))
             ? active_io->rename(from, to) : io_replace(from, to);
}

static int op_remove(const char *path)
{
   return ((active_io != NULL) && (active_io->remove != NULL))
             ? active_io->remove(path) : io_remove(path);
}

// ==========================================================================

static void say(char *err, size_t cap, const char *fmt, ...)
{
   va_list ap;

   if ((err == NULL) || (cap == 0))
      return;
   va_start(ap, fmt);
   vsnprintf(err, cap, fmt, ap);
   va_end(ap);
}

/* append to a message already in err */
static void say_more(char *err, size_t cap, const char *fmt, ...)
{
   va_list ap;
   size_t  n;

   if ((err == NULL) || (cap == 0))
      return;
   n = strlen(err);
   if (n + 1 >= cap)
      return;
   va_start(ap, fmt);
   vsnprintf(err + n, cap - n, fmt, ap);
   va_end(ap);
}

int file_replace_part_path(char *out, size_t cap, const char *dest)
{
   int n;

   if ((out == NULL) || (cap == 0) || (dest == NULL))
      return 0;
   n = snprintf(out, cap, "%s%s", dest, FILE_REPLACE_PART_SUFFIX);
   if ((n < 0) || ((size_t) n >= cap))
   {
      out[0] = 0;
      return 0;
   }
   return 1;
}

FILE *file_replace_fopen(const char *path, const char *mode)
{
   return ((path != NULL) && (mode != NULL)) ? op_open(path, mode) : NULL;
}

int file_replace_remove(const char *path)
{
   return (path != NULL) ? op_remove(path) : -1;
}

int file_replace_exists(const char *path)
{
   FILE *f = file_replace_fopen(path, "rb");

   if (f != NULL)
      fclose(f);
   return f != NULL;
}

int file_replace(const char *part, const char *dest, char *err, size_t cap)
{
   if ((part == NULL) || (dest == NULL))
   {
      say(err, cap, "no file to replace");
      return -1;
   }
   if (op_replace(part, dest) != 0)
   {
#ifdef _WIN32
      unsigned long code = (unsigned long) GetLastError();
#else
      unsigned long code = (unsigned long) errno;
#endif
      say(err, cap, "could not replace %s (error %lu); it is unchanged and the complete "
          "new file is kept as %s", dest, code, part);
      return -1;
   }
   return 0;
}

int file_replace_all(const char *const *parts, const char *const *dests, int n,
                     char *err, size_t cap)
{
   int i, j;

   for (i = 0; i < n; i++)
   {
      if (file_replace(parts[i], dests[i], err, cap) != 0)
      {
         for (j = 0; j < i; j++)
            say_more(err, cap, "; %s was already replaced", dests[j]);
         for (j = i + 1; j < n; j++)
            say_more(err, cap, "; %s is unchanged and its new file is kept as %s",
                     dests[j], parts[j]);
         return -1;
      }
   }
   return 0;
}

int file_write_replace_all(const char *const *dests, const FILE_PART_WRITER *writers,
                           void *const *users, int n, char *err, size_t cap)
{
   char        (*part)[FILE_REPLACE_PATH_MAX];
   const char **pp;
   int          i, j, rc = -1;

   if ((dests == NULL) || (writers == NULL) || (n <= 0))
   {
      say(err, cap, "nothing to write");
      return -1;
   }
   part = (char (*)[FILE_REPLACE_PATH_MAX]) calloc((size_t) n, sizeof(*part));
   pp = (const char **) calloc((size_t) n, sizeof(*pp));
   if ((part == NULL) || (pp == NULL))
   {
      say(err, cap, "out of memory");
      goto done;
   }
   for (i = 0; i < n; i++)
   {
      if (!file_replace_part_path(part[i], sizeof(part[i]), dests[i]))
      {
         say(err, cap, "the path %s is too long", dests[i]);
         goto undo;
      }
      pp[i] = part[i];
      if (err != NULL && cap > 0)
         err[0] = 0;
      if (!writers[i](part[i], (users != NULL) ? users[i] : NULL, err, cap))
      {
         if ((err == NULL) || (cap == 0) || (err[0] == 0))
            say(err, cap, "could not write %s", dests[i]);
         i++;                                   /* its own part goes too */
         goto undo;
      }
   }
   rc = file_replace_all(pp, dests, n, err, cap);
   goto done;

undo:
   /* an incomplete set: remove only the parts, never a destination */
   for (j = 0; j < i; j++)
      if (part[j][0] != 0)
         op_remove(part[j]);
   say_more(err, cap, "; nothing was replaced");
done:
   free(part);
   free(pp);
   return rc;
}
