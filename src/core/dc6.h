/* Derived from win_ds1edit by Paul Siramy (originally dc6info.h).
 * See NOTICE at the repository root for attribution and license status. */

#ifndef _DC6_INFO_H_

#define _DC6_INFO_H_

#include "core/index_frame.h"

/* Complete selected direction; failure clears both outputs. Normalized rows
 * are top-down and origins are signed top-left. A 64 Mi pixel budget across
 * selected frames bounds decompression; the optional mask preserves skips. */
int dc6_decode_indices(const void *bytes, size_t len, int direction,
    DS1EDIT_INDEX_FRAME **frames, size_t *count, char *error, size_t error_cap);
int dc6_draw_index_frame(const DS1EDIT_INDEX_FRAME *frame, ALLEGRO_BITMAP *destination,
    int x0, int y0, const UBYTE *remap);

void dc6_decomp_norm (void * src, ALLEGRO_BITMAP * dst, long size, int x0, int y0);
void dc6_decomp_cmap (void * src, ALLEGRO_BITMAP * dst, long size, int x0, int y0, UBYTE * cmap);
int  anim_load_dc6   (char * name, COF_S * cof, int lay_idx, long user_dir, UBYTE * palshift);

#endif
