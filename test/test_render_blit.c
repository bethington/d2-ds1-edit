/* RLE blits (canvas.c): placement, transparency, horizontal flip, clipping on
 * all four edges, absurd offsets, and the three colour-table modes. Sprites
 * are built with rle_encode from authored index frames. Same poisoned-border
 * harness as test_render_canvas.c. */

#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "unity/unity.h"
#include "render/canvas.h"
#include "render/spritecache.h"

#define W      16
#define H      12
#define PAD    8
#define STRIDE (W + 2 * PAD)
#define POISON 0xAA
#define BG     9

static uint8_t    s_buf[(H + 2 * PAD) * STRIDE];
static uint8_t    s_tag[(H + 2 * PAD) * STRIDE];
static DS1_CANVAS s_cv;
static uint8_t    s_cmap[256 * 256];
static uint8_t    s_table[256];

void setUp(void)
{
   memset(s_buf, POISON, sizeof(s_buf));
   memset(s_tag, POISON, sizeof(s_tag));
   canvas_init_view(&s_cv, s_buf + PAD * STRIDE + PAD, s_tag + PAD * STRIDE + PAD,
                    W, H, STRIDE);
   canvas_fill(&s_cv, BG);
}

void tearDown(void) {}

static uint8_t px(int x, int y) { return s_cv.pixels[y * STRIDE + x]; }
static uint8_t tg(int x, int y) { return s_cv.tags[y * STRIDE + x]; }

static int count_index(uint8_t c)
{
   int x, y, n = 0;
   for (y = 0; y < H; y++)
      for (x = 0; x < W; x++)
         if (px(x, y) == c)
            n++;
   return n;
}

static void assert_borders_intact(void)
{
   int x, y;
   char msg[64];

   for (y = 0; y < H + 2 * PAD; y++)
      for (x = 0; x < STRIDE; x++)
      {
         int inside = (y >= PAD) && (y < PAD + H) && (x >= PAD) && (x < PAD + W);
         if (inside)
            continue;
         snprintf(msg, sizeof(msg), "border byte (%d,%d) overwritten", x, y);
         TEST_ASSERT_EQUAL_HEX8_MESSAGE(POISON, s_buf[y * STRIDE + x], msg);
         TEST_ASSERT_EQUAL_HEX8_MESSAGE(POISON, s_tag[y * STRIDE + x], msg);
      }
}

static DS1_RLE make_sprite(const uint8_t *px_in, int32_t w, int32_t h)
{
   DS1EDIT_INDEX_FRAME f;
   DS1_RLE r;

   memset(&f, 0, sizeof(f));
   f.width = w;
   f.height = h;
   f.stride = w;
   f.pixels = (uint8_t *) px_in;
   f.pixels_len = (size_t) w * h;
   TEST_ASSERT_EQUAL_INT(1, rle_encode(&f, &r));
   return r;
}

static const uint8_t k_small[6] = { 1, 0, 2,
                                    0, 3, 0 };

void test_opaque_blit_places_pixels_and_skips_transparency(void)
{
   DS1_RLE r = make_sprite(k_small, 3, 2);

   canvas_blit_rle(&s_cv, &r, 2, 1, 0);
   TEST_ASSERT_EQUAL_HEX8(1, px(2, 1));
   TEST_ASSERT_EQUAL_HEX8(BG, px(3, 1));
   TEST_ASSERT_EQUAL_HEX8(2, px(4, 1));
   TEST_ASSERT_EQUAL_HEX8(BG, px(2, 2));
   TEST_ASSERT_EQUAL_HEX8(3, px(3, 2));
   TEST_ASSERT_EQUAL_HEX8(CANVAS_TAG_EXACT, tg(3, 2));
   TEST_ASSERT_EQUAL_INT(W * H - 3, count_index(BG));
   rle_free(&r);
}

