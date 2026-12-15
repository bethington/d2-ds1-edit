/* Derived from win_ds1edit by Paul Siramy.
 * See NOTICE at the repository root for attribution and license status. */

#include <string.h>
#include <stdint.h>
#include <ctype.h>
#include "structs.h"
#include "misc.h"
#include "core/animdata.h"
 

// ==========================================================================
UBYTE animdata_hash_value(char * name)
{
   unsigned int i, nb = strlen(name);
   UBYTE        hash = 0;

   for (i=0; i < strlen(name); i++)
   {
      if (name[i] == '.')
         nb = i;
   }
   for (i=0; i < nb; i++)
      hash += toupper(name[i]);
   return hash;
}


// ==========================================================================
void animdata_load(void)
{
   char *name = "Data\\Global\\AnimData.d2", *image = NULL;
   ANIM_DATA_S staged;
   size_t position = 0, length;
   long image_length = 0;
   int bucket, entry;
   free(glb_ds1edit.anim_data.buffer);
   memset(&glb_ds1edit.anim_data, 0, sizeof glb_ds1edit.anim_data);
   memset(&staged, 0, sizeof staged);
   entry = misc_load_mpq_file(name, &image, &image_length, FALSE);
   if (entry == -1 || image == NULL || image_length < 256 * 4) goto invalid;
   length = (size_t)image_length;
   /* Validate all 256 wire buckets before publishing any lookup pointer.
    * Counts are little-endian words, not host long or unaligned int loads. */
   for (bucket = 0; bucket < 256; ++bucket)
   {
      const unsigned char *p;
      uint32_t count;
      if (length - position < 4) goto invalid;
      p = (const unsigned char *)image + position;
      count = (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
              ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
      position += 4;
      if (count > INT32_MAX || count > (length - position) / 160) goto invalid;
      if (count)
      {
         char record_name[9];
         UBYTE hash;
         memcpy(record_name, image + position, 8); record_name[8] = 0;
         hash = animdata_hash_value(record_name);
         staged.block_pointer[hash] = (ANIM_DATA_RECORD_S *)(image + position);
         staged.nb_records[hash] = (int)count;
      }
      position += (size_t)count * 160;
   }
   if (position != length) goto invalid;
   staged.buffer = image; staged.buffer_size = image_length;
   glb_ds1edit.anim_data = staged;
   printf("ok, <%s> found (256 validated buckets)\n", name);
   return;
invalid:
   free(image);
   printf("error : couldn't load complete bounded <%s>\n", name);
}


// ==========================================================================
// 'name' is the cof name, WITHOUT the 'data\global\...' in front.
// The ".cof" extension can be in the name, but it won't be used
int animdata_get_cof_info(char * name, long * fpd, long * speed)
{
   int rc = animdata_get_cof_info_quiet(name, fpd, speed);
   UBYTE hash = animdata_hash_value(name);
   printf("%s is hash %i", name, hash);
   if (rc == 0)
      printf(", record found\n");
   else
      printf(", but error : not found in there\n");
   fflush(stdout);
   return rc;
}

// Quiet variant: same lookup, no debug output. Used by compose loops.
int animdata_get_cof_info_quiet(const char * name, long * fpd, long * speed)
{
   ANIM_DATA_RECORD_S * rec_ptr;
   UBYTE              hash;
   int                i;
   char               rec_name[80], query[9];
   const char       * extension;
   size_t             query_length;

   if (name == NULL || fpd == NULL || speed == NULL)
   {
      if (fpd   != NULL) *fpd   = 0;
      if (speed != NULL) *speed = 0;
      return -1;
   }

   *fpd = *speed = 0;
   extension = strchr(name, '.');
   query_length = extension ? (size_t)(extension - name) : strlen(name);
   if (query_length == 0 || query_length > 8 ||
       (extension && stricmp(extension, ".cof") != 0)) return -1;
   memcpy(query, name, query_length);
   query[query_length] = 0;
   hash = animdata_hash_value(query);
   if (glb_ds1edit.anim_data.block_pointer[hash])
   {
      rec_ptr = glb_ds1edit.anim_data.block_pointer[hash];
      for (i = 0; i < glb_ds1edit.anim_data.nb_records[hash]; i++)
      {
         memset(rec_name, 0, sizeof(rec_name));
         strncpy(rec_name, rec_ptr[i].cof_name, 8);
         if (stricmp(rec_name, query) == 0)
         {
            *fpd   = rec_ptr[i].frames_per_dir;
            *speed = rec_ptr[i].speed;
            return 0;
         }
      }
   }
   *fpd   = 0;
   *speed = 0;
   return -1;
}

// animdata_speed_to_frame_delay_ms lives in core/animdata_math.c
// so unit tests can link it without dragging in editor globals.

int animdata_get_frame_delay_ms(const char * cof_name, int default_ms)
{
   long fpd, speed;

   if (animdata_get_cof_info_quiet(cof_name, &fpd, &speed) != 0)
      return default_ms;
   return animdata_speed_to_frame_delay_ms(speed, default_ms);
}
