/* The view geometry shared by the GPU and software paths (view_geom.c). These
 * pin the behaviour the move out of preview.c must not change: stable layer
 * ordering, the light distance, tile picking, and clamped visible bounds. */

#include <string.h>

#include "unity/unity.h"
#include "structs.h"
#include "render/view_geom.h"

static DS1_S s_ds1[1];
DS1_S *glb_ds1 = s_ds1;

void setUp(void)
{
   memset(s_ds1, 0, sizeof(s_ds1));
   s_ds1[0].width = 10;
   s_ds1[0].height = 10;
   s_ds1[0].tile_w = 160;
   s_ds1[0].tile_h = 80;
   glb_ds1edit.mode = MOD_T;
   glb_ds1edit.win_preview.x0 = -800;
   glb_ds1edit.win_preview.y0 = -100;
   glb_ds1edit.win_preview.w = 1600;
   glb_ds1edit.win_preview.h = 1000;
}

void tearDown(void) {}

void test_sort_is_by_height_then_original_index(void)
{
   ORDER_DATA_S o[4] = { { 0, 5 }, { 1, 1 }, { 2, 5 }, { 3, 0 } };
   wpreview_sort_order_data(o, 4);
   TEST_ASSERT_EQUAL_INT(3, o[0].idx);
   TEST_ASSERT_EQUAL_INT(1, o[1].idx);
   TEST_ASSERT_EQUAL_INT(0, o[2].idx);
   TEST_ASSERT_EQUAL_INT(2, o[3].idx);
}

void test_light_distance_doubles_the_vertical_axis(void)
{
   TEST_ASSERT_EQUAL_INT(5, wpreview_light_dist(0, 0, 3, 2));    /* sqrt(9 + 16) */
   TEST_ASSERT_EQUAL_INT(0, wpreview_light_dist(7, 7, 7, 7));
}

void test_coord_to_tile_picks_the_diamond(void)
{
   int cx, cy;
   coord_to_tile(0, 80, 40, &cx, &cy);       /* centre of tile (0,0) */
   TEST_ASSERT_EQUAL_INT(0, cx);
   TEST_ASSERT_EQUAL_INT(0, cy);
   coord_to_tile(0, 160, 80, &cx, &cy);      /* centre of tile (1,0) */
   TEST_ASSERT_EQUAL_INT(1, cx);
   TEST_ASSERT_EQUAL_INT(0, cy);
}

void test_visible_bounds_are_clamped_to_the_map(void)
{
   int min_x, max_x, min_y, max_y;
   wpreview_get_visible_tile_bounds(0, &min_x, &max_x, &min_y, &max_y);
   TEST_ASSERT_EQUAL_INT(0, min_x);
   TEST_ASSERT_EQUAL_INT(9, max_x);
   TEST_ASSERT_EQUAL_INT(0, min_y);
   TEST_ASSERT_EQUAL_INT(9, max_y);
}

void test_visible_bounds_contain_the_tile_under_the_view_centre(void)
{
   int min_x, max_x, min_y, max_y, cx, cy;

   s_ds1[0].width = 200;
   s_ds1[0].height = 200;
   glb_ds1edit.win_preview.x0 = 0;
   glb_ds1edit.win_preview.y0 = 4000;
   glb_ds1edit.win_preview.w = 640;
   glb_ds1edit.win_preview.h = 480;
   wpreview_get_visible_tile_bounds(0, &min_x, &max_x, &min_y, &max_y);
   coord_to_tile(0, 320, 4240, &cx, &cy);
   TEST_ASSERT_TRUE(min_x <= cx && cx <= max_x);
   TEST_ASSERT_TRUE(min_y <= cy && cy <= max_y);
   TEST_ASSERT_TRUE(max_x - min_x < 40);
   TEST_ASSERT_TRUE(min_x > 0);
}

int main(void)
{
   UNITY_BEGIN();
   RUN_TEST(test_sort_is_by_height_then_original_index);
   RUN_TEST(test_light_distance_doubles_the_vertical_axis);
   RUN_TEST(test_coord_to_tile_picks_the_diamond);
   RUN_TEST(test_visible_bounds_are_clamped_to_the_map);
   RUN_TEST(test_visible_bounds_contain_the_tile_under_the_view_centre);
   return UNITY_END();
}