void test_flip_mirrors_inside_the_same_box(void)
{
   DS1_RLE r = make_sprite(k_small, 3, 2);

   canvas_blit_rle(&s_cv, &r, 2, 1, 1);
   TEST_ASSERT_EQUAL_HEX8(2, px(2, 1));
   TEST_ASSERT_EQUAL_HEX8(BG, px(3, 1));
   TEST_ASSERT_EQUAL_HEX8(1, px(4, 1));
   TEST_ASSERT_EQUAL_HEX8(3, px(3, 2));
   rle_free(&r);
}

void test_clipping_on_all_four_edges_with_and_without_flip(void)
{
   uint8_t solid[16];
   DS1_RLE r;
   int flip;

   memset(solid, 7, sizeof(solid));
   r = make_sprite(solid, 4, 4);
   for (flip = 0; flip <= 1; flip++)
   {
      setUp();
      canvas_blit_rle(&s_cv, &r, -2, -2, flip);          /* top-left: 2x2 visible */
      TEST_ASSERT_EQUAL_INT(4, count_index(7));
      canvas_blit_rle(&s_cv, &r, W - 2, H - 2, flip);    /* bottom-right */
      TEST_ASSERT_EQUAL_INT(8, count_index(7));
      canvas_blit_rle(&s_cv, &r, W - 2, -3, flip);       /* top-right: 2x1 */
      TEST_ASSERT_EQUAL_INT(10, count_index(7));
      canvas_blit_rle(&s_cv, &r, -3, H - 1, flip);       /* bottom-left: 1x1 */
      TEST_ASSERT_EQUAL_INT(11, count_index(7));
      assert_borders_intact();
   }
   rle_free(&r);
}

void test_flip_clips_the_mirrored_side(void)
{
   const uint8_t row[4] = { 1, 2, 3, 4 };
   DS1_RLE r = make_sprite(row, 4, 1);

   canvas_blit_rle(&s_cv, &r, -1, 0, 1);       /* mirrored: 4 3 2 1, first column off */
   TEST_ASSERT_EQUAL_HEX8(3, px(0, 0));
   TEST_ASSERT_EQUAL_HEX8(2, px(1, 0));
   TEST_ASSERT_EQUAL_HEX8(1, px(2, 0));
   TEST_ASSERT_EQUAL_HEX8(BG, px(3, 0));
   assert_borders_intact();
   rle_free(&r);
}

void test_absurd_offsets_write_nothing(void)
{
   uint8_t solid[16];
   DS1_RLE r;

   memset(solid, 7, sizeof(solid));
   r = make_sprite(solid, 4, 4);
   canvas_blit_rle(&s_cv, &r, INT32_MIN, INT32_MAX, 0);
   canvas_blit_rle(&s_cv, &r, INT32_MAX, 0, 1);
   canvas_blit_rle(&s_cv, &r, 0, INT32_MIN, 0);
   canvas_blit_rle(&s_cv, &r, INT32_MAX - 1, INT32_MAX - 1, 1);
   TEST_ASSERT_EQUAL_INT(0, count_index(7));
   assert_borders_intact();
   rle_free(&r);
}

void test_cmap_blit_reads_destination_row_source_column(void)
{
   int s, d;
   const uint8_t one[1] = { 5 };
   DS1_RLE r = make_sprite(one, 1, 1);

   /* Non-symmetric authored table: transposed indexing would read a different
    * cell. Game: dst = cmap[dst * 256 + src] (D2CMP 0x6fe20270). */
   for (d = 0; d < 256; d++)
      for (s = 0; s < 256; s++)
         s_cmap[d * 256 + s] = (uint8_t) ((d * 3 + s * 7 + 1) & 0xFF);
   canvas_blit_rle_cmap(&s_cv, &r, 4, 4, 0, s_cmap);
   TEST_ASSERT_EQUAL_HEX8((BG * 3 + 5 * 7 + 1) & 0xFF, px(4, 4));
   TEST_ASSERT_TRUE(px(4, 4) != (uint8_t) ((5 * 3 + BG * 7 + 1) & 0xFF));
   TEST_ASSERT_EQUAL_HEX8(CANVAS_TAG_TABLE, tg(4, 4));
   TEST_ASSERT_EQUAL_HEX8(BG, px(5, 4));
   rle_free(&r);
}

