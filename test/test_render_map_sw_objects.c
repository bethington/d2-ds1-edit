/* Software map compositor, objects (map_sw.c): where each object is drawn in
 * the game's pass order (floor-level objects in the shadow pass, the others
 * after their bin's walls, insertion order inside a bin), every COF trans_b
 * mode through its own D2CMP table, lit layers darkened before the blend, the
 * game's unit shadow (darkness level 8, half height, sheared), objects outside
 * the map, clipping, the speed label, last_good_frame, zoomed offsets and the
 * placeholder for a frame whose index data is missing.
 *
 * Every blend table is asymmetric and different from the others,
 * T_m[dst*256 + src] = dst + (2m+3)*src + 29m + 5, so a pixel names the table
 * that wrote it and a transposed lookup fails. Darkness row L maps index v
 * to DK(L, v) = DARK_BASE + L + 3v, so it depends on the index too and the
 * order of two tables applied in a row shows. No game data. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "unity/unity.h"
#include "structs.h"
#include "render/canvas.h"
#include "render/map_sw.h"
#include "render/spritecache.h"
#include "render/sw_tables.h"

static DS1_S s_ds1[1];
DS1_S *glb_ds1 = s_ds1;

#define CW     200
#define CH     120
#define PAD    8
#define STRIDE (CW + 2 * PAD)
#define POISON 0xEE
#define DARK_BASE 100
#define DK(L, v)  ((uint8_t) (DARK_BASE + (L) + 3 * (v)))
#define BODY   70                /* index of the test object's pixels   */
#define BODY2  71                /* a second object                     */
#define FLOOR  11                /* the wide floor under the object     */
#define WALL   40                /* the upper wall over the object      */
#define SHTILE 30                /* the shadow tile                     */

/* blend mode m (trans_b 0..4, 6): asymmetric marker table */
#define TBL(m, d, s) ((uint8_t) ((d) + (2 * (m) + 3) * (s) + 29 * (m) + 5))
/* alpha75 is also the shadow-tile table (mode 3) */
#define A75(d, s)    TBL(2, d, s)

enum { B_NONE, B_FLOOR, B_UPPER, B_SHADOW, NBLK };

static BLOCK_TABLE_S s_bt[NBLK];
static BLOCK_S       s_bh[NBLK];
static CACHED_TILE  *s_tiles[NBLK];
static CELL_F_S      s_floor[2];
static CELL_W_S      s_wall[2];
static CELL_S_S      s_shadow[2];
static uint8_t      *s_pl2;
static uint8_t       s_buf[(CH + 2 * PAD) * STRIDE];
static DS1_CANVAS    s_cv;
static MAP_SW_CONTEXT s_ctx;

#define NOBJ 2
static COF_S          s_cof[NOBJ];
static OBJ_DESC_S     s_desc[NOBJ];
static OBJ_S          s_obj[NOBJ];
static int            s_order[NOBJ];
static UBYTE          s_priority[NOBJ][2];
static CACHED_TILE   *s_lay_cache[NOBJ][2];
static ALLEGRO_BITMAP *s_lay_bmp[NOBJ][2];
static int            s_dummy_bitmap;

static CACHED_TILE *solid_tile(int w, int h, uint8_t v)
{
   CACHED_TILE *t = (CACHED_TILE *) calloc(1, sizeof(*t));
   t->width = w;
   t->height = h;
   t->indices = (uint8_t *) malloc((size_t) w * h);
   memset(t->indices, v, (size_t) w * h);
   return t;
}

