/* Software map compositor, tile layers (map_sw.c).
 *
 * A 2x2 map of authored blocks: every block is a small solid sprite whose
 * index says which block it is, and the colour tables are filled with marker
 * values, so each expected pixel names the layer, pass and table that
 * produced it. The pass order is the original game's (D2Client 0x6fb3b110,
 * docs/reference/d2-software-renderer.md "Draw order of a frame"); the tests
 * that say "the GPU path would show X" pin the named differences from
 * preview.c's wpreview_draw_tiles(). No game data. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "unity/unity.h"
#include "structs.h"
#include "core/dt1_draw.h"
#include "render/canvas.h"
#include "render/map_sw.h"
#include "render/spritecache.h"
#include "render/sw_tables.h"

static DS1_S s_ds1[1];
DS1_S *glb_ds1 = s_ds1;

#define CW     400
#define CH     200
#define PAD    8
#define STRIDE (CW + 2 * PAD)
#define POISON 0xEE
#define X0     (-200)            /* view origin: map (0,0) is canvas (200,20) */
#define Y0     (-20)

#define TRANS_MARK 99            /* every CM_TRANS entry (selection tint)       */
#define DARK_BASE  100           /* dark[L][*] = DARK_BASE + L, L = 1..32       */
/* alpha50 (PL2 0x13500, the game's 50 % table) is asymmetric too:
   T[dst*256 + src] = dst + 3*src + 5. */
#define FADE(d, s) ((uint8_t) ((d) + 3 * (s) + 5))
/* alpha75 (PL2 0x3500, the game's shadow-tile table) is asymmetric:
   T[dst*256 + src] = dst + 2*src + 1, so a hit names table and orientation. */
#define A75(d, s)  ((uint8_t) ((d) + 2 * (s) + 1))

#define MW 2                     /* map size in tiles */
#define MH 2
#define NF 2                     /* floor layers  */
#define NW 4                     /* wall layers   */
#define NBLK 17

enum
{
   B_NONE, B_FLOOR, B_LOWER, B_SHADOW, B_UPPER, B_ROOF, B_SPECIAL,
   B_WIDE_FLOOR, B_WIDE_SHADOW, B_FLOOR_UP, B_UPPER2, B_WIDE_ROOF,
   B_ISO, B_FLOOR2, B_WIDE_LOWER, B_WIDE_UPPER, B_WIDER_UPPER
};

static BLOCK_TABLE_S s_bt[NBLK];
static BLOCK_S       s_bh[NBLK];
static CACHED_TILE  *s_tiles[NBLK];
static BLOCK_S       s_bh2[1];               /* DT1 2: the authored iso block */
static CACHED_TILE  *s_tiles2[1];
static uint8_t       s_iso_data[256];
static CELL_F_S      s_floor[MW * MH * NF];
static CELL_W_S      s_wall[MW * MH * NW];
static CELL_S_S      s_shadow[MW * MH];
static uint8_t      *s_pl2;
static uint8_t       s_buf[(CH + 2 * PAD) * STRIDE];
static uint8_t       s_tagbuf[(CH + 2 * PAD) * STRIDE];
static DS1_CANVAS    s_cv;
static MAP_SW_CONTEXT s_ctx;

static CACHED_TILE *solid_tile(int w, int h, uint8_t v)
{
   CACHED_TILE *t = (CACHED_TILE *) calloc(1, sizeof(*t));
   t->width = w;
   t->height = h;
   t->indices = (uint8_t *) malloc((size_t) w * h);
   memset(t->indices, v, (size_t) w * h);
   return t;
}

/* block b: type, 1:1 sprite w x h of index v, zero_line */
static void block(int b, BLK_TYP_E type, int w, int h, uint8_t v, int zero_line)
{
   s_bt[b].type = type;
   s_bt[b].dt1_idx = 1;
   s_bt[b].block_idx = b;
   s_bt[b].zero_line = zero_line;
   s_bt[b].corner_pair_idx = -1;
   s_bh[b].size_x = w;
   s_bh[b].size_y = -h;
   s_bh[b].tiles_number = 1;
   s_tiles[b] = solid_tile(w, h, v);
}

static void free_tile(CACHED_TILE **t)
{
   if (*t != NULL)
   {
      free((*t)->indices);
      free((*t)->opaque_mask);
      free(*t);
      *t = NULL;
   }
}

static CELL_F_S *F(int x, int y, int n) { return &s_floor[(y * MW + x) * NF + n]; }
static CELL_W_S *Wl(int x, int y, int n) { return &s_wall[(y * MW + x) * NW + n]; }
static CELL_S_S *S(int x, int y) { return &s_shadow[y * MW + x]; }

static void wall(int x, int y, int n, int bt, int orientation)
{
   Wl(x, y, n)->bt_idx = bt;
   Wl(x, y, n)->orientation = (UBYTE) orientation;
}