void test_cmap_lit_darkens_the_source_then_blends(void)
{
   int s, d;
   const uint8_t one[1] = { 5 };
   DS1_RLE r = make_sprite(one, 1, 1);

   for (d = 0; d < 256; d++)
      for (s = 0; s < 256; s++)
         s_cmap[d * 256 + s] = (uint8_t) ((d * 3 + s * 7 + 1) & 0xFF);
   for (s = 0; s < 256; s++)
      s_table[s] = (uint8_t) ((s * 5 + 2) & 0xFF);
   canvas_blit_rle_cmap_lit(&s_cv, &r, 4, 4, 0, s_cmap, s_table, CANVAS_TAG_TABLE);
   /* d = cmap[256*d + dark[s]] */
   TEST_ASSERT_EQUAL_HEX8((BG * 3 + ((5 * 5 + 2) & 0xFF) * 7 + 1) & 0xFF, px(4, 4));
   TEST_ASSERT_EQUAL_HEX8(CANVAS_TAG_TABLE, tg(4, 4));
   TEST_ASSERT_EQUAL_HEX8(BG, px(5, 4));
   rle_free(&r);
}

void test_cmap_modes_flip_and_clip_agree_with_a_reference(void)
{
   const uint8_t row[5] = { 1, 2, 0, 4, 5 };
   DS1_RLE r = make_sprite(row, 5, 1);
   int s, d, flip;

   for (d = 0; d < 256; d++)
      for (s = 0; s < 256; s++)
         s_cmap[d * 256 + s] = (uint8_t) ((d * 3 + s * 7 + 1) & 0xFF);
   for (flip = 0; flip <= 1; flip++)
   {
      int x;
      setUp();
      canvas_blit_rle_cmap(&s_cv, &r, -2, 0, flip, s_cmap);
      for (x = 0; x < 5; x++)
      {
         int src_x = flip ? (4 - (x + 2)) : (x + 2);       /* sprite column landing at canvas x */
         uint8_t want = BG;
         if ((src_x >= 0) && (src_x < 5) && (row[src_x] != 0))
            want = (uint8_t) ((BG * 3 + row[src_x] * 7 + 1) & 0xFF);
         if (x < 3)
            TEST_ASSERT_EQUAL_HEX8(want, px(x, 0));
      }
      assert_borders_intact();
   }
   rle_free(&r);
}

void test_lit_blit_maps_the_source_index(void)
{
   int i;
   const uint8_t one[1] = { 5 };
   DS1_RLE r = make_sprite(one, 1, 1);

   for (i = 0; i < 256; i++)
      s_table[i] = (uint8_t) (255 - i);
   canvas_blit_rle_lit(&s_cv, &r, 1, 1, 0, s_table);
   TEST_ASSERT_EQUAL_HEX8(250, px(1, 1));
   TEST_ASSERT_EQUAL_HEX8(CANVAS_TAG_TABLE, tg(1, 1));
   rle_free(&r);
}

void test_shade_blit_maps_the_destination_under_opaque_pixels_only(void)
{
   int i;
   DS1_RLE r = make_sprite(k_small, 3, 2);

   canvas_fill(&s_cv, 40);
   for (i = 0; i < 256; i++)
      s_table[i] = (uint8_t) (i / 2);
   canvas_blit_rle_shade(&s_cv, &r, 0, 0, 0, s_table);
   TEST_ASSERT_EQUAL_HEX8(20, px(0, 0));
   TEST_ASSERT_EQUAL_HEX8(40, px(1, 0));
   TEST_ASSERT_EQUAL_HEX8(20, px(2, 0));
   TEST_ASSERT_EQUAL_HEX8(20, px(1, 1));
   TEST_ASSERT_EQUAL_HEX8(40, px(0, 1));
   rle_free(&r);
}

