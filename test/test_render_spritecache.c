/* The sprite cache (spritecache.c): build once per (key, zoom), hit after,
 * one copy per zoom level matching the reference decimation, placeholders,
 * once-per-asset failure logging, and clearing. */

#include <stdlib.h>
#include <string.h>

#include "unity/unity.h"
#include "render/spritecache.h"

static uint8_t s_px[16 * 8];
static DS1EDIT_INDEX_FRAME s_frame;

void setUp(void)
{
   int x, y;
   spritecache_clear();
   for (y = 0; y < 8; y++)
      for (x = 0; x < 16; x++)
         s_px[y * 16 + x] = (uint8_t) ((x + y * 16) % 250 + 1);
   memset(&s_frame, 0, sizeof(s_frame));
   s_frame.width = 16;
   s_frame.height = 8;
   s_frame.stride = 16;
   s_frame.pixels = s_px;
   s_frame.pixels_len = sizeof(s_px);
}

void tearDown(void) { spritecache_clear(); }

void test_get_builds_once_then_hits(void)
{
   SPRITECACHE_STATS st;
   const DS1_RLE *a = spritecache_get(s_px, &s_frame, SC_ZOOM_11);
   const DS1_RLE *b = spritecache_get(s_px, &s_frame, SC_ZOOM_11);

   TEST_ASSERT_NOT_NULL(a);
   TEST_ASSERT_EQUAL_PTR(a, b);
   spritecache_stats(&st);
   TEST_ASSERT_EQUAL_UINT32(1, st.builds);
   TEST_ASSERT_EQUAL_UINT32(1, st.hits);
   TEST_ASSERT_EQUAL_size_t(1, st.entries);
}

void test_each_zoom_is_its_own_copy(void)
{
   const DS1_RLE *a = spritecache_get(s_px, &s_frame, SC_ZOOM_11);
   const DS1_RLE *b = spritecache_get(s_px, &s_frame, SC_ZOOM_12);
   const DS1_RLE *c = spritecache_get(s_px, &s_frame, SC_ZOOM_21);

   TEST_ASSERT_TRUE(a != b && b != c && a != c);
   TEST_ASSERT_EQUAL_INT32(16, a->w);
   TEST_ASSERT_EQUAL_INT32(8, b->w);
   TEST_ASSERT_EQUAL_INT32(4, b->h);
   TEST_ASSERT_EQUAL_INT32(32, c->w);
}

void test_zoom_copy_matches_the_reference_decimation(void)
{
   uint8_t back[4 * 2];
   const DS1_RLE *r = spritecache_get(s_px, &s_frame, SC_ZOOM_14);
   int x, y;

   TEST_ASSERT_NOT_NULL(r);
   TEST_ASSERT_EQUAL_INT(1, rle_decode(r, back, 4));
   for (y = 0; y < 2; y++)
      for (x = 0; x < 4; x++)
         TEST_ASSERT_EQUAL_HEX8(s_px[(y * 8 / 2) * 16 + (x * 16 / 4)], back[y * 4 + x]);
}

void test_rebuilt_after_clear(void)
{
   SPRITECACHE_STATS st;
   spritecache_get(s_px, &s_frame, SC_ZOOM_11);
   spritecache_clear();
   spritecache_stats(&st);
   TEST_ASSERT_EQUAL_size_t(0, st.entries);
   TEST_ASSERT_NOT_NULL(spritecache_get(s_px, &s_frame, SC_ZOOM_11));
   spritecache_stats(&st);
   TEST_ASSERT_EQUAL_UINT32(1, st.builds);
}

void test_many_keys_survive_table_growth(void)
{
   static uint8_t keys[3000];
   const DS1_RLE *first = spritecache_get(&keys[0], &s_frame, SC_ZOOM_11);
   int i;

   for (i = 1; i < 3000; i++)
      TEST_ASSERT_NOT_NULL(spritecache_get(&keys[i], &s_frame, SC_ZOOM_11));
   TEST_ASSERT_EQUAL_PTR(first, spritecache_get(&keys[0], &s_frame, SC_ZOOM_11));
}

void test_invalid_inputs_return_null(void)
{
   TEST_ASSERT_NULL(spritecache_get(NULL, &s_frame, SC_ZOOM_11));
   TEST_ASSERT_NULL(spritecache_get(s_px, NULL, SC_ZOOM_11));
   TEST_ASSERT_NULL(spritecache_get(s_px, &s_frame, SC_ZOOM_MAX));
   s_frame.width = 8;
   s_frame.height = 8;
   TEST_ASSERT_NULL(spritecache_get(s_px, &s_frame, SC_ZOOM_116));  /* decimates to 0x0 */
}