void setUp(void)
{
   long off;
   int L, i;

   spritecache_clear();
   memset(s_ds1, 0, sizeof(s_ds1));
   memset(s_bt, 0, sizeof(s_bt));
   memset(s_bh, 0, sizeof(s_bh));
   memset(s_floor, 0, sizeof(s_floor));
   memset(s_wall, 0, sizeof(s_wall));
   memset(s_shadow, 0, sizeof(s_shadow));

   block(B_FLOOR,       BT_STATIC,    4,   2,  10, 0);
   block(B_LOWER,       BT_WALL_DOWN, 4,   2,  20, 80);   /* lands at my     */
   block(B_SHADOW,      BT_SHADOW,    4,   2,  30, 80);
   block(B_UPPER,       BT_WALL_UP,   4,   2,  40, 80);
   block(B_ROOF,        BT_ROOF,      4,   2,  50, 0);
   block(B_SPECIAL,     BT_SPECIAL,   1,   1,  60, 80);
   block(B_WIDE_FLOOR,  BT_STATIC,    120, 60, 11, 0);
   block(B_WIDE_SHADOW, BT_SHADOW,    100, 2,  31, 80);
   block(B_FLOOR_UP,    BT_STATIC,    4,   2,  12, 40);   /* lands at my - 40 */
   block(B_UPPER2,      BT_WALL_UP,   4,   2,  41, 80);
   block(B_WIDE_ROOF,   BT_ROOF,      120, 60, 51, 0);
   block(B_FLOOR2,      BT_STATIC,    4,   2,  13, 0);
   block(B_WIDE_LOWER,  BT_WALL_DOWN, 40,  20, 20, 80);
   block(B_WIDE_UPPER,  BT_WALL_UP,   120, 60, 42, 80);
   block(B_WIDER_UPPER, BT_WALL_UP,   200, 60, 43, 80);

   memset(&glb_dt1[1], 0, sizeof(glb_dt1[1]));
   strcpy(glb_dt1[1].name, "authored.dt1");
   glb_dt1[1].block_num = NBLK;
   glb_dt1[1].bh_buffer = s_bh;
   glb_dt1[1].block_cache[ZM_11] = s_tiles;

   s_ds1[0].width = MW;
   s_ds1[0].height = MH;
   s_ds1[0].tile_w = 160;
   s_ds1[0].tile_h = 80;
   s_ds1[0].height_mul = 1;
   s_ds1[0].height_div = 1;
   s_ds1[0].cur_zoom = ZM_11;
   s_ds1[0].block_table = s_bt;
   s_ds1[0].bt_num = NBLK;
   s_ds1[0].floor_buff = s_floor;
   s_ds1[0].floor_num = NF;
   s_ds1[0].floor_line = MW * NF;
   s_ds1[0].wall_buff = s_wall;
   s_ds1[0].wall_num = NW;
   s_ds1[0].wall_line = MW * NW;
   s_ds1[0].shadow_buff = s_shadow;
   s_ds1[0].shadow_num = 1;
   s_ds1[0].shadow_line = MW;
   for (i = 0; i < NF; i++)
      s_ds1[0].floor_layer_mask[i] = 1;
   for (i = 0; i < NW; i++)
      s_ds1[0].wall_layer_mask[i] = 1;
   s_ds1[0].shadow_layer_mask[0] = 1;      /* normal sprite: plain indices */

   glb_ds1edit.mode = MOD_T;
   glb_ds1edit.display_tile_grid = TG_OFF;
   glb_ds1edit.win_preview.x0 = X0;
   glb_ds1edit.win_preview.y0 = Y0;
   glb_ds1edit.win_preview.w = CW;
   glb_ds1edit.win_preview.h = CH;
   glb_config.screen.width = CW;
   glb_config.screen.height = CH;

   /* A full-size PL2 whose tables are marker values. */
   s_pl2 = (uint8_t *) calloc(SW_PL2_FULL_SIZE, 1);
   for (L = 1; L <= 32; L++)
      memset(s_pl2 + SW_PL2_OFF_DARK + (L - 1) * 256, DARK_BASE + L, 256);
   for (off = 0; off < 65536; off++)
   {
      s_pl2[SW_PL2_OFF_ALPHA25 + off] = 0xA1;
      s_pl2[SW_PL2_OFF_ALPHA50 + off] = FADE(off >> 8, off & 0xFF);
      s_pl2[SW_PL2_OFF_ALPHA75 + off] = A75(off >> 8, off & 0xFF);
      s_pl2[SW_PL2_OFF_ADD + off] = 0xA4;
      s_pl2[SW_PL2_OFF_MUL + off] = 0xA5;
      s_pl2[SW_PL2_OFF_LUMA + off] = 0xA6;
   }
   glb_ds1edit.d2_pal[0] = s_pl2;
   glb_ds1edit.pal_size[0] = SW_PL2_FULL_SIZE;
   memset(&glb_ds1edit.cmap[CM_TRANS][0], TRANS_MARK, sizeof(INDEX_COLORMAP));
   memset(&glb_ds1edit.vga_pal[0], 0, sizeof(RGBA_PALETTE));

   TEST_ASSERT_EQUAL_INT(1, map_sw_prepare_context(&s_ctx, 0, 100000, 100000));
   memset(s_buf, POISON, sizeof(s_buf));
   memset(s_tagbuf, POISON, sizeof(s_tagbuf));
   canvas_init_view(&s_cv, s_buf + PAD * STRIDE + PAD, s_tagbuf + PAD * STRIDE + PAD,
                    CW, CH, STRIDE);
}

void tearDown(void)
{
   int b;

   spritecache_clear();
   for (b = 0; b < NBLK; b++)
      free_tile(&s_tiles[b]);
   free_tile(&s_tiles2[0]);
   glb_dt1[1].block_cache[ZM_11] = NULL;
   glb_dt1[1].bh_buffer = NULL;
   memset(&glb_dt1[2], 0, sizeof(glb_dt1[2]));
   glb_ds1edit.d2_pal[0] = NULL;
   free(s_pl2);
}

static uint8_t px(int x, int y) { return s_cv.pixels[y * s_cv.stride + x]; }
static uint8_t tg(int x, int y) { return s_cv.tags[y * s_cv.stride + x]; }
/* map pixel -> canvas pixel */
static uint8_t mp(int mx, int my) { return px(mx - glb_ds1edit.win_preview.x0, my - glb_ds1edit.win_preview.y0); }
static uint8_t mt(int mx, int my) { return tg(mx - glb_ds1edit.win_preview.x0, my - glb_ds1edit.win_preview.y0); }

static void draw(void) { map_sw_draw_view(&s_cv, 0, &s_ctx, -1, -1); }

static void assert_borders_intact(void)
{
   int x, y;
   char msg[64];

   for (y = 0; y < CH + 2 * PAD; y++)
      for (x = 0; x < STRIDE; x++)
      {
         int inside = (y >= PAD) && (y < PAD + CH) && (x >= PAD) && (x < PAD + CW);
         if (inside)
            continue;
         snprintf(msg, sizeof(msg), "border byte (%d,%d) overwritten", x, y);
         TEST_ASSERT_EQUAL_HEX8_MESSAGE(POISON, s_buf[y * STRIDE + x], msg);
         TEST_ASSERT_EQUAL_HEX8_MESSAGE(POISON, s_tagbuf[y * STRIDE + x], msg);
      }
}

/* Cell (x, y) has map anchor ((x - y) * 80, (x + y) * 40). */

void test_floor_draws_at_the_cell_anchor(void)
{
   F(0, 0, 0)->bt_idx = B_FLOOR;
   draw();
   TEST_ASSERT_EQUAL_HEX8(10, mp(0, 0));
   TEST_ASSERT_EQUAL_HEX8(10, mp(3, 1));
   TEST_ASSERT_EQUAL_HEX8(0, mp(4, 0));
   TEST_ASSERT_EQUAL_HEX8(0, mp(-1, 0));
   TEST_ASSERT_EQUAL_HEX8(CANVAS_TAG_EXACT, mt(0, 0));
   assert_borders_intact();
}

