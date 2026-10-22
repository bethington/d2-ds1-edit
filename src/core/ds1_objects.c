/* Derived from win_ds1edit by Paul Siramy; extracted from misc.c unchanged.
 * See NOTICE at the repository root for attribution and license status. */
#include "structs.h"
#include "core/ds1_objects.h"
int ds1_objects_grow(int ds1_idx, long nb_objects)
{
   long old_max;
   long new_max;
   void *new_buffer;
   long old_size;
   long new_size;
   long nb_gran;

   if (nb_objects < 0)
      return 0;

   nb_gran = 1 + (nb_objects / OBJ_MAX_GRANULARITY);
   old_max = glb_ds1[ds1_idx].current_obj_max;
   new_max = old_max + (nb_gran * OBJ_MAX_GRANULARITY);

   // drawing_order
   old_size = old_max * sizeof(int);
   new_size = new_max * sizeof(int);
   new_buffer = (int *)malloc(new_size);
   if (new_buffer == NULL)
      return -1;
   memset(new_buffer, 0x00, new_size);
   memcpy(new_buffer, glb_ds1[ds1_idx].drawing_order, old_size);
   free(glb_ds1[ds1_idx].drawing_order);
   glb_ds1[ds1_idx].drawing_order = (int *)new_buffer;

   // obj
   old_size = old_max * sizeof(OBJ_S);
   new_size = new_max * sizeof(OBJ_S);
   new_buffer = (OBJ_S *)malloc(new_size);
   if (new_buffer == NULL)
      return -1;

   memset(new_buffer, 0x00, new_size);
   memcpy(new_buffer, glb_ds1[ds1_idx].obj, old_size);
   free(glb_ds1[ds1_idx].obj);
   glb_ds1[ds1_idx].obj = (OBJ_S *)new_buffer;

   // obj_undo
   old_size = old_max * sizeof(OBJ_S);
   new_size = new_max * sizeof(OBJ_S);
   new_buffer = (OBJ_S *)malloc(new_size);
   if (new_buffer == NULL)
      return -1;
   memset(new_buffer, 0x00, new_size);
   memcpy(new_buffer, glb_ds1[ds1_idx].obj_undo, old_size);
   free(glb_ds1[ds1_idx].obj_undo);
   glb_ds1[ds1_idx].obj_undo = (OBJ_S *)new_buffer;

   glb_ds1[ds1_idx].current_obj_max = new_max;
   return 0;
}
