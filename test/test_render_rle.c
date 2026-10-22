/* Index frame -> game-style RLE, and the per-zoom copies (spritecache.c).
 *
 * The expected byte streams and decimations are written out by hand from the
 * format rules in canvas.h and the spec ("per-zoom RLE copies made by
 * nearest-pixel decimation (2:1 by pixel doubling)"). */

#include <stdlib.h>
#include <string.h>

#include "unity/unity.h"
#include "render/spritecache.h"

void setUp(void) {}
void tearDown(void) {}

static DS1EDIT_INDEX_FRAME frame_view(uint8_t *px, int32_t w, int32_t h, int32_t stride)
{
   DS1EDIT_INDEX_FRAME f;
   memset(&f, 0, sizeof(f));
   f.width = w;
   f.height = h;
   f.stride = stride;
   f.pixels = px;
   f.pixels_len = (size_t) stride * (size_t) h;
   return f;
}

void test_rle_mixed_row_bytes_and_round_trip(void)
{
   uint8_t row[8] = { 0, 0, 5, 6, 0, 7, 0, 0 };
   uint8_t expect[7] = { 2, 2, 5, 6, 1, 1, 7 };
   uint8_t back[8];
   DS1EDIT_INDEX_FRAME f = frame_view(row, 8, 1, 8);
   DS1_RLE r;

   TEST_ASSERT_EQUAL_INT(1, rle_encode(&f, &r));
   TEST_ASSERT_EQUAL_size_t(7, r.data_len);
   TEST_ASSERT_EQUAL_HEX8_ARRAY(expect, r.data, 7);
   TEST_ASSERT_EQUAL_UINT32(0, r.row[0]);
   TEST_ASSERT_EQUAL_UINT32(7, r.row[1]);
   TEST_ASSERT_EQUAL_INT32(3, r.opaque_count);
   memset(back, 0xEE, sizeof(back));
   TEST_ASSERT_EQUAL_INT(1, rle_decode(&r, back, 8));
   TEST_ASSERT_EQUAL_HEX8_ARRAY(row, back, 8);
   rle_free(&r);
}

void test_rle_long_runs_split_at_255(void)
{
   uint8_t *row = (uint8_t *) calloc(600, 1);
   uint8_t *back = (uint8_t *) malloc(600);
   DS1EDIT_INDEX_FRAME f;
   DS1_RLE r;

   memset(row + 300, 3, 300);
   f = frame_view(row, 600, 1, 600);
   TEST_ASSERT_EQUAL_INT(1, rle_encode(&f, &r));
   /* skip 300 = (255, 0) then (45, 255 px); then (0, 45 px) */
   TEST_ASSERT_EQUAL_size_t(2 + 2 + 255 + 2 + 45, r.data_len);
   TEST_ASSERT_EQUAL_HEX8(255, r.data[0]);
   TEST_ASSERT_EQUAL_HEX8(0, r.data[1]);
   TEST_ASSERT_EQUAL_HEX8(45, r.data[2]);
   TEST_ASSERT_EQUAL_HEX8(255, r.data[3]);
   TEST_ASSERT_EQUAL_HEX8(0, r.data[4 + 255]);
   TEST_ASSERT_EQUAL_HEX8(45, r.data[5 + 255]);
   TEST_ASSERT_EQUAL_INT(1, rle_decode(&r, back, 600));
   TEST_ASSERT_EQUAL_HEX8_ARRAY(row, back, 600);
   rle_free(&r);
   free(row);
   free(back);
}

void test_rle_transparent_rows_are_empty(void)
{
   uint8_t px[12] = { 0 };
   DS1EDIT_INDEX_FRAME f = frame_view(px, 4, 3, 4);
   DS1_RLE r;
   int y;

   TEST_ASSERT_EQUAL_INT(1, rle_encode(&f, &r));
   TEST_ASSERT_EQUAL_size_t(0, r.data_len);
   TEST_ASSERT_EQUAL_INT32(0, r.opaque_count);
   for (y = 0; y <= 3; y++)
      TEST_ASSERT_EQUAL_UINT32(0, r.row[y]);
   rle_free(&r);
}