/* One cell, five layers on the same pixel: peel them off one at a time. */
void test_pass_order_inside_one_cell(void)
{
   F(0, 0, 0)->bt_idx = B_FLOOR;
   wall(0, 0, 0, B_LOWER, 16);
   wall(0, 0, 1, B_UPPER, 1);
   wall(0, 0, 2, B_ROOF, 15);
   S(0, 0)->bt_idx = B_SHADOW;
   draw();
   TEST_ASSERT_EQUAL_HEX8(50, mp(0, 0));          /* roofs last           */
   Wl(0, 0, 2)->flags = FLG_HIDE;
   draw();
   TEST_ASSERT_EQUAL_HEX8(40, mp(0, 0));          /* walls over shadows   */
   Wl(0, 0, 1)->flags = FLG_HIDE;
   draw();
   TEST_ASSERT_EQUAL_HEX8(30, mp(0, 0));          /* shadows over floors  */
   S(0, 0)->flags = FLG_HIDE;
   draw();
   TEST_ASSERT_EQUAL_HEX8(10, mp(0, 0));          /* floors over lower walls */
   F(0, 0, 0)->flags = FLG_HIDE;
   draw();
   TEST_ASSERT_EQUAL_HEX8(20, mp(0, 0));
}

/* editor-pass1-interleave: the game draws every lower wall before any floor.
   The GPU path draws cell (1,0)'s lower wall after cell (0,0)'s floor. */
void test_lower_walls_are_drawn_before_every_floor(void)
{
   F(0, 0, 0)->bt_idx = B_WIDE_FLOOR;           /* covers map (0..119, 0..59) */
   wall(1, 0, 0, B_LOWER, 16);                  /* at (80, 40)                */
   draw();
   TEST_ASSERT_EQUAL_HEX8(11, mp(80, 40));
}

/* editor-pass1-interleave: tile shadows are drawn after every floor. The GPU
   path draws cell (1,0)'s floor over cell (0,0)'s shadow. */
void test_tile_shadows_are_drawn_after_every_floor(void)
{
   S(0, 0)->bt_idx = B_WIDE_SHADOW;             /* covers map (0..99, 0..1)   */
   F(1, 0, 0)->bt_idx = B_FLOOR_UP;             /* at (80, 0)                 */
   draw();
   TEST_ASSERT_EQUAL_HEX8(31, mp(80, 0));
   TEST_ASSERT_EQUAL_HEX8(31, mp(0, 0));
}

/* Floors: layer 1 across the room, then layer 2 (D2Client 0x6fac4050). */
void test_floor_layers_are_drawn_layer_major(void)
{
   F(0, 0, 1)->bt_idx = B_WIDE_FLOOR;           /* layer 2 of cell (0,0)      */
   F(1, 0, 0)->bt_idx = B_FLOOR;                /* layer 1 of cell (1,0)      */
   draw();
   TEST_ASSERT_EQUAL_HEX8(11, mp(80, 40));
}

/* editor-layer-order-prop1: the editor sorts a cell's layers by prop1. */
void test_floor_layers_ignore_prop1(void)
{
   F(0, 0, 0)->bt_idx = B_FLOOR;
   F(0, 0, 0)->prop1 = 9;
   F(0, 0, 1)->bt_idx = B_FLOOR2;
   F(0, 0, 1)->prop1 = 0;
   draw();
   TEST_ASSERT_EQUAL_HEX8(13, mp(0, 0));
}

void test_walls_in_a_cell_are_ordered_by_layer_not_prop1(void)
{
   wall(0, 0, 0, B_UPPER, 1);
   Wl(0, 0, 0)->prop1 = 9;
   wall(0, 0, 1, B_UPPER2, 1);
   Wl(0, 0, 1)->prop1 = 0;
   draw();
   TEST_ASSERT_EQUAL_HEX8(41, mp(0, 0));
}

/* Roofs: layer 1 across every bin, then 2, 3, 4 (D2Client 0x6fac3a00). The
   GPU path draws cell (1,0)'s layer-1 roof after cell (0,0)'s layer-2 roof. */
void test_roofs_are_drawn_layer_major(void)
{
   wall(0, 0, 1, B_WIDE_ROOF, 15);
   wall(1, 0, 0, B_ROOF, 15);
   draw();
   TEST_ASSERT_EQUAL_HEX8(51, mp(80, 40));
}

/* The game writes every byte of an isometric floor block, index 0 included;
   pixels outside the 15-row diamond are not part of any block. The mask is
   the decoder's own record of the pixels it wrote (decode_sub_tile_*_mask,
   as dt1_all_zoom_make stores it on the floor tile; the DT1 bytes are gone
   by the time anything draws). */
/* The authored iso floor block B_ISO (DT1 2) with its decoder mask: index 77
   at map (14, 0), index 0 inside the diamond at (16, 7). */
static void iso_floor_block(void)
{
   uint8_t idx[32 * 15];
   uint8_t *mask = (uint8_t *) calloc(32 * 15, 1);

   memset(s_iso_data, 0, sizeof(s_iso_data));
   s_iso_data[0] = 77;                          /* row 0, x 14                */
   memset(idx, 0, sizeof(idx));
   decode_sub_tile_isometric_mask(idx, mask, 32, 15, 0, 0, s_iso_data, 256);
   TEST_ASSERT_EQUAL_HEX8(77, idx[14]);
   TEST_ASSERT_EQUAL_HEX8(1, mask[7 * 32 + 16]);
   TEST_ASSERT_EQUAL_HEX8(0, mask[0]);

   memset(&glb_dt1[2], 0, sizeof(glb_dt1[2]));
   strcpy(glb_dt1[2].name, "iso.dt1");
   memset(s_bh2, 0, sizeof(s_bh2));
   s_bh2[0].size_x = 32;
   s_bh2[0].size_y = -15;
   s_bh2[0].orientation = 0;
   s_bh2[0].tiles_ptr = 0;
   s_bh2[0].tiles_number = 1;
   s_tiles2[0] = solid_tile(32, 15, 0);
   memcpy(s_tiles2[0]->indices, idx, sizeof(idx));
   s_tiles2[0]->opaque_mask = mask;
   glb_dt1[2].block_num = 1;
   glb_dt1[2].bh_buffer = s_bh2;
   glb_dt1[2].block_cache[ZM_11] = s_tiles2;
   s_bt[B_ISO].type = BT_STATIC;
   s_bt[B_ISO].dt1_idx = 2;
   s_bt[B_ISO].block_idx = 0;
   s_bt[B_ISO].corner_pair_idx = -1;

}

