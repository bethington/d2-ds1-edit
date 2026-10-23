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

#include <stddef.h>
#include <stdint.h>

#include "render/canvas.h"
#include "render/sw_tables.h"

typedef struct MAP_SW_TEXT
{
   int32_t x, y;
   uint8_t color;
   char    text[48];
} MAP_SW_TEXT;

/* The GPU path's blends as palette tables (the compat switches below): each
   continuous formula of preview.c evaluated on the palette's RGB and snapped
   to the nearest entry, as CM_TRANS is. */
typedef struct MAP_SW_COMPAT_TABLES
{
   uint8_t blend[7][65536];      /* [mode][dst*256 + src]; 5 unused           */
   uint8_t shade[2][256];        /* GPU unit shadow dst*L/32, L = 10, 28      */
   uint8_t tint50[65536];        /* wpreview_draw_trans_bitmap(0.5) as drawn:
                                    0.5 src + 0.5 dst, rounded (a5_alpha_tint
                                    under ALPHA / INVERSE_ALPHA)             */
} MAP_SW_COMPAT_TABLES;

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
   unsigned         gpu_compat;      /* MAP_SW_COMPAT_* bits; 0 in normal use   */
   int              hide_objects;    /* 1: draw no object at all; 2: none
                                        outside the map. Test hook
                                        DS1EDIT_SW_HIDE_OBJECTS=1|oob (object
                                        masks for the gates): it CHANGES the
                                        shipped output, never set it in use   */
   int              block_variant;   /* test hook DS1EDIT_SW_BLOCK_VARIANT=k:
                                        draw the k-th block the game may pick
                                        for each floor / wall (game truth);
                                        0 = the editor's block, as shipped    */
   int              variant_walls;   /* 1: the variant hook applies to walls
                                        (DS1EDIT_SW_BLOCK_VARIANT=wk), not floors */
   const MAP_SW_COMPAT_TABLES *compat; /* GPU-formula tables, or NULL        */
} MAP_SW_CONTEXT;

/* ---- GPU-compatibility switches (the parity gate's attribution) ------------
   Each bit puts back the GPU path's behaviour (preview.c) for one named
   parity rule, so scripts/equivalence/renderer_parity.py can render the same
   view with a rule on and off and count, per rule, exactly the pixels it
   changes; with every bit set the canvas must match the GPU path except where
   a table blend snaps a continuous blend to the palette. Never set in normal
   use: the environment variable DS1EDIT_SW_GPU_COMPAT=<rule>[,<rule>...] (or
   "all") sets them for a run, as DS1EDIT_SW_BAND_PIXELS is a test hook for
   banding. The names are the rule names of map_sw.c's header. Every
   DS1EDIT_SW_* variable is read once, at the first map_sw_prepare_context
   (map_sw_read_env); DS1EDIT_SW_COVERAGE=1 adds the coverage planes to the
   software canvases and their dumps (map_sw_dump_planes);
   DS1EDIT_SW_PALETTE_OUT=<path> writes the presented palette (256 x RGB) at
   the first prepare_context; DS1EDIT_SW_BLEND_LOG=<path> writes every table
   write of the last frame (or of the whole banded picture) with the GPU-
   formula table's id (blend modes 0-4 and 6, 7 the 50 % tint, 8 and 9 the
   unit-shadow tints L = 10, 28; 255 any other table), source and replaced
   destination (canvas.h DS1_BLEND_LOG), so the gate replays stacks. */