void test_placeholder_is_a_filled_box_and_reused(void)
{
   uint8_t back[4 * 2];
   const DS1_RLE *p = spritecache_placeholder(3, 2, 200);
   int i;

   TEST_ASSERT_NOT_NULL(p);
   TEST_ASSERT_EQUAL_PTR(p, spritecache_placeholder(3, 2, 200));
   TEST_ASSERT_EQUAL_INT(1, rle_decode(p, back, 3));
   for (i = 0; i < 6; i++)
      TEST_ASSERT_EQUAL_HEX8(200, back[i]);
   TEST_ASSERT_NULL(spritecache_placeholder(0, 2, 200));
   TEST_ASSERT_NULL(spritecache_placeholder(3, 2, 0));    /* index 0 would be invisible */
}

void test_failures_are_logged_once_per_key(void)
{
   int a, b;
   SPRITECACHE_STATS st;

   TEST_ASSERT_EQUAL_INT(1, spritecache_log_failure_once(&a, "test sprite a"));
   TEST_ASSERT_EQUAL_INT(0, spritecache_log_failure_once(&a, "test sprite a"));
   TEST_ASSERT_EQUAL_INT(1, spritecache_log_failure_once(&b, "test sprite b"));
   spritecache_stats(&st);
   TEST_ASSERT_EQUAL_UINT32(2, st.failures_logged);
}

void test_opaque_is_a_separate_entry_without_skip_runs(void)
{
   uint8_t back[4 * 2];
   uint8_t z[4 * 2] = { 0, 5, 0, 7, 9, 0, 0, 1 };
   DS1EDIT_INDEX_FRAME f;
   SPRITECACHE_STATS st;
   const DS1_RLE *n, *o;
   int i;

   memset(&f, 0, sizeof(f));
   f.width = 4; f.height = 2; f.stride = 4; f.pixels = z; f.pixels_len = sizeof(z);
   n = spritecache_get(z, &f, SC_ZOOM_11);
   o = spritecache_get_opaque(z, &f, SC_ZOOM_11);
   TEST_ASSERT_NOT_NULL(n);
   TEST_ASSERT_NOT_NULL(o);
   TEST_ASSERT_TRUE(n != o);
   TEST_ASSERT_EQUAL_PTR(o, spritecache_get_opaque(z, &f, SC_ZOOM_11));
   TEST_ASSERT_EQUAL_PTR(n, spritecache_get(z, &f, SC_ZOOM_11));
   TEST_ASSERT_EQUAL_INT32(8, o->opaque_count);
   TEST_ASSERT_TRUE(n->opaque_count < 8);
   TEST_ASSERT_EQUAL_INT(1, rle_decode(o, back, 4));
   for (i = 0; i < 8; i++)
      TEST_ASSERT_EQUAL_HEX8(z[i], back[i]);
   spritecache_stats(&st);
   TEST_ASSERT_EQUAL_size_t(2, st.entries);
   TEST_ASSERT_EQUAL_UINT32(2, st.builds);
   TEST_ASSERT_EQUAL_UINT32(2, st.hits);
}

/* The masked opaque copy shares the opaque slot: find_opaque sees it, and a
   later spritecache_get_opaque returns the same copy. Zoom copies decimate the
   mask with the pixels. */
void test_masked_opaque_fills_the_opaque_slot(void)
{
   uint8_t z[4 * 2]    = { 0, 5, 0, 7, 9, 0, 0, 1 };
   uint8_t mask[4 * 2] = { 1, 1, 0, 0, 1, 1, 0, 0 };
   uint8_t back[4 * 2];
   uint8_t expect[4 * 2] = { 0, 5, 0, 0, 9, 0, 0, 0 };
   DS1EDIT_INDEX_FRAME f, m;
   const DS1_RLE *o, *h;

   memset(&f, 0, sizeof(f));
   f.width = 4; f.height = 2; f.stride = 4; f.pixels = z; f.pixels_len = sizeof(z);
   m = f;
   m.pixels = mask;
   TEST_ASSERT_NULL(spritecache_find_opaque(z, SC_ZOOM_11));
   o = spritecache_get_opaque_masked(z, &f, &m, SC_ZOOM_11);
   TEST_ASSERT_NOT_NULL(o);
   TEST_ASSERT_EQUAL_PTR(o, spritecache_find_opaque(z, SC_ZOOM_11));
   TEST_ASSERT_EQUAL_PTR(o, spritecache_get_opaque(z, &f, SC_ZOOM_11));
   TEST_ASSERT_EQUAL_INT32(4, o->opaque_count);
   TEST_ASSERT_EQUAL_INT(1, rle_decode(o, back, 4));
   TEST_ASSERT_EQUAL_HEX8_ARRAY(expect, back, 8);
   h = spritecache_get_opaque_masked(z, &f, &m, SC_ZOOM_12);   /* 2x1: (0,0) (2,0) */
   TEST_ASSERT_NOT_NULL(h);
   TEST_ASSERT_EQUAL_INT32(1, h->opaque_count);
   TEST_ASSERT_NULL(spritecache_find_opaque(NULL, SC_ZOOM_11));
}