void test_iso_floor_block_is_opaque_including_index_zero(void)
{
   iso_floor_block();
   wall(0, 0, 0, B_WIDE_LOWER, 16);             /* 40x20 of index 20 under it */
   F(0, 0, 0)->bt_idx = B_ISO;
   draw();
   TEST_ASSERT_EQUAL_HEX8(77, mp(14, 0));
   TEST_ASSERT_EQUAL_HEX8(0, mp(16, 7));        /* index 0 inside the diamond */
   TEST_ASSERT_EQUAL_HEX8(CANVAS_TAG_EXACT, mt(16, 7));
   TEST_ASSERT_EQUAL_HEX8(0, mp(0, 7));
   TEST_ASSERT_EQUAL_HEX8(20, mp(0, 0));        /* outside the diamond        */
   TEST_ASSERT_EQUAL_HEX8(20, mp(13, 0));
   TEST_ASSERT_EQUAL_HEX8(20, mp(0, 14));
   TEST_ASSERT_EQUAL_HEX8(20, mp(35, 5));       /* outside the box            */

   /* the zoom copies decimate the diamond with the pixels */
   s_ds1[0].cur_zoom = ZM_12;
   s_ds1[0].height_div = 2;
   s_ds1[0].tile_w = 80;
   s_ds1[0].tile_h = 40;
   draw();
   TEST_ASSERT_EQUAL_HEX8(0, mp(8, 3));         /* src (16, 6): inside        */
   TEST_ASSERT_EQUAL_HEX8(20, mp(0, 0));        /* src (0, 0): outside        */
}

/* A floor tile without a decoder mask has no block shape to go by: index 0
   stays transparent, as in the GPU path. */
void test_floor_without_a_mask_keeps_index_zero_transparent(void)
{
   s_tiles[B_FLOOR]->indices[1] = 0;
   wall(0, 0, 0, B_LOWER, 16);
   F(0, 0, 0)->bt_idx = B_FLOOR;
   draw();
   TEST_ASSERT_EQUAL_HEX8(10, mp(0, 0));
   TEST_ASSERT_EQUAL_HEX8(20, mp(1, 0));
}

/* D2Common 10512: col = floor((2y + x) / 160), row = floor((2y - x) / 160). */
void test_bins_are_ds1_tiles_with_walls_one_row_up(void)
{
   int c, r;

   map_sw_bin_of_pixel(0, 0, 160, &c, &r);
   TEST_ASSERT_EQUAL_INT(0, c); TEST_ASSERT_EQUAL_INT(0, r);
   map_sw_bin_of_pixel(79, 40, 160, &c, &r);
   TEST_ASSERT_EQUAL_INT(0, c); TEST_ASSERT_EQUAL_INT(0, r);
   map_sw_bin_of_pixel(80, 40, 160, &c, &r);
   TEST_ASSERT_EQUAL_INT(1, c); TEST_ASSERT_EQUAL_INT(0, r);
   map_sw_bin_of_pixel(-80, 40, 160, &c, &r);
   TEST_ASSERT_EQUAL_INT(0, c); TEST_ASSERT_EQUAL_INT(1, r);
   map_sw_bin_of_pixel(-81, 40, 160, &c, &r);
   TEST_ASSERT_EQUAL_INT(-1, c); TEST_ASSERT_EQUAL_INT(1, r);
   map_sw_bin_of_pixel(0, 79, 160, &c, &r);
   TEST_ASSERT_EQUAL_INT(0, c); TEST_ASSERT_EQUAL_INT(0, r);
   map_sw_bin_of_pixel(0, 80, 160, &c, &r);
   TEST_ASSERT_EQUAL_INT(1, c); TEST_ASSERT_EQUAL_INT(1, r);
   map_sw_bin_of_pixel(-1, 0, 160, &c, &r);
   TEST_ASSERT_EQUAL_INT(-1, c); TEST_ASSERT_EQUAL_INT(0, r);
   map_sw_bin_of_pixel(0, -1, 160, &c, &r);
   TEST_ASSERT_EQUAL_INT(-1, c); TEST_ASSERT_EQUAL_INT(-1, r);
   map_sw_bin_of_pixel(40, 20, 80, &c, &r);     /* zoom 1:2: tile (1,0)   */
   TEST_ASSERT_EQUAL_INT(1, c); TEST_ASSERT_EQUAL_INT(0, r);

   map_sw_tile_bin(0, 1, 1, MAP_SW_BIN_FLOOR, &c, &r);
   TEST_ASSERT_EQUAL_INT(1, c); TEST_ASSERT_EQUAL_INT(1, r);
   map_sw_tile_bin(0, 1, 1, MAP_SW_BIN_WALL, &c, &r);
   TEST_ASSERT_EQUAL_INT(1, c); TEST_ASSERT_EQUAL_INT(0, r);
   map_sw_tile_bin(0, 0, 0, MAP_SW_BIN_WALL, &c, &r);
   TEST_ASSERT_EQUAL_INT(0, c); TEST_ASSERT_EQUAL_INT(-1, r);
}

/* flat if |l1-l0| + |l3-l0| + |l2-l1| < 10 (D2Gfx tile lighting) */
void test_flat_light_threshold(void)
{
   const uint8_t flat[4]  = { 100, 105, 105, 104 };   /* 5 + 4 + 0 = 9  */
   const uint8_t shade[4] = { 100, 105, 106, 104 };   /* 5 + 4 + 1 = 10 */
   const uint8_t back[4]  = { 100, 95, 95, 96 };      /* signs ignored: 9 */

   TEST_ASSERT_EQUAL_INT(1, map_sw_tile_light_is_flat(flat));
   TEST_ASSERT_EQUAL_INT(0, map_sw_tile_light_is_flat(shade));
   TEST_ASSERT_EQUAL_INT(1, map_sw_tile_light_is_flat(back));
}

/* No light near: every corner 0, flat, row (0 >> 3) + 1 = 1. The GPU path
   skips such a floor (editor-light-dark-skip). */
void test_light_far_away_uses_the_darkest_row(void)
{
   F(0, 0, 0)->bt_idx = B_FLOOR;
   glb_ds1edit.mode = MOD_L;
   draw();
   TEST_ASSERT_EQUAL_HEX8(DARK_BASE + 1, mp(0, 0));
   TEST_ASSERT_EQUAL_HEX8(CANVAS_TAG_TABLE, mt(0, 0));
}

void test_full_light_is_a_plain_copy(void)
{
   F(0, 0, 0)->bt_idx = B_FLOOR;
   glb_ds1edit.mode = MOD_L;
   TEST_ASSERT_EQUAL_INT(1, map_sw_prepare_context(&s_ctx, 0, 2, 40));
   draw();
   TEST_ASSERT_EQUAL_HEX8(10, mp(0, 0));
   TEST_ASSERT_EQUAL_HEX8(CANVAS_TAG_EXACT, mt(0, 0));
}

