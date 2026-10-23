/* Streamed BMP writer (src/render/bmp_stream.c): the banded headless render
 * appends each band's rows, so the file must not depend on the band height. */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "unity/unity.h"
#include "render/bmp_stream.h"

void setUp(void) {}
void tearDown(void) {}

enum { W = 3, H = 5 };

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

/* source pixels: R,G,B,A bytes (Allegro ABGR_8888_LE memory order) */
static void fill_source(uint8_t *src)
{
   int i;

   for (i = 0; i < W * H; i++)
   {
      src[i * 4 + 0] = (uint8_t) (i * 5 + 1);     /* R */
      src[i * 4 + 1] = (uint8_t) (i * 5 + 2);     /* G */
      src[i * 4 + 2] = (uint8_t) (i * 5 + 3);     /* B */
      src[i * 4 + 3] = 0;                         /* A: must be written opaque */
   }
}

void test_header_and_pixels_are_32_bit_top_down_bgra(void)
{
   uint8_t src[W * H * 4], got[54 + W * H * 4 + 4];
   BMP_STREAM b;
   size_t n;
   int i;

   fill_source(src);
   TEST_ASSERT_EQUAL_INT(1, bmp_stream_begin(&b, "test_render_bmp_a.bmp", W, H));
   TEST_ASSERT_EQUAL_INT(1, bmp_stream_rows(&b, src, H, W * 4));
   TEST_ASSERT_EQUAL_INT(1, bmp_stream_end(&b));
   n = slurp("test_render_bmp_a.bmp", got, sizeof(got));
   remove("test_render_bmp_a.bmp");

   TEST_ASSERT_EQUAL_size_t(54 + W * H * 4, n);
   TEST_ASSERT_EQUAL_MEMORY("BM", got, 2);
   TEST_ASSERT_EQUAL_UINT32(54 + W * H * 4, (uint32_t) (got[2] | got[3] << 8 | got[4] << 16 | (uint32_t) got[5] << 24));
   TEST_ASSERT_EQUAL_UINT8(54, got[10]);
   TEST_ASSERT_EQUAL_UINT8(40, got[14]);
   TEST_ASSERT_EQUAL_UINT8(W, got[18]);
   TEST_ASSERT_EQUAL_HEX8(0xFB, got[22]);          /* height -5: top-down */
   TEST_ASSERT_EQUAL_HEX8(0xFF, got[25]);
   TEST_ASSERT_EQUAL_UINT8(32, got[28]);
   TEST_ASSERT_EQUAL_UINT8(0, got[30]);            /* BI_RGB */
   for (i = 0; i < W * H; i++)
   {
      TEST_ASSERT_EQUAL_UINT8(src[i * 4 + 2], got[54 + i * 4 + 0]);   /* B */
      TEST_ASSERT_EQUAL_UINT8(src[i * 4 + 1], got[54 + i * 4 + 1]);   /* G */
      TEST_ASSERT_EQUAL_UINT8(src[i * 4 + 0], got[54 + i * 4 + 2]);   /* R */
      TEST_ASSERT_EQUAL_UINT8(0xFF, got[54 + i * 4 + 3]);
   }
}

void test_any_band_height_writes_the_same_file(void)
{
   uint8_t src[W * H * 4], whole[54 + W * H * 4 + 4], part[54 + W * H * 4 + 4];
   BMP_STREAM b;
   size_t n1, n2;
   int bh, y;

   fill_source(src);
   TEST_ASSERT_EQUAL_INT(1, bmp_stream_begin(&b, "test_render_bmp_w.bmp", W, H));
   TEST_ASSERT_EQUAL_INT(1, bmp_stream_rows(&b, src, H, W * 4));
   TEST_ASSERT_EQUAL_INT(1, bmp_stream_end(&b));
   n1 = slurp("test_render_bmp_w.bmp", whole, sizeof(whole));
   for (bh = 1; bh <= H + 1; bh++)
   {
      TEST_ASSERT_EQUAL_INT(1, bmp_stream_begin(&b, "test_render_bmp_p.bmp", W, H));
      for (y = 0; y < H; y += bh)
         TEST_ASSERT_EQUAL_INT(1, bmp_stream_rows(&b, src + y * W * 4,
                                                  (y + bh <= H) ? bh : H - y, W * 4));
      TEST_ASSERT_EQUAL_INT(1, bmp_stream_end(&b));
      n2 = slurp("test_render_bmp_p.bmp", part, sizeof(part));
      TEST_ASSERT_EQUAL_size_t(n1, n2);
      TEST_ASSERT_EQUAL_MEMORY(whole, part, n1);
   }
   remove("test_render_bmp_w.bmp");
   remove("test_render_bmp_p.bmp");
}