/* The game's unit shadow (D2CMP 0x6fe1fec0): source rows h-1, h-3, ... from
   the bottom, each output row one pixel left of the row below, on the
   sprite's own bottom line. A 3x5 sprite whose row r is opaque in column
   r % 3 only, drawn at (6, 2): rows 4, 2, 0 land at y = 6, 5, 4. */
void test_shadow_blit_is_half_height_and_sheared(void)
{
   uint8_t rows[15];
   DS1_RLE r;
   int i;

   memset(rows, 0, sizeof(rows));
   for (i = 0; i < 5; i++)
      rows[i * 3 + i % 3] = 1;
   r = make_sprite(rows, 3, 5);
   canvas_fill(&s_cv, 40);
   for (i = 0; i < 256; i++)
      s_table[i] = (uint8_t) (i / 2);
   canvas_blit_rle_shadow(&s_cv, &r, 6, 2, s_table);
   TEST_ASSERT_EQUAL_HEX8(20, px(6 + 1 - 0, 6));     /* row 4, column 1 */
   TEST_ASSERT_EQUAL_HEX8(20, px(6 + 2 - 1, 5));     /* row 2, column 2 */
   TEST_ASSERT_EQUAL_HEX8(20, px(6 + 0 - 2, 4));     /* row 0, column 0 */
   TEST_ASSERT_EQUAL_HEX8(CANVAS_TAG_TABLE, tg(7, 6));
   TEST_ASSERT_EQUAL_INT(W * H - 3, count_index(40));

   setUp();                                          /* clipped on every side */
   memset(rows, 7, sizeof(rows));
   rle_free(&r);
   r = make_sprite(rows, 3, 5);
   canvas_blit_rle_shadow(&s_cv, &r, -1, -3, s_table);
   canvas_blit_rle_shadow(&s_cv, &r, W - 1, H - 4, s_table);
   canvas_blit_rle_shadow(&s_cv, &r, INT32_MIN, INT32_MAX, s_table);
   canvas_blit_rle_shadow(&s_cv, &r, INT32_MAX, INT32_MIN, s_table);
   canvas_blit_rle_shadow(&s_cv, &r, 0, 0, NULL);
   assert_borders_intact();
   rle_free(&r);
}

void test_clip_rect_is_respected(void)
{
   static uint8_t solid[W * H];
   DS1_RLE r;

   memset(solid, 7, sizeof(solid));
   r = make_sprite(solid, W, H);
   canvas_set_clip(&s_cv, 4, 4, 8, 8);
   canvas_blit_rle(&s_cv, &r, 0, 0, 0);
   TEST_ASSERT_EQUAL_INT(16, count_index(7));
   rle_free(&r);
}

void test_null_inputs_write_nothing(void)
{
   DS1_RLE r = make_sprite(k_small, 3, 2);

   canvas_blit_rle(NULL, &r, 0, 0, 0);
   canvas_blit_rle(&s_cv, NULL, 0, 0, 0);
   canvas_blit_rle_cmap(&s_cv, &r, 0, 0, 0, NULL);
   canvas_blit_rle_lit(&s_cv, &r, 0, 0, 0, NULL);
   canvas_blit_rle_cmap_lit(&s_cv, &r, 0, 0, 0, NULL, s_table, 0);
   canvas_blit_rle_cmap_lit(&s_cv, &r, 0, 0, 0, s_cmap, NULL, 0);
   canvas_blit_rle_shade(&s_cv, &r, 0, 0, 0, NULL);
   TEST_ASSERT_EQUAL_INT(W * H, count_index(BG));
   rle_free(&r);
}

/* Per-pixel darkness, the game's Gouraud tile path: the row is interpolated
   bilinearly between the four corner rows over the sprite's box. */
static uint8_t s_dark[33][256];

static void fill_dark_markers(void)
{
   int r;
   for (r = 0; r < 33; r++)
      memset(s_dark[r], 100 + r, 256);
}

