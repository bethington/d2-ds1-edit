/* Canvas primitives (src/render/canvas.c).
 *
 * The canvas under test is a view into a larger buffer whose border is
 * poisoned with 0xAA, in both the pixel and the tag plane, so any write
 * outside the canvas -- the bug a clipped primitive must never have -- shows
 * up as a changed border byte. */

#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "unity/unity.h"
#include "core/file_replace.h"
#include "render/canvas.h"

#define W      16
#define H      12
#define PAD    8
#define STRIDE (W + 2 * PAD)
#define POISON 0xAA

static uint8_t    s_buf[(H + 2 * PAD) * STRIDE];
static uint8_t    s_tag[(H + 2 * PAD) * STRIDE];
static DS1_CANVAS s_cv;

void setUp(void)
{
   memset(s_buf, POISON, sizeof(s_buf));
   memset(s_tag, POISON, sizeof(s_tag));
   canvas_init_view(&s_cv, s_buf + PAD * STRIDE + PAD, s_tag + PAD * STRIDE + PAD,
                    W, H, STRIDE);
   canvas_fill(&s_cv, 0);
}

void tearDown(void) { file_replace_set_io(NULL); }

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

void test_fill_covers_the_canvas_and_nothing_else(void)
{
   canvas_fill(&s_cv, 5);
   TEST_ASSERT_EQUAL_INT(W * H, count_index(5));
   TEST_ASSERT_EQUAL_HEX8(CANVAS_TAG_EXACT, tg(W - 1, H - 1));
   assert_borders_intact();
}

void test_putpixel_outside_is_ignored(void)
{
   canvas_putpixel(&s_cv, -1, 0, 9);
   canvas_putpixel(&s_cv, W, 0, 9);
   canvas_putpixel(&s_cv, 0, -1, 9);
   canvas_putpixel(&s_cv, 0, H, 9);
   canvas_putpixel(&s_cv, INT32_MIN, INT32_MAX, 9);
   TEST_ASSERT_EQUAL_INT(0, count_index(9));
   canvas_putpixel(&s_cv, 3, 4, 9);
   TEST_ASSERT_EQUAL_HEX8(9, px(3, 4));
   assert_borders_intact();
}

void test_hline_clips_left_and_right(void)
{
   canvas_hline(&s_cv, -5, W + 5, 2, 7);
   TEST_ASSERT_EQUAL_INT(W, count_index(7));
   TEST_ASSERT_EQUAL_HEX8(7, px(0, 2));
   TEST_ASSERT_EQUAL_HEX8(7, px(W - 1, 2));
   assert_borders_intact();
}

void test_hline_accepts_reversed_endpoints(void)
{
   canvas_hline(&s_cv, 5, 2, 1, 3);
   TEST_ASSERT_EQUAL_INT(4, count_index(3));
   TEST_ASSERT_EQUAL_HEX8(3, px(2, 1));
   TEST_ASSERT_EQUAL_HEX8(3, px(5, 1));
}

void test_vline_clips_top_and_bottom(void)
{
   canvas_vline(&s_cv, 3, -10, H + 10, 4);
   TEST_ASSERT_EQUAL_INT(H, count_index(4));
   assert_borders_intact();
}

void test_line_is_bresenham_and_tagged(void)
{
   int i;
   canvas_line(&s_cv, 0, 0, 5, 5, 6);
   TEST_ASSERT_EQUAL_INT(6, count_index(6));
   for (i = 0; i <= 5; i++)
   {
      TEST_ASSERT_EQUAL_HEX8(6, px(i, i));
      TEST_ASSERT_EQUAL_HEX8(CANVAS_TAG_LINE, tg(i, i));
   }
}

void test_line_crossing_the_canvas_is_clipped(void)
{
   canvas_line(&s_cv, -8, 3, W + 8, 3, 6);
   TEST_ASSERT_EQUAL_INT(W, count_index(6));
   assert_borders_intact();
}

void test_absurd_lines_write_nothing_outside(void)
{
   canvas_line(&s_cv, -100, -100, -50, -1, 6);
   TEST_ASSERT_EQUAL_INT(0, count_index(6));
   canvas_line(&s_cv, INT32_MIN / 2, 0, INT32_MAX / 2, 0, 6);
   canvas_line(&s_cv, INT32_MIN, INT32_MIN, INT32_MAX, INT32_MAX, 6);
   assert_borders_intact();
}