#define MAP_SW_COMPAT_PASS1_INTERLEAVE   (1u << 0)  /* editor-pass1-interleave            */
#define MAP_SW_COMPAT_LAYER_ORDER_PROP1  (1u << 1)  /* editor-layer-order-prop1           */
#define MAP_SW_COMPAT_ROOF_TILE_MAJOR    (1u << 2)  /* roof-layer-major                   */
#define MAP_SW_COMPAT_FLOOR_TILE_MAJOR   (1u << 3)  /* floor-layer-major                  */
#define MAP_SW_COMPAT_FLOOR_INDEX0       (1u << 4)  /* iso-floor-index0-transparent       */
#define MAP_SW_COMPAT_WALL_BIN_ROW       (1u << 5)  /* wall-bin-row-up                    */
#define MAP_SW_COMPAT_SHADOW_TILE_ORDER  (1u << 6)  /* shadow-tile-bin-order              */
#define MAP_SW_COMPAT_UNIT_ORDER         (1u << 7)  /* unit-bin-order                     */
#define MAP_SW_COMPAT_FLOOR_UNITS_PASS   (1u << 8)  /* floor-level-objects-in-shadow-pass */
#define MAP_SW_COMPAT_FLOOR_UNITS_SHADOW (1u << 9)  /* floor-level-objects-no-shadow      */
#define MAP_SW_COMPAT_SHADOW_SHEAR       (1u << 10) /* cof-shadow-shear                   */
#define MAP_SW_COMPAT_SHADOW_LEVEL       (1u << 11) /* cof-shadow-level                   */
#define MAP_SW_COMPAT_SHADOW_TILE_TABLE  (1u << 12) /* shadow-tile-table                  */
#define MAP_SW_COMPAT_BLEND_TABLES       (1u << 13) /* blend-mode-tables                  */
#define MAP_SW_COMPAT_MODE7              (1u << 14) /* cof-mode-7-brighten                */
#define MAP_SW_COMPAT_ZOOM_CENTRE        (1u << 15) /* zoom-decimation                    */
#define MAP_SW_COMPAT_SELECTION_TINT     (1u << 16) /* selection-tint-cm-trans            */
#define MAP_SW_COMPAT_COUNT              17
#define MAP_SW_COMPAT_ALL                ((1u << MAP_SW_COMPAT_COUNT) - 1u)

/* The rule name of bit i (0 <= i < MAP_SW_COMPAT_COUNT), NULL otherwise. */
const char *map_sw_compat_name(int i);
/* Parses "rule,rule,..." or "all" (spaces ignored, empty = 0). Returns the
   mask; on an unknown name returns 0 and copies it (truncated) to bad. */
unsigned    map_sw_compat_parse(const char *list, char *bad, size_t bad_cap);
/* The mask in force for the next map_sw_prepare_context: the test hook's
   value when set (>= 0), else DS1EDIT_SW_GPU_COMPAT. -1 clears the hook. */
void        map_sw_set_gpu_compat(int mask);
unsigned    map_sw_gpu_compat(void);
/* Reads the DS1EDIT_SW_* test hooks (idempotent; the first call wins). */
void        map_sw_read_env(void);
/* The canvas plane flags for a software canvas that wants tags: with_tags
   unchanged, plus CANVAS_PLANE_COVERAGE when DS1EDIT_SW_COVERAGE=1. */
int         map_sw_dump_planes(int with_tags);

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

/* ---- banded rendering ------------------------------------------------------
   A whole-map render needs w*h bytes of indices, as many of tags and 4*w*h of
   RGBA, and the save copies that again. Above MAP_SW_SINGLE_PASS_PIXELS the
   map is composed in horizontal bands of about MAP_SW_BAND_PIXELS pixels, each
   handed to a callback that writes its rows out, so no full-size image exists
   in memory. A band is the same view as the whole picture (the origin moves,
   nothing else), so the pieces join without a seam. */
#define MAP_SW_SINGLE_PASS_PIXELS ((int64_t) 32 * 1024 * 1024)
#define MAP_SW_BAND_PIXELS        ((int64_t) 8 * 1024 * 1024)

/* Test hook: replace both budgets (pixels). 0, 0 restores the defaults. */
void map_sw_set_band_budget(int64_t single_pass_pixels, int64_t band_pixels);
int64_t map_sw_single_pass_budget(void);
/* The margin render_banded will use for this map (see map_sw_max_extent), in
   pixels; the plan below needs it. */