/* Corners (167, 170, 136, 133) differ by 71: per-pixel rows 21, 22, 18, 17. */
void test_light_is_interpolated_when_the_corners_differ(void)
{
   F(0, 0, 0)->bt_idx = B_FLOOR;
   glb_ds1edit.mode = MOD_L;
   TEST_ASSERT_EQUAL_INT(1, map_sw_prepare_context(&s_ctx, 0, 304, 0));
   draw();
   TEST_ASSERT_EQUAL_HEX8(DARK_BASE + 21, mp(0, 0));
   TEST_ASSERT_EQUAL_HEX8(DARK_BASE + 22, mp(3, 0));
   TEST_ASSERT_EQUAL_HEX8(DARK_BASE + 18, mp(3, 1));
   TEST_ASSERT_EQUAL_HEX8(DARK_BASE + 17, mp(0, 1));
}

/* Corners (119, 121, 121, 119) differ by 2: flat at l0's row, 15. */
void test_light_is_flat_when_the_corners_differ_by_under_ten(void)
{
   F(0, 0, 0)->bt_idx = B_FLOOR;
   glb_ds1edit.mode = MOD_L;
   TEST_ASSERT_EQUAL_INT(1, map_sw_prepare_context(&s_ctx, 0, 352, 40));
   draw();
   TEST_ASSERT_EQUAL_HEX8(DARK_BASE + 15, mp(0, 0));
   TEST_ASSERT_EQUAL_HEX8(DARK_BASE + 15, mp(3, 0));   /* Gouraud would be 16 */
   TEST_ASSERT_EQUAL_HEX8(DARK_BASE + 15, mp(3, 1));
}

void test_light_mode_walls_are_lit_and_roofs_fade(void)
{
   wall(0, 0, 0, B_UPPER, 1);
   wall(1, 0, 0, B_ROOF, 15);
   glb_ds1edit.mode = MOD_L;
   draw();
   TEST_ASSERT_EQUAL_HEX8(DARK_BASE + 1, mp(0, 0));
   TEST_ASSERT_EQUAL_HEX8(FADE(0, 50), mp(80, 40));    /* the game's 50 % table */
   TEST_ASSERT_TRUE(FADE(0, 50) != FADE(50, 0));
}

/* Selection tint is the GPU path's 50 % look (CM_TRANS); faded display modes
   use the game's 50 % table. Two tables, kept apart. */
void test_selected_or_flagged_cells_are_tinted_through_cm_trans(void)
{
   F(0, 0, 0)->bt_idx = B_FLOOR;
   map_sw_draw_view(&s_cv, 0, &s_ctx, 0, 0);      /* tile under the mouse */
   TEST_ASSERT_EQUAL_HEX8(TRANS_MARK, mp(0, 0));
   TEST_ASSERT_EQUAL_HEX8(CANVAS_TAG_TABLE, mt(0, 0));
   F(0, 0, 0)->flags = FLG_SELECTED;
   draw();
   TEST_ASSERT_EQUAL_HEX8(TRANS_MARK, mp(0, 0));
   F(0, 0, 0)->flags = 0;
   wall(0, 0, 0, B_UPPER, 1);
   Wl(0, 0, 0)->flags = FLG_TMP_SELECT;
   draw();
   TEST_ASSERT_EQUAL_HEX8(TRANS_MARK, mp(0, 0));
}

void test_shadow_layer_modes(void)
{
   F(0, 0, 0)->bt_idx = B_FLOOR;
   S(0, 0)->bt_idx = B_SHADOW;
   s_ds1[0].shadow_layer_mask[0] = 3;            /* default: the game's table */
   draw();
   TEST_ASSERT_EQUAL_HEX8(A75(10, 30), mp(0, 0)); /* shadow 30 over floor 10  */
   TEST_ASSERT_TRUE(A75(10, 30) != A75(30, 10));  /* not the transposed read  */
   TEST_ASSERT_EQUAL_HEX8(CANVAS_TAG_TABLE, mt(0, 0));
   s_ds1[0].shadow_layer_mask[0] = 1;            /* normal sprite           */
   draw();
   TEST_ASSERT_EQUAL_HEX8(30, mp(0, 0));
   s_ds1[0].shadow_layer_mask[0] = 2;            /* "white" shape: faded    */
   draw();
   TEST_ASSERT_EQUAL_HEX8(FADE(10, 30), mp(0, 0));
   TEST_ASSERT_TRUE(FADE(10, 30) != FADE(30, 10));
   S(0, 0)->flags = FLG_SELECTED;                /* selection: CM_TRANS     */
   draw();
   TEST_ASSERT_EQUAL_HEX8(TRANS_MARK, mp(0, 0));
   S(0, 0)->flags = 0;
   s_ds1[0].shadow_layer_mask[0] = 0;            /* off                     */
   draw();
   TEST_ASSERT_EQUAL_HEX8(10, mp(0, 0));
}

void test_layer_mask_hides_a_floor(void)
{
   F(0, 0, 0)->bt_idx = B_FLOOR;
   s_ds1[0].floor_layer_mask[0] = 0;
   draw();
   TEST_ASSERT_EQUAL_HEX8(0, mp(0, 0));
}

void test_unknown_tile_draws_a_marker_and_queues_its_label(void)
{
   const MAP_SW_TEXT *t;
   int ux1 = 0 - X0, uy2 = 0 - Y0 + 40 - 1;

   F(0, 0, 0)->bt_idx = B_FLOOR;
   F(0, 0, 0)->prop4 = 0x80;             /* hidden: shown as "unknown" with F9 on */
   s_ds1[0].special_layer_mask = 1;
   draw();
   TEST_ASSERT_EQUAL_HEX8(168, px(ux1, uy2));
   TEST_ASSERT_EQUAL_HEX8(CANVAS_TAG_LINE, tg(ux1, uy2));
   TEST_ASSERT_EQUAL_INT(2, map_sw_text_count());
   t = map_sw_text_at(0);
   TEST_ASSERT_EQUAL_STRING("0 0 0 128", t->text);
   TEST_ASSERT_EQUAL_INT32(ux1 + 8, t->x);
   TEST_ASSERT_EQUAL_INT32(uy2 - 2, t->y);
   TEST_ASSERT_EQUAL_HEX8(0, t->color);
   TEST_ASSERT_EQUAL_HEX8(255, map_sw_text_at(1)->color);
   TEST_ASSERT_NULL(map_sw_text_at(2));
   s_ds1[0].special_layer_mask = 0;      /* F9 off: neither marker nor label */
   draw();
   TEST_ASSERT_EQUAL_INT(0, map_sw_text_count());
   TEST_ASSERT_EQUAL_HEX8(0, px(ux1, uy2));
}

void test_special_tiles_draw_only_with_f9(void)
{
   wall(0, 0, 0, B_SPECIAL, 10);
   draw();
   TEST_ASSERT_EQUAL_HEX8(0, mp(0, 0));
   s_ds1[0].special_layer_mask = 1;
   draw();
   TEST_ASSERT_EQUAL_HEX8(60, mp(0, 0));
}