void test_missing_rows_or_overflow_are_refused(void)
{
   uint8_t src[W * 2 * 4];
   BMP_STREAM b;

   memset(src, 0, sizeof(src));
   TEST_ASSERT_EQUAL_INT(1, bmp_stream_begin(&b, "test_render_bmp_x.bmp", W, H));
   TEST_ASSERT_EQUAL_INT(1, bmp_stream_rows(&b, src, 2, W * 4));
   TEST_ASSERT_EQUAL_INT(0, bmp_stream_end(&b));            /* 3 rows short */
   TEST_ASSERT_EQUAL_INT(1, bmp_stream_begin(&b, "test_render_bmp_x.bmp", W, 1));
   TEST_ASSERT_EQUAL_INT(0, bmp_stream_rows(&b, src, 2, W * 4));   /* too many rows */
   bmp_stream_end(&b);
   remove("test_render_bmp_x.bmp");
   TEST_ASSERT_EQUAL_INT(0, bmp_stream_begin(&b, "test_render_bmp_x.bmp", 0, 4));
   TEST_ASSERT_EQUAL_INT(0, bmp_stream_begin(&b, "test_render_bmp_x.bmp", 4, -1));
}

static int exists(const char *path)
{
   FILE *f = fopen(path, "rb");

   if (f != NULL)
      fclose(f);
   return f != NULL;
}

/* A failed render leaves no partial file: end() on a short or failed stream
   removes it, and a stream that cannot be opened creates nothing. */
void test_a_failed_stream_leaves_no_file(void)
{
   uint8_t src[W * 2 * 4];
   BMP_STREAM b;

   memset(src, 0, sizeof(src));
   TEST_ASSERT_EQUAL_INT(1, bmp_stream_begin(&b, "test_render_bmp_f.bmp", W, H));
   TEST_ASSERT_EQUAL_INT(1, bmp_stream_rows(&b, src, 2, W * 4));
   TEST_ASSERT_FALSE(exists("test_render_bmp_f.bmp"));      /* written beside it until it is whole */
   TEST_ASSERT_EQUAL_INT(0, bmp_stream_end(&b));            /* 3 rows short */
   TEST_ASSERT_FALSE(exists("test_render_bmp_f.bmp.ds1part"));
   TEST_ASSERT_FALSE(exists("test_render_bmp_f.bmp"));

   TEST_ASSERT_EQUAL_INT(1, bmp_stream_begin(&b, "test_render_bmp_f.bmp", W, 1));
   TEST_ASSERT_EQUAL_INT(0, bmp_stream_rows(&b, src, 2, W * 4));   /* too many rows */
   TEST_ASSERT_EQUAL_INT(0, bmp_stream_end(&b));
   TEST_ASSERT_FALSE(exists("test_render_bmp_f.bmp"));

   TEST_ASSERT_EQUAL_INT(1, bmp_stream_begin(&b, "test_render_bmp_f.bmp", W, H));
   bmp_stream_abort(&b);                                    /* the caller's own failure */
   TEST_ASSERT_FALSE(exists("test_render_bmp_f.bmp"));

   TEST_ASSERT_EQUAL_INT(0, bmp_stream_begin(&b, "no_such_dir_ds1edit/x.bmp", W, H));
   TEST_ASSERT_FALSE(exists("no_such_dir_ds1edit/x.bmp"));
}

/* A render never deletes a file it did not create: the existence of each
   output is recorded before anything is opened, and cleanup after a failure
   that happened before the open (an unsupported extension, an fopen failure)
   leaves a pre-existing user file with its original bytes. */
