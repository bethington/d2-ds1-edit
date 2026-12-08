/*
 * libFuzzer harness: DCC sprites (src/core/dcc.c).
 *
 * Decodes every direction of the input through dcc_decode_indices(), the
 * buffer entry point the editor, asset export and compose export share, then
 * lays the frames out the way the editor does. A rejected file is a normal
 * outcome; a crash, sanitizer report or leak is a finding.
 */
#include <stddef.h>
#include <stdint.h>

#include "core/index_frame.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
   DS1EDIT_INDEX_FRAME *frames = NULL;
   size_t count = 0;
   uint8_t **canvases = NULL;
   int w, h, off_x, off_y;
   char err[256];

   if (!dcc_decode_indices(data, size, DS1EDIT_ALL_DIRECTIONS, &frames, &count, err, sizeof(err)))
      return 0;
   if (ds1edit_index_frames_to_canvases(frames, count, &canvases, &w, &h, &off_x, &off_y) == 0)
      ds1edit_index_canvases_free(canvases, count);
   ds1edit_index_frames_free(frames, count);
   return 0;
}
