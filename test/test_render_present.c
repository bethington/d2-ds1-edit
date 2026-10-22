/* Present (present.c): packing per pixel layout, palette table with index 0
 * forced to opaque black, expansion with positive and negative pitch, the
 * locked upload into a bitmap, the forced fallback with its one-time warning,
 * table rebuild on a palette (gamma) change, and pacing arithmetic. Memory
 * bitmaps only: no display. The video-bitmap path is covered by
 * test_render_present_display (Task 14). */

#include <stdint.h>
#include <string.h>

#include "unity/unity.h"
#include "structs.h"
#include "render/canvas.h"
#include "render/present.h"
#include "visual_test_support.h"

static RGBA_PALETTE s_pal;

void setUp(void)
{
   int i;
   TEST_ASSERT_EQUAL_INT(1, visual_allegro_init());
   present_reset();
   for (i = 0; i < 256; i++)
   {
      s_pal.colors[i].r = (uint8_t) i;
      s_pal.colors[i].g = (uint8_t) (255 - i);
      s_pal.colors[i].b = (uint8_t) (i * 3);
      s_pal.colors[i].a = (i == 0) ? 0 : 255;
   }
   s_pal.colors[0].r = 10;    /* index 0 must still come out black */
}

void tearDown(void) { present_reset(); }

void test_pack_follows_each_layout(void)
{
   TEST_ASSERT_EQUAL_HEX32(0xFF030201u, present_pack_rgb(PRESENT_ABGR, 1, 2, 3));
   TEST_ASSERT_EQUAL_HEX32(0xFF010203u, present_pack_rgb(PRESENT_ARGB, 1, 2, 3));
   TEST_ASSERT_EQUAL_HEX32(0x010203FFu, present_pack_rgb(PRESENT_RGBA, 1, 2, 3));
}

void test_table_forces_index_zero_to_opaque_black(void)
{
   uint32_t t[256];
   present_build_table(t, &s_pal, PRESENT_ABGR);
   TEST_ASSERT_EQUAL_HEX32(0xFF000000u, t[0]);
   TEST_ASSERT_EQUAL_HEX32(present_pack_rgb(PRESENT_ABGR, 5, 250, 15), t[5]);
}

void test_expand_handles_a_negative_pitch(void)
{
   uint8_t idx[2 * 3] = { 1, 2, 3, 4, 5, 6 };
   uint32_t out[3 * 2], t[256];
   DS1_CANVAS cv;
   int i;

   for (i = 0; i < 256; i++)
      t[i] = (uint32_t) i;
   canvas_init_view(&cv, idx, NULL, 2, 3, 2);
   /* bottom-up: row 0 of the image is the last row of the buffer */
   present_expand(&cv, t, (uint8_t *) (out + 4), -(int32_t) (2 * sizeof(uint32_t)), 2, 3);
   TEST_ASSERT_EQUAL_UINT32(1, out[4]);
   TEST_ASSERT_EQUAL_UINT32(2, out[5]);
   TEST_ASSERT_EQUAL_UINT32(3, out[2]);
   TEST_ASSERT_EQUAL_UINT32(6, out[1]);
}

static void assert_bitmap_shows(ALLEGRO_BITMAP *bmp, const DS1_CANVAS *cv, const RGBA_PALETTE *pal)
{
   ALLEGRO_LOCKED_REGION *lr = al_lock_bitmap(bmp, ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE,
                                              ALLEGRO_LOCK_READONLY);
   int32_t x, y;

   TEST_ASSERT_NOT_NULL(lr);
   for (y = 0; y < cv->h; y++)
      for (x = 0; x < cv->w; x++)
      {
         const uint8_t *p = (const uint8_t *) lr->data + (ptrdiff_t) y * lr->pitch + x * 4;
         uint8_t i = cv->pixels[y * cv->stride + x];
         TEST_ASSERT_EQUAL_HEX8(i ? pal->colors[i].r : 0, p[0]);
         TEST_ASSERT_EQUAL_HEX8(i ? pal->colors[i].g : 0, p[1]);
         TEST_ASSERT_EQUAL_HEX8(i ? pal->colors[i].b : 0, p[2]);
         TEST_ASSERT_EQUAL_HEX8(255, p[3]);
      }
   al_unlock_bitmap(bmp);
}

