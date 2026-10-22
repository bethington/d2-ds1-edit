/* Derived from win_ds1edit by Paul Siramy (originally wPreview.c).
 * See NOTICE at the repository root for attribution and license status.
 *
 * See view_geom.h. Moved out of preview.c without change. */

#include <math.h>

#include "structs.h"
#include "render/view_geom.h"

#ifdef _MSC_VER
#pragma warning(disable : 4244)   /* ceil() returns double: as in preview.c */
#endif

// ==========================================================================
// compute the distance between 2 points
int wpreview_light_dist(int x0, int y0, int mx, int my)
{
   double dx, dy;

   dx = mx - x0;
   dx *= dx;

   dy = (my - y0) * 2;
   dy *= dy;

   return ceil(sqrt(dx + dy));
}

// ==========================================================================
// The draw passes sort at most 4 layers per tile; a tiny insertion sort is
// much cheaper here than calling qsort thousands of times per frame.
void wpreview_sort_order_data(ORDER_DATA_S *order_data, int count)
{
   int i, j;
   ORDER_DATA_S key;

   for (i = 1; i < count; i++)
   {
      key = order_data[i];
      j = i - 1;
      while (j >= 0)
      {
         if (order_data[j].height < key.height)
            break;
         if ((order_data[j].height == key.height) &&
             (order_data[j].idx <= key.idx))
            break;
         order_data[j + 1] = order_data[j];
         j--;
      }
      order_data[j + 1] = key;
   }
}

// ==========================================================================
// Convert absolute pixel coordinates to major tile coordinates without the
// mode-specific 5x scaling used for object/path sub-cells.
static void wpreview_coord_to_major_tile(int ds1_idx, int ax, int ay,
                                         int *layer_x, int *layer_y)
{
   int bx, by, cx, cy, rx, ry;

   if (ax < 0)
      ax -= glb_ds1[ds1_idx].tile_w;
   if (ay < 0)
      ay -= glb_ds1[ds1_idx].tile_h;

   bx = ax / glb_ds1[ds1_idx].tile_w;
   by = ay / glb_ds1[ds1_idx].tile_h;
   cx = bx + by;
   cy = -bx + by;

   rx = ax % glb_ds1[ds1_idx].tile_w;
   ry = ay % glb_ds1[ds1_idx].tile_h;
   if (ax < 0)
      rx = glb_ds1[ds1_idx].tile_w + rx;
   if (ay < 0)
      ry = glb_ds1[ds1_idx].tile_h + ry;

   if (ry >= -rx / 2 + glb_ds1[ds1_idx].tile_w / 2 + glb_ds1[ds1_idx].tile_h / 2)
      cx++;
   else if (ry < -rx / 2 + glb_ds1[ds1_idx].tile_h / 2)
      cx--;
   else if (glb_ds1[ds1_idx].tile_w / 2 - ry >=
            -rx / 2 + glb_ds1[ds1_idx].tile_w / 2 + glb_ds1[ds1_idx].tile_h / 2)
      cy--;
   else if (glb_ds1[ds1_idx].tile_w / 2 - ry < -rx / 2 + glb_ds1[ds1_idx].tile_h / 2)
      cy++;

   *layer_x = cx;
   *layer_y = cy;
}

// ==========================================================================
// Estimate the major-tile bounds that can contribute to the current view.
void wpreview_get_visible_tile_bounds(int ds1_idx,
                                             int *min_x, int *max_x,
                                             int *min_y, int *max_y)
{
   int px, py, pw, ph;
   int corners[4][2];
   int i, cx, cy;
   int x_pad = 2;
   int y_pad = 4;

   px = glb_ds1edit.win_preview.x0;
   py = glb_ds1edit.win_preview.y0;
   pw = glb_ds1edit.win_preview.w;
   ph = glb_ds1edit.win_preview.h;

   corners[0][0] = px - glb_ds1[ds1_idx].tile_w;
   corners[0][1] = py - glb_ds1[ds1_idx].tile_h * y_pad;
   corners[1][0] = px + pw + glb_ds1[ds1_idx].tile_w;
   corners[1][1] = py - glb_ds1[ds1_idx].tile_h * y_pad;
   corners[2][0] = px - glb_ds1[ds1_idx].tile_w;
   corners[2][1] = py + ph + glb_ds1[ds1_idx].tile_h * y_pad;
   corners[3][0] = px + pw + glb_ds1[ds1_idx].tile_w;
   corners[3][1] = py + ph + glb_ds1[ds1_idx].tile_h * y_pad;

   *min_x = glb_ds1[ds1_idx].width - 1;
   *max_x = 0;
   *min_y = glb_ds1[ds1_idx].height - 1;
   *max_y = 0;

   for (i = 0; i < 4; i++)
   {
      wpreview_coord_to_major_tile(ds1_idx, corners[i][0], corners[i][1], &cx, &cy);
      if (cx < *min_x)
         *min_x = cx;
      if (cx > *max_x)
         *max_x = cx;
      if (cy < *min_y)
         *min_y = cy;
      if (cy > *max_y)
         *max_y = cy;
   }

   *min_x -= x_pad;
   *max_x += x_pad;
   *min_y -= y_pad;
   *max_y += y_pad;

   if (*min_x < 0)
      *min_x = 0;
   if (*min_y < 0)
      *min_y = 0;
   if (*max_x >= glb_ds1[ds1_idx].width)
      *max_x = glb_ds1[ds1_idx].width - 1;
   if (*max_y >= glb_ds1[ds1_idx].height)
      *max_y = glb_ds1[ds1_idx].height - 1;
}

// ==========================================================================
// which tile (or sub-tile) is at this coordinates ?
void coord_to_tile(int ds1_idx, int ax, int ay, int *layer_x, int *layer_y)
{
   int bx, by, cx, cy, rx, ry;

   // ax & ay adjustement, depending of the current mode
   if ((glb_ds1edit.mode == MOD_O) ||
       (glb_ds1edit.mode == MOD_P) ||
       (glb_ds1edit.mode == MOD_L))
   {
      ax *= 5;
      ay *= 5;
   }

   // negative tile coordinates adjustment
   if (ax < 0)
      ax -= glb_ds1[ds1_idx].tile_w;
   if (ay < 0)
      ay -= glb_ds1[ds1_idx].tile_h;

   // search the Major tile's Coordinates
   bx = ax / glb_ds1[ds1_idx].tile_w;
   by = ay / glb_ds1[ds1_idx].tile_h;
   cx = bx + by;
   cy = -bx + by;

   // fine adjustements (Minor tile's Coordinates)
   rx = ax % glb_ds1[ds1_idx].tile_w;
   ry = ay % glb_ds1[ds1_idx].tile_h;
   if (ax < 0)
      rx = glb_ds1[ds1_idx].tile_w + rx;
   if (ay < 0)
      ry = glb_ds1[ds1_idx].tile_h + ry;

   if (ry >= -rx / 2 + glb_ds1[ds1_idx].tile_w / 2 + glb_ds1[ds1_idx].tile_h / 2)
      cx++;
   else if (ry < -rx / 2 + glb_ds1[ds1_idx].tile_h / 2)
      cx--;
   else if (glb_ds1[ds1_idx].tile_w / 2 - ry >=
            -rx / 2 + glb_ds1[ds1_idx].tile_w / 2 + glb_ds1[ds1_idx].tile_h / 2)
      cy--;
   else if (glb_ds1[ds1_idx].tile_w / 2 - ry < -rx / 2 + glb_ds1[ds1_idx].tile_h / 2)
      cy++;

   // end
   *layer_x = cx;
   *layer_y = cy;
}