void test_rect_outline_is_inclusive(void)
{
   canvas_rect(&s_cv, 1, 1, 4, 3, 8);
   TEST_ASSERT_EQUAL_INT(10, count_index(8));
   TEST_ASSERT_EQUAL_HEX8(8, px(4, 3));
   TEST_ASSERT_EQUAL_HEX8(0, px(2, 2));
}

void test_rectfill_clips_all_four_edges(void)
{
   canvas_rectfill(&s_cv, -3, -3, W + 3, H + 3, 2);
   TEST_ASSERT_EQUAL_INT(W * H, count_index(2));
   assert_borders_intact();
}

void test_clip_rect_limits_every_primitive(void)
{
   canvas_set_clip(&s_cv, 4, 4, 8, 8);
   canvas_fill(&s_cv, 1);
   TEST_ASSERT_EQUAL_INT(16, count_index(1));
   TEST_ASSERT_EQUAL_HEX8(CANVAS_TAG_EXACT, tg(4, 4));
   canvas_rectfill(&s_cv, 0, 0, W - 1, H - 1, 3);
   TEST_ASSERT_EQUAL_INT(16, count_index(3));
   TEST_ASSERT_EQUAL_HEX8(CANVAS_TAG_EXACT, tg(7, 7));
   canvas_line(&s_cv, 0, 0, W - 1, H - 1, 6);
   TEST_ASSERT_EQUAL_INT(3, count_index(6));
   TEST_ASSERT_EQUAL_HEX8(CANVAS_TAG_LINE, tg(6, 4));
   TEST_ASSERT_EQUAL_HEX8(CANVAS_TAG_EXACT, tg(0, 0));
   canvas_reset_clip(&s_cv);
   TEST_ASSERT_EQUAL_INT32(W, s_cv.clip.x1);
}

void test_sub_clip_limits_hline_vline_putpixel_and_rect(void)
{
   canvas_set_clip(&s_cv, 4, 4, 8, 8);

   /* hline: spans all four edges' worth of overshoot in x; rows outside skipped */
   canvas_hline(&s_cv, -5, W + 5, 5, 7);
   TEST_ASSERT_EQUAL_INT(4, count_index(7));
   TEST_ASSERT_EQUAL_HEX8(7, px(4, 5));
   TEST_ASSERT_EQUAL_HEX8(7, px(7, 5));
   TEST_ASSERT_EQUAL_HEX8(0, px(3, 5));
   TEST_ASSERT_EQUAL_HEX8(0, px(8, 5));
   canvas_hline(&s_cv, -5, W + 5, 3, 7);
   canvas_hline(&s_cv, -5, W + 5, 8, 7);
   TEST_ASSERT_EQUAL_INT(4, count_index(7));

   /* vline: same, in y */
   canvas_vline(&s_cv, 6, -10, H + 10, 4);
   TEST_ASSERT_EQUAL_INT(4, count_index(4));
   TEST_ASSERT_EQUAL_HEX8(4, px(6, 4));
   TEST_ASSERT_EQUAL_HEX8(4, px(6, 7));
   TEST_ASSERT_EQUAL_HEX8(0, px(6, 3));
   TEST_ASSERT_EQUAL_HEX8(0, px(6, 8));
   canvas_vline(&s_cv, 3, -10, H + 10, 4);
   canvas_vline(&s_cv, 8, -10, H + 10, 4);
   TEST_ASSERT_EQUAL_INT(4, count_index(4));

   /* putpixel: just outside each edge is dropped, the clip corners are kept */
   canvas_putpixel(&s_cv, 3, 5, 9);
   canvas_putpixel(&s_cv, 8, 5, 9);
   canvas_putpixel(&s_cv, 5, 3, 9);
   canvas_putpixel(&s_cv, 5, 8, 9);
   TEST_ASSERT_EQUAL_INT(0, count_index(9));
   canvas_putpixel(&s_cv, 4, 4, 9);
   canvas_putpixel(&s_cv, 7, 7, 9);
   TEST_ASSERT_EQUAL_INT(2, count_index(9));

   /* rect partly outside: top and left edges are clipped away, bottom (y=6,
      x 4..6) and right (x=6, y 4..6) remain and share the corner (6,6) */
   canvas_rect(&s_cv, 2, 2, 6, 6, 8);
   TEST_ASSERT_EQUAL_INT(5, count_index(8));
   TEST_ASSERT_EQUAL_HEX8(8, px(4, 6));
   TEST_ASSERT_EQUAL_HEX8(8, px(6, 6));
   TEST_ASSERT_EQUAL_HEX8(8, px(6, 4));
   TEST_ASSERT_EQUAL_HEX8(0, px(3, 6));
   TEST_ASSERT_EQUAL_HEX8(0, px(6, 3));

   assert_borders_intact();
}

