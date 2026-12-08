/*
 * libFuzzer harness: DT1 tile sets (src/core/dt1.c, src/core/dt1_decode.c).
 *
 * dt1_add_mem() runs the same header checks, block-table read and sub-tile
 * decoding as dt1_add(), on the input bytes instead of an archive member.
 * Allegro is initialised without a display, so the block images it builds
 * are memory bitmaps. test/visual_test_support.c supplies the editor
 * globals and the archive/error hooks; its ds1edit_error() only counts, so a
 * call to it (which would end the editor) is turned into a crash here.
 */
#include <stdio.h>
#include <stdlib.h>

#include "structs.h"
#include "core/dt1.h"
#include "visual_test_support.h"

int LLVMFuzzerInitialize(int *argc, char ***argv)
{
   (void)argc;
   (void)argv;
   if (!visual_allegro_init())
   {
      fprintf(stderr, "fuzz_dt1: al_init failed\n");
      abort();
   }
   /* dt1_all_zoom_make() overlays the editor's own tiles from slot 0 onto
    * special tiles; keep slot 0 empty so every input lands in slot 1+ and
    * runs that path too. */
   glb_dt1[0].ds1_usage = 1;
   return 0;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
   int errors = visual_error_count();
   int idx = dt1_add_mem("Data\\Global\\Tiles\\fuzz.dt1", data, size);

   if (idx >= 0)
      dt1_del(idx);
   if (visual_error_count() != errors)
   {
      fprintf(stderr, "fuzz_dt1: ds1edit_error() reached: %s\n", visual_last_error());
      abort();
   }
   return 0;
}