void test_gouraud_interpolates_the_row_between_the_corners(void)
{
   static const uint8_t solid[9] = { 5, 5, 5, 5, 5, 5, 5, 0, 5 };
   DS1_RLE r = make_sprite(solid, 3, 3);

   fill_dark_markers();
   canvas_blit_rle_gouraud(&s_cv, &r, 2, 1, s_dark, 1, 9, 17, 9);
   TEST_ASSERT_EQUAL_HEX8(101, px(2, 1));          /* top-left corner row      */
   TEST_ASSERT_EQUAL_HEX8(109, px(4, 1));          /* top-right                */
   TEST_ASSERT_EQUAL_HEX8(117, px(4, 3));          /* bottom-right             */
   TEST_ASSERT_EQUAL_HEX8(109, px(2, 3));          /* bottom-left              */
   TEST_ASSERT_EQUAL_HEX8(105, px(3, 1));          /* (1*2 + 9*2) / 4          */
   TEST_ASSERT_EQUAL_HEX8(109, px(3, 2));          /* (1 + 9 + 17 + 9) / 4     */
   TEST_ASSERT_EQUAL_HEX8(BG, px(3, 3));           /* transparent stays        */
   TEST_ASSERT_EQUAL_HEX8(CANVAS_TAG_TABLE, tg(3, 2));
   rle_free(&r);
}

void test_gouraud_clips_and_clamps_rows(void)
{
   static uint8_t solid[W * H];
   DS1_RLE r;

   memset(solid, 7, sizeof(solid));
   r = make_sprite(solid, 3, 3);
   fill_dark_markers();
   /* corner rows outside 1..32 are clamped: 0 -> 1, 99 -> 32 */
   canvas_blit_rle_gouraud(&s_cv, &r, -1, -1, s_dark, 0, 99, 99, 0);
   TEST_ASSERT_EQUAL_HEX8(100 + 17, px(0, 0));     /* sprite (1,1): (1+32+32+1)/4 rounded */
   TEST_ASSERT_EQUAL_HEX8(100 + 32, px(1, 1));     /* sprite (2,2): bottom-right */
   canvas_blit_rle_gouraud(&s_cv, &r, W - 1, H - 1, s_dark, 1, 1, 1, 1);
   TEST_ASSERT_EQUAL_HEX8(101, px(W - 1, H - 1));
   canvas_blit_rle_gouraud(&s_cv, &r, -100000, 3, s_dark, 1, 1, 1, 1);
   canvas_blit_rle_gouraud(&s_cv, &r, 3, 2000000000, s_dark, 1, 1, 1, 1);
   canvas_blit_rle_gouraud(&s_cv, &r, 0, 0, NULL, 1, 1, 1, 1);
   assert_borders_intact();
   rle_free(&r);
}

/* A masked opaque sprite (floor iso blocks): every masked pixel is written,
   index 0 included, from the first to the last column; unmasked pixels leave
   the destination alone, whatever their index. */