void test_rle_respects_stride(void)
{
   /* width 4, stride 10: the padding holds garbage that must not leak in */
   uint8_t px[20] = { 1, 0, 2, 3, 9, 9, 9, 9, 9, 9,
                      0, 4, 0, 5, 9, 9, 9, 9, 9, 9 };
   uint8_t expect[8] = { 1, 0, 2, 3, 0, 4, 0, 5 };
   uint8_t back[8];
   DS1EDIT_INDEX_FRAME f = frame_view(px, 4, 2, 10);
   DS1_RLE r;

   TEST_ASSERT_EQUAL_INT(1, rle_encode(&f, &r));
   TEST_ASSERT_EQUAL_INT(1, rle_decode(&r, back, 4));
   TEST_ASSERT_EQUAL_HEX8_ARRAY(expect, back, 8);
   rle_free(&r);
}

void test_rle_rejects_bad_frames(void)
{
   uint8_t px[4] = { 1, 2, 3, 4 };
   DS1EDIT_INDEX_FRAME f = frame_view(px, 4, 1, 4);
   DS1_RLE r;

   TEST_ASSERT_EQUAL_INT(0, rle_encode(NULL, &r));
   f.width = 0;
   TEST_ASSERT_EQUAL_INT(0, rle_encode(&f, &r));
   f.width = 4;
   f.stride = 3;
   TEST_ASSERT_EQUAL_INT(0, rle_encode(&f, &r));
   f.stride = 4;
   f.pixels = NULL;
   TEST_ASSERT_EQUAL_INT(0, rle_encode(&f, &r));
}

void test_short_pixels_len_is_rejected(void)
{
   uint8_t px[16] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 1, 2, 3, 4, 5, 6, 7 };
   DS1EDIT_INDEX_FRAME f = frame_view(px, 4, 4, 4), z;
   DS1_RLE r;

   /* needs stride * (h - 1) + w = 16; 15 is one short */
   f.pixels_len = 15;
   TEST_ASSERT_EQUAL_INT(0, rle_encode(&f, &r));
   TEST_ASSERT_EQUAL_INT(0, rle_encode_opaque(&f, &r));
   TEST_ASSERT_EQUAL_INT(0, sc_zoom_frame(&f, SC_ZOOM_11, &z));
   TEST_ASSERT_NULL(z.pixels);
   TEST_ASSERT_EQUAL_INT(0, sc_zoom_frame(&f, SC_ZOOM_14, &z));
   TEST_ASSERT_NULL(z.pixels);
   /* the last row need not include its stride padding */
   f.pixels_len = 16;
   TEST_ASSERT_EQUAL_INT(1, rle_encode(&f, &r));
   rle_free(&r);
}

/* Opaque variant: index 0 is an ordinary copy pixel (the game draws isometric
   floor blocks opaque, index 0 included). */
void test_rle_opaque_keeps_index_zero_as_copy_pixels(void)
{
   uint8_t row[8] = { 0, 0, 5, 6, 0, 7, 0, 0 };
   uint8_t expect[10] = { 0, 8, 0, 0, 5, 6, 0, 7, 0, 0 };
   uint8_t back[8];
   DS1EDIT_INDEX_FRAME f = frame_view(row, 8, 1, 8);
   DS1_RLE r;

   TEST_ASSERT_EQUAL_INT(1, rle_encode_opaque(&f, &r));
   TEST_ASSERT_EQUAL_size_t(10, r.data_len);
   TEST_ASSERT_EQUAL_HEX8_ARRAY(expect, r.data, 10);
   TEST_ASSERT_EQUAL_UINT32(0, r.row[0]);
   TEST_ASSERT_EQUAL_UINT32(10, r.row[1]);
   TEST_ASSERT_EQUAL_INT32(8, r.opaque_count);
   memset(back, 0xEE, sizeof(back));
   TEST_ASSERT_EQUAL_INT(1, rle_decode(&r, back, 8));
   TEST_ASSERT_EQUAL_HEX8_ARRAY(row, back, 8);
   rle_free(&r);
}

void test_rle_opaque_all_zero_frame_is_fully_counted(void)
{
   uint8_t px[12] = { 0 };
   uint8_t back[12];
   DS1EDIT_INDEX_FRAME f = frame_view(px, 4, 3, 4);
   DS1_RLE r;

   TEST_ASSERT_EQUAL_INT(1, rle_encode_opaque(&f, &r));
   TEST_ASSERT_EQUAL_INT32(12, r.opaque_count);
   TEST_ASSERT_EQUAL_size_t(3 * (2 + 4), r.data_len);
   memset(back, 0xEE, sizeof(back));
   TEST_ASSERT_EQUAL_INT(1, rle_decode(&r, back, 4));
   TEST_ASSERT_EQUAL_HEX8_ARRAY(px, back, 12);
   rle_free(&r);
}

