/* Derived from win_ds1edit by Paul Siramy (originally misc.c).
 * See NOTICE at the repository root for attribution and license status. */

#include <stdio.h>
#include <string.h>

#include "structs.h"
#include "misc.h"
#include "mpq/MpqView.h"

// ==========================================================================
// Load a file: first from the mod directories, then from the first open MPQ
// that has it. The caller frees *buffer.
// return the entry number, or -1 when the file isn't found, or its name is
// empty or too long; *buffer is then NULL and *buf_len is 0
int misc_load_mpq_file(char *filename, char **buffer, long *buf_len, int output)
{
   void *loaded = NULL;
   size_t len;
   int i, entry;

   if ((buffer == NULL) || (buf_len == NULL))
      return -1;
   *buffer = NULL;
   *buf_len = 0;
   if (filename == NULL)
      return -1;
   len = strlen(filename);
   if ((len == 0) || (len >= sizeof(glb_ds1edit.strtmp)))
      return -1;

   // the mpq library expects backslashes as directory separators
   memmove(glb_ds1edit.strtmp, filename, len + 1);
   for (i = 0; glb_ds1edit.strtmp[i] != 0; i++)
   {
      if (glb_ds1edit.strtmp[i] == '/')
         glb_ds1edit.strtmp[i] = '\\';
   }

   // 1st try in mod directory
   for (i = 0; i < MAX_MOD_DIR; i++)
   {
      entry = mod_load_in_mem(glb_config.mod_dir[i], glb_ds1edit.strtmp, &loaded, buf_len, output);
      if (entry != -1)
      {
         *buffer = (char *)loaded;
         if (output)
            printf(", found in %s\n", glb_config.mod_dir[i]);
         return entry;
      }
   }

   // 2nd try, in a mpq
   for (i = 0; i < MAX_MPQ_FILE; i++)
   {
      if (glb_mpq_struct[i].is_open != FALSE)
      {
         glb_mpq = &glb_mpq_struct[i];
         entry = mpq_batch_load_in_mem(glb_ds1edit.strtmp, &loaded, buf_len, output);
         if (entry != -1)
         {
            *buffer = (char *)loaded;
            if (output)
               printf(", found in %s\n", glb_config.mpq_file[i]);
            return entry;
         }
      }
   }

   // not found
   *buf_len = 0;
   return -1;
}
