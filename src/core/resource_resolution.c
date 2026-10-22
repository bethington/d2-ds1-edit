/* Derived from win_ds1edit by Paul Siramy; extracted from misc.c.
 * See NOTICE at the repository root for attribution and license status. */
#include "structs.h"
#include "misc.h"
#include "error.h"
#include "mpq/MpqView.h"

// ==========================================================================
// load a file from mpq
//    first try in the mod directory, if not found in the 1st mpq it can
int misc_load_mpq_file(char *filename, char **buffer, long *buf_len, int output)
{
   int i, entry, max;
   void *loaded = NULL;

   if (buffer == NULL || buf_len == NULL) return -1;
   *buffer = NULL;
   *buf_len = 0;
   if (filename == NULL || filename[0] == 0 ||
       strlen(filename) >= sizeof glb_ds1edit.strtmp) return -1;

   // convert slash ('/') to backslash ('\\')
   // seems the mpq library expect backslash and not slash as directory separator
   strcpy(glb_ds1edit.strtmp, filename);
   max = strlen(glb_ds1edit.strtmp);
   for (i = 0; i < max; i++)
   {
      if (glb_ds1edit.strtmp[i] == '/')
         glb_ds1edit.strtmp[i] = '\\';
   }

   // 1st try in mod directory
   for (i = 0; i < MAX_MOD_DIR; i++)
   {
      entry = mod_load_in_mem(
          glb_config.mod_dir[i],
          glb_ds1edit.strtmp,
          &loaded,
          buf_len);
      *buffer = loaded;
      if (entry != -1)
      {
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
         entry = mpq_batch_load_in_mem(
             glb_ds1edit.strtmp,
             &loaded,
             buf_len,
             output);
         *buffer = loaded;
         if (entry != -1)
         {
            if (output)
               printf(", found in %s\n", glb_config.mpq_file[i]);
            return entry;
         }
      }
   }

   // not found
   return -1;
}

// ==========================================================================
// return the column number of a txt file, given its name
int misc_get_txt_column_num(RQ_ENUM txt_idx, char *col_name)
{
   int i = 0;
   char *desc, tmp_str[256],
       txt_list[RQ_MAX][80] = {
           {"Data\\Global\\Excel\\LvlTypes.txt"},
           {"Data\\Global\\Excel\\LvlPrest.txt"},
           {"data\\obj.txt"},
           {"Data\\Global\\Excel\\Objects.txt"},
           {"Data\\Global\\Excel\\Levels.txt"},
       };

   if (txt_idx >= RQ_MAX)
      return -1;
   for (;;)
   {
      desc = glb_txt_req_ptr[txt_idx][i];
      if (desc == NULL)
      {
         sprintf(tmp_str, "misc_get_txt_column_num() :\n"
                          "   can't find <%s> in txt file <%i> <%s>\n",
                 col_name, txt_idx, txt_list[txt_idx]);
         ds1edit_error(tmp_str);
      }
      else
      {
         if (stricmp(col_name, desc) == 0)
            return i;
         else
            i++;
      }
   }
}