void test_rle_opaque_long_row_splits_at_255(void)
{
   uint8_t *row = (uint8_t *) calloc(600, 1);
   uint8_t *back = (uint8_t *) malloc(600);
   DS1EDIT_INDEX_FRAME f = frame_view(row, 600, 1, 600);
   DS1_RLE r;

   TEST_ASSERT_EQUAL_INT(1, rle_encode_opaque(&f, &r));
   /* 255 + 255 + 90 pixels, each with a (0, n) header */
   TEST_ASSERT_EQUAL_size_t(3 * 2 + 600, r.data_len);
   TEST_ASSERT_EQUAL_INT32(600, r.opaque_count);
   TEST_ASSERT_EQUAL_INT(1, rle_decode(&r, back, 600));
   TEST_ASSERT_EQUAL_HEX8_ARRAY(row, back, 600);
   rle_free(&r);
   free(row);
   free(back);
}

void test_zoom_ratios(void)
{
   int mul, div;
   TEST_ASSERT_EQUAL_INT(1, sc_zoom_ratio(SC_ZOOM_21, &mul, &div));
   TEST_ASSERT_EQUAL_INT(2, mul);
   TEST_ASSERT_EQUAL_INT(1, div);
   TEST_ASSERT_EQUAL_INT(1, sc_zoom_ratio(SC_ZOOM_116, &mul, &div));
   TEST_ASSERT_EQUAL_INT(1, mul);
   TEST_ASSERT_EQUAL_INT(16, div);
   TEST_ASSERT_EQUAL_INT(0, sc_zoom_ratio(SC_ZOOM_MAX, &mul, &div));
   TEST_ASSERT_EQUAL_INT(0, sc_zoom_ratio(-1, &mul, &div));
}

void test_zoom_11_is_a_copy(void)
{
   uint8_t px[6] = { 1, 2, 3, 4, 5, 6 };
   DS1EDIT_INDEX_FRAME f = frame_view(px, 3, 2, 3), z;

   TEST_ASSERT_EQUAL_INT(1, sc_zoom_frame(&f, SC_ZOOM_11, &z));
   TEST_ASSERT_EQUAL_INT32(3, z.width);
   TEST_ASSERT_EQUAL_INT32(2, z.height);
   TEST_ASSERT_EQUAL_HEX8_ARRAY(px, z.pixels, 6);
   TEST_ASSERT_TRUE(z.pixels != px);
   free(z.pixels);
}

void test_zoom_21_doubles_pixels(void)
{
   uint8_t px[2] = { 1, 2 };
   uint8_t expect[8] = { 1, 1, 2, 2, 1, 1, 2, 2 };
   DS1EDIT_INDEX_FRAME f = frame_view(px, 2, 1, 2), z;

   TEST_ASSERT_EQUAL_INT(1, sc_zoom_frame(&f, SC_ZOOM_21, &z));
   TEST_ASSERT_EQUAL_INT32(4, z.width);
   TEST_ASSERT_EQUAL_INT32(2, z.height);
   TEST_ASSERT_EQUAL_HEX8_ARRAY(expect, z.pixels, 8);
   free(z.pixels);
}

void test_zoom_out_levels_match_reference_decimation(void)
{
   static const int zooms[4] = { SC_ZOOM_12, SC_ZOOM_14, SC_ZOOM_18, SC_ZOOM_116 };
   static uint8_t px[160 * 80];
   DS1EDIT_INDEX_FRAME f = frame_view(px, 160, 80, 160), z;
   int i, x, y, mul, div;

   for (y = 0; y < 80; y++)
      for (x = 0; x < 160; x++)
         px[y * 160 + x] = (uint8_t) (((x * 7 + y * 13) % 255) + 1);

   for (i = 0; i < 4; i++)
   {
      TEST_ASSERT_EQUAL_INT(1, sc_zoom_ratio(zooms[i], &mul, &div));
      TEST_ASSERT_EQUAL_INT(1, sc_zoom_frame(&f, zooms[i], &z));
      TEST_ASSERT_EQUAL_INT32(160 / div, z.width);
      TEST_ASSERT_EQUAL_INT32(80 / div, z.height);
      for (y = 0; y < z.height; y++)
         for (x = 0; x < z.width; x++)
            TEST_ASSERT_EQUAL_HEX8(px[(y * 80 / z.height) * 160 + (x * 160 / z.width)],
                                   z.pixels[y * z.width + x]);
      free(z.pixels);
   }
}