void test_set_clip_is_clamped_to_the_buffer(void)
{
   canvas_set_clip(&s_cv, -10, -10, W + 10, H + 10);
   TEST_ASSERT_EQUAL_INT32(0, s_cv.clip.x0);
   TEST_ASSERT_EQUAL_INT32(0, s_cv.clip.y0);
   TEST_ASSERT_EQUAL_INT32(W, s_cv.clip.x1);
   TEST_ASSERT_EQUAL_INT32(H, s_cv.clip.y1);
   canvas_set_clip(&s_cv, 10, 10, 2, 2);
   TEST_ASSERT_EQUAL_INT32(s_cv.clip.x0, s_cv.clip.x1);
   canvas_fill(&s_cv, 4);
   TEST_ASSERT_EQUAL_INT(0, count_index(4));
}

void test_create_rejects_bad_sizes(void)
{
   DS1_CANVAS cv;
   TEST_ASSERT_EQUAL_INT(0, canvas_create(&cv, 0, 5, 0));
   TEST_ASSERT_EQUAL_INT(0, canvas_create(&cv, 5, -1, 0));
   TEST_ASSERT_NULL(cv.pixels);
}

static size_t slurp(const char *path, uint8_t *buf, size_t cap)
{
   FILE  *f = fopen(path, "rb");
   size_t n;

   if (f == NULL)
      return 0;
   n = fread(buf, 1, cap, f);
   fclose(f);
   return n;
}

/* The banded headless render streams the dump band by band: the file must be
   byte for byte the one canvas_write_dump writes for the whole canvas, tags
   included, whatever the band height (the last band is short). */
