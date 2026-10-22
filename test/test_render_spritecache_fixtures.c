/* Index frame -> RLE -> blit reproduces the index frame, for the authored
 * decoder fixtures in test/equivalence/fixtures/decoders (DC6, DCC; their
 * expected frames come from scripts/equivalence/decoder_cases.py) and for an
 * authored isometric DT1 sub-tile decoded by the production decoder. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "unity/unity.h"
#include "core/index_frame.h"
#include "core/dt1_draw.h"
#include "render/canvas.h"
#include "render/spritecache.h"
#include "visual_test_support.h"

void setUp(void) { spritecache_clear(); }
void tearDown(void) { spritecache_clear(); }

/* Blit the frame's cached RLE onto a zeroed canvas the frame's size and
   compare every index. */
static void assert_round_trip(const DS1EDIT_INDEX_FRAME *f, const char *what)
{
   DS1_CANVAS cv;
   const DS1_RLE *r;
   int32_t x, y;
   char msg[160];

   if ((f->width == 0) || (f->height == 0))
      return;                                   /* empty frames draw nothing */
   r = spritecache_get(f->pixels, f, SC_ZOOM_11);
   snprintf(msg, sizeof(msg), "%s: no RLE", what);
   TEST_ASSERT_NOT_NULL_MESSAGE(r, msg);
   TEST_ASSERT_EQUAL_INT(1, canvas_create(&cv, f->width, f->height, 0));
   canvas_blit_rle(&cv, r, 0, 0, 0);
   for (y = 0; y < f->height; y++)
      for (x = 0; x < f->width; x++)
      {
         snprintf(msg, sizeof(msg), "%s pixel (%d,%d)", what, (int) x, (int) y);
         TEST_ASSERT_EQUAL_HEX8_MESSAGE(f->pixels[(size_t) y * f->stride + x],
                                        cv.pixels[(size_t) y * cv.stride + x], msg);
      }
   canvas_destroy(&cv);
}

static void round_trip_file(const char *name, int is_dcc)
{
   char path[512], what[200], err[200];
   unsigned char *bytes;
   size_t len, count = 0, i;
   DS1EDIT_INDEX_FRAME *frames = NULL;
   int ok;

   snprintf(path, sizeof(path), "%s/%s", DS1EDIT_DECODER_FIXTURES, name);
   bytes = visual_read_file(path, &len);
   TEST_ASSERT_NOT_NULL_MESSAGE(bytes, path);
   ok = is_dcc ? dcc_decode_indices(bytes, len, DS1EDIT_ALL_DIRECTIONS, &frames, &count, err, sizeof(err))
               : dc6_decode_indices(bytes, len, DS1EDIT_ALL_DIRECTIONS, &frames, &count, err, sizeof(err));
   TEST_ASSERT_EQUAL_INT_MESSAGE(1, ok, err);
   TEST_ASSERT_TRUE(count > 0);
   for (i = 0; i < count; i++)
   {
      snprintf(what, sizeof(what), "%s frame %u", name, (unsigned) i);
      assert_round_trip(&frames[i], what);
   }
   spritecache_clear();   /* the cache must never be keyed by a freed buffer */
   ds1edit_index_frames_free(frames, count);
   free(bytes);
}

void test_dc6_fixtures_round_trip(void)
{
   round_trip_file("dc6_rle_basic.dc6", 0);
   round_trip_file("dc6_multi_direction.dc6", 0);
   round_trip_file("dc6_clip.dc6", 0);
}

void test_dcc_fixtures_round_trip(void)
{
   round_trip_file("dcc_single.dcc", 1);
   round_trip_file("dcc_sequence.dcc", 1);
   round_trip_file("dcc_flag0.dcc", 1);
}

void test_dt1_isometric_subtile_round_trips(void)
{
   /* An isometric sub-tile is 256 bytes laid out on a 32x15 diamond. */
   uint8_t data[256], buf[32 * 15];
   DS1EDIT_INDEX_FRAME f;
   int i;

   for (i = 0; i < 256; i++)
      data[i] = (uint8_t) (i % 254 + 1);
   memset(buf, 0, sizeof(buf));
   decode_sub_tile_isometric(buf, 32, 15, 0, 0, data, 256);
   memset(&f, 0, sizeof(f));
   f.width = 32;
   f.height = 15;
   f.stride = 32;
   f.pixels = buf;
   f.pixels_len = sizeof(buf);
   assert_round_trip(&f, "dt1 isometric sub-tile");
}

int main(void)
{
   UNITY_BEGIN();
   RUN_TEST(test_dc6_fixtures_round_trip);
   RUN_TEST(test_dcc_fixtures_round_trip);
   RUN_TEST(test_dt1_isometric_subtile_round_trips);
   return UNITY_END();
}
