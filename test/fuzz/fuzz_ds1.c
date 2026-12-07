/*
 * libFuzzer harness: DS1 maps (src/core/ds1.c).
 *
 * ds1_read_checked_mem() runs ds1_read_checked()'s whole reader, through its
 * bounds-checked DS1_CURSOR, on the input bytes. A map that loads is read a
 * second time at a different size, which takes the crop/extend path, and
 * each slot is released the way the editor releases it. The map-integrity
 * test support supplies the editor globals and the hooks outside the reader
 * (test/support/editor_test_state.c, test/support/ds1_test_stubs.c); its
 * ds1edit_error() aborts, so reaching it is a finding.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "structs.h"
#include "core/ds1.h"
#include "support/editor_test_state.h"

static const char FUZZ_NAME[] = "Data\\Global\\Tiles\\fuzz\\fuzz.ds1";

int LLVMFuzzerInitialize(int *argc, char ***argv)
{
   (void)argc;
   (void)argv;
   if (!editor_test_state_init(0, 1, 1))
   {
      fprintf(stderr, "fuzz_ds1: editor_test_state_init failed\n");
      abort();
   }
   return 0;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
   char err[512];
   long w, h;

   if (ds1_read_checked_mem(FUZZ_NAME, data, size, 0, 0, 0, err, sizeof(err)) != 0)
      return 0;
   w = glb_ds1[0].width;
   h = glb_ds1[0].height;
   editor_test_state_free_slot(0);

   /* Crop or extend: one tile narrower and one taller, kept small. */
   if (ds1_read_checked_mem(FUZZ_NAME, data, size, 0, (int)(w > 1 ? (w - 1) % 64 + 1 : 1),
                            (int)(h % 64 + 1), err, sizeof(err)) == 0)
      editor_test_state_free_slot(0);
   return 0;
}