static void make_canvas(DS1_CANVAS *cv)
{
   int32_t x, y;
   TEST_ASSERT_EQUAL_INT(1, canvas_create(cv, 8, 4, 0));
   for (y = 0; y < 4; y++)
      for (x = 0; x < 8; x++)
         cv->pixels[y * 8 + x] = (uint8_t) (y * 8 + x);   /* includes index 0 */
}

void test_upload_into_a_memory_bitmap(void)
{
   DS1_CANVAS cv;
   ALLEGRO_BITMAP *bmp = al_create_bitmap(8, 4);

   make_canvas(&cv);
   TEST_ASSERT_EQUAL_INT(PRESENT_MEMORY_TARGET, present_canvas_to_bitmap(bmp, &cv, &s_pal));
   TEST_ASSERT_EQUAL_STRING("memory-target", present_last_path());
   assert_bitmap_shows(bmp, &cv, &s_pal);
   TEST_ASSERT_NULL(present_warning());          /* no display: not a slow path */
   canvas_destroy(&cv);
   al_destroy_bitmap(bmp);
}

void test_forced_fallback_draws_the_same_picture_and_warns(void)
{
   DS1_CANVAS cv;
   ALLEGRO_BITMAP *bmp = al_create_bitmap(8, 4);

   make_canvas(&cv);
   present_force_fallback(1);
   TEST_ASSERT_EQUAL_INT(PRESENT_FALLBACK, present_canvas_to_bitmap(bmp, &cv, &s_pal));
   TEST_ASSERT_EQUAL_STRING("fallback", present_last_path());
   assert_bitmap_shows(bmp, &cv, &s_pal);
   TEST_ASSERT_NOT_NULL(present_warning());
   TEST_ASSERT_NOT_NULL(strstr(present_warning(), "fallback"));
   canvas_destroy(&cv);
   al_destroy_bitmap(bmp);
}

void test_palette_change_rebuilds_the_table(void)
{
   DS1_CANVAS cv;
   ALLEGRO_BITMAP *bmp = al_create_bitmap(8, 4);

   make_canvas(&cv);
   present_canvas_to_bitmap(bmp, &cv, &s_pal);
   s_pal.colors[5].r = 99;                      /* what a gamma change does in place */
   present_canvas_to_bitmap(bmp, &cv, &s_pal);
   assert_bitmap_shows(bmp, &cv, &s_pal);
   canvas_destroy(&cv);
   al_destroy_bitmap(bmp);
}

void test_canvas_larger_than_the_bitmap_copies_the_overlap(void)
{
   DS1_CANVAS cv, small;
   ALLEGRO_BITMAP *bmp = al_create_bitmap(4, 2);

   make_canvas(&cv);
   TEST_ASSERT_EQUAL_INT(PRESENT_MEMORY_TARGET, present_canvas_to_bitmap(bmp, &cv, &s_pal));
   canvas_init_view(&small, cv.pixels, NULL, 4, 2, cv.stride);
   assert_bitmap_shows(bmp, &small, &s_pal);
   canvas_destroy(&cv);
   al_destroy_bitmap(bmp);
}

void test_bad_input_is_refused(void)
{
   DS1_CANVAS cv;
   make_canvas(&cv);
   TEST_ASSERT_EQUAL_INT(-1, present_canvas_to_bitmap(NULL, &cv, &s_pal));
   TEST_ASSERT_EQUAL_INT(-1, present_canvas_to_bitmap((ALLEGRO_BITMAP *) NULL, NULL, &s_pal));
   canvas_destroy(&cv);
}

/* This Unity build has double assertions disabled (UNITY_EXCLUDE_DOUBLE is
   the default), so compare by hand. */
static int near(double a, double b) { return (a - b < 1e-9) && (b - a < 1e-9); }

void test_pacing_schedules_every_period_and_resyncs_when_late(void)
{
   double next = 0.0;
   TEST_ASSERT_TRUE(near(0.0, present_pace_delay(10.0, &next, 0.02)));
   TEST_ASSERT_TRUE(near(10.02, next));
   TEST_ASSERT_TRUE(near(0.015, present_pace_delay(10.005, &next, 0.02)));
   TEST_ASSERT_TRUE(near(10.04, next));
   TEST_ASSERT_TRUE(near(0.0, present_pace_delay(11.0, &next, 0.02)));   /* fell behind */
   TEST_ASSERT_TRUE(near(11.02, next));
}