void test_masked_opaque_sprite_writes_exactly_the_mask(void)
{
   static const uint8_t pix[4 * 3]  = { 0, 5, 6, 0,
                                        7, 0, 0, 8,
                                        11, 11, 0, 0 };
   static const uint8_t mask[4 * 3] = { 1, 0, 1, 1,      /* both edge columns  */
                                        1, 1, 0, 1,      /* 0 inside the mask  */
                                        0, 1, 1, 0 };    /* 11 outside the mask */
   DS1EDIT_INDEX_FRAME f, m;
   const DS1_RLE *r;

   memset(&f, 0, sizeof(f));
   f.width = 4; f.height = 3; f.stride = 4; f.pixels = (uint8_t *) pix; f.pixels_len = 12;
   m = f;
   m.pixels = (uint8_t *) mask;
   spritecache_clear();
   r = spritecache_get_opaque_masked(pix, &f, &m, SC_ZOOM_11);
   TEST_ASSERT_NOT_NULL(r);
   TEST_ASSERT_EQUAL_PTR(r, spritecache_find_opaque(pix, SC_ZOOM_11));
   canvas_blit_rle(&s_cv, r, 2, 1, 0);
   TEST_ASSERT_EQUAL_HEX8(0, px(2, 1));    /* masked 0, left edge   */
   TEST_ASSERT_EQUAL_HEX8(BG, px(3, 1));   /* 5 outside the mask    */
   TEST_ASSERT_EQUAL_HEX8(6, px(4, 1));
   TEST_ASSERT_EQUAL_HEX8(0, px(5, 1));    /* masked 0, right edge  */
   TEST_ASSERT_EQUAL_HEX8(7, px(2, 2));
   TEST_ASSERT_EQUAL_HEX8(0, px(3, 2));    /* index 0 inside        */
   TEST_ASSERT_EQUAL_HEX8(BG, px(4, 2));
   TEST_ASSERT_EQUAL_HEX8(8, px(5, 2));
   TEST_ASSERT_EQUAL_HEX8(BG, px(2, 3));   /* 11 outside the mask   */
   TEST_ASSERT_EQUAL_HEX8(11, px(3, 3));
   TEST_ASSERT_EQUAL_HEX8(0, px(4, 3));
   TEST_ASSERT_EQUAL_HEX8(BG, px(5, 3));
   TEST_ASSERT_EQUAL_HEX8(CANVAS_TAG_EXACT, tg(3, 2));
   TEST_ASSERT_EQUAL_INT(W * H - 8, count_index(BG));
   assert_borders_intact();
   spritecache_clear();
}

/* The original per-pixel formula, kept as the reference the incremental
   walk in canvas_blit_rle_gouraud must reproduce exactly. */
static int ref_row(int w, int h, int i, int j, int tl, int tr, int br, int bl)
{
   int64_t wd = (w > 1) ? w - 1 : 1, ht = (h > 1) ? h - 1 : 1, area = wd * ht;
   int64_t left  = (int64_t) tl * (ht - j) + (int64_t) bl * j;
   int64_t right = (int64_t) tr * (ht - j) + (int64_t) br * j;
   return (int) ((left * (wd - i) + right * i + area / 2) / area);
}

void test_gouraud_walk_matches_the_reference_formula(void)
{
   static const int lights[][4] = {
      { 1, 32, 32, 1 }, { 32, 1, 1, 32 }, { 1, 1, 32, 32 }, { 5, 9, 17, 9 },
      { 31, 2, 17, 30 }, { 7, 7, 7, 8 }, { 32, 16, 1, 24 }, { 3, 29, 11, 20 } };
   static uint8_t px_in[W * H];
   int w, h, k, x, y, ox;
   char msg[96];

   fill_dark_markers();
   for (k = 0; k < (int) (sizeof(px_in)); k++)
      px_in[k] = (uint8_t) ((k % 7) ? 5 : 0);       /* gaps exercise the skips */
   for (k = 0; k < (int) (sizeof(lights) / sizeof(lights[0])); k++)
      for (w = 1; w <= W; w++)
         for (h = 1; h <= H; h += 3)
            for (ox = -3; ox <= 0; ox += 3)            /* also clipped on the left */
            {
               DS1_RLE r = make_sprite(px_in, w, h);
               const int *l = lights[k];

               canvas_fill(&s_cv, BG);
               canvas_blit_rle_gouraud(&s_cv, &r, ox, 0, s_dark, l[0], l[1], l[2], l[3]);
               for (y = 0; y < h; y++)
                  for (x = 0; x < w; x++)
                  {
                     int cx = ox + x;
                     if (cx < 0)
                        continue;
                     snprintf(msg, sizeof(msg), "w %d h %d light set %d pixel (%d,%d)",
                              w, h, k, x, y);
                     if (px_in[y * w + x] == 0)
                        TEST_ASSERT_EQUAL_HEX8_MESSAGE(BG, px(cx, y), msg);
                     else
                        TEST_ASSERT_EQUAL_HEX8_MESSAGE(
                           100 + ref_row(w, h, x, y, l[0], l[1], l[2], l[3]), px(cx, y), msg);
                  }
               rle_free(&r);
            }
   assert_borders_intact();
}

