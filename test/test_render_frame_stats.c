/* Frame-time statistics for the --selftest report (frame_stats.c). Unity is
 * built without double assertions here, so values are compared by hand. */

#include <string.h>

#include "unity/unity.h"
#include "render/frame_stats.h"

static FRAME_STATS s;

void setUp(void) { TEST_ASSERT_EQUAL_INT(1, frame_stats_init(&s, 16)); }
void tearDown(void) { frame_stats_free(&s); }

static int near(double a, double b) { return (a - b < 1e-9) && (b - a < 1e-9); }

void test_percentiles_use_nearest_rank(void)
{
   int i;
   for (i = 10; i >= 1; i--)
      frame_stats_add(&s, (double) i);
   TEST_ASSERT_TRUE(near(5.0, frame_stats_percentile(&s, 50.0)));
   TEST_ASSERT_TRUE(near(10.0, frame_stats_percentile(&s, 95.0)));
   TEST_ASSERT_TRUE(near(1.0, frame_stats_percentile(&s, 0.0)));
   TEST_ASSERT_TRUE(near(10.0, frame_stats_percentile(&s, 100.0)));
}

void test_percentile_rank_is_not_pushed_up_by_float_error(void)
{
   FRAME_STATS big;
   int i;
   /* 7.0 / 100.0 * 100.0 is 7.000000000000001: a bare ceil() picks rank 8. */
   TEST_ASSERT_EQUAL_INT(1, frame_stats_init(&big, 100));
   for (i = 1; i <= 100; i++)
      frame_stats_add(&big, (double) i);
   TEST_ASSERT_TRUE(near(7.0, frame_stats_percentile(&big, 7.0)));
   TEST_ASSERT_TRUE(near(29.0, frame_stats_percentile(&big, 29.0)));
   TEST_ASSERT_TRUE(near(57.0, frame_stats_percentile(&big, 57.0)));
   frame_stats_free(&big);
}

void test_format_rejects_null_frame(void)
{
   char out[512];
   TEST_ASSERT_EQUAL_INT(0, frame_stats_format(NULL, NULL, NULL, out, sizeof(out)));
}

void test_empty_stats_report_zero(void)
{
   TEST_ASSERT_TRUE(near(0.0, frame_stats_percentile(&s, 50.0)));
}

void test_samples_beyond_capacity_are_ignored(void)
{
   int i;
   for (i = 0; i < 40; i++)
      frame_stats_add(&s, 1.0);
   TEST_ASSERT_EQUAL_INT(16, s.count);
}

void test_histogram_bucket_edges(void)
{
   int c[FRAME_STATS_BUCKETS];
   frame_stats_add(&s, 3.99);    /* lt4    */
   frame_stats_add(&s, 4.0);     /* lt8    */
   frame_stats_add(&s, 16.69);   /* lt16_7 */
   frame_stats_add(&s, 16.7);    /* lt25   */
   frame_stats_add(&s, 100.0);   /* ge100  */
   frame_stats_histogram(&s, c);
   TEST_ASSERT_EQUAL_INT(1, c[0]);
   TEST_ASSERT_EQUAL_INT(1, c[1]);
   TEST_ASSERT_EQUAL_INT(0, c[2]);
   TEST_ASSERT_EQUAL_INT(1, c[3]);
   TEST_ASSERT_EQUAL_INT(1, c[4]);
   TEST_ASSERT_EQUAL_INT(1, c[8]);
}

void test_report_lines_are_exact(void)
{
   FRAME_STATS compose, present;
   char out[512];

   TEST_ASSERT_EQUAL_INT(1, frame_stats_init(&compose, 4));
   TEST_ASSERT_EQUAL_INT(1, frame_stats_init(&present, 4));
   frame_stats_add(&s, 10.0);
   frame_stats_add(&s, 20.0);
   frame_stats_add(&compose, 5.0);
   frame_stats_add(&compose, 6.0);
   frame_stats_add(&present, 1.0);
   frame_stats_add(&present, 2.0);
   TEST_ASSERT_EQUAL_INT(1, frame_stats_format(&s, &compose, &present, out, sizeof(out)));
   TEST_ASSERT_EQUAL_STRING(
      "selftest: frametimes n=2 frame_median_ms=10.000 frame_p95_ms=20.000 "
      "compose_median_ms=5.000 present_median_ms=1.000 fps_median=100.0\n"
      "selftest: histogram_ms lt4=0 lt8=0 lt12=1 lt16_7=0 lt25=1 lt33_4=0 lt50=0 "
      "lt100=0 ge100=0\n", out);
   TEST_ASSERT_EQUAL_INT(0, frame_stats_format(&s, &compose, &present, out, 20));
   frame_stats_free(&compose);
   frame_stats_free(&present);
}

int main(void)
{
   UNITY_BEGIN();
   RUN_TEST(test_percentiles_use_nearest_rank);
   RUN_TEST(test_percentile_rank_is_not_pushed_up_by_float_error);
   RUN_TEST(test_format_rejects_null_frame);
   RUN_TEST(test_empty_stats_report_zero);
   RUN_TEST(test_samples_beyond_capacity_are_ignored);
   RUN_TEST(test_histogram_bucket_edges);
   RUN_TEST(test_report_lines_are_exact);
   return UNITY_END();
}