/* w x w, only the diagonal (row r, column r) opaque: each row names itself */
static CACHED_TILE *diagonal_tile(int w, uint8_t v)
{
   CACHED_TILE *t = solid_tile(w, w, 0);
   int r;

   for (r = 0; r < w; r++)
      t->indices[r * w + r] = v;
   return t;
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

static void object_cof(int i, uint8_t v)
{
   COF_S *c = &s_cof[i];

   memset(c, 0, sizeof(*c));
   c->lay = 1;
   c->fpd = 1;
   c->dir = 1;
   c->priority = s_priority[i];
   s_priority[i][0] = 0;
   s_priority[i][1] = 0;
   s_lay_cache[i][0] = solid_tile(2, 2, v);
   s_lay_cache[i][1] = NULL;
   s_lay_bmp[i][0] = (ALLEGRO_BITMAP *) &s_dummy_bitmap;   /* never dereferenced by map_sw */
   s_lay_bmp[i][1] = NULL;
   c->lay_inf[0].bmp_num = 1;
   c->lay_inf[0].cache = s_lay_cache[i];
   c->lay_inf[0].bmp = s_lay_bmp[i];
   s_desc[i].usage_count = 1;
   s_desc[i].cof = c;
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

   /* map 1 x 2. View origin (-10, -10): map (0, 0) is canvas (10, 10). */
   block(B_FLOOR,  BT_STATIC,  120, 60, FLOOR,  0);    /* cell (0,0): canvas (10..129, 10..69)  */
   block(B_UPPER,  BT_WALL_UP, 100, 30, WALL,   80);   /* cell (0,0): canvas (10..109, 10..39)  */
   block(B_SHADOW, BT_SHADOW,  200, 10, SHTILE, 110);  /* cell (0,1): canvas (-70..129, 20..29) */

   memset(&glb_dt1[1], 0, sizeof(glb_dt1[1]));
   strcpy(glb_dt1[1].name, "authored.dt1");
   glb_dt1[1].block_num = NBLK;
   glb_dt1[1].bh_buffer = s_bh;
   glb_dt1[1].block_cache[ZM_11] = s_tiles;

   s_ds1[0].width = 1;
   s_ds1[0].height = 2;
   s_ds1[0].tile_w = 160;
   s_ds1[0].tile_h = 80;
   s_ds1[0].height_mul = 1;
   s_ds1[0].height_div = 1;
   s_ds1[0].cur_zoom = ZM_11;
   s_ds1[0].block_table = s_bt;
   s_ds1[0].bt_num = NBLK;
   s_ds1[0].floor_buff = s_floor;
   s_ds1[0].floor_num = 1;
   s_ds1[0].floor_line = 1;
   s_ds1[0].wall_buff = s_wall;
   s_ds1[0].wall_num = 1;
   s_ds1[0].wall_line = 1;
   s_ds1[0].shadow_buff = s_shadow;
   s_ds1[0].shadow_num = 1;
   s_ds1[0].shadow_line = 1;
   s_ds1[0].floor_layer_mask[0] = 1;
   s_ds1[0].wall_layer_mask[0] = 1;
   s_ds1[0].shadow_layer_mask[0] = 3;      /* default: the game's shadow-tile table */
   s_ds1[0].animations_layer_mask = 1;
   s_ds1[0].objects_layer_mask = OL_NONE;

   /* object 0 at sub-cell (0,0): dx0 = 80, dy0 = 12 -> canvas (90, 22) */
   memset(s_desc, 0, sizeof(s_desc));
   for (i = 0; i < NOBJ; i++)
      object_cof(i, (uint8_t) (i == 0 ? BODY : BODY2));
   glb_ds1edit.obj_desc = s_desc;
   glb_ds1edit.obj_desc_num = NOBJ;

   memset(s_obj, 0, sizeof(s_obj));
   for (i = 0; i < NOBJ; i++)
   {
      s_obj[i].desc_idx = i;
      s_order[i] = i;
   }
   s_ds1[0].obj = s_obj;
   s_ds1[0].obj_num = 1;
   s_ds1[0].drawing_order = s_order;

   glb_ds1edit.mode = MOD_T;
   glb_ds1edit.display_tile_grid = TG_OFF;
   glb_ds1edit.win_preview.x0 = -10;
   glb_ds1edit.win_preview.y0 = -10;
   glb_ds1edit.win_preview.w = CW;
   glb_ds1edit.win_preview.h = CH;
   glb_config.screen.width = CW;
   glb_config.screen.height = CH;
   glb_config.stretch_sprites = TRUE;

   /* grey-ramp base palette (for the computed brighten table), marker tables */
   s_pl2 = (uint8_t *) calloc(SW_PL2_FULL_SIZE, 1);
   for (i = 0; i < 256; i++)
      memset(s_pl2 + i * 4, i, 3);
   for (L = 1; L <= 32; L++)
      for (i = 0; i < 256; i++)
         s_pl2[SW_PL2_OFF_DARK + (L - 1) * 256 + i] = DK(L, i);
   for (off = 0; off < 65536; off++)
   {
      int d = (int) (off >> 8), s = (int) (off & 0xFF);
      s_pl2[SW_PL2_OFF_ALPHA25 + off] = TBL(0, d, s);
      s_pl2[SW_PL2_OFF_ALPHA50 + off] = TBL(1, d, s);
      s_pl2[SW_PL2_OFF_ALPHA75 + off] = TBL(2, d, s);
      s_pl2[SW_PL2_OFF_ADD + off]     = TBL(3, d, s);
      s_pl2[SW_PL2_OFF_MUL + off]     = TBL(4, d, s);
      s_pl2[SW_PL2_OFF_LUMA + off]    = TBL(6, d, s);
   }
   glb_ds1edit.d2_pal[0] = s_pl2;
   glb_ds1edit.pal_size[0] = SW_PL2_FULL_SIZE;
   memset(&glb_ds1edit.cmap[CM_TRANS][0], 99, sizeof(INDEX_COLORMAP));
   memset(&glb_ds1edit.vga_pal[0], 0, sizeof(RGBA_PALETTE));

   TEST_ASSERT_EQUAL_INT(1, map_sw_prepare_context(&s_ctx, 0, 100000, 100000));
   memset(s_buf, POISON, sizeof(s_buf));
   canvas_init_view(&s_cv, s_buf + PAD * STRIDE + PAD, NULL, CW, CH, STRIDE);
}

void tearDown(void)
{
   int b, i;

   spritecache_clear();
   for (b = 0; b < NBLK; b++)
      free_tile(&s_tiles[b]);
   for (i = 0; i < NOBJ; i++)
   {
      free_tile(&s_lay_cache[i][0]);
      free_tile(&s_lay_cache[i][1]);
   }
   glb_dt1[1].block_cache[ZM_11] = NULL;
   glb_dt1[1].bh_buffer = NULL;
   glb_ds1edit.d2_pal[0] = NULL;
   glb_ds1edit.obj_desc = NULL;
   glb_ds1edit.obj_desc_num = 0;
   free(s_pl2);
}

static uint8_t px(int x, int y) { return s_cv.pixels[y * s_cv.stride + x]; }
static void draw(void) { map_sw_draw_view(&s_cv, 0, &s_ctx, -1, -1); }

static void assert_borders_intact(void)
{
   int x, y;
   char msg[64];

   for (y = 0; y < CH + 2 * PAD; y++)
      for (x = 0; x < STRIDE; x++)
      {
         if ((y >= PAD) && (y < PAD + CH) && (x >= PAD) && (x < PAD + CW))
            continue;
         snprintf(msg, sizeof(msg), "border byte (%d,%d) overwritten", x, y);
         TEST_ASSERT_EQUAL_HEX8_MESSAGE(POISON, s_buf[y * STRIDE + x], msg);
      }
}

/* object 0's layer becomes the 4x4 diagonal sprite */
static void use_diagonal_sprite(void)
{
   free_tile(&s_lay_cache[0][0]);
   s_lay_cache[0][0] = diagonal_tile(4, BODY);
}

/* ---- placement ------------------------------------------------------------ */

void test_object_draws_at_its_sub_cell_position(void)
{
   draw();
   TEST_ASSERT_EQUAL_HEX8(BODY, px(90, 22));
   TEST_ASSERT_EQUAL_HEX8(BODY, px(91, 23));
   TEST_ASSERT_EQUAL_HEX8(0, px(92, 22));
   TEST_ASSERT_EQUAL_HEX8(0, px(89, 22));
   assert_borders_intact();
}

/* floor-level-objects-in-shadow-pass: orderflag 1 is the game's floor-layer
   flag, drawn in the shadow pass, so the main pass's walls cover it. Every
   other object is drawn after its bin's walls. */
void test_floor_level_objects_are_drawn_before_the_walls(void)
{
   s_wall[0].bt_idx = B_UPPER;
   s_wall[0].orientation = 1;
   s_cof[0].orderflag = 1;
   draw();
   TEST_ASSERT_EQUAL_HEX8(WALL, px(90, 22));
   s_cof[0].orderflag = 0;
   draw();
   TEST_ASSERT_EQUAL_HEX8(BODY, px(90, 22));
   s_cof[0].orderflag = 2;
   draw();
   TEST_ASSERT_EQUAL_HEX8(BODY, px(90, 22));
   s_cof[0].orderflag = 3;                      /* not an objects.txt value: never drawn, as on the GPU path */
   draw();
   TEST_ASSERT_EQUAL_HEX8(WALL, px(90, 22));
}

/* Floor-level objects come after the floors and after the shadow tiles of
   their bin (the room's tile entries are appended before its units,
   D2Client 0x6fb2a5d0). Cell (0,1)'s shadow tile is in bin (0,0), the
   object's bin. */
void test_floor_level_objects_are_drawn_after_the_bins_shadow_tiles(void)
{
   s_floor[0].bt_idx = B_FLOOR;
   s_shadow[1].bt_idx = B_SHADOW;
   s_cof[0].orderflag = 1;
   draw();
   TEST_ASSERT_EQUAL_HEX8(BODY, px(90, 22));
   TEST_ASSERT_EQUAL_HEX8(A75(FLOOR, SHTILE), px(95, 22));
   TEST_ASSERT_EQUAL_HEX8(FLOOR, px(95, 40));
}

/* unit-bin-order: inside a bin, objects are drawn in insertion order, not
   sorted by sub-tile (the GPU path's drawing_order). */
void test_objects_in_one_bin_are_drawn_in_insertion_order(void)
{
   s_ds1[0].obj_num = 2;
   s_obj[1].x = 0;
   s_obj[1].y = 0;
   s_order[0] = 1;                              /* the editor's depth order: 1, then 0 */
   s_order[1] = 0;
   draw();
   TEST_ASSERT_EQUAL_HEX8(BODY2, px(90, 22));
   s_cof[0].orderflag = 1;                      /* both floor-level: same rule in the shadow pass */
   s_cof[1].orderflag = 1;
   draw();
   TEST_ASSERT_EQUAL_HEX8(BODY2, px(90, 22));
}

/* An object in a later bin covers one in an earlier bin, whatever their
   insertion order: object 0 at tile (0,1) is in bin (0,1), after bin (0,0). */
void test_bins_are_drawn_row_by_row(void)
{
   free_tile(&s_lay_cache[0][0]);
   free_tile(&s_lay_cache[1][0]);
   s_lay_cache[0][0] = solid_tile(30, 30, BODY);
   s_lay_cache[1][0] = solid_tile(30, 30, BODY2);
   s_ds1[0].obj_num = 2;
   s_obj[0].x = 0;                              /* sub-cell (0,5), tile (0,1): canvas (10, 62) */
   s_obj[0].y = 5;
   s_obj[1].x = 0;                              /* sub-cell (0,4), tile (0,0): canvas (26, 54) */
   s_obj[1].y = 4;
   draw();
   TEST_ASSERT_EQUAL_HEX8(BODY, px(30, 70));    /* bin (0,1) after bin (0,0) */
   TEST_ASSERT_EQUAL_HEX8(BODY2, px(50, 56));
}

/* ---- COF blend modes ------------------------------------------------------ */

void test_each_trans_b_mode_uses_its_own_table(void)
{
   uint8_t expect[8];
   int mode, other;
   char msg[48];

   s_floor[0].bt_idx = B_FLOOR;
   for (mode = 0; mode <= 6; mode++)
      expect[mode] = (mode == 5) ? BODY : TBL(mode, FLOOR, BODY);
   expect[7] = s_ctx.tables->bright[BODY];
   /* the markers are all different, and none equals its transposed lookup */
   for (mode = 0; mode <= 7; mode++)
   {
      TEST_ASSERT_NOT_EQUAL(FLOOR, expect[mode]);
      if ((mode != 5) && (mode != 7))
         TEST_ASSERT_NOT_EQUAL(TBL(mode, BODY, FLOOR), expect[mode]);
      for (other = 0; other < mode; other++)
         TEST_ASSERT_NOT_EQUAL(expect[other], expect[mode]);
   }

   s_cof[0].lay_inf[0].trans_a = 1;
   for (mode = 0; mode <= 7; mode++)
   {
      s_cof[0].lay_inf[0].trans_b = (UBYTE) mode;
      draw();
      snprintf(msg, sizeof(msg), "trans_b %d", mode);
      TEST_ASSERT_EQUAL_HEX8_MESSAGE(expect[mode], px(90, 22), msg);
      TEST_ASSERT_EQUAL_HEX8_MESSAGE(FLOOR, px(92, 22), msg);
   }
   s_cof[0].lay_inf[0].trans_b = 8;             /* out of range: opaque, as on the GPU path */
   draw();
   TEST_ASSERT_EQUAL_HEX8(BODY, px(90, 22));
   s_cof[0].lay_inf[0].trans_a = 0;             /* trans_b ignored without trans_a: mode 5 */
   s_cof[0].lay_inf[0].trans_b = 3;
   draw();
   TEST_ASSERT_EQUAL_HEX8(BODY, px(90, 22));
}

/* cof-light-mod-l: in MOD_L a layer is lit like the game's units, darkened
   before it is blended (DrawImage 0x6f8765e0). The light source is far away,
   so every light byte is 0: darkness level 1. The lit floor under the object
   is DK(1, FLOOR), the darkened source DK(1, BODY): different, so a
   transposed lookup shows. */
void test_lit_translucent_layer_is_darkened_before_the_blend(void)
{
   const uint8_t d = DK(1, FLOOR), s = DK(1, BODY);
   const uint8_t want = TBL(1, d, s);

   TEST_ASSERT_NOT_EQUAL(d, s);
   TEST_ASSERT_NOT_EQUAL(TBL(1, s, d), want);                    /* transposed      */
   TEST_ASSERT_NOT_EQUAL(DK(1, TBL(1, d, BODY)), want);          /* blend, then dark */
   TEST_ASSERT_NOT_EQUAL(TBL(1, d, BODY), want);                 /* unlit            */

   glb_ds1edit.mode = MOD_L;
   s_floor[0].bt_idx = B_FLOOR;
   draw();
   TEST_ASSERT_EQUAL_HEX8(s, px(90, 22));                        /* opaque layer: dark[1][src] */
   TEST_ASSERT_EQUAL_HEX8(d, px(95, 22));                        /* the lit floor under it     */

   s_cof[0].lay_inf[0].trans_a = 1;
   s_cof[0].lay_inf[0].trans_b = 1;
   draw();
   TEST_ASSERT_EQUAL_HEX8(want, px(90, 22));
}

/* Mode 7 (brighten): the source goes through the brighten table, then the
   darkness row of the light doubled, at least 0x40: light 0 -> 0x40 -> level
   9 (renderer-113c.json draw_modes.map 7). */
void test_mode_7_doubles_the_light_with_a_floor_of_0x40(void)
{
   const uint8_t *bright = s_ctx.tables->bright;
   const uint8_t  want = DK(9, bright[BODY]);

   TEST_ASSERT_NOT_EQUAL(bright[DK(9, BODY)], want);             /* darken, then brighten */
   TEST_ASSERT_NOT_EQUAL(DK(1, bright[BODY]), want);             /* light not doubled     */
   s_cof[0].lay_inf[0].trans_a = 1;
   s_cof[0].lay_inf[0].trans_b = 7;
   glb_ds1edit.mode = MOD_L;
   draw();
   TEST_ASSERT_EQUAL_HEX8(want, px(90, 22));
}

/* ---- shadows -------------------------------------------------------------- */

/* cof-shadow-level, cof-shadow-shear: the game's unit shadow (D2CMP
   0x6fe1fec0) takes every second source row from the bottom, moves each
   output row one pixel further left, and darkens the destination through
   level 8, whatever trans_a says. The 4x4 diagonal at (90,22): source row 3
   (pixel (93,25)) stays at (93,25); source row 1 (pixel (91,23)) moves to
   (90,24); rows 0 and 2 are dropped. */
void test_object_shadow_is_level_8_half_height_and_sheared(void)
{
   int x, y, n = 0;

   use_diagonal_sprite();
   s_cof[0].orderflag = 3;                      /* body never drawn: only the shadow */
   s_cof[0].lay_inf[0].shad_a = 1;
   draw();
   TEST_ASSERT_EQUAL_HEX8(DK(8, 0), px(93, 25));
   TEST_ASSERT_EQUAL_HEX8(DK(8, 0), px(90, 24));
   for (y = 0; y < CH; y++)
      for (x = 0; x < CW; x++)
         if (px(x, y) != 0)
            n++;
   TEST_ASSERT_EQUAL_INT(2, n);

   s_cof[0].lay_inf[0].trans_a = 1;             /* not dark[28]: same table */
   draw();
   TEST_ASSERT_EQUAL_HEX8(DK(8, 0), px(93, 25));
   TEST_ASSERT_EQUAL_HEX8(DK(8, 0), px(90, 24));

   s_cof[0].lay_inf[0].shad_a = 0;
   draw();
   TEST_ASSERT_EQUAL_HEX8(0, px(93, 25));
   TEST_ASSERT_EQUAL_HEX8(0, px(90, 24));
}

/* Inside the shadow pass, the bin's shadow tile comes before the unit's
   shadow: the level-8 row over the shadow tile, not alpha75 over the shadow. */
void test_unit_shadow_follows_the_bins_shadow_tile(void)
{
   use_diagonal_sprite();
   s_floor[0].bt_idx = B_FLOOR;
   s_shadow[1].bt_idx = B_SHADOW;
   s_cof[0].orderflag = 3;
   s_cof[0].lay_inf[0].shad_a = 1;
   draw();
   TEST_ASSERT_EQUAL_HEX8(DK(8, A75(FLOOR, SHTILE)), px(93, 25));
   TEST_ASSERT_EQUAL_HEX8(A75(FLOOR, SHTILE), px(92, 25));
}

/* floor-level-objects-no-shadow: a floor-level unit goes into the shadow pass
   as itself only; the game queues no shadow for it (D2Client 0x6fb2a5d0). */
void test_floor_level_objects_cast_no_shadow(void)
{
   use_diagonal_sprite();
   s_floor[0].bt_idx = B_FLOOR;
   s_cof[0].orderflag = 1;
   s_cof[0].lay_inf[0].shad_a = 1;
   draw();
   TEST_ASSERT_EQUAL_HEX8(BODY, px(93, 25));
   TEST_ASSERT_EQUAL_HEX8(FLOOR, px(90, 24));
}

/* Blended Shadows off (the game's registry option): solid index 0 for unit
   shadows, plain copies of shadow tiles. On by default. */
void test_blended_shadows_off_draws_solid_shadows(void)
{
   TEST_ASSERT_EQUAL_INT(1, s_ctx.blended_shadows);
   use_diagonal_sprite();
   s_floor[0].bt_idx = B_FLOOR;
   s_shadow[1].bt_idx = B_SHADOW;
   s_cof[0].orderflag = 3;
   s_cof[0].lay_inf[0].shad_a = 1;
   s_ctx.blended_shadows = 0;
   draw();
   TEST_ASSERT_EQUAL_HEX8(0, px(90, 24));
   TEST_ASSERT_EQUAL_HEX8(SHTILE, px(92, 25));
}

/* ---- out of bounds and clipping ----------------------------------------- */

/* Objects outside width*5 x height*5 are drawn at their real position, after
   every pass, as wpreview_draw_oob_objects does; nothing is looked up by tile.
   (-1, 2): dx0 = 32, dy0 = 20 -> canvas (42, 30), under the wall. */
void test_out_of_bounds_object_is_drawn_at_its_real_position(void)
{
   s_wall[0].bt_idx = B_UPPER;
   s_wall[0].orientation = 1;
   s_obj[0].x = -1;
   s_obj[0].y = 2;
   s_cof[0].orderflag = 1;                      /* drawn whatever its orderflag */
   draw();
   TEST_ASSERT_EQUAL_HEX8(BODY, px(42, 30));
   TEST_ASSERT_EQUAL_HEX8(BODY, px(43, 31));
   TEST_ASSERT_EQUAL_HEX8(WALL, px(44, 30));

   s_obj[0].x = 6;                              /* past the right edge: x >= width * 5 */
   s_obj[0].y = 3;                              /* dx0 = 128, dy0 = 84 -> canvas (138, 94) */
   draw();
   TEST_ASSERT_EQUAL_HEX8(BODY, px(138, 94));
   TEST_ASSERT_EQUAL_HEX8(BODY, px(139, 95));
   assert_borders_intact();
}

/* The software compositor draws an out-of-bounds sprite exactly once (preview.c
   no longer draws it too on this path: render_select_gpu_draws_map()). A
   blended sprite shows a second draw: it would be blended over itself. */
void test_out_of_bounds_blended_sprite_is_blended_once(void)
{
   s_obj[0].x = -1;
   s_obj[0].y = 2;                              /* canvas (42, 30), nothing under it */
   s_cof[0].lay_inf[0].trans_a = 1;
   s_cof[0].lay_inf[0].trans_b = 1;
   draw();
   TEST_ASSERT_EQUAL_HEX8(TBL(1, 0, BODY), px(42, 30));
   TEST_ASSERT_NOT_EQUAL(TBL(1, TBL(1, 0, BODY), BODY), px(42, 30));
}

void test_far_out_of_bounds_objects_are_clipped_safely(void)
{
   static const long far[][2] = {
      { 2000000000L, 0 }, { -2000000000L, 0 }, { 0, 2000000000L }, { 0, -2000000000L },
      { 2000000000L, 2000000000L }, { -2000000000L, -2000000000L }, { 6, 0 }, { 0, -6 }
   };
   int i, x, y;

   s_cof[0].lay_inf[0].shad_a = 1;
   for (i = 0; i < (int) (sizeof(far) / sizeof(far[0])); i++)
   {
      s_obj[0].x = far[i][0];
      s_obj[0].y = far[i][1];
      draw();
      if (i < 6)
         for (y = 0; y < CH; y++)
            for (x = 0; x < CW; x++)
               TEST_ASSERT_EQUAL_HEX8(0, px(x, y));
      assert_borders_intact();
   }
}

/* A sprite and its sheared shadow straddling the canvas edges write nothing
   outside the canvas. */
void test_objects_clip_at_the_canvas_edges(void)
{
   free_tile(&s_lay_cache[0][0]);
   s_lay_cache[0][0] = solid_tile(30, 30, BODY);
   s_cof[0].lay_inf[0].shad_a = 1;
   glb_ds1edit.win_preview.x0 = 95;             /* object at canvas (-15, 22) */
   draw();
   TEST_ASSERT_EQUAL_HEX8(BODY, px(0, 22));
   TEST_ASSERT_EQUAL_HEX8(BODY, px(14, 51));
   assert_borders_intact();
   glb_ds1edit.win_preview.x0 = 80 - CW + 15;   /* right edge */
   glb_ds1edit.win_preview.y0 = 12 - CH + 15;   /* bottom edge */
   draw();
   TEST_ASSERT_EQUAL_HEX8(BODY, px(CW - 1, CH - 1));
   assert_borders_intact();
   glb_ds1edit.win_preview.x0 = 80 + 10;        /* top-left corner, shadow sheared off the left */
   glb_ds1edit.win_preview.y0 = 12 + 10;
   draw();
   TEST_ASSERT_EQUAL_HEX8(BODY, px(0, 0));
   assert_borders_intact();
}

/* ---- banded rendering (huge headless maps) -------------------------------- */

#define MAX_LABELS 8
typedef struct BAND_SINK
{
   uint8_t *img;                 /* CW x CH assembled from the bands */
   int      bands, last_end;
   int      text_in_bands;
   int      n_labels;            /* labels seen, in whole-picture coordinates */
   int32_t  label_y[MAX_LABELS];
   char     label_text[MAX_LABELS][48];
} BAND_SINK;

static int collect_band(const DS1_CANVAS *band, int32_t y_off, void *user)
{
   BAND_SINK *s = (BAND_SINK *) user;
   int32_t y;

   TEST_ASSERT_EQUAL_INT(s->last_end, y_off);          /* in order, no gaps */
   TEST_ASSERT_EQUAL_INT(CW, band->w);
   for (y = 0; y < band->h; y++)
      memcpy(s->img + (size_t) (y_off + y) * CW, band->pixels + (size_t) y * band->stride, CW);
   s->last_end = y_off + band->h;
   s->bands++;
   s->text_in_bands += map_sw_text_count();
   for (y = 0; y < map_sw_text_count() && s->n_labels < MAX_LABELS; y++)
   {
      s->label_y[s->n_labels] = map_sw_text_at(y)->y + y_off;
      strcpy(s->label_text[s->n_labels], map_sw_text_at(y)->text);
      s->n_labels++;
   }
   return 1;
}

static void assert_banded_equals_single(int band_h)
{
   static uint8_t whole[CW * CH], banded[CW * CH];
   BAND_SINK sink;
   int32_t y, single_y[MAX_LABELS];
   char single_text[MAX_LABELS][48];
   int n_single;
   char msg[40];

   draw();
   for (y = 0; y < CH; y++)
      memcpy(whole + (size_t) y * CW, s_cv.pixels + (size_t) y * s_cv.stride, CW);
   {
      int nz = 0, k;

      for (k = 0; k < CW * CH; k++)
         nz += (whole[k] != 0);
      TEST_ASSERT_TRUE_MESSAGE(nz > 500, "the scene must draw something to compare");
   }
   memset(banded, 0xEE, sizeof(banded));
   n_single = map_sw_text_count();
   for (y = 0; y < n_single && y < MAX_LABELS; y++)
   {
      single_y[y] = map_sw_text_at(y)->y;
      strcpy(single_text[y], map_sw_text_at(y)->text);
   }
   memset(&sink, 0, sizeof(sink));
   sink.img = banded;
   TEST_ASSERT_EQUAL_INT(1, map_sw_render_banded(0, &s_ctx, -10, -10, CW, CH, band_h, 0,
                                                 collect_band, &sink));
   snprintf(msg, sizeof(msg), "band height %d", band_h);
   TEST_ASSERT_EQUAL_INT_MESSAGE(CH, sink.last_end, msg);
   TEST_ASSERT_EQUAL_INT_MESSAGE((CH + band_h - 1) / band_h, sink.bands, msg);
   TEST_ASSERT_EQUAL_MEMORY_MESSAGE(whole, banded, sizeof(whole), msg);
   /* every label of the single pass is queued by a band that shows it, at the
      same whole-picture position */
   {
      int i, j, found;

      TEST_ASSERT_TRUE_MESSAGE(n_single > 0, "the scene must queue a label");
      for (i = 0; i < n_single; i++)
      {
         found = 0;
         for (j = 0; j < sink.n_labels; j++)
            found |= (sink.label_y[j] == single_y[i]) &&
                     (strcmp(sink.label_text[j], single_text[i]) == 0);
         TEST_ASSERT_TRUE_MESSAGE(found, msg);
      }
   }
   /* the editor's view is put back */
   TEST_ASSERT_EQUAL_INT(-10, glb_ds1edit.win_preview.x0);
   TEST_ASSERT_EQUAL_INT(-10, glb_ds1edit.win_preview.y0);
   TEST_ASSERT_EQUAL_INT(CH, glb_ds1edit.win_preview.h);
   TEST_ASSERT_EQUAL_INT(CH, glb_config.screen.height);
}

/* A scene with sprites, a wall and a shadow straddling band boundaries, an
   out-of-bounds object and a blended one: every band height gives the picture
   a single pass gives. */
void test_banded_output_equals_single_pass_output(void)
{
   static const int heights[] = { 1, 7, 13, 25, 60, CH, CH + 50 };
   size_t i;

   s_floor[0].bt_idx = B_FLOOR;
   s_wall[0].bt_idx = B_UPPER;
   s_wall[0].orientation = 1;
   s_shadow[1].bt_idx = B_SHADOW;
   s_ds1[0].obj_num = 2;
   s_obj[1].x = -1;                             /* out of bounds */
   s_obj[1].y = 2;
   s_cof[0].lay_inf[0].shad_a = 1;              /* the unit shadow is sheared across rows */
   s_cof[1].lay_inf[0].trans_a = 1;
   s_cof[1].lay_inf[0].trans_b = 1;
   s_ds1[0].objects_layer_mask = OL_SPEED;      /* queues labels */
   s_cof[0].spd_mul = 7;
   for (i = 0; i < sizeof(heights) / sizeof(heights[0]); i++)
      assert_banded_equals_single(heights[i]);
}

/* A tall sprite anchored far outside a band still reaches into it. With a
   small tile (4 px) the tile walk's own padding is a few dozen pixels, so a
   fixed margin of tile heights loses the sprite in every band it only reaches
   from outside; the margin derived from the map's largest sprite does not.
   Map 60 x 60 cells; object at sub-cell (125, 125) = cell (25, 25), anchored
   at canvas row 114, its 2 x 150 sprite drawn 114 rows above the anchor, so it
   covers canvas rows 0..149: the anchor is 100 rows from the top bands. */
void test_band_margin_covers_a_tall_sprite_anchored_outside_the_band(void)
{
   static CELL_F_S f[3600];
   static CELL_W_S w[3600];
   static CELL_S_S sh[3600];
   static uint8_t whole[CW * CH], banded[CW * CH];
   BAND_SINK sink;
   int32_t y;
   int k, nz = 0, diff = 0;

   memset(f, 0, sizeof(f));
   memset(w, 0, sizeof(w));
   memset(sh, 0, sizeof(sh));
   s_ds1[0].width = 60;
   s_ds1[0].height = 60;
   s_ds1[0].floor_line = 60;
   s_ds1[0].wall_line = 60;
   s_ds1[0].shadow_line = 60;
   s_ds1[0].tile_w = 8;
   s_ds1[0].tile_h = 4;
   s_ds1[0].floor_buff = f;
   s_ds1[0].wall_buff = w;
   s_ds1[0].shadow_buff = sh;
   free_tile(&s_lay_cache[0][0]);
   s_lay_cache[0][0] = solid_tile(2, 150, BODY);
   s_cof[0].xoffset = 0;
   s_cof[0].yoffset = -114;
   s_obj[0].x = 125;
   s_obj[0].y = 125;
   draw();
   for (y = 0; y < CH; y++)
      memcpy(whole + (size_t) y * CW, s_cv.pixels + (size_t) y * s_cv.stride, CW);
   for (k = 0; k < CW * CH; k++)
      nz += (whole[k] == BODY);
   TEST_ASSERT_TRUE_MESSAGE(nz > 200, "the tall sprite must be on the canvas");

   /* the old rule: a margin of 8 tile heights loses it */
   map_sw_set_band_margin(8 * 4);
   memset(&sink, 0, sizeof(sink));
   sink.img = banded;
   memset(banded, 0, sizeof(banded));
   TEST_ASSERT_EQUAL_INT(1, map_sw_render_banded(0, &s_ctx, -10, -10, CW, CH, 10, 0,
                                                 collect_band, &sink));
   for (k = 0; k < CW * CH; k++)
      diff += (whole[k] != banded[k]);
   TEST_ASSERT_TRUE_MESSAGE(diff > 0, "a fixed margin of 8 tile heights should miss the sprite");

   /* the margin derived from the largest sprite does not */
   map_sw_set_band_margin(-1);
   memset(&sink, 0, sizeof(sink));
   sink.img = banded;
   memset(banded, 0, sizeof(banded));
   TEST_ASSERT_EQUAL_INT(1, map_sw_render_banded(0, &s_ctx, -10, -10, CW, CH, 10, 0,
                                                 collect_band, &sink));
   TEST_ASSERT_EQUAL_MEMORY(whole, banded, sizeof(whole));
   /* the reach is the larger part, above (114) or below (150 - 114) the anchor */
   TEST_ASSERT_TRUE(map_sw_max_extent(0) >= 114);
   TEST_ASSERT_TRUE(map_sw_max_extent(0) < 114 + 150);
}

void test_max_extent_follows_blocks_zoom_and_floor(void)
{
   int64_t base = map_sw_max_extent(0);

   TEST_ASSERT_TRUE(base >= 60 + 80);                    /* the 60-high floor block, a tile */
   s_ds1[0].height_mul = 2;                              /* 2:1 doubles every reach */
   TEST_ASSERT_TRUE(map_sw_max_extent(0) >= 2 * 60);
   s_ds1[0].height_mul = 1;
   s_bt[B_UPPER].roof_y = 500;                           /* a roof block reaching up */
   TEST_ASSERT_TRUE(map_sw_max_extent(0) >= 500 + 30);
   s_bt[B_UPPER].roof_y = 0;
   s_ds1[0].bt_num = 0;                                  /* nothing loaded: only the floor */
   s_ds1[0].obj_num = 0;
   TEST_ASSERT_TRUE(map_sw_max_extent(0) >= 0);
}

void test_band_plan_follows_the_budget_hook(void)
{
   int32_t bh = 0;

   map_sw_set_band_budget(0, 0);                       /* defaults */
   TEST_ASSERT_EQUAL_INT(0, map_sw_plan_bands(1000, 1000, 0, 0, &bh));
   TEST_ASSERT_EQUAL_INT(1000, bh);
   TEST_ASSERT_EQUAL_INT(1, map_sw_plan_bands(16000, 8000, 0, 0, &bh));
   TEST_ASSERT_TRUE(bh >= 1);
   TEST_ASSERT_TRUE((int64_t) bh * 16000 <= MAP_SW_BAND_PIXELS);
   /* not even one row fits, and nothing overflows: refused, not over-allocated */
   TEST_ASSERT_EQUAL_INT(-1, map_sw_plan_bands(2147483647, 2147483647, 0, 0, &bh));

   map_sw_set_band_budget(1000, 500);                  /* the test hook */
   TEST_ASSERT_EQUAL_INT(0, map_sw_plan_bands(10, 10, 0, 0, &bh));
   TEST_ASSERT_EQUAL_INT(1, map_sw_plan_bands(100, 100, 0, 0, &bh));
   TEST_ASSERT_EQUAL_INT(5, bh);
   map_sw_set_band_budget(0, 0);
}

/* The band canvas holds the band plus a margin above and below, and a tag
   plane: (band_h + 2 * margin) * w * planes must stay within the band budget
   for a map with tall sprites, and when even one row does not fit the plan
   says so. */
void test_band_plan_counts_the_margin_and_the_tag_plane(void)
{
   const int64_t w = 200, h = 100000, m = 264;
   int planes, b;
   int32_t bh = 0;
   const int64_t min_cost1 = (1 + 2 * m) * w;          /* one row, one plane */

   for (planes = 1; planes <= 2; planes++)
      for (b = 0; b < 4; b++)
      {
         int64_t budget = min_cost1 * planes * (b == 0 ? 1 : 3 * b);
         int64_t cost;

         map_sw_set_band_budget(1000, budget);
         TEST_ASSERT_EQUAL_INT(1, map_sw_plan_bands(w, h, m, planes - 1, &bh));
         cost = ((int64_t) bh + 2 * m) * w * planes;
         TEST_ASSERT_TRUE(bh >= 1);
         TEST_ASSERT_TRUE_MESSAGE(cost <= budget, "band canvas within the budget");
         TEST_ASSERT_TRUE_MESSAGE(cost + w * planes > budget, "and as tall as the budget allows");
         if (b == 0)
         {
            TEST_ASSERT_EQUAL_INT(1, bh);
            map_sw_set_band_budget(1000, budget - 1);   /* one row no longer fits */
            TEST_ASSERT_EQUAL_INT(-1, map_sw_plan_bands(w, h, m, planes - 1, &bh));
         }
      }
   map_sw_set_band_budget(0, 0);
}

/* render_banded never allocates over the budget: a band height whose canvas
   (margin included) does not fit is refused before any drawing. */
void test_render_banded_refuses_a_canvas_over_the_budget(void)
{
   static uint8_t img[CW * CH];
   BAND_SINK sink;
   /* margin is clamped to the 120-row picture: 120 + band_h + 120 rows of 200 */
   const int64_t one_row = (1 + 2 * 120) * (int64_t) CW;

   map_sw_set_band_margin(264);
   map_sw_set_band_budget(1000, one_row);
   memset(&sink, 0, sizeof(sink));
   TEST_ASSERT_EQUAL_INT(0, map_sw_render_banded(0, &s_ctx, -10, -10, CW, CH, 2, 0,
                                                 collect_band, &sink));
   TEST_ASSERT_EQUAL_INT(0, sink.bands);                    /* nothing drawn */
   sink.img = img;
   TEST_ASSERT_EQUAL_INT(1, map_sw_render_banded(0, &s_ctx, -10, -10, CW, CH, 1, 0,
                                                 collect_band, &sink));
   TEST_ASSERT_EQUAL_INT(CH, sink.bands);
   TEST_ASSERT_TRUE(map_sw_last_band_canvas_pixels() <= one_row);
   map_sw_set_band_margin(-1);
   map_sw_set_band_budget(0, 0);
}

void test_render_banded_refuses_bad_arguments(void)
{
   BAND_SINK sink = { NULL, 0, 0, 0 };

   TEST_ASSERT_EQUAL_INT(0, map_sw_render_banded(0, &s_ctx, 0, 0, 0, 10, 5, 0, collect_band, &sink));
   TEST_ASSERT_EQUAL_INT(0, map_sw_render_banded(0, &s_ctx, 0, 0, 10, 10, 0, 0, collect_band, &sink));
   TEST_ASSERT_EQUAL_INT(0, map_sw_render_banded(0, &s_ctx, 0, 0, 10, 10, 5, 0, NULL, &sink));
}

/* ---- editor features kept from the GPU path ------------------------------- */

void test_speed_label_is_queued_in_speed_mode(void)
{
   s_ds1[0].objects_layer_mask = OL_SPEED;
   s_cof[0].spd_mul = 7;
   draw();
   TEST_ASSERT_EQUAL_INT(2, map_sw_text_count());
   TEST_ASSERT_EQUAL_STRING("speed =   7", map_sw_text_at(0)->text);
   TEST_ASSERT_EQUAL_INT32(47, map_sw_text_at(0)->x);
   TEST_ASSERT_EQUAL_INT32(15, map_sw_text_at(0)->y);
   TEST_ASSERT_EQUAL_HEX8(0, map_sw_text_at(0)->color);
   TEST_ASSERT_EQUAL_HEX8(255, map_sw_text_at(1)->color);
   glb_ds1edit.mode = MOD_O;                    /* no speed info while editing objects */
   draw();
   TEST_ASSERT_EQUAL_INT(0, map_sw_text_count());
}

/* A COF without directions, or a current direction outside them, draws
   nothing: priority[] would be read out of range. */
void test_cof_direction_out_of_range_draws_nothing(void)
{
   static const int dirs[][2] = { { 0, 0 }, { 0, 5 }, { 1, 1 }, { 1, -1 } };
   int i, x, y;

   s_cof[0].lay_inf[0].shad_a = 1;
   for (i = 0; i < 4; i++)
   {
      s_cof[0].dir = (UBYTE) dirs[i][0];
      s_cof[0].cur_dir = dirs[i][1];
      draw();
      for (y = 0; y < CH; y++)
         for (x = 0; x < CW; x++)
            TEST_ASSERT_EQUAL_HEX8_MESSAGE(0, px(x, y), "direction out of range");
   }
}

void test_frame_beyond_the_layer_uses_last_good_frame(void)
{
   s_cof[0].fpd = 2;
   s_cof[0].cur_frame = 1;                      /* the layer has only frame 0 */
   s_cof[0].lay_inf[0].last_good_frame = 0;
   draw();
   TEST_ASSERT_EQUAL_HEX8(BODY, px(90, 22));
}

void test_zoomed_offsets_follow_stretch_sprite(void)
{
   s_ds1[0].cur_zoom = ZM_12;
   s_ds1[0].height_div = 2;
   s_ds1[0].tile_w = 80;
   s_ds1[0].tile_h = 40;
   s_cof[0].xoffset = 3;
   s_cof[0].lay_inf[0].off_x = 3;
   /* dx0 = 40, dy0 = 8. stretch: 3/2 + 3/2 = 2; combined: 6/2 = 3 */
   draw();
   TEST_ASSERT_EQUAL_HEX8(BODY, px(52, 18));
   TEST_ASSERT_EQUAL_HEX8(0, px(53, 18));
   glb_config.stretch_sprites = FALSE;
   draw();
   TEST_ASSERT_EQUAL_HEX8(BODY, px(53, 18));
}

void test_frame_without_index_data_draws_a_placeholder(void)
{
   free_tile(&s_lay_cache[0][0]);               /* bitmap present, index data missing */
   draw();
   TEST_ASSERT_EQUAL_HEX8(s_ctx.placeholder, px(90, 22));
   TEST_ASSERT_EQUAL_HEX8(s_ctx.placeholder, px(90 + 15, 22 + 15));
   s_lay_bmp[0][0] = NULL;                      /* nothing at all: nothing drawn, as on the GPU path */
   draw();
   TEST_ASSERT_EQUAL_HEX8(0, px(90, 22));
}

void test_hidden_animation_layer_draws_no_objects(void)
{
   int pass, x, y;

   s_cof[0].lay_inf[0].shad_a = 1;
   s_ds1[0].animations_layer_mask = 0;
   for (pass = 0; pass < 2; pass++)
   {
      s_obj[0].x = pass ? -1 : 0;               /* in the map, then out of bounds */
      s_obj[0].y = pass ? 2 : 0;
      draw();
      for (y = 0; y < CH; y++)
         for (x = 0; x < CW; x++)
            TEST_ASSERT_EQUAL_HEX8(0, px(x, y));
   }
}

/* ---- GPU-compatibility switches (the parity gate's attribution) ---------- */

/* wall-bin-row-up: bin (0,0) holds the walls of cell (0,1) and then the
   objects of cell (0,0), so the object covers the next row's wall; the
   switch puts the GPU's per-tile order back (a tile's walls, then its
   objects). */
void test_compat_wall_bin_row_draws_a_tiles_walls_before_its_objects(void)
{
   free_tile(&s_tiles[B_UPPER]);
   block(B_UPPER, BT_WALL_UP, 200, 60, WALL, 110);  /* cell (0,1): canvas (-70..129, 20..79) */
   s_wall[1].bt_idx = B_UPPER;
   s_wall[1].orientation = 1;
   draw();
   TEST_ASSERT_EQUAL_HEX8(BODY, px(90, 22));
   s_ctx.gpu_compat = MAP_SW_COMPAT_WALL_BIN_ROW;
   draw();
   TEST_ASSERT_EQUAL_HEX8(WALL, px(90, 22));
}

/* shadow-tile-bin-order and wall-bin-row-up on shadow tiles: the shadow tile
   of cell (0,1) is in the unit's bin (0,0) and comes first; binned at its
   own row it comes after the unit's shadow; with every tile first (GPU
   pass 1) it is under the unit's shadow again. */
void test_compat_shadow_tiles_against_unit_shadows(void)
{
   use_diagonal_sprite();
   s_floor[0].bt_idx = B_FLOOR;
   s_shadow[1].bt_idx = B_SHADOW;
   s_cof[0].orderflag = 3;
   s_cof[0].lay_inf[0].shad_a = 1;
   s_ctx.gpu_compat = MAP_SW_COMPAT_WALL_BIN_ROW;
   draw();
   TEST_ASSERT_EQUAL_HEX8(A75(DK(8, FLOOR), SHTILE), px(93, 25));
   s_ctx.gpu_compat |= MAP_SW_COMPAT_SHADOW_TILE_ORDER;
   draw();
   TEST_ASSERT_EQUAL_HEX8(DK(8, A75(FLOOR, SHTILE)), px(93, 25));
}

/* unit-bin-order: the switch draws a bin's objects in drawing_order. */
void test_compat_unit_order_follows_drawing_order(void)
{
   s_ds1[0].obj_num = 2;
   s_order[0] = 1;
   s_order[1] = 0;
   s_ctx.gpu_compat = MAP_SW_COMPAT_UNIT_ORDER;
   draw();
   TEST_ASSERT_EQUAL_HEX8(BODY, px(90, 22));        /* 1, then 0 */
   s_order[0] = 0;
   s_order[1] = 1;
   draw();
   TEST_ASSERT_EQUAL_HEX8(BODY2, px(90, 22));
}

/* floor-level-objects-in-shadow-pass: in the game a floor-level object is
   drawn in its bin's slot of the shadow pass, so a later bin's unit shadow
   darkens it; under the switch it is drawn after every shadow (GPU pass 3).
   Object 1 (tile (0,1), orderflag 3: shadow only) is offset over object 0. */
void test_compat_floor_level_objects_after_every_shadow(void)
{
   s_ds1[0].obj_num = 2;
   s_obj[1].x = 4;
   s_obj[1].y = 5;                                  /* dx0 64, dy0 84 */
   s_cof[1].xoffset = 16;
   s_cof[1].yoffset = -72;                          /* -> canvas (90, 22) */
   s_cof[1].orderflag = 3;
   s_cof[1].lay_inf[0].shad_a = 1;
   s_cof[0].orderflag = 1;
   draw();
   TEST_ASSERT_EQUAL_HEX8(DK(8, BODY), px(90, 23)); /* the 2x2 shadow's one row */
   TEST_ASSERT_EQUAL_HEX8(BODY, px(90, 22));
   s_ctx.gpu_compat = MAP_SW_COMPAT_FLOOR_UNITS_PASS;
   draw();
   TEST_ASSERT_EQUAL_HEX8(BODY, px(90, 23));
}

/* floor-level-objects-no-shadow: the switch gives a floor-level object its
   shadow back (the sheared row 1 pixel at (90,24) is not under the body). */
void test_compat_floor_level_objects_cast_a_shadow(void)
{
   use_diagonal_sprite();
   s_cof[0].orderflag = 1;
   s_cof[0].lay_inf[0].shad_a = 1;
   draw();
   TEST_ASSERT_EQUAL_HEX8(0, px(90, 24));
   s_ctx.gpu_compat = MAP_SW_COMPAT_FLOOR_UNITS_SHADOW;
   draw();
   TEST_ASSERT_EQUAL_HEX8(DK(8, 0), px(90, 24));
   TEST_ASSERT_EQUAL_HEX8(BODY, px(93, 25));
}

/* cof-shadow-shear: the switch shades the sprite's own shape at the shadow
   position; cof-shadow-level: through the GPU tint's table (L = trans_a ? 28
   : 10), here the compat table built on the fixture's palette. */
void test_compat_shadow_shape_and_level(void)
{
   int x, y, n = 0;

   use_diagonal_sprite();
   s_cof[0].orderflag = 3;
   s_cof[0].lay_inf[0].shad_a = 1;
   s_ctx.gpu_compat = MAP_SW_COMPAT_SHADOW_SHEAR;
   draw();
   for (y = 0; y < CH; y++)
      for (x = 0; x < CW; x++)
         if (px(x, y) != 0)
            n++;
   TEST_ASSERT_EQUAL_INT(4, n);
   TEST_ASSERT_EQUAL_HEX8(DK(8, 0), px(90, 22));
   TEST_ASSERT_EQUAL_HEX8(DK(8, 0), px(92, 24));

   map_sw_set_gpu_compat((int) (MAP_SW_COMPAT_SHADOW_SHEAR | MAP_SW_COMPAT_SHADOW_LEVEL));
   TEST_ASSERT_EQUAL_INT(1, map_sw_prepare_context(&s_ctx, 0, 100000, 100000));
   map_sw_set_gpu_compat(-1);
   TEST_ASSERT_NOT_NULL(s_ctx.compat);
   s_floor[0].bt_idx = B_FLOOR;
   draw();
   TEST_ASSERT_EQUAL_HEX8(s_ctx.compat->shade[0][FLOOR], px(90, 22));
   s_cof[0].lay_inf[0].trans_a = 1;
   draw();
   TEST_ASSERT_EQUAL_HEX8(s_ctx.compat->shade[1][FLOOR], px(90, 22));
}

/* blend-mode-tables: the switch swaps each D2CMP table for the GPU formula's
   palette table; the cof-mode-7-brighten switch makes trans_b 7 opaque. */
void test_compat_blend_tables_and_mode_7(void)
{
   int mode;
   char msg[32];

   map_sw_set_gpu_compat((int) (MAP_SW_COMPAT_BLEND_TABLES | MAP_SW_COMPAT_MODE7));
   TEST_ASSERT_EQUAL_INT(1, map_sw_prepare_context(&s_ctx, 0, 100000, 100000));
   map_sw_set_gpu_compat(-1);
   TEST_ASSERT_NOT_NULL(s_ctx.compat);
   s_floor[0].bt_idx = B_FLOOR;
   s_cof[0].lay_inf[0].trans_a = 1;
   for (mode = 0; mode <= 7; mode++)
   {
      s_cof[0].lay_inf[0].trans_b = (UBYTE) mode;
      draw();
      snprintf(msg, sizeof(msg), "trans_b %d", mode);
      TEST_ASSERT_EQUAL_HEX8_MESSAGE(((mode == 5) || (mode == 7)) ? BODY
                                        : s_ctx.compat->blend[mode][FLOOR * 256 + BODY],
                                     px(90, 22), msg);
   }
}

/* The GPU formulas behind the compat tables, on a grey-ramp palette. */
void test_compat_tables_follow_the_gpu_formulas(void)
{
   RGBA_PALETTE *pal = &glb_ds1edit.vga_pal[0];
   int i;

   for (i = 0; i < 256; i++)
   {
      pal->colors[i].r = (uint8_t) i;
      pal->colors[i].g = (uint8_t) i;
      pal->colors[i].b = (uint8_t) i;
   }
   map_sw_set_gpu_compat((int) MAP_SW_COMPAT_ALL);
   TEST_ASSERT_EQUAL_INT(1, map_sw_prepare_context(&s_ctx, 0, 0, 0));
   map_sw_set_gpu_compat(-1);
   /* grey ramp: the nearest entry is the value itself (index 0 is never chosen) */
   /* a5_alpha_tint(a) under ALPHA / INVERSE_ALPHA: s*a + d*(1-a) */
   TEST_ASSERT_EQUAL_HEX8(115, s_ctx.compat->blend[0][100 * 256 + 160]);  /* 40 + 75        */
   TEST_ASSERT_EQUAL_HEX8(130, s_ctx.compat->blend[1][100 * 256 + 160]);  /* 80 + 50        */
   TEST_ASSERT_EQUAL_HEX8(145, s_ctx.compat->blend[2][100 * 256 + 160]);  /* 120 + 25       */
   TEST_ASSERT_EQUAL_HEX8(130, s_ctx.compat->tint50[100 * 256 + 160]);    /* .5s + .5d      */
   TEST_ASSERT_EQUAL_HEX8(255, s_ctx.compat->blend[3][100 * 256 + 160]);  /* clamped add    */
   TEST_ASSERT_EQUAL_HEX8(63,  s_ctx.compat->blend[4][100 * 256 + 160]);  /* 160 * 100/255  */
   TEST_ASSERT_EQUAL_HEX8(197, s_ctx.compat->blend[6][100 * 256 + 160]);  /* 160 + 100*95/255 */
   TEST_ASSERT_EQUAL_HEX8(31,  s_ctx.compat->shade[0][100]);              /* 100 * 10/32    */
   TEST_ASSERT_EQUAL_HEX8(87,  s_ctx.compat->shade[1][100]);              /* 100 * (1 - 32/255): alpha 8-bit */
   memset(pal, 0, sizeof(*pal));
}

/* 2:1 renders of maps with very tall sprites: the margin alone can exceed
   the default band budget; the plan then grows it to MAP_SW_BAND_MIN_ROWS
   rows (within the ceiling). A budget from the test hook is never grown. */
void test_band_plan_grows_the_default_budget_for_a_tall_margin(void)
{
   const int64_t w = 15680, h = 7840, m = 1536;    /* act1_town at 2:1 */
   int32_t bh = 0;
   int64_t budget;

   map_sw_set_band_budget(0, 0);
   budget = map_sw_band_budget_for(w, h, m, 1);
   TEST_ASSERT_TRUE(budget > MAP_SW_BAND_PIXELS);
   TEST_ASSERT_TRUE(budget <= MAP_SW_BAND_PIXELS_CEILING);
   TEST_ASSERT_EQUAL_INT(1, map_sw_plan_bands(w, h, m, 1, &bh));
   TEST_ASSERT_TRUE(bh >= MAP_SW_BAND_MIN_ROWS);
   TEST_ASSERT_TRUE(((int64_t) bh + 2 * m) * w * 2 <= budget);
   /* a margin that leaves room for MAP_SW_BAND_MIN_ROWS keeps the default */
   TEST_ASSERT_TRUE(map_sw_band_budget_for(1000, h, 10, 1) == MAP_SW_BAND_PIXELS);
   /* beyond the ceiling: refused as before */
   TEST_ASSERT_TRUE(map_sw_band_budget_for(2000000000, h, m, 1) == MAP_SW_BAND_PIXELS);
   TEST_ASSERT_EQUAL_INT(-1, map_sw_plan_bands(2000000000, h, m, 1, &bh));
   TEST_ASSERT_TRUE(map_sw_band_budget_for(w, h, 40000, 1) == MAP_SW_BAND_PIXELS);
   /* the coverage planes count: four planes need twice the tags-only budget */
   TEST_ASSERT_TRUE(map_sw_band_budget_for(w, h, m, CANVAS_PLANE_TAGS | CANVAS_PLANE_COVERAGE) ==
                    2 * map_sw_band_budget_for(w, h, m, CANVAS_PLANE_TAGS));
   /* the hook is a hard limit */
   map_sw_set_band_budget(1000, MAP_SW_BAND_PIXELS);
   TEST_ASSERT_EQUAL_INT(-1, map_sw_plan_bands(w, h, m, 1, &bh));
   map_sw_set_band_budget(0, 0);
}

/* A drawing_order with a repeated entry (a corrupt or stale table) must not
   link an object into its bin twice: that would make the bin list a cycle. */
void test_repeated_drawing_order_entries_are_binned_once(void)
{
   s_ds1[0].obj_num = 2;
   s_order[0] = 0;
   s_order[1] = 0;                               /* object 1 missing, 0 twice */
   s_ctx.gpu_compat = MAP_SW_COMPAT_UNIT_ORDER;
   draw();                                       /* returns: no endless bin walk */
   TEST_ASSERT_EQUAL_HEX8(BODY, px(90, 22));
   assert_borders_intact();
}

int main(void)
{
   UNITY_BEGIN();
   RUN_TEST(test_object_draws_at_its_sub_cell_position);
   RUN_TEST(test_floor_level_objects_are_drawn_before_the_walls);
   RUN_TEST(test_floor_level_objects_are_drawn_after_the_bins_shadow_tiles);
   RUN_TEST(test_objects_in_one_bin_are_drawn_in_insertion_order);
   RUN_TEST(test_bins_are_drawn_row_by_row);
   RUN_TEST(test_each_trans_b_mode_uses_its_own_table);
   RUN_TEST(test_lit_translucent_layer_is_darkened_before_the_blend);
   RUN_TEST(test_mode_7_doubles_the_light_with_a_floor_of_0x40);
   RUN_TEST(test_object_shadow_is_level_8_half_height_and_sheared);
   RUN_TEST(test_unit_shadow_follows_the_bins_shadow_tile);
   RUN_TEST(test_floor_level_objects_cast_no_shadow);
   RUN_TEST(test_blended_shadows_off_draws_solid_shadows);
   RUN_TEST(test_out_of_bounds_object_is_drawn_at_its_real_position);
   RUN_TEST(test_out_of_bounds_blended_sprite_is_blended_once);
   RUN_TEST(test_far_out_of_bounds_objects_are_clipped_safely);
   RUN_TEST(test_objects_clip_at_the_canvas_edges);
   RUN_TEST(test_banded_output_equals_single_pass_output);
   RUN_TEST(test_band_margin_covers_a_tall_sprite_anchored_outside_the_band);
   RUN_TEST(test_max_extent_follows_blocks_zoom_and_floor);
   RUN_TEST(test_band_plan_follows_the_budget_hook);
   RUN_TEST(test_band_plan_counts_the_margin_and_the_tag_plane);
   RUN_TEST(test_render_banded_refuses_a_canvas_over_the_budget);
   RUN_TEST(test_render_banded_refuses_bad_arguments);
   RUN_TEST(test_speed_label_is_queued_in_speed_mode);
   RUN_TEST(test_cof_direction_out_of_range_draws_nothing);
   RUN_TEST(test_frame_beyond_the_layer_uses_last_good_frame);
   RUN_TEST(test_zoomed_offsets_follow_stretch_sprite);
   RUN_TEST(test_frame_without_index_data_draws_a_placeholder);
   RUN_TEST(test_hidden_animation_layer_draws_no_objects);
   RUN_TEST(test_compat_wall_bin_row_draws_a_tiles_walls_before_its_objects);
   RUN_TEST(test_compat_shadow_tiles_against_unit_shadows);
   RUN_TEST(test_compat_unit_order_follows_drawing_order);
   RUN_TEST(test_compat_floor_level_objects_after_every_shadow);
   RUN_TEST(test_compat_floor_level_objects_cast_a_shadow);
   RUN_TEST(test_compat_shadow_shape_and_level);
   RUN_TEST(test_compat_blend_tables_and_mode_7);
   RUN_TEST(test_compat_tables_follow_the_gpu_formulas);
   RUN_TEST(test_band_plan_grows_the_default_budget_for_a_tall_margin);
   RUN_TEST(test_repeated_drawing_order_entries_are_binned_once);
   return UNITY_END();
}