void test_zoom_that_decimates_to_nothing_is_refused(void)
{
   uint8_t px[64] = { 1 };
   DS1EDIT_INDEX_FRAME f = frame_view(px, 8, 8, 8), z;
   TEST_ASSERT_EQUAL_INT(0, sc_zoom_frame(&f, SC_ZOOM_116, &z));
   TEST_ASSERT_NULL(z.pixels);
}

void test_zoom_scales_origin_with_floor_division(void)
{
   uint8_t px[16] = { 1 };
   DS1EDIT_INDEX_FRAME f = frame_view(px, 4, 4, 4), z;

   f.origin_x = -5;
   f.origin_y = 5;
   TEST_ASSERT_EQUAL_INT(1, sc_zoom_frame(&f, SC_ZOOM_12, &z));
   TEST_ASSERT_EQUAL_INT32(-3, z.origin_x);
   TEST_ASSERT_EQUAL_INT32(2, z.origin_y);
   free(z.pixels);
}

/* Masked opaque: every pixel the mask marks is a copy pixel, index 0
   included; everything else is skipped. For floor tiles, whose iso blocks the
   game writes opaque but whose box corners lie outside every block. */
void test_rle_masked_copies_marked_pixels_including_zero(void)
{
   uint8_t row[8]  = { 3, 0, 0, 6, 0, 7, 0, 4 };
   uint8_t mask[8] = { 0, 1, 1, 1, 0, 1, 1, 0 };
   uint8_t expect[10] = { 1, 3, 0, 0, 6, 1, 2, 7, 0 };
   DS1EDIT_INDEX_FRAME f = frame_view(row, 8, 1, 8), m = frame_view(mask, 8, 1, 8);
   DS1_RLE r;

   TEST_ASSERT_EQUAL_INT(1, rle_encode_masked(&f, &m, &r));
   TEST_ASSERT_EQUAL_size_t(9, r.data_len);
   TEST_ASSERT_EQUAL_HEX8_ARRAY(expect, r.data, 9);
   TEST_ASSERT_EQUAL_INT32(5, r.opaque_count);
   rle_free(&r);
}

void test_rle_masked_rejects_a_mask_of_another_size(void)
{
   uint8_t row[8] = { 0 }, mask[8] = { 1 };
   DS1EDIT_INDEX_FRAME f = frame_view(row, 8, 1, 8), m = frame_view(mask, 4, 2, 4);
   DS1_RLE r;

   TEST_ASSERT_EQUAL_INT(0, rle_encode_masked(&f, &m, &r));
   TEST_ASSERT_EQUAL_INT(0, rle_encode_masked(&f, NULL, &r));
}

int main(void)
{
   UNITY_BEGIN();
   RUN_TEST(test_rle_mixed_row_bytes_and_round_trip);
   RUN_TEST(test_rle_long_runs_split_at_255);
   RUN_TEST(test_rle_transparent_rows_are_empty);
   RUN_TEST(test_rle_respects_stride);
   RUN_TEST(test_rle_rejects_bad_frames);
   RUN_TEST(test_short_pixels_len_is_rejected);
   RUN_TEST(test_rle_opaque_keeps_index_zero_as_copy_pixels);
   RUN_TEST(test_rle_opaque_all_zero_frame_is_fully_counted);
   RUN_TEST(test_rle_opaque_long_row_splits_at_255);
   RUN_TEST(test_zoom_ratios);
   RUN_TEST(test_zoom_11_is_a_copy);
   RUN_TEST(test_zoom_21_doubles_pixels);
   RUN_TEST(test_zoom_out_levels_match_reference_decimation);
   RUN_TEST(test_zoom_that_decimates_to_nothing_is_refused);
   RUN_TEST(test_zoom_scales_origin_with_floor_division);
   RUN_TEST(test_rle_masked_copies_marked_pixels_including_zero);
   RUN_TEST(test_rle_masked_rejects_a_mask_of_another_size);
   return UNITY_END();
}
