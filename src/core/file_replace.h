/* Replacing an output file without ever losing the one already there.
 *
 * An output is written in full to a sibling "<dest>.ds1part" and then moved
 * over <dest> in one step:
 *   Windows: MoveFileExW(part, dest, MOVEFILE_REPLACE_EXISTING |
 *            MOVEFILE_WRITE_THROUGH)
 *   POSIX:   rename(2), which replaces atomically.
 * So <dest> holds either its old bytes or the complete new ones, never a
 * truncated file and never nothing. If the move fails, <dest> is untouched
 * and the complete part file is KEPT (the error names it): a finished output
 * is never deleted. Only a part file whose writing failed is removed.
 *
 * Paths are UTF-8. On Windows a path that is not valid UTF-8 is read in the
 * ANSI code page instead, which is what a C argv holds there; every open,
 * remove and move here decodes a path the same way, so a part file is always
 * found again under the name it was written with.
 *
 * File operations go through a DS1_SAVE_IO (core/ds1_save_io.h, the checked
 * DS1 save's injectable operations; that save does not use this module).
 * Here `rename` means "atomically replace". Tests swap the table with
 * file_replace_set_io() to inject failures.
 */
#ifndef DS1EDIT_CORE_FILE_REPLACE_H
#define DS1EDIT_CORE_FILE_REPLACE_H

#include <stddef.h>
#include <stdio.h>

#include "core/ds1_save_io.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FILE_REPLACE_PART_SUFFIX ".ds1part"

/* The real operations: UTF-8 aware open/remove and the atomic replace. */
const DS1_SAVE_IO *file_replace_default_io(void);
/* Test hook: route every call below through `io` (NULL restores the default).
   Unset members fall back to the default. */
void file_replace_set_io(const DS1_SAVE_IO *io);

/* "<dest>.ds1part" into out. 1 on success, 0 when it does not fit. */
int   file_replace_part_path(char *out, size_t cap, const char *dest);
/* fopen / remove with the module's path decoding (and the injected io). */
FILE *file_replace_fopen(const char *path, const char *mode);
int   file_replace_remove(const char *path);
int   file_replace_exists(const char *path);

/* Move the complete file `part` over `dest`. 0 on success; -1 with a message
   in err when it failed, in which case dest is unchanged and part is kept. */
int file_replace(const char *part, const char *dest, char *err, size_t cap);

/* Publish n complete parts in order (parts[i] over dests[i]). Stops at the
   first failure: the outputs before it are already replaced, it and the ones
   after it are unchanged and their parts are kept; err says which is which.
   There is no rollback of the ones already replaced. 0 when all were. */
int file_replace_all(const char *const *parts, const char *const *dests, int n,
                     char *err, size_t cap);

/* Writes one complete output to `part`. 1 on success; on failure 0, optionally
   with a message in err. It need not clean up: the caller removes the part. */
typedef int (*FILE_PART_WRITER)(const char *part, void *user, char *err, size_t cap);

/* Write every output to its part (writers[i](part_i, users[i])), and only when
   all n are complete publish them with file_replace_all(). If any writer
   fails, every part written so far is removed and no destination is touched.
   0 on success, -1 with a message in err. */
int file_write_replace_all(const char *const *dests, const FILE_PART_WRITER *writers,
                           void *const *users, int n, char *err, size_t cap);

#ifdef __cplusplus
}
#endif

#endif
