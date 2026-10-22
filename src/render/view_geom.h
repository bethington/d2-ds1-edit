/* View geometry shared by the GPU path (preview.c) and the software path
 * (map_sw.c): moved out of preview.c unchanged so both draw the same tiles in
 * the same order. Reads glb_ds1 / glb_ds1edit; makes no Allegro calls. */

#ifndef DS1EDIT_RENDER_VIEW_GEOM_H
#define DS1EDIT_RENDER_VIEW_GEOM_H

#include "structs.h"

int  wpreview_light_dist(int x0, int y0, int mx, int my);
void wpreview_sort_order_data(ORDER_DATA_S *order_data, int count);
void wpreview_get_visible_tile_bounds(int ds1_idx, int *min_x, int *max_x,
                                      int *min_y, int *max_y);
void coord_to_tile(int ds1_idx, int ax, int ay, int *layer_x, int *layer_y);

#endif