/* SC_ZOOM_CENTRE (the parity gate's zoom-decimation switch): the source
   pixel under each destination pixel's centre, floor((k + 0.5) * N), and
   ceil(w / N - 0.5) pixels across; SC_ZOOM_LOW_X / _Y take the pixel one
   before on that axis. Each variant is its own cache entry; at 1:1 and 2:1
   the flag changes nothing and shares the entry. */
void test_centre_sampling_and_its_low_variants(void)
{
   static uint8_t px7[7 * 5];
   DS1EDIT_INDEX_FRAME f7;
   uint8_t back[4 * 2];
   const DS1_RLE *c, *lx, *lxy, *plain;
   int x, y;

   c = spritecache_get(s_px, &s_frame, SC_ZOOM_14 | SC_ZOOM_CENTRE);
   plain = spritecache_get(s_px, &s_frame, SC_ZOOM_14);
   TEST_ASSERT_NOT_NULL(c);
   TEST_ASSERT_TRUE(c != plain);
   TEST_ASSERT_EQUAL_INT(1, rle_decode(c, back, 4));
   for (y = 0; y < 2; y++)
      for (x = 0; x < 4; x++)
         TEST_ASSERT_EQUAL_HEX8(s_px[(4 * y + 2) * 16 + (4 * x + 2)], back[y * 4 + x]);
   lx = spritecache_get(s_px, &s_frame, SC_ZOOM_14 | SC_ZOOM_CENTRE | SC_ZOOM_LOW_X);
   lxy = spritecache_get(s_px, &s_frame,
                         SC_ZOOM_14 | SC_ZOOM_CENTRE | SC_ZOOM_LOW_X | SC_ZOOM_LOW_Y);
   TEST_ASSERT_TRUE((lx != c) && (lxy != lx));
   TEST_ASSERT_EQUAL_INT(1, rle_decode(lx, back, 4));
   TEST_ASSERT_EQUAL_HEX8(s_px[2 * 16 + 1], back[0]);
   TEST_ASSERT_EQUAL_INT(1, rle_decode(lxy, back, 4));
   TEST_ASSERT_EQUAL_HEX8(s_px[1 * 16 + 1], back[0]);
   /* the flag means nothing without a decimation */
   TEST_ASSERT_EQUAL_PTR(spritecache_get(s_px, &s_frame, SC_ZOOM_11),
                         spritecache_get(s_px, &s_frame, SC_ZOOM_11 | SC_ZOOM_CENTRE));

   /* odd sizes: 7 x 5 at 1:2 -> 3 x 2 (centres 1, 3, 5 and 1, 3) */
   for (x = 0; x < 35; x++)
      px7[x] = (uint8_t) (x + 1);
   memset(&f7, 0, sizeof(f7));
   f7.width = 7;
   f7.height = 5;
   f7.stride = 7;
   f7.pixels = px7;
   f7.pixels_len = sizeof(px7);
   c = spritecache_get(px7, &f7, SC_ZOOM_12 | SC_ZOOM_CENTRE);
   TEST_ASSERT_NOT_NULL(c);
   TEST_ASSERT_EQUAL_INT32(3, c->w);
   TEST_ASSERT_EQUAL_INT32(2, c->h);
   TEST_ASSERT_EQUAL_INT(1, rle_decode(c, back, 3));
   for (y = 0; y < 2; y++)
      for (x = 0; x < 3; x++)
         TEST_ASSERT_EQUAL_HEX8(px7[(2 * y + 1) * 7 + (2 * x + 1)], back[y * 3 + x]);
}

int main(void)
{
   UNITY_BEGIN();
   RUN_TEST(test_get_builds_once_then_hits);
   RUN_TEST(test_each_zoom_is_its_own_copy);
   RUN_TEST(test_zoom_copy_matches_the_reference_decimation);
   RUN_TEST(test_rebuilt_after_clear);
   RUN_TEST(test_many_keys_survive_table_growth);
   RUN_TEST(test_invalid_inputs_return_null);
   RUN_TEST(test_placeholder_is_a_filled_box_and_reused);
   RUN_TEST(test_failures_are_logged_once_per_key);
   RUN_TEST(test_opaque_is_a_separate_entry_without_skip_runs);
   RUN_TEST(test_masked_opaque_fills_the_opaque_slot);
   RUN_TEST(test_centre_sampling_and_its_low_variants);
   return UNITY_END();
}
