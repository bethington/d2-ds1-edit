#ifndef DS1EDIT_INDEX_FRAME_H
#define DS1EDIT_INDEX_FRAME_H
#include <stddef.h>
#include <stdint.h>

/* Normalized top-down rows, signed top-left origin. Index zero is transparent.
 * write_mask, when present, distinguishes an explicit literal from a skip;
 * it is not an alpha value. source_flags preserves uninterpreted source bits. */
typedef struct DS1EDIT_INDEX_FRAME {
    int32_t width, height, stride, origin_x, origin_y, frame, direction;
    uint32_t source_flags;
    size_t pixels_len;
    uint8_t *pixels;
    uint8_t *write_mask;
} DS1EDIT_INDEX_FRAME;

void ds1edit_index_frames_free(DS1EDIT_INDEX_FRAME *frames, size_t count);
#endif