void test_cleanup_never_deletes_a_pre_existing_file(void)
{
   static const char original[] = "the user's own file";
   uint8_t got[64];
   size_t n;
   FILE *f;
   int existed;

   f = fopen("test_render_bmp_sentinel.out", "wb");
   TEST_ASSERT_NOT_NULL(f);
   fwrite(original, 1, sizeof(original), f);
   fclose(f);

   existed = bmp_stream_path_exists("test_render_bmp_sentinel.out");
   TEST_ASSERT_TRUE(existed);
   bmp_stream_remove_if_new("test_render_bmp_sentinel.out", existed);   /* failed before open */
   TEST_ASSERT_TRUE(exists("test_render_bmp_sentinel.out"));
   n = slurp("test_render_bmp_sentinel.out", got, sizeof(got));
   TEST_ASSERT_EQUAL_size_t(sizeof(original), n);
   TEST_ASSERT_EQUAL_MEMORY(original, got, n);
   remove("test_render_bmp_sentinel.out");

   /* a file this render created is removed */
   existed = bmp_stream_path_exists("test_render_bmp_sentinel.out");
   TEST_ASSERT_FALSE(existed);
   f = fopen("test_render_bmp_sentinel.out", "wb");
   fclose(f);
   bmp_stream_remove_if_new("test_render_bmp_sentinel.out", existed);
   TEST_ASSERT_FALSE(exists("test_render_bmp_sentinel.out"));
   bmp_stream_remove_if_new(NULL, 0);                         /* no crash */
}

/* A file already at the output path survives a stream that fails (short, or
   abandoned), and is replaced only by a complete one. */
void test_a_failed_stream_leaves_an_existing_file_alone(void)
{
   static const char original[] = "keep me";
   uint8_t src[W * H * 4], got[64 + W * H * 4];
   BMP_STREAM b;
   FILE *f = fopen("test_render_bmp_keep.bmp", "wb");
   size_t n;

   TEST_ASSERT_NOT_NULL(f);
   fwrite(original, 1, sizeof(original), f);
   fclose(f);
   memset(src, 0, sizeof(src));

   TEST_ASSERT_EQUAL_INT(1, bmp_stream_begin(&b, "test_render_bmp_keep.bmp", W, H));
   TEST_ASSERT_EQUAL_INT(1, bmp_stream_rows(&b, src, 2, W * 4));
   TEST_ASSERT_EQUAL_INT(0, bmp_stream_end(&b));
   n = slurp("test_render_bmp_keep.bmp", got, sizeof(got));
   TEST_ASSERT_EQUAL_size_t(sizeof(original), n);
   TEST_ASSERT_EQUAL_MEMORY(original, got, n);

   TEST_ASSERT_EQUAL_INT(1, bmp_stream_begin(&b, "test_render_bmp_keep.bmp", W, H));
   bmp_stream_abort(&b);
   n = slurp("test_render_bmp_keep.bmp", got, sizeof(got));
   TEST_ASSERT_EQUAL_size_t(sizeof(original), n);

   TEST_ASSERT_EQUAL_INT(1, bmp_stream_begin(&b, "test_render_bmp_keep.bmp", W, H));
   TEST_ASSERT_EQUAL_INT(1, bmp_stream_rows(&b, src, H, W * 4));
   TEST_ASSERT_EQUAL_INT(1, bmp_stream_end(&b));
   n = slurp("test_render_bmp_keep.bmp", got, sizeof(got));
   TEST_ASSERT_EQUAL_size_t(54 + W * H * 4, n);             /* replaced by the complete one */
   TEST_ASSERT_FALSE(exists("test_render_bmp_keep.bmp.ds1part"));
   remove("test_render_bmp_keep.bmp");
}

/* A file the format cannot describe is refused up front, with a reason. */
void test_size_check_names_the_reason(void)
{
   TEST_ASSERT_NULL(bmp_stream_size_problem(16000, 8000));
   TEST_ASSERT_NOT_NULL(bmp_stream_size_problem(0, 8000));
   TEST_ASSERT_NOT_NULL(bmp_stream_size_problem(40000, 40000));        /* 6.4 GB */
   TEST_ASSERT_NOT_NULL(bmp_stream_size_problem(2147483647, 2147483647)); /* no int32/size_t wrap */
}

int main(void)
{
   UNITY_BEGIN();
   RUN_TEST(test_header_and_pixels_are_32_bit_top_down_bgra);
   RUN_TEST(test_any_band_height_writes_the_same_file);
   RUN_TEST(test_missing_rows_or_overflow_are_refused);
   RUN_TEST(test_size_check_names_the_reason);
   RUN_TEST(test_a_failed_stream_leaves_no_file);
   RUN_TEST(test_cleanup_never_deletes_a_pre_existing_file);
   RUN_TEST(test_a_failed_stream_leaves_an_existing_file_alone);
   return UNITY_END();
}