/* stride != w: the padding columns hold junk and must never be presented. */
static void make_padded(DS1_CANVAS *v, uint8_t *buf)
{
   int x, y;
   memset(buf, 0xEE, 9 * 3);
   for (y = 0; y < 3; y++)
      for (x = 0; x < 5; x++)
         buf[y * 9 + x] = (uint8_t) (1 + y * 5 + x);
   canvas_init_view(v, buf, NULL, 5, 3, 9);
}

void test_expand_reads_rows_by_stride(void)
{
   uint8_t buf[9 * 3];
   uint32_t out[5 * 3], t[256];
   DS1_CANVAS v;
   int i;

   for (i = 0; i < 256; i++)
      t[i] = (uint32_t) i;
   make_padded(&v, buf);
   present_expand(&v, t, (uint8_t *) out, 5 * sizeof(uint32_t), 5, 3);
   for (i = 0; i < 15; i++)
      TEST_ASSERT_EQUAL_UINT32((uint32_t) (i + 1), out[i]);
}

void test_upload_with_stride_and_a_larger_bitmap(void)
{
   uint8_t buf[9 * 3];
   DS1_CANVAS v;
   ALLEGRO_BITMAP *bmp = al_create_bitmap(7, 5);   /* larger than the 5x3 canvas */
   ALLEGRO_LOCKED_REGION *lr;
   int x, y;

   make_padded(&v, buf);
   al_set_target_bitmap(bmp);
   al_clear_to_color(al_map_rgb(255, 0, 255));
   TEST_ASSERT_EQUAL_INT(PRESENT_MEMORY_TARGET, present_canvas_to_bitmap(bmp, &v, &s_pal));
   lr = al_lock_bitmap(bmp, ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE, ALLEGRO_LOCK_READONLY);
   TEST_ASSERT_NOT_NULL(lr);
   for (y = 0; y < 5; y++)
      for (x = 0; x < 7; x++)
      {
         const uint8_t *p = (const uint8_t *) lr->data + (ptrdiff_t) y * lr->pitch + x * 4;
         int in = (x < 5 && y < 3), i = in ? buf[y * 9 + x] : 0;
         TEST_ASSERT_EQUAL_HEX8(i ? s_pal.colors[i].r : 0, p[0]);
         TEST_ASSERT_EQUAL_HEX8(i ? s_pal.colors[i].g : 0, p[1]);
         TEST_ASSERT_EQUAL_HEX8(i ? s_pal.colors[i].b : 0, p[2]);
      }
   al_unlock_bitmap(bmp);
   al_destroy_bitmap(bmp);
}

void test_fallback_fills_the_rest_too(void)
{
   uint8_t buf[9 * 3];
   DS1_CANVAS v;
   ALLEGRO_BITMAP *bmp = al_create_bitmap(7, 5);
   ALLEGRO_COLOR c;
   uint8_t r, g, b;

   make_padded(&v, buf);
   al_set_target_bitmap(bmp);
   al_clear_to_color(al_map_rgb(255, 0, 255));
   present_force_fallback(1);
   TEST_ASSERT_EQUAL_INT(PRESENT_FALLBACK, present_canvas_to_bitmap(bmp, &v, &s_pal));
   c = al_get_pixel(bmp, 6, 4);
   al_unmap_rgb(c, &r, &g, &b);
   TEST_ASSERT_EQUAL_HEX8(0, r + g + b);
   c = al_get_pixel(bmp, 4, 2);
   al_unmap_rgb(c, &r, &g, &b);
   TEST_ASSERT_EQUAL_HEX8(s_pal.colors[15].r, r);
   al_destroy_bitmap(bmp);
}

int main(void)
{
   UNITY_BEGIN();
   RUN_TEST(test_pack_follows_each_layout);
   RUN_TEST(test_table_forces_index_zero_to_opaque_black);
   RUN_TEST(test_expand_handles_a_negative_pitch);
   RUN_TEST(test_upload_into_a_memory_bitmap);
   RUN_TEST(test_forced_fallback_draws_the_same_picture_and_warns);
   RUN_TEST(test_palette_change_rebuilds_the_table);
   RUN_TEST(test_canvas_larger_than_the_bitmap_copies_the_overlap);
   RUN_TEST(test_bad_input_is_refused);
   RUN_TEST(test_expand_reads_rows_by_stride);
   RUN_TEST(test_upload_with_stride_and_a_larger_bitmap);
   RUN_TEST(test_fallback_fills_the_rest_too);
   RUN_TEST(test_pacing_schedules_every_period_and_resyncs_when_late);
   return UNITY_END();
}
