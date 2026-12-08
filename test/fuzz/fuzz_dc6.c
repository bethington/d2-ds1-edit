/*
 * libFuzzer harness: DC6 sprites (src/core/index_frame.c, src/core/dc6_header.c).
 *
 * anim_load_dc6() in src/core/dc6.c only loads the file from the archives and
 * hands the bytes to dc6_decode_indices(), so this drives that buffer entry
 * point directly, plus the single-frame header probe asset export uses, and
 * lays the frames out the way the editor does.
 */
#include <stddef.h>
#include <stdint.h>

#include "core/dc6_header.h"
#include "core/index_frame.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
   DS1EDIT_INDEX_FRAME *frames = NULL;
   size_t count = 0;
   uint8_t **canvases = NULL;
   int w, h, off_x, off_y;
   char err[256];

   (void)dc6_header_is_single_frame(data, (long)size);

   if (!dc6_decode_indices(data, size, DS1EDIT_ALL_DIRECTIONS, &frames, &count, err, sizeof(err)))
      return 0;
   if (ds1edit_index_frames_to_canvases(frames, count, &canvases, &w, &h, &off_x, &off_y) == 0)
      ds1edit_index_canvases_free(canvases, count);
   ds1edit_index_frames_free(frames, count);
   return 0;
}
