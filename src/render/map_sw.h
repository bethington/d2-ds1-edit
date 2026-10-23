/* Software map compositor: draws one view of a DS1 into an 8-bit canvas.
 *
 * The pass order is the original game's world draw (D2Client 0x6fb3b110,
 * docs/reference/d2-software-renderer.md "Draw order of a frame"), not the
 * GPU path's: every lower wall, then the floors layer by layer, then the
 * shadow pass per bin (its shadow tiles, then its floor-level objects and the
 * other objects' shadows), then per bin its walls (by layer) and its other
 * objects, then the roofs layer by layer; objects outside the map last. A bin
 * is one DS1 tile (D2Common 10512); walls and roofs sit one bin row up, an
 * object in the tile under it, objects in a bin in insertion order. Where this differs from preview.c's
 * wpreview_draw_tiles() the difference is a named parity rule (Task 13):
 * editor-pass1-interleave, editor-layer-order-prop1, roof-layer-major,
 * iso-floor-index0-transparent and the others listed in map_sw.c.
 *
 * Editing state (selection tint, hidden layers, layer masks, F9 markers and
 * special tiles, the tile grid, placeholders for blocks that failed to decode)
 * is the editor's and is drawn as the GPU path draws it. Sprites come from the
 * sprite cache; blends go through the D2CMP tables. No Allegro calls: labels
 * are queued (map_sw_text_*) for the caller to draw. */

#ifndef DS1EDIT_RENDER_MAP_SW_H
#define DS1EDIT_RENDER_MAP_SW_H

#include <stdint.h>

#include "render/canvas.h"
#include "render/sw_tables.h"

typedef struct MAP_SW_TEXT
{
   int32_t x, y;
   uint8_t color;
   char    text[48];
} MAP_SW_TEXT;

typedef struct MAP_SW_CONTEXT
{
   const SW_TABLES *tables;          /* blend + darkness tables, active act       */
   const uint8_t   *trans;           /* selection tint: CM_TRANS, [dst*256+src],
                                        the GPU path's 50 % alpha look            */
   const uint8_t   *fade;            /* faded layers: the game's 50 % table
                                        (PL2 0x13500, sw_tables_blend(t, 1))      */
   const uint8_t   *shadow;          /* shadow tiles: the game's 75 % table
                                        (PL2 0x3500, sw_tables_blend(t, 2))      */
   uint8_t          placeholder;     /* nearest index to magenta                  */
   int32_t          light_x, light_y;/* MOD_L light source, map pixels            */
   int              blended_shadows; /* the game's "Blended Shadows" option, 1 by
                                        default: unit shadows through darkness
                                        level 8, shadow tiles through alpha75;
                                        0: solid index 0 / plain shadow tiles   */
} MAP_SW_CONTEXT;

int  map_sw_prepare_context(MAP_SW_CONTEXT *ctx, int pal_idx,
                            int32_t light_x, int32_t light_y);

DS1_CANVAS       *map_sw_frame_canvas(int32_t w, int32_t h, int with_tags);
const DS1_CANVAS *map_sw_last_canvas(void);

/* Draws the view in glb_ds1edit.win_preview (canvas pixel (0,0) = map pixel
   (x0, y0)). (cx, cy) is the tile under the mouse (MOD_T selection), -1, -1
   for none. Clears the canvas to index 0 and the label queue first. */
void map_sw_draw_view(DS1_CANVAS *cv, int ds1_idx, const MAP_SW_CONTEXT *ctx,
                      int cx, int cy);

int  map_sw_full_bounds(int ds1_idx, int32_t *minx, int32_t *miny,
                        int32_t *maxx, int32_t *maxy);

int                map_sw_text_count(void);
const MAP_SW_TEXT *map_sw_text_at(int i);

/* ---- bins (D2Common ordinal 10512, 0x6fd9da40) ---------------------------
   A map pixel (x, y) belongs to bin col = floor((2y + x) / tile_w),
   row = floor((2y - x) / tile_w); tile_w is 160 at 1:1. A cell's floor-level
   content lands in bin (x, y); its walls and roofs in (x, y - 1). Bins are
   drawn row by row, left to right. */
enum
{
   MAP_SW_BIN_FLOOR = 0,             /* units and other floor-level content */
   MAP_SW_BIN_WALL  = 1              /* wall and roof tiles: one row up     */
};

void map_sw_bin_of_pixel(int32_t x, int32_t y, int32_t tile_w, int *col, int *row);
void map_sw_tile_bin(int ds1_idx, int x, int y, int kind, int *col, int *row);

/* Test hook: called for every (bin, cell, kind) the passes visit, with the
   bin (col, row), the cell (x, y) and MAP_SW_BIN_*. NULL turns it off. */
typedef void (*MAP_SW_WALK_FN)(int col, int row, int x, int y, int kind, void *user);
void map_sw_set_walk_observer(MAP_SW_WALK_FN fn, void *user);

/* D2Gfx tile lighting: a block whose corner lights l[0..3] (top-left,
   top-right, bottom-right, bottom-left) satisfy
   |l1 - l0| + |l3 - l0| + |l2 - l1| < 10 is lit flat with l0; otherwise every
   pixel's darkness row is interpolated (Gouraud). 1 when flat. */
int  map_sw_tile_light_is_flat(const uint8_t l[4]);

#endif