void test_zoom_one_half_uses_the_half_size_copy(void)
{
   F(0, 0, 0)->bt_idx = B_FLOOR;
   s_ds1[0].cur_zoom = ZM_12;
   s_ds1[0].height_div = 2;
   s_ds1[0].tile_w = 80;
   s_ds1[0].tile_h = 40;
   draw();
   TEST_ASSERT_EQUAL_HEX8(10, mp(0, 0));
   TEST_ASSERT_EQUAL_HEX8(10, mp(1, 0));
   TEST_ASSERT_EQUAL_HEX8(0, mp(2, 0));
   TEST_ASSERT_EQUAL_HEX8(0, mp(0, 1));
}

void test_full_bounds_cover_every_sprite(void)
{
   int32_t minx, miny, maxx, maxy;

   F(0, 0, 0)->bt_idx = B_FLOOR;
   wall(0, 0, 0, B_LOWER, 16);
   TEST_ASSERT_EQUAL_INT(1, map_sw_full_bounds(0, &minx, &miny, &maxx, &maxy));
   TEST_ASSERT_EQUAL_INT32(0, minx);
   TEST_ASSERT_EQUAL_INT32(0, miny);
   TEST_ASSERT_EQUAL_INT32(4, maxx);
   TEST_ASSERT_EQUAL_INT32(2, maxy);
   F(0, 0, 0)->bt_idx = 0;
   Wl(0, 0, 0)->bt_idx = 0;
   TEST_ASSERT_EQUAL_INT(0, map_sw_full_bounds(0, &minx, &miny, &maxx, &maxy));
}

void test_missing_tile_data_draws_a_placeholder_and_logs_once(void)
{
   SPRITECACHE_STATS st;
   CACHED_TILE *keep = s_tiles[B_FLOOR];

   F(0, 0, 0)->bt_idx = B_FLOOR;
   s_tiles[B_FLOOR] = NULL;                 /* header says pixels, no index data */
   draw();
   draw();
   TEST_ASSERT_EQUAL_HEX8(s_ctx.placeholder, mp(0, 0));
   TEST_ASSERT_EQUAL_HEX8(s_ctx.placeholder, mp(159, 79));
   spritecache_stats(&st);
   TEST_ASSERT_EQUAL_UINT32(1, st.failures_logged);
   s_tiles[B_FLOOR] = keep;
}

void test_an_empty_block_draws_nothing(void)
{
   CACHED_TILE *keep = s_tiles[B_FLOOR];

   F(0, 0, 0)->bt_idx = B_FLOOR;
   s_tiles[B_FLOOR] = NULL;
   s_bh[B_FLOOR].size_x = 0;                /* the decoder skipped it as empty */
   draw();
   TEST_ASSERT_EQUAL_HEX8(0, mp(0, 0));
   s_tiles[B_FLOOR] = keep;
}

/* Over-floor grid: after floors and shadows, under walls. */
void test_tile_grid_over_floor_is_between_floors_and_walls(void)
{
   int bx = 160 / 2 - X0 - 1, by = -Y0 - 1;     /* first line starts here */

   glb_ds1edit.display_tile_grid = TG_OVERFLOOR;
   draw();
   TEST_ASSERT_EQUAL_HEX8(255, px(bx, by));
   TEST_ASSERT_EQUAL_HEX8(CANVAS_TAG_LINE, tg(bx, by));
   F(0, 0, 0)->bt_idx = B_WIDE_FLOOR;
   draw();
   TEST_ASSERT_EQUAL_HEX8(255, px(bx - 2, by + 1));   /* on the line, over the floor */
   wall(0, 0, 1, B_WIDE_UPPER, 1);
   draw();
   TEST_ASSERT_EQUAL_HEX8(42, px(bx - 2, by + 1));    /* the wall covers it */
}

/* Sprites hanging off every edge of the canvas, plain and Gouraud-lit. */
void test_sprites_clip_at_the_canvas_edges(void)
{
   F(0, 0, 0)->bt_idx = B_FLOOR;
   glb_ds1edit.win_preview.x0 = 2;              /* cell (0,0) at canvas (-2, -1) */
   glb_ds1edit.win_preview.y0 = 1;
   draw();
   TEST_ASSERT_EQUAL_HEX8(10, px(0, 0));
   TEST_ASSERT_EQUAL_HEX8(10, px(1, 0));
   TEST_ASSERT_EQUAL_HEX8(0, px(2, 0));
   TEST_ASSERT_EQUAL_HEX8(0, px(0, 1));
   assert_borders_intact();

   glb_ds1edit.mode = MOD_L;
   TEST_ASSERT_EQUAL_INT(1, map_sw_prepare_context(&s_ctx, 0, 304, 0));
   draw();
   TEST_ASSERT_EQUAL_HEX8(DARK_BASE + 18, px(0, 0));   /* sprite (2, 1) */
   assert_borders_intact();

   glb_ds1edit.mode = MOD_T;
   glb_ds1edit.win_preview.x0 = -(CW - 2);      /* cell (0,0) at canvas (CW-2, CH-1) */
   glb_ds1edit.win_preview.y0 = -(CH - 1);
   wall(0, 0, 0, B_WIDE_UPPER, 1);
   draw();
   TEST_ASSERT_EQUAL_HEX8(42, px(CW - 1, CH - 1));
   assert_borders_intact();
}

/* Bins across cells: the walls of cell (1,0) sit in bin (1,-1), those of
   (0,1) in bin (0,0). Row-major bin order draws (0,1)'s wall last. */
void test_walls_of_overlapping_cells_follow_row_major_bin_order(void)
{
   wall(1, 0, 0, B_WIDE_UPPER, 1);              /* (80,40)..(199,99)  */
   wall(0, 1, 0, B_WIDER_UPPER, 1);             /* (-80,40)..(119,99) */
   draw();
   TEST_ASSERT_EQUAL_HEX8(43, mp(80, 40));
   TEST_ASSERT_EQUAL_HEX8(42, mp(150, 40));
}

/* Every (bin, cell, kind) the passes walk satisfies map_sw_tile_bin, and
   every visible cell is reached for both kinds. */
static int s_walk_bad, s_walk_seen[2][MH][MW];

static void walk_observer(int col, int row, int x, int y, int kind, void *user)
{
   int c, r;

   (void) user;
   map_sw_tile_bin(0, x, y, kind, &c, &r);
   if ((c != col) || (r != row) || (kind < 0) || (kind > 1) ||
       (x < 0) || (x >= MW) || (y < 0) || (y >= MH))
   {
      s_walk_bad++;
      return;
   }
   s_walk_seen[kind][y][x]++;
}