/* The coverage planes (parity gate): each write counts a layer; a table
   write deepens the blend stack, any other write resets it; a fill clears
   both; the planes follow the clip like the pixels. */
void test_coverage_counts_layers_and_blend_depth(void)
{
   static uint8_t cov[(H + 2 * PAD) * STRIDE], dep[(H + 2 * PAD) * STRIDE];
   DS1_RLE r = make_sprite(k_small, 3, 2);
   uint8_t *c = cov + PAD * STRIDE + PAD, *d = dep + PAD * STRIDE + PAD;
   int i;

   memset(cov, POISON, sizeof(cov));
   memset(dep, POISON, sizeof(dep));
   canvas_attach_coverage(&s_cv, c, d);
   canvas_fill(&s_cv, BG);
   TEST_ASSERT_EQUAL_HEX8(0, c[0]);
   TEST_ASSERT_EQUAL_HEX8(0, d[0]);
   for (i = 0; i < 256 * 256; i++)
      s_cmap[i] = (uint8_t) (i & 0xFF);
   canvas_blit_rle(&s_cv, &r, 2, 1, 0);              /* opaque: (2,1) (4,1) (3,2) */
   canvas_blit_rle_cmap(&s_cv, &r, 2, 1, 0, s_cmap);  /* two blends on top */
   canvas_blit_rle_cmap(&s_cv, &r, 2, 1, 0, s_cmap);
   TEST_ASSERT_EQUAL_HEX8(3, c[1 * STRIDE + 2]);
   TEST_ASSERT_EQUAL_HEX8(2, d[1 * STRIDE + 2]);
   TEST_ASSERT_EQUAL_HEX8(0, c[1 * STRIDE + 3]);     /* transparent: untouched */
   canvas_blit_rle(&s_cv, &r, 2, 1, 0);              /* opaque again: depth resets */
   TEST_ASSERT_EQUAL_HEX8(4, c[1 * STRIDE + 2]);
   TEST_ASSERT_EQUAL_HEX8(0, d[1 * STRIDE + 2]);
   canvas_blit_rle_cmap(&s_cv, &r, -2, 1, 0, s_cmap);  /* clipped on the left */
   TEST_ASSERT_EQUAL_HEX8(1, c[1 * STRIDE + 0]);
   TEST_ASSERT_EQUAL_HEX8(1, d[1 * STRIDE + 0]);
   for (i = 0; i < (int) sizeof(cov); i++)
   {
      int y = i / STRIDE, x = i % STRIDE;
      if ((y >= PAD) && (y < PAD + H) && (x >= PAD) && (x < PAD + W))
         continue;
      TEST_ASSERT_EQUAL_HEX8(POISON, cov[i]);
      TEST_ASSERT_EQUAL_HEX8(POISON, dep[i]);
   }
   canvas_fill(&s_cv, BG);
   TEST_ASSERT_EQUAL_HEX8(0, c[1 * STRIDE + 2]);
   canvas_attach_coverage(&s_cv, NULL, NULL);
   rle_free(&r);
}

/* The blend log records every table write: the pixel, the table's id, the
   source and the destination it replaced (stacks replay from it); opaque
   writes are not logged; rows outside [keep_y0, keep_y1) are dropped. */