void test_streamed_dump_equals_the_one_shot_dump(void)
{
   enum { CW = 5, CH = 7 };
   static uint8_t whole[17 + 2 * CW * CH + 8], streamed[17 + 2 * CW * CH + 8];
   DS1_CANVAS cv, band;
   DS1_CANVAS_DUMP d;
   int32_t y, bh;
   size_t n1, n2;

   TEST_ASSERT_EQUAL_INT(1, canvas_create(&cv, CW, CH, 1));
   for (y = 0; y < CH * CW; y++)
   {
      cv.pixels[y] = (uint8_t) (y * 7 + 1);
      cv.tags[y] = (uint8_t) (y % 3);
   }
   TEST_ASSERT_EQUAL_INT(1, canvas_write_dump(&cv, "test_render_canvas_whole.bin"));
   for (bh = 1; bh <= CH + 1; bh++)
   {
      TEST_ASSERT_EQUAL_INT(1, canvas_dump_begin(&d, "test_render_canvas_streamed.bin", CW, CH, 1));
      for (y = 0; y < CH; y += bh)
      {
         int32_t rows = (y + bh <= CH) ? bh : CH - y;

         canvas_init_view(&band, cv.pixels + y * cv.stride, cv.tags + y * cv.stride,
                          CW, rows, cv.stride);
         TEST_ASSERT_EQUAL_INT(1, canvas_dump_band(&d, &band));
      }
      TEST_ASSERT_EQUAL_INT(1, canvas_dump_end(&d));
      n1 = slurp("test_render_canvas_whole.bin", whole, sizeof(whole));
      n2 = slurp("test_render_canvas_streamed.bin", streamed, sizeof(streamed));
      TEST_ASSERT_EQUAL_size_t(17 + 2 * CW * CH, n1);
      TEST_ASSERT_EQUAL_size_t(n1, n2);
      TEST_ASSERT_EQUAL_MEMORY(whole, streamed, n1);
   }
   remove("test_render_canvas_streamed.bin");
   /* too few rows: not a complete dump */
   TEST_ASSERT_EQUAL_INT(1, canvas_dump_begin(&d, "test_render_canvas_streamed.bin", CW, CH, 1));
   canvas_init_view(&band, cv.pixels, cv.tags, CW, 2, cv.stride);
   TEST_ASSERT_EQUAL_INT(1, canvas_dump_band(&d, &band));
   TEST_ASSERT_EQUAL_INT(0, canvas_dump_end(&d));
   /* a failed dump leaves neither the file nor the temp file behind */
   TEST_ASSERT_EQUAL_size_t(0, slurp("test_render_canvas_streamed.bin.tags.tmp", whole, 1));
   TEST_ASSERT_EQUAL_size_t(0, slurp("test_render_canvas_streamed.bin", whole, 1));

   /* a band of the wrong width fails the dump, and end() cleans up */
   TEST_ASSERT_EQUAL_INT(1, canvas_dump_begin(&d, "test_render_canvas_streamed.bin", CW, CH, 1));
   canvas_init_view(&band, cv.pixels, cv.tags, CW - 1, 2, cv.stride);
   TEST_ASSERT_EQUAL_INT(0, canvas_dump_band(&d, &band));
   TEST_ASSERT_EQUAL_INT(0, canvas_dump_end(&d));
   TEST_ASSERT_EQUAL_size_t(0, slurp("test_render_canvas_streamed.bin", whole, 1));
   TEST_ASSERT_EQUAL_size_t(0, slurp("test_render_canvas_streamed.bin.tags.tmp", whole, 1));

   /* the caller's own failure: abort removes everything */
   TEST_ASSERT_EQUAL_INT(1, canvas_dump_begin(&d, "test_render_canvas_streamed.bin", CW, CH, 1));
   canvas_dump_abort(&d);
   TEST_ASSERT_EQUAL_size_t(0, slurp("test_render_canvas_streamed.bin", whole, 1));
   TEST_ASSERT_EQUAL_size_t(0, slurp("test_render_canvas_streamed.bin.tags.tmp", whole, 1));

   /* a file already at the path survives a failed dump */
   {
      FILE *k = fopen("test_render_canvas_streamed.bin", "wb");

      TEST_ASSERT_NOT_NULL(k);
      fwrite("keep", 1, 4, k);
      fclose(k);
      TEST_ASSERT_EQUAL_INT(1, canvas_dump_begin(&d, "test_render_canvas_streamed.bin", CW, CH, 1));
      TEST_ASSERT_EQUAL_INT(0, canvas_dump_end(&d));               /* no rows */
      TEST_ASSERT_EQUAL_size_t(4, slurp("test_render_canvas_streamed.bin", whole, sizeof(whole)));
      TEST_ASSERT_EQUAL_MEMORY("keep", whole, 4);
      TEST_ASSERT_EQUAL_INT(1, canvas_dump_begin(&d, "test_render_canvas_streamed.bin", CW, CH, 1));
      canvas_dump_abort(&d);
      TEST_ASSERT_EQUAL_size_t(4, slurp("test_render_canvas_streamed.bin", whole, sizeof(whole)));
      remove("test_render_canvas_streamed.bin");
   }

   /* a path that cannot be created */
   TEST_ASSERT_EQUAL_INT(0, canvas_dump_begin(&d, "no_such_dir_ds1edit/x.idx", CW, CH, 1));
   TEST_ASSERT_EQUAL_size_t(0, slurp("no_such_dir_ds1edit/x.idx", whole, 1));
   remove("test_render_canvas_whole.bin");
   canvas_destroy(&cv);
}

void test_dump_round_trips_header_indices_and_tags(void)
{
   DS1_CANVAS cv;
   uint8_t    got[17 + 6 + 6];
   FILE      *f;
   size_t     n;

   TEST_ASSERT_EQUAL_INT(1, canvas_create(&cv, 3, 2, 1));
   canvas_putpixel(&cv, 2, 1, 77);
   canvas_line(&cv, 0, 0, 0, 0, 5);
   TEST_ASSERT_EQUAL_INT(1, canvas_write_dump(&cv, "test_render_canvas_dump.bin"));
   canvas_destroy(&cv);

   f = fopen("test_render_canvas_dump.bin", "rb");
   TEST_ASSERT_NOT_NULL(f);
   n = fread(got, 1, sizeof(got), f);
   fclose(f);
   remove("test_render_canvas_dump.bin");

   TEST_ASSERT_EQUAL_size_t(sizeof(got), n);
   TEST_ASSERT_EQUAL_MEMORY("DS1IDX1", got, 8);
   TEST_ASSERT_EQUAL_HEX8(3, got[8]);
   TEST_ASSERT_EQUAL_HEX8(0, got[9]);
   TEST_ASSERT_EQUAL_HEX8(2, got[12]);
   TEST_ASSERT_EQUAL_HEX8(1, got[16]);
   TEST_ASSERT_EQUAL_HEX8(5, got[17 + 0]);          /* (0,0) index */
   TEST_ASSERT_EQUAL_HEX8(77, got[17 + 5]);         /* (2,1) index */
   TEST_ASSERT_EQUAL_HEX8(CANVAS_TAG_LINE, got[23 + 0]);
   TEST_ASSERT_EQUAL_HEX8(CANVAS_TAG_EXACT, got[23 + 5]);
}