void test_every_walked_bin_matches_map_sw_tile_bin(void)
{
   int k, x, y;

   s_walk_bad = 0;
   memset(s_walk_seen, 0, sizeof(s_walk_seen));
   map_sw_set_walk_observer(walk_observer, NULL);
   draw();
   map_sw_set_walk_observer(NULL, NULL);
   TEST_ASSERT_EQUAL_INT(0, s_walk_bad);
   for (k = 0; k < 2; k++)
      for (y = 0; y < MH; y++)
         for (x = 0; x < MW; x++)
            TEST_ASSERT_TRUE(s_walk_seen[k][y][x] > 0);
}

/* ---- GPU-compatibility switches (the parity gate's attribution) ---------- */

void test_compat_names_parse_back_to_their_bits(void)
{
   char bad[16];
   int i;

   for (i = 0; i < MAP_SW_COMPAT_COUNT; i++)
   {
      TEST_ASSERT_NOT_NULL(map_sw_compat_name(i));
      TEST_ASSERT_EQUAL_UINT(1u << i, map_sw_compat_parse(map_sw_compat_name(i), bad, sizeof(bad)));
      TEST_ASSERT_EQUAL_STRING("", bad);
   }
   TEST_ASSERT_NULL(map_sw_compat_name(MAP_SW_COMPAT_COUNT));
   TEST_ASSERT_NULL(map_sw_compat_name(-1));
   TEST_ASSERT_EQUAL_UINT(MAP_SW_COMPAT_ALL, map_sw_compat_parse("all", bad, sizeof(bad)));
   TEST_ASSERT_EQUAL_UINT(0, map_sw_compat_parse("", bad, sizeof(bad)));
   TEST_ASSERT_EQUAL_UINT(0, map_sw_compat_parse(NULL, bad, sizeof(bad)));
   TEST_ASSERT_EQUAL_UINT(MAP_SW_COMPAT_PASS1_INTERLEAVE | MAP_SW_COMPAT_UNIT_ORDER,
                          map_sw_compat_parse(" editor-pass1-interleave, unit-bin-order ,",
                                              bad, sizeof(bad)));
   TEST_ASSERT_EQUAL_UINT(0, map_sw_compat_parse("unit-bin-order,no-such-rule-at-all", bad, sizeof(bad)));
   TEST_ASSERT_EQUAL_STRING("no-such-rule-at", bad);          /* truncated to fit */
}

void test_compat_hook_sets_the_context(void)
{
   map_sw_set_gpu_compat((int) MAP_SW_COMPAT_ROOF_TILE_MAJOR);
   TEST_ASSERT_EQUAL_INT(1, map_sw_prepare_context(&s_ctx, 0, 0, 0));
   TEST_ASSERT_EQUAL_UINT(MAP_SW_COMPAT_ROOF_TILE_MAJOR, s_ctx.gpu_compat);
   TEST_ASSERT_NULL(s_ctx.compat);                  /* no table switch, no tables */
   map_sw_set_gpu_compat((int) MAP_SW_COMPAT_BLEND_TABLES);
   TEST_ASSERT_EQUAL_INT(1, map_sw_prepare_context(&s_ctx, 0, 0, 0));
   TEST_ASSERT_NOT_NULL(s_ctx.compat);
   map_sw_set_gpu_compat(-1);
   TEST_ASSERT_EQUAL_INT(1, map_sw_prepare_context(&s_ctx, 0, 0, 0));
   TEST_ASSERT_EQUAL_UINT(0, s_ctx.gpu_compat);     /* no environment variable here */
}

/* Each switch reverses the result of the game-order test above it. */
void test_compat_interleave_draws_lower_walls_and_shadows_per_cell(void)
{
   F(0, 0, 0)->bt_idx = B_WIDE_FLOOR;
   wall(1, 0, 0, B_LOWER, 16);
   s_ctx.gpu_compat = MAP_SW_COMPAT_PASS1_INTERLEAVE;
   draw();
   TEST_ASSERT_EQUAL_HEX8(20, mp(80, 40));          /* cell (1,0)'s lower wall after (0,0)'s floor */

   F(0, 0, 0)->bt_idx = 0;
   wall(1, 0, 0, 0, 0);
   S(0, 0)->bt_idx = B_WIDE_SHADOW;
   F(1, 0, 0)->bt_idx = B_FLOOR_UP;
   draw();
   TEST_ASSERT_EQUAL_HEX8(12, mp(80, 0));           /* cell (1,0)'s floor over (0,0)'s shadow */
   TEST_ASSERT_EQUAL_HEX8(31, mp(0, 0));
}

void test_compat_floor_tile_major_draws_every_layer_of_a_cell(void)
{
   F(0, 0, 1)->bt_idx = B_WIDE_FLOOR;
   F(1, 0, 0)->bt_idx = B_FLOOR;
   s_ctx.gpu_compat = MAP_SW_COMPAT_FLOOR_TILE_MAJOR;
   draw();
   TEST_ASSERT_EQUAL_HEX8(10, mp(80, 40));
}

void test_compat_prop1_sorts_floor_and_wall_layers(void)
{
   F(0, 0, 0)->bt_idx = B_FLOOR;
   F(0, 0, 0)->prop1 = 9;
   F(0, 0, 1)->bt_idx = B_FLOOR2;
   F(0, 0, 1)->prop1 = 0;
   wall(1, 0, 0, B_UPPER, 1);
   Wl(1, 0, 0)->prop1 = 9;
   wall(1, 0, 1, B_UPPER2, 1);
   Wl(1, 0, 1)->prop1 = 0;
   s_ctx.gpu_compat = MAP_SW_COMPAT_LAYER_ORDER_PROP1;
   draw();
   TEST_ASSERT_EQUAL_HEX8(10, mp(0, 0));            /* prop1 9 last */
   TEST_ASSERT_EQUAL_HEX8(40, mp(80, 40));
   /* the same with the floors drawn cell by cell */
   s_ctx.gpu_compat |= MAP_SW_COMPAT_FLOOR_TILE_MAJOR;
   draw();
   TEST_ASSERT_EQUAL_HEX8(10, mp(0, 0));
}

void test_compat_roof_tile_major_draws_every_layer_of_a_cell(void)
{
   wall(0, 0, 1, B_WIDE_ROOF, 15);
   wall(1, 0, 0, B_ROOF, 15);
   s_ctx.gpu_compat = MAP_SW_COMPAT_ROOF_TILE_MAJOR;
   draw();
   TEST_ASSERT_EQUAL_HEX8(50, mp(80, 40));
}

