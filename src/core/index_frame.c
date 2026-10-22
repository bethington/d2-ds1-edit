#include <stdlib.h>
#include "core/index_frame.h"

void ds1edit_index_frames_free(DS1EDIT_INDEX_FRAME *frames, size_t count)
{
    size_t i;
    if (!frames) return;
    for (i = 0; i < count; ++i) {
        free(frames[i].pixels);
        free(frames[i].write_mask);
    }
    free(frames);
}