static int canvas_fail_rename(const char *from, const char *to)
{
   (void) from;
   (void) to;
   return -1;
}

static long canvas_file_size(const char *path)
{
   FILE *f = fopen(path, "rb");
   long  n;

   if (f == NULL)
      return -1;
   fseek(f, 0, SEEK_END);
   n = ftell(f);
   fclose(f);
   return n;
}

/* Both dump writers publish by one move: when it fails (injected) the file
   already at the path keeps its bytes and the complete dump is kept as
   <path>.ds1part. A write that fails leaves only the old file. */
void test_dump_writers_never_truncate_or_lose_an_output(void)
{
   static const DS1_SAVE_IO broken_move = { NULL, NULL, NULL, NULL, canvas_fail_rename, NULL };
   static const char original[] = "USER DATA";
   const long whole = 17 + 2 * 6 * 4;              /* header + indices + tags */
   DS1_CANVAS cv;
   DS1_CANVAS_DUMP d;
   FILE *f;
   int i;

   TEST_ASSERT_EQUAL_INT(1, canvas_create(&cv, 6, 4, 1));
   canvas_fill(&cv, 7);
   for (i = 0; i < 2; i++)
   {
      f = fopen("test_render_canvas_keep.idx", "wb");
      TEST_ASSERT_NOT_NULL(f);
      fwrite(original, 1, sizeof(original), f);
      fclose(f);
      file_replace_set_io(&broken_move);
      if (i == 0)
         TEST_ASSERT_EQUAL_INT(0, canvas_write_dump(&cv, "test_render_canvas_keep.idx"));
      else
      {
         TEST_ASSERT_EQUAL_INT(1, canvas_dump_begin(&d, "test_render_canvas_keep.idx", 6, 4, 1));
         TEST_ASSERT_EQUAL_INT(1, canvas_dump_band(&d, &cv));
         TEST_ASSERT_EQUAL_INT(0, canvas_dump_end(&d));
      }
      file_replace_set_io(NULL);
      TEST_ASSERT_EQUAL_INT((long) sizeof(original), canvas_file_size("test_render_canvas_keep.idx"));
      TEST_ASSERT_EQUAL_INT(whole, canvas_file_size("test_render_canvas_keep.idx.ds1part"));
      remove("test_render_canvas_keep.idx.ds1part");
   }
   /* a complete dump replaces it and leaves no part */
   TEST_ASSERT_EQUAL_INT(1, canvas_write_dump(&cv, "test_render_canvas_keep.idx"));
   TEST_ASSERT_EQUAL_INT(whole, canvas_file_size("test_render_canvas_keep.idx"));
   TEST_ASSERT_EQUAL_INT(-1, canvas_file_size("test_render_canvas_keep.idx.ds1part"));
   remove("test_render_canvas_keep.idx");
   /* a write that cannot happen creates nothing */
   TEST_ASSERT_EQUAL_INT(0, canvas_write_dump(&cv, "no_such_dir_ds1edit/k.idx"));
   TEST_ASSERT_EQUAL_INT(-1, canvas_file_size("no_such_dir_ds1edit/k.idx.ds1part"));
   canvas_destroy(&cv);
}

/* With the coverage planes the dump's flag byte is 3 and the cover and depth
   planes follow the tags; the streamed dump writes the same bytes. */