void test_blend_log_records_table_writes(void)
{
   DS1_BLEND_LOG log;
   DS1_RLE r = make_sprite(k_small, 3, 2);
   static uint8_t other[256 * 256];
   int i;

   memset(&log, 0, sizeof(log));
   canvas_blend_log_reset(&log);
   log.width = W;
   canvas_blend_log_table(&log, s_cmap, 4);
   for (i = 0; i < 256 * 256; i++)
      s_cmap[i] = (uint8_t) ((i >> 8) + 1);           /* dst + 1 */
   s_cv.log = &log;
   canvas_blit_rle(&s_cv, &r, 2, 1, 0);               /* opaque: nothing logged */
   TEST_ASSERT_EQUAL_size_t(0, log.n);
   canvas_blit_rle_cmap(&s_cv, &r, 2, 1, 0, s_cmap);
   TEST_ASSERT_EQUAL_size_t(3, log.n);                /* (2,1) (4,1) (3,2) */
   TEST_ASSERT_EQUAL_UINT32(1 * W + 2, log.rec[0] | (log.rec[1] << 8));
   TEST_ASSERT_EQUAL_HEX8(4, log.rec[4]);
   TEST_ASSERT_EQUAL_HEX8(1, log.rec[5]);             /* source index */
   TEST_ASSERT_EQUAL_HEX8(1, log.rec[6]);             /* replaced: the opaque 1 */
   canvas_blit_rle_cmap(&s_cv, &r, 2, 1, 1, other);   /* flipped, unknown table */
   TEST_ASSERT_EQUAL_size_t(6, log.n);
   TEST_ASSERT_EQUAL_HEX8(255, log.rec[3 * 8 + 4]);
   TEST_ASSERT_EQUAL_UINT32(1 * W + 4, log.rec[3 * 8] | (log.rec[3 * 8 + 1] << 8));
   TEST_ASSERT_EQUAL_HEX8(1, log.rec[3 * 8 + 5]);     /* source pixel 0 lands at x 4 */
   log.keep_y0 = 2;                                    /* row 1 dropped now */
   canvas_blit_rle_cmap(&s_cv, &r, 2, 1, 0, s_cmap);
   TEST_ASSERT_EQUAL_size_t(7, log.n);
   TEST_ASSERT_EQUAL_INT(1, canvas_blend_log_write(&log, "test_render_blit_log.bin"));
   {
      FILE *f = fopen("test_render_blit_log.bin", "rb");
      uint8_t hdr[12];

      TEST_ASSERT_NOT_NULL(f);
      TEST_ASSERT_EQUAL_size_t(12, fread(hdr, 1, 12, f));
      fclose(f);
      TEST_ASSERT_EQUAL_MEMORY("DS1BLOG1", hdr, 8);
      TEST_ASSERT_EQUAL_HEX8(7, hdr[8]);
   }
   remove("test_render_blit_log.bin");
   s_cv.log = NULL;
   canvas_blend_log_free(&log);
   rle_free(&r);
}

int main(void)
{
   UNITY_BEGIN();
   RUN_TEST(test_opaque_blit_places_pixels_and_skips_transparency);
   RUN_TEST(test_flip_mirrors_inside_the_same_box);
   RUN_TEST(test_clipping_on_all_four_edges_with_and_without_flip);
   RUN_TEST(test_flip_clips_the_mirrored_side);
   RUN_TEST(test_absurd_offsets_write_nothing);
   RUN_TEST(test_cmap_blit_reads_destination_row_source_column);
   RUN_TEST(test_cmap_lit_darkens_the_source_then_blends);
   RUN_TEST(test_cmap_modes_flip_and_clip_agree_with_a_reference);
   RUN_TEST(test_lit_blit_maps_the_source_index);
   RUN_TEST(test_shade_blit_maps_the_destination_under_opaque_pixels_only);
   RUN_TEST(test_shadow_blit_is_half_height_and_sheared);
   RUN_TEST(test_clip_rect_is_respected);
   RUN_TEST(test_null_inputs_write_nothing);
   RUN_TEST(test_gouraud_interpolates_the_row_between_the_corners);
   RUN_TEST(test_gouraud_clips_and_clamps_rows);
   RUN_TEST(test_gouraud_walk_matches_the_reference_formula);
   RUN_TEST(test_masked_opaque_sprite_writes_exactly_the_mask);
   RUN_TEST(test_coverage_counts_layers_and_blend_depth);
   RUN_TEST(test_blend_log_records_table_writes);
   return UNITY_END();
}