int64_t map_sw_band_margin(int ds1_idx);

/* Plans a w x h picture: 0 when one pass will do (*band_h = h); 1 when it must
   be banded, *band_h being the tallest band whose canvas stays within the band
   budget: (band_h + 2 * margin) * w * planes <= the budget, planes being 2 with
   a tag plane and 1 without, margin clamped to h as render_banded clamps it;
   -1 when even one row does not fit (*band_h = 0): the caller fails with a
   reason rather than over-allocating. 64-bit arithmetic. */
int  map_sw_plan_bands(int64_t w, int64_t h, int64_t margin, int with_tags, int32_t *band_h);
/* The band budget in force (MAP_SW_BAND_PIXELS unless the test hook changed it). */
int64_t map_sw_band_budget(void);
/* The budget a w x h picture with this margin is planned and rendered with:
   the default band budget, grown when the margin alone (a map with very tall
   sprites, at 2:1 in particular) leaves it fewer than MAP_SW_BAND_MIN_ROWS
   rows, up to MAP_SW_BAND_PIXELS_CEILING pixel-planes; the grown budget is
   logged on stdout. Measured need, act1_town at 2:1 (15680 wide, margin
   1536): 100 Mi pixel-planes for indices + tags, 199 Mi with the gate's
   coverage planes (4 planes); the ceiling (256 Mi) leaves headroom over
   that and is still one block a 32-bit process gets. A budget
   set through the test hook is never grown. with_tags: canvas plane flags
   (CANVAS_PLANE_*), as for map_sw_plan_bands and map_sw_render_banded. */
#define MAP_SW_BAND_MIN_ROWS       256
#define MAP_SW_BAND_PIXELS_CEILING ((int64_t) 256 * 1024 * 1024)
int64_t map_sw_band_budget_for(int64_t w, int64_t h, int64_t margin, int with_tags);
/* Pixels (all planes) of the band canvas the last render_banded allocated. */
int64_t map_sw_last_band_canvas_pixels(void);

/* Called per band, top to bottom, with the band's canvas and its first row in
   the whole picture. The label queue (map_sw_text_*) holds that band's labels
   in band coordinates. Return 0 to stop. */
typedef int (*MAP_SW_BAND_FN)(const DS1_CANVAS *band, int32_t y_off, void *user);

/* Renders the w x h view whose top-left map pixel is (x0, y0) in bands of
   band_h rows. Each band is composed with MAP_SW_BAND_MARGIN_TILES tile
   heights of extra rows above and below it (clamped to the picture), because
   the tile walk culls by the view and a tall sprite anchored just outside a
   band still reaches into it; the callback sees only the band's own rows, and
   its labels are shifted to band coordinates. Sets glb_ds1edit.win_preview and
   glb_config.screen for each band and puts them back. 1 when every band was
   made and accepted. */
#define MAP_SW_BAND_MARGIN_TILES 8   /* twice the floor under the derived margin, in tile heights */

/* Largest vertical reach, in pixels at the map's zoom, of anything the passes
   draw from its cell or object anchor: the biggest DT1 block (zero_line, roof_y
   and height, plus a tile), every object layer frame (COF and layer offsets
   plus the frame's height) and the placeholder box. A sprite anchored further
   than this from a row cannot touch it, so it is the band margin. */
int64_t map_sw_max_extent(int ds1_idx);

/* Test hook: force the band margin to px (>= 0); -1 restores the derived one
   (map_sw_max_extent plus two tile heights, never below the floor above). */
void map_sw_set_band_margin(int64_t px);
int  map_sw_render_banded(int ds1_idx, const MAP_SW_CONTEXT *ctx, int32_t x0, int32_t y0,
                          int32_t w, int32_t h, int32_t band_h, int with_tags,
                          MAP_SW_BAND_FN fn, void *user);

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