void test_coverage_planes_are_dumped_after_the_tags(void)
{
   enum { CW = 4, CH = 5 };
   static uint8_t whole[17 + 4 * CW * CH + 8], streamed[17 + 4 * CW * CH + 8];
   DS1_CANVAS cv, band;
   DS1_CANVAS_DUMP d;
   int32_t y, k;
   size_t n1, n2;

   TEST_ASSERT_EQUAL_INT(4, canvas_plane_count(CANVAS_PLANE_TAGS | CANVAS_PLANE_COVERAGE));
   TEST_ASSERT_EQUAL_INT(2, canvas_plane_count(CANVAS_PLANE_TAGS));
   TEST_ASSERT_EQUAL_INT(1, canvas_plane_count(0));
   TEST_ASSERT_EQUAL_INT(1, canvas_create(&cv, CW, CH, CANVAS_PLANE_TAGS | CANVAS_PLANE_COVERAGE));
   TEST_ASSERT_NOT_NULL(cv.cover);
   TEST_ASSERT_NOT_NULL(cv.depth);
   for (k = 0; k < CW * CH; k++)
   {
      cv.pixels[k] = (uint8_t) (k + 1);
      cv.tags[k] = (uint8_t) (k % 3);
      cv.cover[k] = (uint8_t) (k + 100);
      cv.depth[k] = (uint8_t) (k + 200);
   }
   TEST_ASSERT_EQUAL_INT(1, canvas_write_dump(&cv, "test_render_canvas_cov.bin"));
   n1 = slurp("test_render_canvas_cov.bin", whole, sizeof(whole));
   TEST_ASSERT_EQUAL_size_t(17 + 4 * CW * CH, n1);
   TEST_ASSERT_EQUAL_HEX8(3, whole[16]);
   TEST_ASSERT_EQUAL_HEX8(100, whole[17 + 2 * CW * CH]);
   TEST_ASSERT_EQUAL_HEX8(200, whole[17 + 3 * CW * CH]);

   TEST_ASSERT_EQUAL_INT(1, canvas_dump_begin(&d, "test_render_canvas_covs.bin", CW, CH,
                                              CANVAS_PLANE_TAGS | CANVAS_PLANE_COVERAGE));
   for (y = 0; y < CH; y += 2)
   {
      int32_t rows = (y + 2 <= CH) ? 2 : CH - y;

      canvas_init_view(&band, cv.pixels + y * cv.stride, cv.tags + y * cv.stride, CW, rows,
                       cv.stride);
      canvas_attach_coverage(&band, cv.cover + y * cv.stride, cv.depth + y * cv.stride);
      TEST_ASSERT_EQUAL_INT(1, canvas_dump_band(&d, &band));
   }
   TEST_ASSERT_EQUAL_INT(1, canvas_dump_end(&d));
   n2 = slurp("test_render_canvas_covs.bin", streamed, sizeof(streamed));
   TEST_ASSERT_EQUAL_size_t(n1, n2);
   TEST_ASSERT_EQUAL_MEMORY(whole, streamed, n1);
   TEST_ASSERT_EQUAL_size_t(0, slurp("test_render_canvas_covs.bin.cover.tmp", whole, 1));
   TEST_ASSERT_EQUAL_size_t(0, slurp("test_render_canvas_covs.bin.depth.tmp", whole, 1));

   /* a band without the planes fails a coverage dump */
   TEST_ASSERT_EQUAL_INT(1, canvas_dump_begin(&d, "test_render_canvas_covs.bin", CW, CH,
                                              CANVAS_PLANE_TAGS | CANVAS_PLANE_COVERAGE));
   canvas_init_view(&band, cv.pixels, cv.tags, CW, CH, cv.stride);
   TEST_ASSERT_EQUAL_INT(0, canvas_dump_band(&d, &band));
   canvas_dump_abort(&d);
   remove("test_render_canvas_cov.bin");
   remove("test_render_canvas_covs.bin");
   canvas_destroy(&cv);
}

int main(void)
{
   UNITY_BEGIN();
   RUN_TEST(test_fill_covers_the_canvas_and_nothing_else);
   RUN_TEST(test_putpixel_outside_is_ignored);
   RUN_TEST(test_hline_clips_left_and_right);
   RUN_TEST(test_hline_accepts_reversed_endpoints);
   RUN_TEST(test_vline_clips_top_and_bottom);
   RUN_TEST(test_line_is_bresenham_and_tagged);
   RUN_TEST(test_line_crossing_the_canvas_is_clipped);
   RUN_TEST(test_absurd_lines_write_nothing_outside);
   RUN_TEST(test_rect_outline_is_inclusive);
   RUN_TEST(test_rectfill_clips_all_four_edges);
   RUN_TEST(test_clip_rect_limits_every_primitive);
   RUN_TEST(test_sub_clip_limits_hline_vline_putpixel_and_rect);
   RUN_TEST(test_set_clip_is_clamped_to_the_buffer);
   RUN_TEST(test_create_rejects_bad_sizes);
   RUN_TEST(test_dump_round_trips_header_indices_and_tags);
   RUN_TEST(test_streamed_dump_equals_the_one_shot_dump);
   RUN_TEST(test_dump_writers_never_truncate_or_lose_an_output);
   RUN_TEST(test_coverage_planes_are_dumped_after_the_tags);
   return UNITY_END();
}