void test_compat_floor_index0_keeps_index_zero_transparent(void)
{
   iso_floor_block();
   wall(0, 0, 0, B_WIDE_LOWER, 16);
   F(0, 0, 0)->bt_idx = B_ISO;
   s_ctx.gpu_compat = MAP_SW_COMPAT_FLOOR_INDEX0;
   draw();
   TEST_ASSERT_EQUAL_HEX8(77, mp(14, 0));
   TEST_ASSERT_EQUAL_HEX8(20, mp(16, 7));           /* index 0: the lower wall shows */
}

void test_compat_shadow_tile_table_is_the_gpu_tint(void)
{
   F(0, 0, 0)->bt_idx = B_FLOOR;
   S(0, 0)->bt_idx = B_SHADOW;
   s_ds1[0].shadow_layer_mask[0] = 3;            /* default */
   map_sw_set_gpu_compat((int) MAP_SW_COMPAT_SHADOW_TILE_TABLE);
   TEST_ASSERT_EQUAL_INT(1, map_sw_prepare_context(&s_ctx, 0, 100000, 100000));
   map_sw_set_gpu_compat(-1);
   draw();
   TEST_ASSERT_EQUAL_HEX8(s_ctx.compat->tint50[10 * 256 + 30], mp(0, 0));
   TEST_ASSERT_EQUAL_HEX8(CANVAS_TAG_TABLE, mt(0, 0));
}

/* selection-tint-cm-trans: the switch tints selection through the GPU's tint
   as it draws it instead of CM_TRANS. */
void test_compat_selection_tint_is_the_gpu_tint(void)
{
   F(0, 0, 0)->bt_idx = B_FLOOR;
   F(0, 0, 0)->flags = FLG_SELECTED;
   draw();
   TEST_ASSERT_EQUAL_HEX8(TRANS_MARK, mp(0, 0));
   map_sw_set_gpu_compat((int) MAP_SW_COMPAT_SELECTION_TINT);
   TEST_ASSERT_EQUAL_INT(1, map_sw_prepare_context(&s_ctx, 0, 100000, 100000));
   map_sw_set_gpu_compat(-1);
   draw();
   TEST_ASSERT_EQUAL_HEX8(s_ctx.compat->tint50[0 * 256 + 10], mp(0, 0));
   TEST_ASSERT_TRUE(s_ctx.trans == s_ctx.compat->tint50);
}

/* DS1EDIT_SW_BLOCK_VARIANT (game truth): the k-th of the blocks the game may
   pick for the cell's key (used_by_game), mod their count; 0 = as shipped. */
void test_block_variant_hook_picks_the_games_other_blocks(void)
{
   int i;

   for (i = 0; i < NBLK; i++)
      s_bt[i].used_by_game = 0;
   s_bt[B_FLOOR].used_by_game = 1;               /* every authored block shares */
   s_bt[B_FLOOR2].used_by_game = 1;              /* key 0 / 0 / 0              */
   F(0, 0, 0)->bt_idx = B_FLOOR;
   draw();
   TEST_ASSERT_EQUAL_HEX8(10, mp(0, 0));
   s_ctx.block_variant = 1;
   draw();
   TEST_ASSERT_EQUAL_HEX8(13, mp(0, 0));         /* B_FLOOR2 */
   s_ctx.block_variant = 2;                      /* wraps to the first */
   draw();
   TEST_ASSERT_EQUAL_HEX8(10, mp(0, 0));
   s_bt[B_FLOOR2].used_by_game = 0;              /* one candidate: unchanged */
   s_ctx.block_variant = 1;
   draw();
   TEST_ASSERT_EQUAL_HEX8(10, mp(0, 0));
}

int main(void)
{
   UNITY_BEGIN();
   RUN_TEST(test_floor_draws_at_the_cell_anchor);
   RUN_TEST(test_pass_order_inside_one_cell);
   RUN_TEST(test_lower_walls_are_drawn_before_every_floor);
   RUN_TEST(test_tile_shadows_are_drawn_after_every_floor);
   RUN_TEST(test_floor_layers_are_drawn_layer_major);
   RUN_TEST(test_floor_layers_ignore_prop1);
   RUN_TEST(test_walls_in_a_cell_are_ordered_by_layer_not_prop1);
   RUN_TEST(test_roofs_are_drawn_layer_major);
   RUN_TEST(test_iso_floor_block_is_opaque_including_index_zero);
   RUN_TEST(test_floor_without_a_mask_keeps_index_zero_transparent);
   RUN_TEST(test_bins_are_ds1_tiles_with_walls_one_row_up);
   RUN_TEST(test_flat_light_threshold);
   RUN_TEST(test_light_far_away_uses_the_darkest_row);
   RUN_TEST(test_full_light_is_a_plain_copy);
   RUN_TEST(test_light_is_interpolated_when_the_corners_differ);
   RUN_TEST(test_light_is_flat_when_the_corners_differ_by_under_ten);
   RUN_TEST(test_light_mode_walls_are_lit_and_roofs_fade);
   RUN_TEST(test_selected_or_flagged_cells_are_tinted_through_cm_trans);
   RUN_TEST(test_shadow_layer_modes);
   RUN_TEST(test_layer_mask_hides_a_floor);
   RUN_TEST(test_unknown_tile_draws_a_marker_and_queues_its_label);
   RUN_TEST(test_special_tiles_draw_only_with_f9);
   RUN_TEST(test_zoom_one_half_uses_the_half_size_copy);
   RUN_TEST(test_full_bounds_cover_every_sprite);
   RUN_TEST(test_missing_tile_data_draws_a_placeholder_and_logs_once);
   RUN_TEST(test_an_empty_block_draws_nothing);
   RUN_TEST(test_tile_grid_over_floor_is_between_floors_and_walls);
   RUN_TEST(test_sprites_clip_at_the_canvas_edges);
   RUN_TEST(test_walls_of_overlapping_cells_follow_row_major_bin_order);
   RUN_TEST(test_every_walked_bin_matches_map_sw_tile_bin);
   RUN_TEST(test_compat_names_parse_back_to_their_bits);
   RUN_TEST(test_compat_hook_sets_the_context);
   RUN_TEST(test_compat_interleave_draws_lower_walls_and_shadows_per_cell);
   RUN_TEST(test_compat_floor_tile_major_draws_every_layer_of_a_cell);
   RUN_TEST(test_compat_prop1_sorts_floor_and_wall_layers);
   RUN_TEST(test_compat_roof_tile_major_draws_every_layer_of_a_cell);
   RUN_TEST(test_compat_floor_index0_keeps_index_zero_transparent);
   RUN_TEST(test_compat_shadow_tile_table_is_the_gpu_tint);
   RUN_TEST(test_compat_selection_tint_is_the_gpu_tint);
   RUN_TEST(test_block_variant_hook_picks_the_games_other_blocks);
   return UNITY_END();
}
